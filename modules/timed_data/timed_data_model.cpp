#include "modules/timed_data/timed_data_model.h"

#include "base/check.h"
#include "base/format_time.h"
#include "base/time/clock.h"
#include "base/utf_convert.h"
#include "common/data_value_traits.h"
#include "common/timed_data_util.h"
#include "profile/window_definition.h"
#include "scada/date_time.h"
#include "timed_data/timed_data_property.h"

// TimedDataModel

TimedDataModel::TimedDataModel(TimedDataModelContext&& context)
    : TimedDataModelContext{std::move(context)} {
  timed_data_.property_change_handler = [this](const PropertySet& properties) {
    if (properties.is_current_changed()) {
      UpdateRows(
          {timed_data_.current().source_timestamp, scada::kMaxTime});
    }
  };

  timed_data_.update_handler =
      [this](std::span<const scada::DataValue> values) {
        if (!values.empty()) {
          UpdateRows({values.front().source_timestamp,
                      values.back().source_timestamp});
        }
      };

  timed_data_.ready_handler = [this] {
    UpdateRows({timed_data_.ready_from(), scada::kMaxTime});
  };

  timed_data_.node_modified_handler = [this] { NotifyModelChanged(); };
}

void TimedDataModel::Init(const WindowDefinition& window_def) {
  if (const WindowItem* item = window_def.FindItem("Item")) {
    SetFormula(item->GetString("path"));
  }

  SetTimeRange(RestoreTimeRange(window_def).value_or(scada::RelativeTimeRange::Type::Day));
}

void TimedDataModel::UpdateRows(const scada::TimeRange& range) {
  auto new_begin = begin_iterator_;

  int new_count = 0;
  if (timed_data_.connected()) {
    const auto& values = timed_data_.values();
    new_begin = LowerBound(values, timed_data_.from());
    auto new_end = UpperBound(values, end_time_);
    new_count = new_end - new_begin;
  }

  if (new_count > count_) {
    int first = count_;
    int count = new_count - count_;
    NotifyItemsAdding(first, count);
    begin_iterator_ = new_begin;
    count_ = new_count;
    NotifyItemsAdded(first, count);

  } else if (new_count < count_) {
    int first = new_count;
    int count = count_ - new_count;
    NotifyItemsRemoving(first, count);
    begin_iterator_ = new_begin;
    count_ = new_count;
    NotifyItemsRemoved(first, count);
  }

  {
    const auto& values = timed_data_.values();
    int start = LowerBound(values, timed_data_.from());
    int first = LowerBound(values, range.first);
    int last = UpperBound(values, range.second);
    first = std::max(first, start);
    last = std::min(last, start + count_);
    // The changed range can lie entirely outside the visible window — e.g. a
    // live update arriving while the view shows a past (frozen) window — in
    // which case the clamp leaves an empty [first, last) and there is nothing
    // to notify (NotifyItemsChanged rejects count <= 0). `last` is exclusive
    // (UpperBound), so the changed row count is last - first.
    if (first < last) {
      NotifyItemsChanged(first - start, last - first);
    }
  }

  if (working_changed_handler)
    working_changed_handler();
}

const scada::DataValue& TimedDataModel::value(int row) const {
  scada::base::Check(row < count_);
  return timed_data_.values()[begin_iterator_ + row];
}

int TimedDataModel::GetRowCount() {
  return count_;
}

void TimedDataModel::GetCell(scada::aui::TableCell& cell) {
  const auto& data_value = value(cell.row);

  switch (cell.column_id) {
    case CID_TIME:
      cell.text = UtfConvert<char16_t>(FormatTime(
          data_value.source_timestamp, TIME_FORMAT_DATE | TIME_FORMAT_TIME |
                                           TIME_FORMAT_MSEC |
                                           (utc_time_ ? TIME_FORMAT_UTC : 0)));
      break;

    case CID_VALUE:
      // Format without quality.
      cell.text = timed_data_.GetValueString(
          data_value.value, data_value.qualifier, ValueFormat{0});
      break;

    case CID_QUALITY:
      cell.text = ToString16(data_value.qualifier);
      break;

    case CID_COLLECTION_TIME:
      cell.text = UtfConvert<char16_t>(FormatTime(
          data_value.server_timestamp, TIME_FORMAT_DATE | TIME_FORMAT_TIME |
                                           TIME_FORMAT_MSEC |
                                           (utc_time_ ? TIME_FORMAT_UTC : 0)));
      break;
  }

  // highlight current time
  //	if (data && time == ((::Item*)data->rec)->val_time)
  //		cell.clrb = RGB(255, 255, 0);
}

void TimedDataModel::SetFormula(std::string_view formula) {
  TimedDataSpec timed_data;
  try {
    timed_data.SetFrom(timed_data_.from());
    timed_data.Connect(timed_data_service_, formula);

  } catch (const std::exception&) {
  }

  timed_data_ = timed_data;
  SetTimeRange(time_range_);
  UpdateRows({scada::kMinTime, scada::kMaxTime});
}

scada::RelativeTimeRange TimedDataModel::GetTimeRange() const {
  return time_range_;
}

scada::TimeRange TimedDataModel::GetShownTimeRange(scada::Time now) const {
  return scada::ShownTimeRange(time_range_, loaded_range_, now);
}

void TimedDataModel::SetTimeRange(const scada::RelativeTimeRange& time_range) {
  time_range_ = time_range;
  loaded_range_ = scada::ToTimeRange(time_range_, clock_.Now());
  const auto [start, end] = loaded_range_;

  timed_data_.SetRange({start, end});

  // The resolved end, not `time_range.end`: a dates-only period ends a day
  // after the date it stores, and a finished one stores no end at all.
  const bool open_ended =
      time_range.follows_now() ||
      (time_range.is_custom() && scada::IsNull(time_range.end));
  // Rows run up to end_time_ inclusive, but the midnight that ends a period of
  // whole days belongs to the next day.
  const bool whole_days = time_range.is_previous() || time_range.dates;
  end_time_ = open_ended   ? scada::kMaxTime
              : whole_days ? end - scada::Duration{1}
                           : end;

  UpdateRows({scada::kMinTime, end_time_});
}
