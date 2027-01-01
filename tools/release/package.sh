#!/usr/bin/env bash
# Packages a built Client for a GitHub release: a .dmg on macOS, a .zip on
# Windows. The `release` path of .github/workflows/ci.yml runs this on a `v*`
# tag; it is a script rather than inline workflow steps so that the exact
# packaging CI performs can be dry-run on a developer's machine.
#
#   client/tools/release/package.sh <build dir> <version> <output dir>
#
#   <build dir>   the configured product tree, e.g. client/build/ninja; the
#                 Release outputs are read from <build dir>/bin/Release
#   <version>     the version being released, e.g. 2.6.0 (no leading `v`)
#   <output dir>  receives the package plus <package>.notes.md, a fragment
#                 the release job pastes into the release notes
#
# Environment (all optional; each group is all-or-nothing):
#
#   MACOS_SIGNING_IDENTITY       a "Developer ID Application: ..." identity
#                                already in a keychain codesign can reach.
#                                Unset: the app is ad-hoc signed, and the
#                                notes say Gatekeeper will refuse it.
#   APPLE_ID, APPLE_TEAM_ID,     notarisation credentials for notarytool
#   APPLE_APP_SPECIFIC_PASSWORD  (requires MACOS_SIGNING_IDENTITY). The app is
#                                notarised and stapled on its own, then the
#                                .dmg, so the copy a user drags out of the
#                                image carries its ticket and opens offline.
#   SCADA_SOURCE_DIRS            space-separated git checkouts whose remote and
#                                commit are recorded in SOURCES.txt -- the
#                                client and every sibling product it was built
#                                from, which is the Corresponding Source.
#
# THE DISPLAY RUNTIME IS NEVER PACKAGED HERE. The runtime binary's licence is
# not settled (superproject tasks.md 788), and a Client without it is a
# supported state: schematic windows report that there is no display runtime
# (ADR 0013). A build configured with SCADA_DISPLAY_RUNTIME_LIBRARY stages the
# library beside the executable, so this script removes it explicitly and then
# refuses a package that still contains one. Lifting this is a deliberate
# change to this script once 788 is closed, never a configure option.

set -euo pipefail

if [ $# -ne 3 ]; then
  sed -n '2,/^$/p' "$0" | sed 's/^# \{0,1\}//'
  exit 2
fi

build_dir=$(cd "$1" && pwd)
version=$2
mkdir -p "$3"
out_dir=$(cd "$3" && pwd)
bin_dir="$build_dir/bin/Release"
here=$(cd "$(dirname "$0")" && pwd)
client_root=$(cd "$here/../.." && pwd)
name_base="Telecontrol-SCADA-Client-$version"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

die() { echo "package.sh: $*" >&2; exit 1; }

# One triplet directory under vcpkg_installed (plus vcpkg's own bookkeeping).
triplet_dir() {
  local d
  for d in "$build_dir"/vcpkg_installed/*/; do
    case "$(basename "$d")" in vcpkg) continue ;; esac
    [ -d "$d/share" ] && { echo "${d%/}"; return; }
  done
  die "no vcpkg_installed/<triplet> under $build_dir"
}

# The documents that travel with every package: the client's own licence and
# notices, the third-party licence of every vcpkg port linked into it, and
# where the exact sources are.
stage_documents() {
  local dest=$1 port_dir port
  cp "$client_root/LICENSE" "$client_root/COPYRIGHT" "$client_root/NOTICE" "$dest/"
  # LICENSE-EXCEPTION.txt is deliberately absent: it is a draft marked
  # NOT IN FORCE (tasks.md 788) and ships only once it grants something.

  # Every port's `copyright` file, which is where vcpkg puts the licence text
  # of what it built. Static linking (macOS) and DLLs (Windows) both
  # distribute these libraries, so their notices go with the binary.
  mkdir -p "$dest/THIRD-PARTY-LICENSES"
  for port_dir in "$(triplet_dir)"/share/*/; do
    port=$(basename "$port_dir")
    [ -f "$port_dir/copyright" ] &&
      cp "$port_dir/copyright" "$dest/THIRD-PARTY-LICENSES/$port.txt"
  done
  # The icons are Lucide (ISC), compiled into the binary: NOTICE names them,
  # and the licence text it points to has to travel with every copy too.
  cp "$client_root/res/icons/LICENSE" "$dest/THIRD-PARTY-LICENSES/lucide.txt"

  {
    echo "Telecontrol SCADA Client $version"
    echo
    echo "Built from these sources (GPL-3.0 Corresponding Source):"
    local d
    for d in ${SCADA_SOURCE_DIRS:-$client_root}; do
      if git -C "$d" rev-parse HEAD >/dev/null 2>&1; then
        printf '  %-16s %s @ %s\n' "$(basename "$d")" \
          "$(git -C "$d" remote get-url origin 2>/dev/null || echo '?')" \
          "$(git -C "$d" rev-parse HEAD)"
      fi
    done
  } > "$dest/SOURCES.txt"
}

refuse_display_runtime() {
  local found
  found=$(find "$1" -iname '*display_runtime*' -print)
  [ -z "$found" ] || die "the display runtime must not be packaged (tasks.md 788): $found"
}

# smoke_test <executable> [<PATH>] [<Qt platform>] [<module>]
# Starts the packaged executable, offscreen by default, and expects it still
# running after a few seconds. A missing DLL or dylib ends the process at once,
# so this is what proves the package is self-contained rather than working only
# beside the build tree. The PATH is the client's alone; the script's own tools
# keep theirs. On Windows a client without its platform plugin runs on too, in
# an error box that waits for a click, so there the plugin is given as the module
# that has to be loaded.
smoke_test() {
  local exe=$1 child_path=${2:-$PATH} platform=${3:-offscreen} module=${4:-}
  echo "package.sh: smoke-testing $exe"
  (unset QT_PLUGIN_PATH
   export PATH=$child_path QT_QPA_PLATFORM=$platform
   exec "$exe") > "$work/smoke.log" 2>&1 &
  local pid=$!
  sleep 10
  if kill -0 "$pid" 2>/dev/null; then
    local loaded=1 found=
    if [ -n "$module" ]; then
      # By process id: another Client may be running on this computer.
      found=$(tasklist //nh //m "$module" //fi "pid eq $(cat "/proc/$pid/winpid")" 2>&1 || true)
      grep -qi "^$(basename "$exe")" <<< "$found" || loaded=
    fi
    kill "$pid" 2>/dev/null || true
    wait "$pid" 2>/dev/null || true
    [ -n "$loaded" ] || die "the packaged client runs without $module, so it shows Qt's error box and no window: $found"
    echo "package.sh: still running after 10 s -- ok"
  else
    local rc=0
    wait "$pid" || rc=$?
    cat "$work/smoke.log" >&2
    die "the packaged client exited within 10 s (exit code $rc)"
  fi
}

# Signs every Mach-O inside the bundle first and the bundle last. codesign
# seals nested code by its own signature, so signing only the outer bundle
# fails ("code object is not signed at all") the moment a dylib, framework or
# plugin is added; --deep is no substitute, because it does not apply the
# entitlements to nested code and Apple advises against it for signing. Today
# the bundle holds one executable (Qt is static on arm64-osx), so the loop is
# what keeps a future nested binary from breaking the release on first use.
# "$@" is the codesign options shared by every item.
sign_bundle() {
  local app=$1 f
  shift
  while IFS= read -r -d '' f; do
    if file -b "$f" | grep -q 'Mach-O'; then
      codesign --force "$@" "$f"
    fi
  done < <(find "$app/Contents" -type f ! -path "$app/Contents/MacOS/client" \
    ! -path '*/_CodeSignature/*' -print0)
  # Frameworks and nested bundles are sealed as a whole, after their contents.
  while IFS= read -r -d '' f; do
    codesign --force "$@" "$f"
  done < <(find "$app/Contents" -depth \( -name '*.framework' -o -name '*.app' \
    -o -name '*.bundle' -o -name '*.plugin' \) -type d -print0)
  codesign --force "$@" --entitlements "$entitlements" "$app"
}

# Submits one file to Apple's notary service and fails unless it is accepted.
# `notarytool submit --wait` exits 0 once the service reaches ANY final state,
# Invalid and Rejected included (notarytool(1)), so the status is read from
# the JSON rather than trusted from the exit code, and a refusal prints the
# notary log, which is the only place that says what was wrong.
notarise() {
  local file=$1 out id status
  local creds=(--apple-id "$APPLE_ID" --team-id "$APPLE_TEAM_ID"
    --password "$APPLE_APP_SPECIFIC_PASSWORD")
  echo "package.sh: notarising $(basename "$file")"
  out=$(xcrun notarytool submit "$file" --wait --output-format json "${creds[@]}") ||
    die "notarytool submit failed: $out"
  id=$(plutil -extract id raw -o - - <<<"$out" 2>/dev/null || true)
  status=$(plutil -extract status raw -o - - <<<"$out" 2>/dev/null || true)
  echo "package.sh: submission ${id:-?}: ${status:-?}"
  if [ "$status" != "Accepted" ]; then
    [ -n "$id" ] && xcrun notarytool log "$id" "${creds[@]}" >&2 || true
    die "notarisation of $(basename "$file") ended as '${status:-unknown}': $out"
  fi
}

package_macos() {
  local arch app_name app dmg notes identity minos entitlements
  arch=$(uname -m)
  app_name="Telecontrol SCADA Client.app"
  dmg="$out_dir/$name_base-macos-$arch.dmg"
  notes="$dmg.notes.md"
  identity=${MACOS_SIGNING_IDENTITY:-}
  entitlements="$client_root/app/qt/client.entitlements"

  [ -d "$bin_dir/client.app" ] || die "no $bin_dir/client.app; build Release first"

  local stage="$work/dmg"
  mkdir -p "$stage"
  app="$stage/$app_name"
  # ditto rather than cp -R: it preserves the bundle's extended attributes
  # and symlinks exactly, which codesign later checks.
  ditto "$bin_dir/client.app" "$app"
  rm -f "$app"/Contents/MacOS/*display_runtime*
  # The runtime's stencil goes with it; codesign refuses it there besides.
  rm -rf "$app/Contents/MacOS/Stencils"
  refuse_display_runtime "$app"

  # codesign refuses a bundle with data files under Contents/MacOS ("code
  # object is not signed at all / In subcomponent: .../client_ru.qm"), which
  # is where the build mirrors the catalogs because InstalledTranslation reads
  # applicationDirPath() + "/translations". Move them to Resources, where a
  # bundle's data belongs, and leave a symlink at the path the app reads:
  # a symlink is sealed as a symlink, and the lookup resolves through it.
  if [ -d "$app/Contents/MacOS/translations" ]; then
    mv "$app/Contents/MacOS/translations" "$app/Contents/Resources/translations"
    ln -s ../Resources/translations "$app/Contents/MacOS/translations"
  fi

  # Qt is static on arm64-osx, so the bundle should link nothing outside the
  # OS. A dylib from a build machine's prefix would load here and nowhere
  # else; refuse it rather than discover it on a user's Mac.
  local foreign
  foreign=$(otool -L "$app/Contents/MacOS/client" | tail -n +2 |
    awk '{print $1}' | grep -v -E '^(/usr/lib/|/System/Library/)' || true)
  [ -z "$foreign" ] || die "client links libraries outside the OS: $foreign"

  minos=$(otool -l "$app/Contents/MacOS/client" |
    awk '/LC_BUILD_VERSION/{f=1} f&&$1=="minos"{print $2; exit}')

  local docs="$stage/Documents"
  mkdir -p "$docs"
  stage_documents "$docs"
  ln -s /Applications "$stage/Applications"

  if [ -n "$identity" ]; then
    # --options runtime is the hardened runtime, which notarisation requires.
    # --timestamp is a secure timestamp from Apple, which it also requires.
    sign_bundle "$app" --options runtime --timestamp --sign "$identity"
  else
    # Ad hoc. The linker already ad-hoc signed the executable, but that seal
    # covers only the Mach-O; re-signing the bundle seals its resources and
    # translations too, so a damaged download is detected rather than run.
    sign_bundle "$app" --sign -
  fi
  codesign --verify --deep --strict --verbose=2 "$app"
  smoke_test "$app/Contents/MacOS/client"

  local notarising=
  if [ -n "$identity" ] && [ -n "${APPLE_ID:-}" ]; then
    notarising=1
    # The app first, on its own. A ticket stapled to the .dmg covers the
    # image, but the copy a user drags into /Applications leaves that ticket
    # behind, and its first launch then asks Apple online -- which a SCADA
    # workstation on an isolated network cannot do. Stapling the app itself
    # makes that first launch work offline. notarytool takes a zip, not a
    # bare bundle; ditto --keepParent makes the archive Apple documents.
    ditto -c -k --keepParent "$app" "$work/app.zip"
    notarise "$work/app.zip"
    rm -f "$work/app.zip"
    xcrun stapler staple "$app"
    xcrun stapler validate "$app"
    codesign --verify --deep --strict --verbose=2 "$app"
    spctl --assess --type execute --verbose=2 "$app"
  fi

  # hdiutil on hosted macOS runners intermittently fails with "Resource
  # busy"; a short retry is the usual remedy.
  rm -f "$dmg"
  # The size is given with room to spare: on macOS 26.7 hdiutil's own estimate
  # was too small for this one large executable ("No space left on device",
  # 2026-12-31). Compression leaves the empty part out of the .dmg.
  local size_mb
  size_mb=$(($(du -sm "$stage" | cut -f1) + 64))
  local attempt
  for attempt in 1 2 3; do
    if hdiutil create -volname "Telecontrol SCADA Client $version" \
        -size "${size_mb}m" -srcfolder "$stage" -ov -format UDZO "$dmg"; then
      break
    fi
    [ "$attempt" = 3 ] && die "hdiutil create failed three times"
    sleep 5
  done

  local signing
  if [ -n "$identity" ]; then
    codesign --force --timestamp --sign "$identity" "$dmg"
    codesign --verify --strict --verbose=2 "$dmg"
    if [ -n "$notarising" ]; then
      # Then the image, so the download itself passes Gatekeeper when opened;
      # stapling attaches the ticket so that check works offline too.
      notarise "$dmg"
      xcrun stapler staple "$dmg"
      xcrun stapler validate "$dmg"
      spctl --assess --type open --context context:primary-signature -v "$dmg"
      signing="Signed with a Developer ID and notarised by Apple."
    else
      signing="Signed with a Developer ID but **not notarised**: macOS will refuse the first launch. Allow it in *System Settings → Privacy & Security → Open Anyway*."
    fi
  else
    # Control-click → Open no longer bypasses Gatekeeper since macOS 15, so
    # the notes give the two routes that still work.
    signing="**Not signed or notarised.** macOS will refuse to open it from a download. After the first refusal, allow it in *System Settings → Privacy & Security → Open Anyway*, or run \`xattr -dr com.apple.quarantine \"/Applications/$app_name\"\` once after copying it."
  fi

  cat > "$notes" <<EOF
**macOS** — \`$(basename "$dmg")\`: Apple silicon ($arch), macOS ${minos:-?} or later. Open the disk image and drag the app to *Applications*. $signing
EOF
  echo "package.sh: wrote $dmg"
}

package_windows() {
  local zip_name stage notes plugins crt
  zip_name="$name_base-windows-x64"
  stage="$work/$zip_name"
  notes="$out_dir/$zip_name.zip.notes.md"
  mkdir -p "$stage"

  [ -f "$bin_dir/client.exe" ] || die "no $bin_dir/client.exe; build Release first"
  cp "$bin_dir/client.exe" "$stage/"
  cp -R "$bin_dir/translations" "$stage/translations"

  # Qt is shared on x64-windows. Its plugins are not deployed beside the build
  # outputs (the CI test step points QT_PLUGIN_PATH at vcpkg's copy instead),
  # so the package carries vcpkg's whole plugin tree, its directories beside the
  # executable, as windeployqt puts them: Qt looks in the program's own
  # directory, but not in a `plugins/` there, since vcpkg's Qt is built to look
  # in `Qt6/plugins`. Releases up to 2.6.11 had `plugins/` and did not start. All
  # of it rather than a picked list, which could forget one.
  plugins="$(triplet_dir)/Qt6/plugins"
  [ -d "$plugins" ] || die "no Qt plugins at $plugins"
  [ -f "$plugins/platforms/qwindows.dll" ] || die "no platforms/qwindows.dll in $plugins"
  cp -R "$plugins/." "$stage/"

  # The DLL closure. vcpkg copies every DLL any target needs into the shared
  # bin/Release, test binaries' included, so the package takes exactly what
  # client.exe and the plugins import, transitively, and resolves each from
  # there. What only a plugin imports is not there but in vcpkg's own bin/.
  # Any other name has to be the CRT handled below or a DLL of Windows; one
  # that is neither would fail on the user's computer, so it ends the script.
  command -v dumpbin > /dev/null || die "no dumpbin on PATH; run from a developer command prompt"
  local triplet_bin
  triplet_bin="$(triplet_dir)/bin"
  local queue=("$stage/client.exe") crt_dlls=() f dll deps
  while IFS= read -r -d '' f; do queue+=("$f"); done \
    < <(find "$stage" -mindepth 2 -iname '*.dll' -print0)
  declare -A seen=()
  while [ ${#queue[@]} -gt 0 ]; do
    f=${queue[0]}
    queue=("${queue[@]:1}")
    deps=$(dumpbin //nologo //dependents "$f") || die "dumpbin cannot read $f"
    for dll in $(grep -io '^ *[a-z0-9_.+-]*\.dll' <<< "$deps" | tr -d ' '); do
      local key=${dll,,}
      [ -n "${seen[$key]:-}" ] && continue
      seen[$key]=1
      if [ -f "$bin_dir/$dll" ]; then
        cp "$bin_dir/$dll" "$stage/"
        queue+=("$stage/$dll")
        continue
      fi
      if [ -f "$triplet_bin/$dll" ]; then
        cp "$triplet_bin/$dll" "$stage/"
        queue+=("$stage/$dll")
        continue
      fi
      case "$key" in
        api-ms-win-*|ext-ms-*) continue ;;
        msvcp140*|vcruntime140*|concrt140*) crt_dlls+=("$dll"); continue ;;
        # In System32 only where somebody installed a redistributable.
        msvcp[0-9]*|msvcr[0-9]*|mfc[0-9]*|vcomp*|ucrtbased.dll)
          die "$(basename "$f") needs $dll, which is not part of Windows" ;;
      esac
      [ -f "/c/Windows/System32/$dll" ] ||
        die "$(basename "$f") needs $dll, which neither the build, vcpkg nor Windows has"
    done
  done

  # The MSVC runtime, so the client starts on a machine without the Visual
  # C++ Redistributable. VCToolsRedistDir is set by the developer command
  # prompt (ilammy/msvc-dev-cmd in CI); the files under its CRT directory are
  # the ones Microsoft designates for app-local redistribution.
  [ -n "${VCToolsRedistDir:-}" ] || die "VCToolsRedistDir is not set; run from a developer command prompt"
  local crts=("$(cygpath -u "$VCToolsRedistDir")"/x64/Microsoft.VC*.CRT)
  crt=${crts[0]}
  [ -d "$crt" ] || die "no MSVC CRT redist under $VCToolsRedistDir"
  cp "$crt"/*.dll "$stage/"
  # A debug runtime, say, is not among them.
  for dll in "${crt_dlls[@]}"; do
    [ -n "$(find "$stage" -maxdepth 1 -iname "$dll")" ] || die "no $dll in $crt"
  done

  refuse_display_runtime "$stage"
  stage_documents "$stage"

  # Run with nothing but the OS on PATH, so a DLL the closure missed fails
  # here instead of being found in the build tree.
  # On the native platform, which is the one whose plugin can be missing.
  smoke_test "$stage/client.exe" "/c/Windows/System32:/c/Windows" windows qwindows.dll

  rm -f "$out_dir/$zip_name.zip"
  (cd "$work" && 7z a -tzip -bd "$out_dir/$zip_name.zip" "$zip_name" > /dev/null)

  cat > "$notes" <<EOF
**Windows** — \`$zip_name.zip\`: Windows 10 or later, x64. Unzip anywhere and run \`client.exe\`. **Not code-signed**: Windows SmartScreen may warn on first launch; choose *More info* → *Run anyway*.
EOF
  echo "package.sh: wrote $out_dir/$zip_name.zip"
}

case "$(uname -s)" in
  Darwin) package_macos ;;
  MINGW*|MSYS*|CYGWIN*) package_windows ;;
  *) die "packaging is defined for macOS and Windows only" ;;
esac
