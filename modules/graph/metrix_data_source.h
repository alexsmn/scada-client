#pragma once

#include "base/any_executor.h"
#include "base/cancelation.h"
#include "base/lifetime.h"
#include "common/node_state.h"
#include "timed_data/timed_data.h"
#include "timed_data/timed_data_spec.h"

#include "aui/graph.h"

#include <memory>

// When the outage that `data_value`, an offline value, tells of was noticed.
// Its source timestamp is that of the last reading, which was in effect until
// then: a device may send a value only when it changes.
scada::Time GetOutageStart(const scada::DataValue& data_value);

class MetrixDataSource : public GraphDataSource {
 public:
  // The executor every coroutine this source spawns runs on. It must be the
  // GUI executor: the continuations touch the plot's axis range and call
  // update() on a QWidget. There is deliberately no default constructor --
  // it used to supply a private ThreadExecutor, i.e. a real thread per line,
  // and ran those continuations off the GUI thread.
  explicit MetrixDataSource(AnyExecutor executor);
  virtual ~MetrixDataSource();

  void SetTimedData(const TimedDataSpec& spec);
  // `range` is in the graph's time; a shifted source reads it time_shift()
  // earlier.
  void SetRange(const scada::TimeRange& range);

  // Draws the item's history `shift` later than it happened, so an earlier
  // period lies over the shown one — a comparison line. A shifted source has
  // no current value: "now" a day ago is not a value the operator can read off
  // the axis. `title_suffix` follows the item's title in the legend and the
  // export, to say which period the line is.
  void SetTimeShift(scada::Duration shift, std::u16string title_suffix);
  scada::Duration time_shift() const { return time_shift_; }

  bool is_ready() const { return timed_data_.ready(); }
  scada::NodeId node_id() const { return timed_data_.node_id(); }
  bool connected() const { return timed_data_.connected(); }
  const TimedDataSpec& timed_data() const SCADA_LIFETIME_BOUND {
    return timed_data_;
  }
  std::string GetPath() const { return timed_data_.formula(); }
  const std::u16string& title() const SCADA_LIFETIME_BOUND { return title_; }
  // The node's engineering units (AnalogItemType_EngineeringUnits), empty when
  // it has none — a discrete item, an expression, or an analog nobody
  // configured units for.
  const std::u16string& units() const SCADA_LIFETIME_BOUND { return units_; }

  // Configured analog-limit bands (AnalogItemType_LimitLoLo/Lo/Hi/HiHi), or
  // kGraphUnknownValue when the node does not carry that band. Fed to
  // ComputeLimitMarkers to draw limit markers on the pane.
  double limit_lolo() const { return limit_lolo_; }
  double limit_lo() const { return limit_lo_; }
  double limit_hi() const { return limit_hi_; }
  double limit_hihi() const { return limit_hihi_; }

  void SetCurrentValue(double value);

  // GraphDataSource
  virtual double GetCurrentValue() const override { return current_value_; };
  virtual std::unique_ptr<PointEnumerator> EnumPoints(
      double from,
      double to,
      bool include_left_bound,
      bool include_right_bound) override;
#if defined(UI_QT)
  virtual QString GetYAxisLabel(double value) const override;
  // The display format's label, widened to the grid's decimals when the format
  // carries fewer: a «0.00» signal on a 0.005 grid.
  virtual QString GetYAxisTickLabel(double value,
                                    double tick_step) const override;
#endif
  virtual GraphRange GetHorizontalRange() const override;
  virtual GraphRange GetVerticalRange() const override { return range_; }

 protected:
  void OnItemChanged();
  void OnHistoryChanged();

  void UpdateRange();
  void UpdateLimits();
  void UpdateUnits();

  void ScheduleUpdateEarliestTimestamp();
  void SetEarliestTimestamp(scada::Time timestamp);

  void OnPropertyChanged(const PropertySet& properties);

  GraphRange range_;
  double current_value_ = kGraphUnknownValue;

  TimedDataSpec timed_data_;
  std::u16string title_;
  std::u16string units_;

  scada::Duration time_shift_ = scada::Duration::zero();
  std::u16string title_suffix_;

  scada::Time earliest_timestamp_ = scada::kNullTime;
  Cancelation update_horizontal_range_cancelation_;
  AnyExecutor executor_;
};

#if defined(UI_QT)
// Returns `label` — the number `value` as a display format wrote it — with at
// least `decimals` decimals, keeping the format's decimal separator. A label
// that is not a plain number (a state name) is returned unchanged.
QString WidenToDecimals(const QString& label, double value, int decimals);
#endif
