#include "graph/metrix_data_source.h"
#include "base/time/time_wire_codec.h"

#include "base/any_executor.h"
#include "base/awaitable.h"
#include "common/data_value_traits.h"
#include "common/timed_data_util.h"
#include "model/data_items_node_ids.h"
#include "node_service/node_util.h"
#include "timed_data/timed_data_property.h"

namespace {

std::pair<scada::Time, scada::Time> GetTimeRange(const TimedDataSpec& spec) {
  const auto& values = spec.values();
  return !values.empty()
             ? std::pair<scada::Time,
                         scada::Time>{values.front().source_timestamp,
                                      values.back().source_timestamp}
             : std::pair<scada::Time, scada::Time>{};
}

scada::Time GetLatestTimestamp(const TimedDataSpec& spec) {
  const auto& values = spec.values();
  return !values.empty() ? values.back().source_timestamp : scada::Time{};
}

}  // namespace

scada::Time GetOutageStart(const scada::DataValue& data_value) {
  return std::max(data_value.source_timestamp, data_value.server_timestamp);
}

// MetrixPointEnum

class MetrixPointEnum : public PointEnumerator {
 public:
  // `shift_seconds` moves every point later by that much; a shifted
  // enumeration leaves out the current value.
  MetrixPointEnum(TimedDataSpec& timed_data, double shift_seconds)
      : timed_data_(timed_data),
        shift_seconds_{shift_seconds},
        include_current_{shift_seconds == 0} {}

  // Returns false if there is no data and iterator is invalid.
  bool Reset(double from,
             double to,
             bool include_left_bound,
             bool include_right_bound);

  // PointEnumerator
  virtual size_t GetCount() const override;
  virtual bool EnumNext(GraphPoint& point) override;

 private:
  TimedDataSpec& timed_data_;
  const double shift_seconds_;
  const bool include_current_;
  size_t current_position_ = 0;
  size_t last_position_ = 0;
  std::size_t count_ = 0;
  double enum_right_bound_;
  bool enum_include_right_bound_;
  bool enum_current_passed_;

  // Fills `point` from `data_value`. An offline value gives two points: the
  // last reading, and `gap_start_`, up to which the reading was in effect.
  // `next` is the time of the value after it, if any.
  void SetPoint(const scada::DataValue& data_value,
                scada::Time next,
                GraphPoint& point);

  // Where the gap after the point just returned begins.
  std::optional<GraphPoint> gap_start_;

  // Time of last returned value. Supposed for detection if current value is
  // duplicate of last historical value.
  scada::Time last_value_time_;
};

bool MetrixPointEnum::Reset(double x_from,
                            double x_to,
                            bool include_left_bound,
                            bool include_right_bound) {
  count_ = 0;
  last_value_time_ = scada::Time();
  gap_start_.reset();
  enum_right_bound_ = x_to;
  enum_include_right_bound_ = include_right_bound;
  enum_current_passed_ = false;

  const auto& values = timed_data_.values();

  current_position_ =
      LowerBound(values, scada::base::DecodeDoubleT(x_from - shift_seconds_));
  if (include_left_bound && current_position_ != 0) {
    --current_position_;
  }

  last_position_ =
      UpperBound(values, scada::base::DecodeDoubleT(x_to - shift_seconds_));
  if (include_right_bound && last_position_ != values.size()) {
    ++last_position_;
  }

  count_ += last_position_ - current_position_;

  if (include_current_ && !timed_data_.current().is_null()) {
    if (values.empty() || values.back().source_timestamp <
                              timed_data_.current().source_timestamp) {
      ++count_;
    }
  }

  return true;
}

void MetrixPointEnum::SetPoint(const scada::DataValue& data_value,
                               scada::Time next,
                               GraphPoint& point) {
  const scada::Qualifier qualifier = data_value.qualifier;
  point.x =
      scada::base::EncodeDoubleT(data_value.source_timestamp) + shift_seconds_;
  point.y = data_value.value.get_or(0.0);
  point.good =
      !qualifier.bad() && !qualifier.stale() && !qualifier.misconfigured();
  point.gap = false;
  if (!qualifier.offline())
    return;

  const scada::Time gap_start = GetOutageStart(data_value);
  if (gap_start <= data_value.source_timestamp) {
    point.gap = true;
  } else if (gap_start < next) {
    gap_start_ = point;
    gap_start_->x = scada::base::EncodeDoubleT(gap_start) + shift_seconds_;
    gap_start_->gap = true;
  }
}

size_t MetrixPointEnum::GetCount() const {
  return count_;
}

bool MetrixPointEnum::EnumNext(GraphPoint& point) {
  if (count_ == 0)
    return false;

  const auto& values = timed_data_.values();
  if (gap_start_) {
    point = *gap_start_;
    gap_start_.reset();

  } else if (current_position_ != last_position_) {
    const auto& data_value = values[current_position_];
    SetPoint(data_value,
             current_position_ + 1 < values.size()
                 ? values[current_position_ + 1].source_timestamp
                 : scada::kMaxTime,
             point);
    last_value_time_ = data_value.source_timestamp;
    ++current_position_;

  } else if (include_current_ && !enum_current_passed_) {
    enum_current_passed_ = true;

    const scada::DataValue& current = timed_data_.current();
    if (last_value_time_ >= current.source_timestamp)
      return false;

    SetPoint(current, scada::kMaxTime, point);

  } else
    return false;

  if (point.x <= enum_right_bound_)
    return true;

  if (enum_include_right_bound_) {
    enum_include_right_bound_ = false;
    return true;
  }

  return false;
}

// MetrixDataSource

MetrixDataSource::MetrixDataSource(AnyExecutor executor)
    : executor_{std::move(executor)} {
  timed_data_.ready_handler = [this] { OnHistoryChanged(); };
  timed_data_.update_handler =
      [this](std::span<const scada::DataValue> values) { OnHistoryChanged(); };
  timed_data_.node_modified_handler = [this] { OnItemChanged(); };
  timed_data_.property_change_handler = [this](const PropertySet& properties) {
    OnPropertyChanged(properties);
  };
  timed_data_.deletion_handler = [this] {
    if (observer_)
      observer_->OnDataSourceDeleted();
  };
}

MetrixDataSource::~MetrixDataSource() = default;

void MetrixDataSource::SetTimedData(const TimedDataSpec& spec) {
  timed_data_ = spec;
  OnItemChanged();
}

void MetrixDataSource::SetRange(const scada::TimeRange& range) {
  if (time_shift_ == scada::Duration::zero()) {
    timed_data_.SetRange(range);
    return;
  }
  // The live tail has no meaning a period ago: read up to "now" then.
  const scada::Time to =
      range.second == kTimedDataCurrentOnly ? scada::Now() : range.second;
  timed_data_.SetRange({range.first - time_shift_, to - time_shift_});
}

void MetrixDataSource::SetTimeShift(scada::Duration shift,
                                    std::u16string title_suffix) {
  time_shift_ = shift;
  title_suffix_ = std::move(title_suffix);
  OnItemChanged();
}

std::unique_ptr<PointEnumerator> MetrixDataSource::EnumPoints(
    double from,
    double to,
    bool include_left_bound,
    bool include_right_bound) {
  auto point_enum = std::make_unique<MetrixPointEnum>(
      timed_data_, std::chrono::duration<double>{time_shift_}.count());
  bool has_data =
      point_enum->Reset(from, to, include_left_bound, include_right_bound);
  return has_data ? std::move(point_enum) : nullptr;
}

void MetrixDataSource::UpdateRange() {
  if (timed_data_.logical()) {
    range_ = GraphRange::Logical();
    return;
  }

  range_ = {};

  if (auto node = timed_data_.node();
      IsInstanceOf(node, scada::data_items::id::AnalogItemType)) {
    range_ = GraphRange(
        node[scada::data_items::id::AnalogItemType_EuLo].value().get_or(
            kGraphUnknownValue),
        node[scada::data_items::id::AnalogItemType_EuHi].value().get_or(
            kGraphUnknownValue));
  }

  // Auto-compute range from data when node limits are unavailable.
  if (range_.low() == kGraphUnknownValue) {
    auto values = timed_data_.values();
    double lo = std::numeric_limits<double>::max();
    double hi = std::numeric_limits<double>::lowest();
    for (const auto& v : values) {
      double d = v.value.get_or(kGraphUnknownValue);
      if (d != kGraphUnknownValue) {
        lo = std::min(lo, d);
        hi = std::max(hi, d);
      }
    }
    if (lo <= hi) {
      double margin = std::max((hi - lo) * 0.05, 1.0);
      range_ = GraphRange(lo - margin, hi + margin);
    }
  }
}

void MetrixDataSource::UpdateLimits() {
  if (auto node = timed_data_.node()) {
    limit_lo_ =
        node[scada::data_items::id::AnalogItemType_LimitLo].value().get_or(
            kGraphUnknownValue);
    limit_hi_ =
        node[scada::data_items::id::AnalogItemType_LimitHi].value().get_or(
            kGraphUnknownValue);
    limit_lolo_ =
        node[scada::data_items::id::AnalogItemType_LimitLoLo].value().get_or(
            kGraphUnknownValue);
    limit_hihi_ =
        node[scada::data_items::id::AnalogItemType_LimitHiHi].value().get_or(
            kGraphUnknownValue);
  } else {
    limit_lo_ = kGraphUnknownValue;
    limit_hi_ = kGraphUnknownValue;
    limit_lolo_ = kGraphUnknownValue;
    limit_hihi_ = kGraphUnknownValue;
  }
}

void MetrixDataSource::UpdateUnits() {
  units_ =
      timed_data_.node()[scada::data_items::id::AnalogItemType_EngineeringUnits]
          .value()
          .get_or(scada::LocalizedText{})
          .text;
}

void MetrixDataSource::OnItemChanged() {
  title_ = timed_data_.GetTitle().text + title_suffix_;
  UpdateRange();
  UpdateLimits();
  UpdateUnits();

  SetEarliestTimestamp(GetTimeRange(timed_data_).first);
  ScheduleUpdateEarliestTimestamp();

  if (observer_)
    observer_->OnDataSourceItemChanged();

  const auto& tvq = timed_data_.current();
  double value = tvq.value.get_or(kGraphUnknownValue);
  SetCurrentValue(value);
}

void MetrixDataSource::OnHistoryChanged() {
  if (observer_)
    observer_->OnDataSourceHistoryChanged();
}

void MetrixDataSource::OnPropertyChanged(const PropertySet& properties) {
  if (properties.is_current_changed()) {
    if (timed_data_.historical())
      OnHistoryChanged();

    const auto& tvq = timed_data_.current();
    double value = tvq.value.get_or(kGraphUnknownValue);
    SetCurrentValue(value);
  }

  if (properties.is_item_changed())
    OnItemChanged();

  if (properties.is_title_changed()) {
    title_ = timed_data_.GetTitle().text + title_suffix_;
    if (observer_)
      observer_->OnDataSourceItemChanged();
  }
}

#if defined(UI_QT)
QString WidenToDecimals(const QString& label, double value, int decimals) {
  const QString trimmed = label.trimmed();
  QString parseable = trimmed;
  parseable.replace(u',', u'.');
  bool is_number = false;
  parseable.toDouble(&is_number);
  if (!is_number) {
    return label;
  }
  const qsizetype separator = parseable.indexOf(u'.');
  const qsizetype shown = separator < 0 ? 0 : parseable.size() - separator - 1;
  if (shown >= decimals) {
    return label;
  }
  QString widened = QString::number(value, 'f', decimals);
  if (trimmed.contains(u',')) {
    widened.replace(u'.', u',');
  }
  return widened;
}

QString MetrixDataSource::GetYAxisLabel(double value) const {
  // Number only: the axis is a fixed 50 px (Graph::kVerticalAxisWidth), and a
  // tick reading «-32 Мвар» clipped to «-32 Мва». The units are in the value
  // grid, after the series name.
  constexpr ValueFormat kAxisFormat{.flags = FORMAT_DEFAULT & ~FORMAT_UNITS};
  return QString::fromStdU16String(
      timed_data_.GetValueString(value, {}, kAxisFormat));
}

QString MetrixDataSource::GetYAxisTickLabel(double value,
                                            double tick_step) const {
  return WidenToDecimals(GetYAxisLabel(value), value,
                         views::GetTickDecimals(tick_step));
}
#endif

void MetrixDataSource::SetCurrentValue(double value) {
  // See SetTimeShift(): a period ago has no current value.
  if (time_shift_ != scada::Duration::zero())
    value = kGraphUnknownValue;
  if (current_value_ == value)
    return;

  current_value_ = value;

  if (observer_)
    observer_->OnDataSourceCurrentValueChanged();
}

void MetrixDataSource::ScheduleUpdateEarliestTimestamp() {
  update_horizontal_range_cancelation_.Cancel();

  auto cancelation = update_horizontal_range_cancelation_.ref();
  auto node = timed_data_.node().scada_node();
  auto executor = executor_;

  CoSpawn(
      executor_,
      [this, cancelation, node,
       executor = std::move(executor)]() mutable -> Awaitable<void> {
        if (cancelation.canceled())
          co_return;

        auto values = co_await node.read_value_history(
            {.from = scada::kMinTime, .to = scada::kMaxTime, .max_count = 1});
        if (!values.ok()) {
          co_return;
        }

        if (cancelation.canceled())
          co_return;

        SetEarliestTimestamp(
            values->empty() ? scada::Time{} : values->front().source_timestamp);
      });
}

void MetrixDataSource::SetEarliestTimestamp(scada::Time timestamp) {
  if (earliest_timestamp_ == timestamp) {
    return;
  }

  earliest_timestamp_ = timestamp;

  if (observer_)
    observer_->OnDataSourceHistoryChanged();
}

GraphRange MetrixDataSource::GetHorizontalRange() const {
  auto latest_timestamp = GetTimeRange(timed_data_).second;
  if (scada::IsNull(earliest_timestamp_) || scada::IsNull(latest_timestamp) ||
      earliest_timestamp_ >= latest_timestamp) {
    return {};
  }

  return {scada::base::EncodeDoubleT(earliest_timestamp_ + time_shift_),
          scada::base::EncodeDoubleT(latest_timestamp + time_shift_),
          GraphRange::TIME};
}
