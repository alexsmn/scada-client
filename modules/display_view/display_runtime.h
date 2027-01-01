#pragma once

#include "display/abi/display_abi.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The client's half of the `display` C ABI (ADR 0013 phase 4).
//
// The schematic renderer arrives as a shared library loaded at run time, not as
// source, because `display`'s SOURCE is never published and the public Qt
// client must still build. The binary is published separately, as a release
// asset, so absence of the library is a state a user fixes by downloading one
// rather than a capability this client does not have. Everything below is a
// thin C++ skin over `display/abi/display_abi.h` whose only job is to keep the
// ABI's rules -- the handle to close, the strings that belong to the document,
// the error buffer to copy out of -- from leaking into widget code.
//
// NOTHING HERE NAMES A `display` TYPE. That is the point: the types are the
// client's own, so the client's source closure contains one C header and no
// private product. When a field looks redundant against
// `scada::display::view::ShapeHit`, it is deliberately a separate declaration.

// A rectangle in a document's page coordinates. Page Y grows UPWARD, as it does
// in the authored document; a widget flips it.
struct DisplayRect {
  double x = 0;
  double y = 0;
  double w = 0;
  double h = 0;
};

// Which reader opens a file. `kAuto` decides from the extension.
enum class DisplayDocumentKind { kAuto, kVds, kModus };

// One shape found under a hit-test point. The strings are OWNED COPIES, unlike
// the ABI's, so a caller may keep a hit for as long as it likes.
struct DisplayShapeHit {
  int32_t id = 0;
  DisplayRect bounds;
  std::string name;
  std::string text;
  std::string data_source;
};

// What a person did to a display.
enum class DisplayTrigger { kMenu, kClick, kDoubleClick };

// What a display may ask the client to do. See ScadaDisplayActionKind.
enum class DisplayActionKind {
  kManualInput,
  kControl,
  kAcknowledge,
  kOpenDisplay,
};

// Something a Vidicon display offers to do where it was clicked. The runtime
// only names it; the client opens the window under its own checks and rights.
struct DisplayAction {
  DisplayActionKind kind = DisplayActionKind::kManualInput;
  // The menu item's text; empty for a click.
  std::string caption;
  // The data source to act on, or the file to open, relative to the
  // display and with either separator. Outside data: check where it leads.
  std::string target;
  bool separator_before = false;
  bool checked = false;
  bool disabled = false;
};

// Equipment-state colours, packed 0x00RRGGBB. The host supplies resolved design
// tokens and the renderer decides how a state uses them.
struct DisplayStatePalette {
  uint32_t sl_live = 0;
  uint32_t sl_energized = 0;
  uint32_t sl_closed = 0;
  uint32_t sl_open = 0;
  uint32_t bad = 0;
  uint32_t uncertain = 0;
};

// Why an operation failed, in a form a dialog can show.
struct DisplayError {
  int32_t code = 0;
  std::string message;
};

// Why this client will not drive the ABI table a library handed it, or empty
// when it will.
//
// Free, and declared here, because the loading path is a process-wide singleton
// over a real shared library: there is no way to hand it a table that is one
// version too new, or one that under-reports its own size, short of building a
// library that lies. A test calls this with a table it wrote itself.
//
// The two members it reads sit at fixed offsets in every ABI version, which is
// what makes them readable at all before anything else about the table is
// known. See `display/abi/display_abi.h`, "VERSIONING".
std::string DisplayRuntimeTableRejection(const ScadaDisplayApi& api);

// Whether a table this client accepted keeps the quality-marking contract —
// a bad reading hatched, a missing or bad value shown as "?" — which is what
// ABI 4 means (backlog 1006). An older runtime is still driven, since it
// draws everything else correctly; the client warns instead. Free for the
// same reason as DisplayRuntimeTableRejection: the only way to hold an older
// table is to write one.
bool DisplayRuntimeMarksQuality(const ScadaDisplayApi& api);

// The loaded runtime library, or the reason there is none.
//
// ABSENCE IS A SUPPORTED STATE, not a build configuration (ADR 0013 design
// point 3). A client whose runtime is missing or rejected runs normally and
// reports "no display runtime" where a schematic would be, because that is the
// state a stranger who cloned the public repository is in before they download
// one. There is deliberately no way to compile the display surface out.
class DisplayRuntime {
 public:
  // Loads the runtime the first time it is asked for, and answers the same way
  // every time after. Returns nullptr when no runtime could be loaded;
  // `unavailable_reason()` then says why, in operator-facing terms.
  static const DisplayRuntime* Get();

  // Empty while a runtime is loaded. Otherwise the reason, already translated.
  static std::string_view unavailable_reason();

  // Where a runtime is looked for, in order. Exposed so a test can assert on
  // the search rather than on one machine's filesystem.
  static std::vector<std::filesystem::path> SearchPaths();

  const ScadaDisplayApi& api() const { return *api_; }

  // What the loaded library says it is, for diagnostics and logs.
  std::string_view version() const { return version_; }

  // Whether it marks bad and missing readings; see DisplayRuntimeMarksQuality.
  // When it does not, the loader has logged a warning once.
  bool marks_quality() const;

  DisplayRuntime(const DisplayRuntime&) = delete;
  DisplayRuntime& operator=(const DisplayRuntime&) = delete;

 private:
  friend class DisplayRuntimeLoader;

  DisplayRuntime(const ScadaDisplayApi* api, std::string version);

  const ScadaDisplayApi* api_;
  std::string version_;
};

// What the status strip says about `runtime`, already translated: empty when
// there is none or it marks bad readings, and otherwise a warning that the
// schematic may draw a bad or missing value as a good one (backlog 1006).
std::u16string DisplayRuntimeQualityNotice(const DisplayRuntime* runtime);

// One open display, over the ABI.
//
// Mirrors `scada::display::view::DisplayDocument` member for member, except for
// rendering: the ABI carries PIXELS, so a caller supplies a buffer instead of a
// QPainter. That is the cost ADR 0013 states outright -- a zoomed schematic
// scales a bitmap where the linked facade re-rendered as vector.
class DisplayRuntimeDocument {
 public:
  // Loads `path`. Returns nullptr and fills `error` when there is no runtime,
  // when the file is missing, or when the parser rejects it.
  static std::unique_ptr<DisplayRuntimeDocument> Open(
      const std::filesystem::path& path,
      DisplayDocumentKind kind,
      DisplayError* error);

  ~DisplayRuntimeDocument();

  DisplayRuntimeDocument(const DisplayRuntimeDocument&) = delete;
  DisplayRuntimeDocument& operator=(const DisplayRuntimeDocument&) = delete;

  // The document's own title, or the file's stem when it carries none.
  const std::string& Title() const { return title_; }

  // The authored page rectangle, always origin-anchored with a positive size.
  DisplayRect PageBounds() const { return page_bounds_; }

  // Paints the whole page into `pixels` as premultiplied BGRA, scaled to fill
  // `width` x `height`, with `stride` bytes per row. False on failure.
  bool RenderBgra(uint8_t* pixels,
                  int32_t width,
                  int32_t height,
                  int32_t stride,
                  DisplayError* error);

  // The topmost shape containing the page point, or nullopt over bare page.
  std::optional<DisplayShapeHit> HitTest(double page_x, double page_y) const;

  // Installs the equipment-state palette, or clears it with nullptr so the
  // authored appearance is painted verbatim.
  void SetStatePalette(const DisplayStatePalette* palette);

  // Records the latest value and quality for one data source and returns the
  // region needing repaint.
  DisplayRect SetDataSourceState(std::string_view data_source,
                                 std::string_view value,
                                 int32_t quality);

  // ABI 2. Each answers as if nothing were bound when the loaded runtime
  // serves ABI 1, which knows no Modus bindings: the schematic then draws as
  // authored, without values, as it did before ABI 2 existed.

  // The data sources the document's bindings name, once each — what the host
  // subscribes to: a Modus document's binding keys, a VDS document's tag
  // addresses (or, in one without tags, its shape names).
  std::vector<std::string> DataSources() const;

  // Writes `text` as the text of every element bound to `data_source` as a
  // value, and returns the region needing repaint (empty if none is).
  DisplayRect SetDataSourceText(std::string_view data_source,
                                std::string_view text);

  // The first element bound to `data_source`, or nullopt.
  std::optional<DisplayShapeHit> FindDataSourceShape(
      std::string_view data_source) const;

  // ABI 3. A runtime serving an older ABI takes a reading as a position and
  // text — all it can draw — marks no alarm and knows no hyperlink.

  // Records one data source's latest reading — the number when there is one,
  // and the text a table would show — and returns the region needing repaint.
  // This is what drives a Vidicon schematic, whose shapes compute from the
  // number.
  DisplayRect SetDataSourceValue(std::string_view data_source,
                                 std::optional<double> value,
                                 std::string_view text,
                                 int32_t quality);

  // Frames the elements bound to `data_source` in `colour` (0x00RRGGBB), or
  // removes the frame with nullopt; the host toggles it to blink.
  DisplayRect SetDataSourceAlarm(std::string_view data_source,
                                 std::optional<uint32_t> colour);

  // The hyperlink of shape `shape_id`, as authored, or empty.
  std::string ShapeHyperlink(int32_t shape_id) const;

  // ABI 5. A runtime serving an older ABI cannot re-point a faceplate.

  // Whether the loaded runtime can set a shape's custom property.
  bool CanSetShapeProperty() const;

  // Sets custom property `label` of shape `shape_id` to `value` and
  // re-evaluates its tag address templates -- re-points a faceplate
  // (docs/product/faceplates-via-vds-masters.md, P4). True when it was set;
  // false when the shape has no such property, or the runtime is older than
  // ABI 5. After a true the data sources may have changed: read DataSources()
  // again.
  bool SetShapeProperty(int32_t shape_id,
                        std::string_view label,
                        std::string_view value);

  // Whether RenderBgra leaves the page transparent rather than white, so the
  // drawing sits on the host's own background. False, and the page stays
  // white, with a runtime older than ABI 5.
  bool SetTransparentPage(bool transparent);

  // ABI 6. With a runtime serving an older ABI nothing blinks, and a Vidicon
  // text field shows the reading's own text.

  // Says when `data_source`'s reading was taken, what its object is called and
  // its units, which a Vidicon schematic's formulas ask for. Takes effect with
  // the next SetDataSourceValue for it.
  void SetDataSourceDetails(std::string_view data_source,
                            std::optional<std::chrono::milliseconds> timestamp,
                            std::string_view description,
                            std::string_view units);

  // How long the document's blinking stays in each of its two phases, or
  // nullopt when nothing in it can blink.
  std::optional<std::chrono::milliseconds> BlinkPeriod() const;

  // Moves the clock blinking is drawn by and returns the region that looks
  // different for it, empty when nothing does.
  DisplayRect AdvanceTime(std::chrono::milliseconds now);

  // RenderBgra, but only `region` of the page, into a buffer that already
  // holds the drawing at this size. False on failure, and with an older
  // runtime.
  bool RenderRegionBgra(uint8_t* pixels,
                        int32_t width,
                        int32_t height,
                        int32_t stride,
                        const DisplayRect& region);

  // ABI 7. A runtime serving an older ABI offers nothing to do.

  // What a Vidicon display offers at a page point on `trigger`: the items of a
  // shape's menu, or what a click on it may do.
  std::vector<DisplayAction> ActionsAt(double page_x,
                                       double page_y,
                                       DisplayTrigger trigger);

  // ABI 8.

  // Sets custom property `label` to `value` on every shape that has it, at any
  // depth, and points the tag addresses built from it at the new object.
  // Returns how many addresses the drawing's templates build, or nullopt with a
  // runtime older than ABI 8. After 0 or a failure, which is 0 too, the drawing
  // may show the object it showed before. The data sources may have changed:
  // read DataSources() again.
  std::optional<int> SetParameter(std::string_view label,
                                  std::string_view value);

 private:
  bool HasAbi2() const;
  bool HasAbi3() const;
  bool HasAbi5() const;
  bool HasAbi6() const;
  bool HasAbi7() const;
  bool HasAbi8() const;

  DisplayRuntimeDocument(const DisplayRuntime& runtime,
                         ScadaDisplayDocument document);

  const DisplayRuntime& runtime_;
  ScadaDisplayDocument document_;

  // Read once at open: the ABI's strings belong to the document and the page
  // bounds cost a call, while both are asked for on every paint.
  std::string title_;
  DisplayRect page_bounds_;
};

// Sets custom property `label` to `value` on the shapes of `document` that are
// bound to its data sources, with ABI 5's calls: what
// DisplayRuntimeDocument::SetParameter does, for a runtime older than ABI 8.
// Returns how many shapes took it. Two kinds are not reached, as no call names
// them: a shape inside a group, and one sharing its address with an earlier
// shape that keeps it (backlog 1327).
int SetParameterShapeByShape(DisplayRuntimeDocument& document,
                             std::string_view label,
                             std::string_view value);
