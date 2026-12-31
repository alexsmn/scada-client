#include "ui/common/client_utils.h"

#include "aui/text_fold.h"
#include "aui/translation.h"
#include "base/any_executor.h"
#include "base/format_time.h"
#include "base/thread_executor.h"
#include "base/u16format.h"
#include "base/utf_convert.h"
#include "common/formula_util.h"
#include "events/event_set.h"
#include "events/local_events.h"
#include "model/data_items_node_ids.h"
#include "model/devices_node_ids.h"
#include "model/node_id_util.h"
#include "node_service/node_awaitable.h"
#include "node_service/node_format.h"
#include "node_service/node_service.h"
#include "node_service/node_util.h"
#include "profile/profile.h"
#include "resources/common_resources.h"
#include "services/task_manager.h"
#include "timed_data/timed_data_spec.h"
#include "ui/common/client_utils.h"

#include <QtGlobal>

#include <tuple>

std::u16string FormatHostName(std::string_view host_name) {
  if (host_name.empty()) {
    return Translate("Local");
  } else {
    return UtfConvert<char16_t>(host_name);
  }
}

inline void AppendHint(std::u16string& hint,
                       std::u16string_view title,
                       std::u16string_view value) {
  if (value.empty())
    return;
  hint += u16format(L"\n{}: {}", title, value);
}

// What the letters in the brackets before a value mean, one line each; the
// letters are those of `GetStatusMarks`.
std::u16string GetStatusMarksHint(const TimedDataSpec& timed_data) {
  static constexpr struct {
    char16_t mark;
    const char* text;
  } kTexts[] = {
      {u'Н', QT_TRANSLATE_NOOP("", "Connection failure")},
      {u'К', QT_TRANSLATE_NOOP("", "Configuration error")},
      {u'С', QT_TRANSLATE_NOOP("", "No connection to the device")},
      {u'Р', QT_TRANSLATE_NOOP("", "Entered manually")},
      {u'2', QT_TRANSLATE_NOOP("", "From the backup channel")},
      {u'Б', QT_TRANSLATE_NOOP("", "Blocked")},
      {u'У', QT_TRANSLATE_NOOP("", "Stale value")},
      {u'В', QT_TRANSLATE_NOOP("", "Limit violation")},
  };

  std::u16string hint;
  for (const char16_t mark :
       GetStatusMarks(timed_data.node(), timed_data.current().qualifier)) {
    for (const auto& entry : kTexts) {
      if (entry.mark == mark)
        AppendHint(hint, std::u16string{u'['} + mark + u']',
                   Translate(entry.text));
    }
  }
  return hint;
}

std::u16string GetTimedDataTooltipText(const TimedDataSpec& timed_data) {
  auto name = timed_data.GetTitle();

  auto val = timed_data.GetCurrentString();

  auto str_time = UtfConvert<char16_t>(
      FormatTime(timed_data.change_time(),
                 TIME_FORMAT_DATE | TIME_FORMAT_TIME | TIME_FORMAT_MSEC));
  auto str_utime = UtfConvert<char16_t>(
      FormatTime(timed_data.current().source_timestamp,
                 TIME_FORMAT_DATE | TIME_FORMAT_TIME | TIME_FORMAT_MSEC));

  auto str = std::move(name.text);
  AppendHint(str, Translate("Value"), val);
  str += GetStatusMarksHint(timed_data);
  AppendHint(str, Translate("Time"), str_time);
  AppendHint(str, Translate("Updated"), str_utime);

  // events
  const auto* events = timed_data.GetEvents();
  if (events && !events->empty()) {
    size_t count = 0;
    for (auto i = events->rbegin(); i != events->rend(); ++i, ++count) {
      const scada::Event& event = **i;
      if (!count)
        str += L'\n';
      // limit for 3 events
      if (count >= 3) {
        str += u16format(L"\n(+ {} {})", events->size() - count,
                         Translate("events"));
        break;
      }
      // add event
      std::u16string stime = UtfConvert<char16_t>(FormatTime(
          event.time, TIME_FORMAT_DATE | TIME_FORMAT_TIME | TIME_FORMAT_MSEC));
      str += u16format(L"\n{} {}", stime, event.message.text);
    }
  }

  return str;
}

namespace {

void InsertLimited(NodeIdSet& target,
                   const NodeIdSet& source,
                   size_t max_count) {
  for (const auto& node_id : source) {
    if (target.size() >= max_count)
      return;
    target.emplace(node_id);
  }
}

}  // namespace

Awaitable<NodeIdSet> ExpandGroupItemIdsAsync(AnyExecutor executor,
                                             const NodeRef& node,
                                             size_t max_count) {
  if (max_count == 0)
    co_return NodeIdSet{};

  co_await FetchChildren(node);

  NodeIdSet node_ids;
  if (node.node_class() == scada::NodeClass::Variable) {
    node_ids.emplace(node.node_id());
  }

  for (const auto& child : node.targets(scada::id::Organizes)) {
    if (node_ids.size() >= max_count)
      break;
    auto child_node_ids = co_await ExpandGroupItemIdsAsync(
        executor, child, max_count - node_ids.size());
    InsertLimited(node_ids, child_node_ids, max_count);
  }

  for (const auto& child : node.targets(scada::id::HasComponent)) {
    if (node_ids.size() >= max_count)
      break;
    auto child_node_ids = co_await ExpandGroupItemIdsAsync(
        executor, child, max_count - node_ids.size());
    InsertLimited(node_ids, child_node_ids, max_count);
  }

  co_return node_ids;
}

void CompletePath(const std::u16string& text,
                  int& start,
                  std::vector<std::u16string>& list) {}

void DeleteTreeRecordsRecursive(TaskManager& task_manager,
                                const NodeRef& node) {
  std::ignore = task_manager.PostDeleteTask(node.node_id());
}

void SortNamedNodes(NamedNodes& list) {
  std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) {
    return CompareForDisplay(a.first, b.first) < 0;
  });
}

void GetNamedNodesHelper(const NodeRef& parent,
                         const scada::NodeId& type_definition_id,
                         NamedNodes& result) {
  for (const auto& child : parent.targets(scada::id::Organizes)) {
    if (IsInstanceOf(child, type_definition_id)) {
      result.emplace_back(GetFullDisplayName(child), child);
      GetNamedNodesHelper(child, type_definition_id, result);
    }
  }
}

NamedNodes GetNamedNodes(const NodeRef& root,
                         const scada::NodeId& type_definition_id) {
  NamedNodes result;
  result.reserve(32);
  GetNamedNodesHelper(root, type_definition_id, result);
  return result;
}

void GetNodesRecursive(const NodeRef& parent, std::vector<NodeRef>& nodes) {
  for (auto& node : parent.targets(scada::id::Organizes)) {
    nodes.emplace_back(node);
    GetNodesRecursive(node, nodes);
  }
}
