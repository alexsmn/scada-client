#include "limit_model.h"
#include "services/operator_number.h"

#include "aui/dialog_service.h"
#include "aui/translation.h"
#include "base/awaitable.h"
#include "base/format.h"
#include "common/format.h"
#include "model/data_items_node_ids.h"
#include "scada/co_result.h"
#include "services/task_manager.h"

#include <algorithm>
#include <array>
#include <charconv>

LimitModel::LimitModel(LimitDialogContext&& context)
    : LimitDialogContext{std::move(context)} {}

std::u16string LimitModel::GetWindowTitle() const {
  return Translate("Limits");
}

std::u16string LimitModel::GetSourceTitle() const {
  return ToString16(node_.display_name());
}

namespace {

// A band in full, in the interface's number format. The item's display format
// is for reading: every band shown is written back on Apply, so one rounded by
// the format would be stored rounded.
std::u16string FormatBand(const scada::Variant& band) {
  double value = 0;
  if (band.is_null() || !band.get(value))
    return {};
  // Room for the longest double without an exponent.
  std::array<char, 400> buffer;
  const auto [end, error] =
      std::to_chars(buffer.data(), buffer.data() + buffer.size(), value,
                    std::chars_format::fixed);
  if (error != std::errc{})
    return {};
  std::u16string text{buffer.data(), end};
  std::ranges::replace(text, u'.',
                       static_cast<char16_t>(DisplayDecimalSeparator()));
  return text;
}

}  // namespace

LimitModel::Limits LimitModel::GetLimits() const {
  auto lo = node_[scada::data_items::id::AnalogItemType_LimitLo].value();
  auto hi = node_[scada::data_items::id::AnalogItemType_LimitHi].value();
  auto lolo = node_[scada::data_items::id::AnalogItemType_LimitLoLo].value();
  auto hihi = node_[scada::data_items::id::AnalogItemType_LimitHiHi].value();

  return {FormatBand(lo), FormatBand(hi), FormatBand(lolo), FormatBand(hihi)};
}

void LimitModel::WriteLimits(const Limits& limits) {
  // A second Apply while the first is still in flight would post the same
  // bands again and race two completions onto one dialog.
  if (writing_)
    return;

  // The bands are shown in the interface's number format («10,8» in Russian),
  // so they are read back the way the Control dialog reads a setpoint. A band
  // that is not a number is refused: it used to become 0 without a word, so a
  // typo wrote a limit of zero.
  bool all_parsed = true;
  const auto parse = [&all_parsed](const std::u16string& text) {
    if (text.empty())
      return scada::Variant{};
    const std::optional<double> value = ParseOperatorNumber(text);
    if (!value) {
      all_parsed = false;
      return scada::Variant{};
    }
    return scada::Variant{*value};
  };
  auto limit_lo = parse(limits.lo);
  auto limit_hi = parse(limits.hi);
  auto limit_lolo = parse(limits.lolo);
  auto limit_hihi = parse(limits.hihi);
  if (!all_parsed) {
    ReportInvalidNumber();
    return;
  }

  scada::NodeProperties properties;
  properties.emplace_back(scada::data_items::id::AnalogItemType_LimitLo,
                          limit_lo);
  properties.emplace_back(scada::data_items::id::AnalogItemType_LimitHi,
                          limit_hi);
  properties.emplace_back(scada::data_items::id::AnalogItemType_LimitLoLo,
                          limit_lolo);
  properties.emplace_back(scada::data_items::id::AnalogItemType_LimitHiHi,
                          limit_hihi);

  writing_ = true;

  // `PostUpdateTask` returns a lazy awaitable — spawn it detached so the
  // update actually runs. Discarded, it never starts, and the operator's edits
  // are silently dropped while the dialog closes as if they had been written.
  // Same defect as the one fixed for ID_ITEM_ENABLE/ID_ITEM_DISABLE in
  // `modules/configuration/configuration_module.cpp`.
  //
  // The status is awaited rather than discarded: it is the only thing that
  // distinguishes a written band from a refused one, and the operator is owed
  // that distinction. Holds a weak_ptr rather than `this` — the dialog now
  // outlives the post (it stays open until `completion_handler` runs) but it
  // can still be closed from underneath one, and a rejected dialog destroys
  // the model while its task is in flight.
  CoSpawn(executor_,
          [&task_manager = task_manager_, model = weak_from_this(),
           node_id = node_.node_id(),
           properties = std::move(properties)]() mutable -> Awaitable<void> {
            auto status = co_await task_manager.PostUpdateTask(
                node_id, /*attributes=*/{}, std::move(properties));
            if (auto model_ptr = model.lock())
              model_ptr->OnWriteComplete(status);
          });
}

void LimitModel::ReportInvalidNumber() {
  if (!dialog_service_) {
    completion_handler(false);
    return;
  }
  CoSpawn(executor_, [completion_handler = completion_handler,
                      dialog_service = dialog_service_,
                      message = Translate("A limit is not a number."),
                      title = GetWindowTitle()]() mutable {
    return ReportWriteErrorAsync(std::move(completion_handler), *dialog_service,
                                 std::move(message), std::move(title));
  });
}

void LimitModel::OnWriteComplete(const scada::Status& status) {
  writing_ = false;

  if (status) {
    completion_handler(true);
    return;
  }

  // Nothing to report through: complete anyway rather than stranding the
  // dialog with a disabled Apply button and no explanation.
  if (!dialog_service_) {
    completion_handler(false);
    return;
  }

  CoSpawn(executor_, [completion_handler = completion_handler,
                      dialog_service = dialog_service_,
                      message = ToString16(status) + u'.',
                      title = GetWindowTitle()]() mutable {
    return ReportWriteErrorAsync(std::move(completion_handler), *dialog_service,
                                 std::move(message), std::move(title));
  });
}

Awaitable<void> LimitModel::ReportWriteErrorAsync(
    std::function<void(bool ok)> completion_handler,
    DialogService& dialog_service,
    std::u16string message,
    std::u16string title) {
  try {
    co_await dialog_service.RunMessageBox(message, title,
                                          MessageBoxMode::Error);
  } catch (...) {
  }

  // False, so the dialog stays open on the values the operator typed and the
  // rejected edit can be corrected or retried. Completing outside the try
  // matters: a dialog service that throws must still release the dialog, or a
  // failed write leaves Apply disabled for good.
  completion_handler(false);
  co_return;
}
