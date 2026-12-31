#include "screenshot_options.h"

#include "base/utf_convert.h"

#include <boost/program_options.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <Windows.h>
#include <shellapi.h>
#elif defined(__APPLE__)
#include <crt_externs.h>
#endif

namespace {

ScreenshotOptions g_options;
bool g_options_initialized = false;

std::string TrimAsciiWhitespace(std::string value) {
  auto is_space = [](unsigned char c) { return std::isspace(c) != 0; };
  auto begin = std::ranges::find_if_not(value, is_space);
  auto end =
      std::ranges::find_if_not(value.rbegin(), value.rend(), is_space).base();
  if (begin >= end)
    return {};
  return std::string(begin, end);
}

std::vector<std::string> GetProcessArgs() {
  std::vector<std::string> args;

#ifdef _WIN32
  int argc = 0;
  LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (!wargv)
    return args;

  for (int i = 1; i < argc; ++i)
    args.push_back(UtfConvert<char>(wargv[i]));
  LocalFree(wargv);
#elif defined(__APPLE__)
  auto* argc = _NSGetArgc();
  auto*** argv = _NSGetArgv();
  if (!argc || !argv || !*argv)
    return args;

  for (int i = 1; i < *argc; ++i)
    args.emplace_back((*argv)[i]);
#else
  // Linux: the kernel's copy of argv, NUL-separated. There was no branch here,
  // so every option -- `--out` first -- read as missing, and
  // client_screenshot_check failed on the client's first Linux CI run to
  // reach it (scada-client run 36306873339).
  std::ifstream cmdline{"/proc/self/cmdline", std::ios::binary};
  std::string arg;
  bool first = true;
  while (std::getline(cmdline, arg, '\0')) {
    if (!first)
      args.push_back(arg);
    first = false;
  }
#endif

  return args;
}

std::unordered_set<std::string> ParseOnlyList(std::string_view raw) {
  std::unordered_set<std::string> filenames;
  std::string token;
  for (char ch : raw) {
    if (ch == ',' || ch == ';' || ch == '\n' || ch == '\r') {
      auto trimmed = TrimAsciiWhitespace(std::move(token));
      if (!trimmed.empty())
        filenames.emplace(std::move(trimmed));
      token.clear();
      continue;
    }
    token.push_back(ch);
  }

  auto trimmed = TrimAsciiWhitespace(std::move(token));
  if (!trimmed.empty())
    filenames.emplace(std::move(trimmed));

  return filenames;
}

}  // namespace

std::expected<ScreenshotOptions, std::string> ParseScreenshotOptions(
    std::span<const std::string> args) {
  namespace po = boost::program_options;

  std::string output_dir;
  std::string image_manifest;
  std::string data_file;
  std::string only;
  std::string theme;
  std::string language;

  po::options_description desc{"Screenshot generator options"};
  desc.add_options()("out", po::value(&output_dir)->required(),
                     "Output directory for screenshots")(
      "image-manifest", po::value(&image_manifest),
      "Path to screenshot image manifest")(
      "data", po::value(&data_file),
      "Path to the screenshot fixture (default: the source tree's "
      "screenshot_data.json)")(
      "only", po::value(&only),
      "Comma/semicolon/newline-separated filenames to capture")(
      "theme", po::value(&theme),
      "Design-token appearance to render under: dark|light|hc (default: dark)")(
      "lang", po::value(&language),
      "Language of the interface and the data: ru|en (default: ru)");

  // `allow_unregistered` is what lets `--gtest_*` reach gtest untouched. It is
  // also what silently swallowed a misspelt or non-existent flag, so the
  // leftovers are collected and rejected below rather than discarded.
  const std::vector<std::string> arg_copy(args.begin(), args.end());
  po::parsed_options parsed{&desc};
  // program_options reports what it cannot parse by throwing.
  try {
    parsed = po::command_line_parser(arg_copy)
                 .options(desc)
                 .allow_unregistered()
                 .run();
  } catch (const po::error& error) {
    return std::unexpected{error.what()};
  }

  std::vector<std::string> unknown;
  for (auto& token :
       po::collect_unrecognized(parsed.options, po::include_positional)) {
    if (token.starts_with("--gtest_"))
      continue;
    unknown.push_back(std::move(token));
  }
  if (!unknown.empty()) {
    std::string message = "unknown option(s):";
    for (const auto& token : unknown) {
      message += ' ';
      message += token;
    }
    return std::unexpected{std::move(message)};
  }

  po::variables_map vm;
  try {
    po::store(std::move(parsed), vm);
    po::notify(vm);
  } catch (const po::error& error) {
    return std::unexpected{error.what()};
  }

  ScreenshotOptions options;
  options.output_dir = std::move(output_dir);

  if (vm.count("image-manifest")) {
    options.image_manifest = std::move(image_manifest);
  }

  if (vm.count("data")) {
    options.data_file = std::move(data_file);
  }

  if (vm.count("only")) {
    options.only_filenames = ParseOnlyList(only);
  }

  if (vm.count("theme")) {
    options.theme = std::move(theme);
  }

  if (vm.count("lang")) {
    if (language != "ru" && language != "en")
      return std::unexpected{"--lang must be ru or en, not " + language};
    options.language = std::move(language);
  }

  return options;
}

void InitScreenshotOptions() {
  if (g_options_initialized)
    return;

  std::expected<ScreenshotOptions, std::string> options =
      ParseScreenshotOptions(GetProcessArgs());
  if (!options) {
    std::cerr << options.error() << std::endl;
    // Not exit(): this may be under a test and a live QApplication, whose
    // teardown has nothing to add to the message.
    std::_Exit(2);
  }
  g_options = *std::move(options);
  g_options_initialized = true;
}

const ScreenshotOptions& GetScreenshotOptions() {
  if (!g_options_initialized)
    InitScreenshotOptions();
  return g_options;
}

bool ShouldCaptureScreenshot(std::string_view filename) {
  const auto& only = GetScreenshotOptions().only_filenames;
  return only.empty() || only.contains(std::string(filename));
}

void LimitScreenshotsTo(std::unordered_set<std::string> filenames) {
  InitScreenshotOptions();
  g_options.only_filenames = std::move(filenames);
}
