#include "modules/watch/watch_model.h"

#include "aui/severity_colors.h"
#include "aui/translation.h"
#include "base/format_time.h"
#include "base/string_util.h"
#include "base/utf_convert.h"
#include "events/event_severity.h"
#include "node_service/node_service.h"
#include "node_service/node_util.h"

#include <algorithm>
#include <fstream>
#include <optional>

namespace {

// The columns the model renders; see watch_view.cpp for their titles.
constexpr int kColumnCount = 9;

static const int kHighWaterMarkLines = 10000;
static const int kLowWaterMarkLines = 9000;

scada::Time GetEventTime(const WatchModel::Row& row) {
  return row.event.time;
}

// Whether the row is protocol traffic. A structured frame is traffic by
// construction; without one, fall back to the message marker so a server that
// predates DeviceFrameEventType still produces a usable trace.
bool IsTraffic(const WatchModel::Row& row) {
  if (row.frame)
    return true;
  return IsProtocolTraffic(ClassifyDeviceLogLine(row.event.message.text));
}

// Case-insensitive substring test. ASCII folding only: the columns the filter
// exists for — IOA, type id, cause, sequence numbers — are digits and Latin
// mnemonics, and folding Cyrillic correctly needs a locale the model has no
// business carrying.
bool ContainsFolded(std::u16string_view haystack, std::u16string_view needle) {
  const auto equal_folded = [](char16_t left, char16_t right) {
    return ToLowerAscii(left) == ToLowerAscii(right);
  };
  return !std::ranges::search(haystack, needle, equal_folded).empty();
}

}  // namespace

// WatchModel

WatchModel::WatchModel(WatchModelContext&& context)
    : WatchModelContext{std::move(context)} {}

void WatchModel::OnEvent(const scada::Event& event) {
  if (!paused_)
    AddLine(Row{.event = event});
}

void WatchModel::OnDeviceFrame(const scada::DeviceFrameEvent& event) {
  if (!paused_)
    AddLine(Row{.event = event.base, .frame = event.frame});
}

void WatchModel::OnError(const scada::Status& status) {
  scada::Event event;
  event.message =
      Translate("Subscription interrupted. The device may have been deleted.");
  AddLine(Row{.event = std::move(event)});
}

void WatchModel::AddLine(Row row) {
  const scada::Event& event = row.event;
  // Events originate from the server (or local error lines); a null time is
  // tolerated by the ordered insert below.

  // Event time never changes.
  auto same_time_events =
      std::ranges::equal_range(events_, event.time, std::less{}, &GetEventTime);

  for (Row& r : same_time_events) {
    scada::Event& e = r.event;
    if (e.event_id == event.event_id) {
      if (e.receive_time < event.receive_time ||
          (e.receive_time == event.receive_time && e != event)) {
        r = row;
        int index = static_cast<int>(&r - events_.data());
        NotifyItemsChanged(index, 1);
      }
      return;
    }
  }

  int index = std::ranges::upper_bound(events_, event.time, std::less{},
                                       &GetEventTime) -
              events_.begin();

  // `visible_` holds indices into `events_`, so an insert shifts every index at
  // or after it. Done before the row notification so the model is consistent
  // when the view reads back.
  for (int& i : visible_) {
    if (i >= index)
      ++i;
  }

  const bool visible = IsVisible(row);
  int visible_index = 0;
  if (visible) {
    visible_index = static_cast<int>(
        std::lower_bound(visible_.begin(), visible_.end(), index) -
        visible_.begin());
    NotifyItemsAdding(visible_index, 1);
  }

  events_.emplace(events_.begin() + index, std::move(row));

  if (visible) {
    visible_.insert(visible_.begin() + visible_index, index);
    NotifyItemsAdded(visible_index, 1);
  }

  if (events_.size() > kHighWaterMarkLines) {
    int delete_count = static_cast<int>(events_.size()) - kLowWaterMarkLines;
    // Only the *visible* rows among the trimmed ones are rows as far as the
    // view is concerned.
    int visible_deleted = static_cast<int>(
        std::lower_bound(visible_.begin(), visible_.end(), delete_count) -
        visible_.begin());
    if (visible_deleted > 0)
      NotifyItemsRemoving(0, visible_deleted);
    events_.erase(events_.begin(), events_.begin() + delete_count);
    visible_.erase(visible_.begin(), visible_.begin() + visible_deleted);
    for (int& i : visible_)
      i -= delete_count;
    if (visible_deleted > 0)
      NotifyItemsRemoved(0, visible_deleted);
  }
}

void WatchModel::RebuildVisible() {
  visible_.clear();
  for (int i = 0; i < static_cast<int>(events_.size()); ++i) {
    if (IsVisible(events_[i]))
      visible_.push_back(i);
  }
}

const WatchModel::Row& WatchModel::VisibleRow(int row) const {
  return events_[visible_[row]];
}

const WatchModel::Row* WatchModel::FindVisibleRow(int row) const {
  if (row < 0 || row >= static_cast<int>(visible_.size()))
    return nullptr;
  return &VisibleRow(row);
}

DeviceLogDirection WatchModel::DirectionOf(const Row& row) const {
  if (row.frame) {
    switch (row.frame->direction) {
      case scada::DeviceFrame::kInbound:
        return DeviceLogDirection::kInbound;
      case scada::DeviceFrame::kOutbound:
        return DeviceLogDirection::kOutbound;
      default:
        return DeviceLogDirection::kNone;
    }
  }
  return ClassifyDeviceLogLine(row.event.message.text).direction;
}

void WatchModel::SetMode(WatchMode mode) {
  if (mode_ == mode)
    return;
  mode_ = mode;
  ReplaceVisible();
}

void WatchModel::SetFilter(WatchFilter filter) {
  if (filter_ == filter)
    return;
  filter_ = std::move(filter);
  ReplaceVisible();
}

void WatchModel::ReplaceVisible() {
  // Mode and filter change which rows exist, not their contents. Notify the
  // removal of the old row set and the arrival of the new one rather than
  // trying to diff two predicates — the log is bounded, and both are
  // deliberate operator actions, not something that happens per event.
  int old_rows = GetRowCount();
  if (old_rows > 0)
    NotifyItemsRemoving(0, old_rows);
  RebuildVisible();
  if (old_rows > 0)
    NotifyItemsRemoved(0, old_rows);

  int new_rows = GetRowCount();
  if (new_rows > 0) {
    NotifyItemsAdding(0, new_rows);
    NotifyItemsAdded(0, new_rows);
  }
}

bool WatchModel::IsVisible(const Row& row) const {
  if (mode_ == WatchMode::kFrameTrace && !IsTraffic(row))
    return false;

  // A row with no APCI format — a plain log line, a decoded-ASDU row, or a
  // frame from a server that predates the structured event — is not a frame of
  // any format, so no format filter admits it.
  //
  // Both branches are string_views on purpose. `row.frame->format : ""` mixes
  // a std::string with a char array, so the conditional's result is a
  // temporary std::string, and the view outlived it. Clang's and GCC's
  // short-string buffer kept reading "I"; MSVC's did not, and every format
  // filter came up empty on Windows (WatchModelTest.FiltersByFrameKind and
  // three more, scada-client run 40138625293).
  const std::string_view format =
      row.frame ? std::string_view{row.frame->format} : std::string_view{};
  switch (filter_.kind) {
    case WatchFilter::Kind::kAny:
      break;
    case WatchFilter::Kind::kInformation:
      if (format != "I")
        return false;
      break;
    case WatchFilter::Kind::kSupervisoryAndUnnumbered:
      if (format != "S" && format != "U")
        return false;
      break;
  }

  if (filter_.errors_only && row.event.severity < scada::kSeverityWarning)
    return false;

  if (!filter_.text.empty() && !MatchesFilterText(row))
    return false;

  return true;
}

// Matched against the columns rather than the raw fields, so what the operator
// types is matched against what the operator can see.
bool WatchModel::MatchesFilterText(const Row& row) const {
  for (int column = 0; column < kColumnCount; ++column) {
    if (ContainsFolded(CellText(row, column), filter_.text))
      return true;
  }
  return false;
}

void WatchModel::SetDevice(NodeRef device) {
  if (device_ == device) {
    return;
  }

  device_ = std::move(device);

  Clear();

  event_source_.Start(
      device_.node_id(),
      scada::ToTimeRangeWithOpenRange(time_range_, /*now=*/scada::Now()),
      /*delegate=*/*this);
}

void WatchModel::SetTimeRange(const scada::RelativeTimeRange& time_range) {
  // A relative period picked again is read again: "Previous Day" names another
  // day after midnight. Only fixed dates are sure to be the same period. Not
  // while paused: a paused log takes no lines, so the read would empty it.
  if (time_range_ == time_range &&
      (paused_ || time_range.type == scada::RelativeTimeRange::Type::Custom)) {
    return;
  }

  time_range_ = time_range;

  Clear();

  event_source_.Start(
      device_.node_id(),
      scada::ToTimeRangeWithOpenRange(time_range_, /*now=*/scada::Now()),
      /*delegate=*/*this);
}

void WatchModel::SaveLog(const std::filesystem::path& path) {
  std::ofstream str(path);
  for (int i = 0; i < GetRowCount(); ++i) {
    for (int j = 0; j < kColumnCount; j++) {
      std::string text = UtfConvert<char>(GetCellText(i, j));
      if (j)
        str << '\t';
      str << text;
    }
    str << '\n';
  }
}

int WatchModel::GetRowCount() {
  return static_cast<int>(visible_.size());
}

void WatchModel::GetCell(scada::aui::TableCell& cell) {
  const Row& row = VisibleRow(cell.row);

  // Both colours come from the single severity source, so the row follows the
  // active appearance. This used to paint two literal `Rgba` fills and set no
  // text colour at all: the fills were theme-independent while the text was
  // not, so under the dark appearance -- which the client takes from the host
  // OS by default -- the theme's near-white default landed on pale yellow and
  // the warning rows were close to invisible. On a device log that is a frame
  // trace, so the rows hardest to read were the timeouts and the lost links.
  if (const std::optional<scada::aui::EventBackground> background =
          events::EventBackgroundForSeverity(row.event.severity)) {
    const scada::aui::EventRowColors colors =
        scada::aui::EventRowColorsFor(*background);
    cell.cell_color = colors.background;
    cell.text_color = colors.text;
  }

  cell.text = CellText(row, cell.column_id);
}

std::u16string WatchModel::CellText(const Row& row, int column_id) const {
  const scada::Event& event = row.event;
  std::u16string text;

  switch (column_id) {
    case 0:
      text = UtfConvert<char16_t>(
          FormatTime(event.time, TIME_FORMAT_TIME | TIME_FORMAT_MSEC));
      break;

    case 1:
      if (event.source_node_id.is_null())
        break;
      text = GetDisplayName(node_service_, event.source_node_id).text;
      if (text.empty())
        text = u"?";
      break;

    case 2: {
      // The direction marker is chrome: it is shown in its own column (3), so
      // the message reads without it in both modes.
      text = std::u16string{ClassifyDeviceLogLine(event.message.text).text};
      break;
    }

    case 3:
      switch (DirectionOf(row)) {
        case DeviceLogDirection::kInbound:
          text = Translate("RX");
          break;
        case DeviceLogDirection::kOutbound:
          text = Translate("TX");
          break;
        case DeviceLogDirection::kNone:
          break;
      }
      break;

    // The decoded frame columns. Blank unless the server sent structured frame
    // data — an ordinary log line has none, and neither does any server older
    // than DeviceFrameEventType. Zero means "not applicable" rather than a real
    // value: IOA 0 is not a valid object address and type/cause 0 are unused.
    case 4:
      if (row.frame && row.frame->type_id != 0)
        text = UtfConvert<char16_t>(std::to_string(row.frame->type_id));
      break;

    case 5:
      if (row.frame && row.frame->cause != 0)
        text = UtfConvert<char16_t>(std::to_string(row.frame->cause));
      break;

    case 6:
      if (row.frame && row.frame->object_address != 0) {
        text = UtfConvert<char16_t>(std::to_string(row.frame->object_address));
      }
      break;

    // Link-layer format and the APCI sequence numbers, read from the frame's
    // own octets at the connection layer. Shown together as N(S)/N(R) because
    // that is how the standard names them and how an engineer reads a window
    // stall. Blank when the frame carries no APCI — an -101 frame, or a
    // decoded-ASDU row that never saw the wire header.
    case 7:
      if (row.frame && !row.frame->format.empty())
        text = UtfConvert<char16_t>(row.frame->format);
      break;

    case 8:
      if (row.frame && !row.frame->format.empty()) {
        const scada::DeviceFrame& f = *row.frame;
        // S-format has no N(S) and U-format has neither; show only what the
        // format actually carries rather than padding with zeros.
        if (f.format == "I") {
          text = UtfConvert<char16_t>(std::to_string(f.send_sequence) + "/" +
                                      std::to_string(f.receive_sequence));
        } else if (f.format == "S") {
          text = UtfConvert<char16_t>("\u2014/" +
                                      std::to_string(f.receive_sequence));
        }
      }
      break;
  }

  return text;
}

void WatchModel::Clear() {
  int row_count = GetRowCount();
  if (row_count == 0) {
    // A filter may hide every line; they go all the same.
    events_.clear();
    return;
  }

  NotifyItemsRemoving(0, row_count);
  events_.clear();
  visible_.clear();
  NotifyItemsRemoved(0, row_count);
}
