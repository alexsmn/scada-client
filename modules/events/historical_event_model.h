#pragma once

#include "base/any_executor.h"
#include "base/check.h"
#include "base/lifetime.h"

#include "base/awaitable.h"
#include "base/boost_log.h"
#include "base/cancelation.h"
#include "base/format_time.h"
#include "base/relative_time_range.h"
#include "scada/event.h"
#include "scada/history_service.h"

#include <boost/signals2/signal.hpp>
#include <list>

class HistoricalEventModel {
 public:
  HistoricalEventModel(AnyExecutor executor,
                       scada::HistoryService& history_service)
      : executor_{std::move(executor)}, history_service_{history_service} {}

  void Init(const scada::RelativeTimeRange& range) { time_range_ = range; }

  const scada::RelativeTimeRange& time_range() const SCADA_LIFETIME_BOUND {
    return time_range_;
  }
  void SetTimeRange(const scada::RelativeTimeRange& range) {
    time_range_ = range;
  }

  // The bounds the events were last read for.
  const scada::TimeRange& loaded_range() const SCADA_LIFETIME_BOUND {
    return loaded_range_;
  }

  const auto& events() const SCADA_LIFETIME_BOUND { return historical_events_; }

  const scada::Event& AddEvent(scada::Event event) {
    return historical_events_.emplace_back(std::move(event));
  }

  void Update();

  bool working() const { return request_running_; }

  void CancelRequest() {
    cancelation_.Cancel();
    if (request_running_) {
      request_running_ = false;
      on_working_changed();
    }
  }

  boost::signals2::signal<void()> refilter_now;
  // Fired after working() changes.
  boost::signals2::signal<void()> on_working_changed;

 private:
  Awaitable<void> UpdateAsync(CancelationRef request_cancelation,
                              scada::Time from,
                              scada::Time to);

  void OnHistoryReadEventsCompleted(
      scada::StatusOr<scada::HistoryReadEventsResult>&& result);

  const AnyExecutor executor_;

  scada::HistoryService& history_service_;

  // Filter.
  scada::RelativeTimeRange time_range_;
  scada::TimeRange loaded_range_;

  // Contains only historical events. |rows_| holds pointers on items from
  // it, so it shall not be vector.
  using EventContainer = std::list<scada::Event>;
  EventContainer historical_events_;

  bool request_running_ = false;

  Cancelation cancelation_;
};

inline void HistoricalEventModel::Update() {
  // Another period may be picked while a slow journal is still loading.
  CancelRequest();
  historical_events_.clear();

  loaded_range_ = scada::ToTimeRange(time_range_, /*now=*/scada::Now());
  const auto [from, to] = loaded_range_;

  BOOST_LOG_TRIVIAL(info) << "Query events from " << FormatTime(from).c_str();

  request_running_ = true;
  on_working_changed();

  CoSpawn(executor_,
          [this, request_cancelation = cancelation_.ref(), from,
           to]() mutable -> Awaitable<void> {
            if (request_cancelation.canceled()) {
              co_return;
            }

            co_await UpdateAsync(request_cancelation, from, to);
          });
}

inline Awaitable<void> HistoricalEventModel::UpdateAsync(
    CancelationRef request_cancelation,
    scada::Time from,
    scada::Time to) {
  auto result = co_await history_service_.HistoryReadEvents(
      scada::ServiceContext{}, scada::id::Server, from, to,
      scada::EventFilter{scada::EventFilter::ACKED});
  if (request_cancelation.canceled()) {
    co_return;
  }

  OnHistoryReadEventsCompleted(std::move(result));
}

inline void HistoricalEventModel::OnHistoryReadEventsCompleted(
    scada::StatusOr<scada::HistoryReadEventsResult>&& result) {
  scada::base::Check(request_running_);
  // Only acked events were requested, but the server response is external
  // data, so this is not enforced here.

  // A failed read leaves the journal empty, as it did when the status field
  // was carried alongside an empty event list and never inspected.
  if (result.ok()) {
    historical_events_.assign(std::make_move_iterator(result->events.begin()),
                              std::make_move_iterator(result->events.end()));
  } else {
    historical_events_.clear();
  }

  request_running_ = false;

  refilter_now();
  on_working_changed();
}
