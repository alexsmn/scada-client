#pragma once

#include "base/awaitable.h"
#include "node_service/node_ref.h"

#include <optional>

// A node's configured analog limit bands (AnalogItemType_LimitLoLo/Lo/Hi/HiHi).
// An absent entry is a band the node does not configure, which is never
// reported as breached.
struct LimitValues {
  std::optional<double> lolo;
  std::optional<double> lo;
  std::optional<double> hi;
  std::optional<double> hihi;

  bool empty() const { return !lolo && !lo && !hi && !hihi; }
};

// The band a value currently sits in.
enum class LimitBand { kNormal, kLo, kLoLo, kHi, kHiHi };

// Classifies `value` against `limits`. A value exactly on a limit counts as
// breaching it (the limit is the threshold the process must stay inside), and
// the more severe band wins where two overlap, so a misconfigured node whose
// Hi sits above its HiHi still reports the worse breach rather than the
// narrower one.
LimitBand LimitBandFor(double value, const LimitValues& limits);

// True for the alarm bands (LoLo, HiHi); the inner bands are warnings.
inline bool IsAlarmBand(LimitBand band) {
  return band == LimitBand::kLoLo || band == LimitBand::kHiHi;
}

// True for the bands above the normal range (Hi, HiHi).
inline bool IsHighBand(LimitBand band) {
  return band == LimitBand::kHi || band == LimitBand::kHiHi;
}

// Reads `item`'s configured limit bands as they are resident now. Bands that
// are not resident read as unconfigured, so call FetchLimitBands() first.
LimitValues ReadLimitValues(const NodeRef& item);

// Makes `item`'s configured limit bands readable, completing once they are.
//
// Reading one band is `item[AnalogItemType_LimitHi].value()`, and three
// separate things have to be resident before that answers: the item's own
// children (the band nodes hang beneath it), its type chain (the aggregate
// declaration the subscript resolves against is declared on the type), and each
// band node's own value. Selecting a node makes none of them resident — the
// selection connects live data, and TimedData fetches the node alone — so a
// surface that reads the bands straight off a freshly selected node reads four
// empty Variants and concludes the node configures no limits.
Awaitable<void> FetchLimitBands(NodeRef item);
