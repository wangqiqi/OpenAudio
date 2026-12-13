#pragma once

// oa::annotation — pure data model for speech / audio annotation.
//
// The model absorbs ideas from Praat TextGrid and ELAN tiers: a Document
// references one audio file and owns an ordered list of Tiers; each Tier
// carries a kind, an optional label vocabulary, and an ordered list of
// Intervals ([start, end) in seconds). Format I/O (JSON / TextGrid / RTTM /
// CTM) lives in oa/annotation/formats/*.hpp and maps onto these types.
//
// This header depends on nothing but oa::core (Status) — no audio, no GUI.

#include <oa/core/status.hpp>

#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace oa {
namespace annotation {

/// One marked item on a tier. Times are seconds; [start, end) is
/// half-open. A zero-length interval (start == end) is a point marker.
struct Interval {
  double start = 0.0;
  double end = 0.0;
  std::string label;
  /// Optional extras (speaker id, confidence, source, ...). Kept as
  /// string->string so every export format can serialize it losslessly.
  std::map<std::string, std::string> meta;
};

/// Tier semantics (TextGrid / ELAN inspired):
///   Span          — segment / event classification ("speech", "dog bark")
///   Speaker       — speaker turns (RTTM semantics: one label per turn)
///   Transcription — word / character level transcript tokens
///   Point         — zero-length point markers
enum class TierKind {
  Span,
  Speaker,
  Transcription,
  Point,
};

/// Stable short name for a TierKind ("span" / "speaker" / "transcription" /
/// "point"); used by the JSON and TextGrid exporters.
const char* tier_kind_name(TierKind kind);

/// Ordered label vocabulary for a tier. An empty set means free-form
/// labeling (any label is accepted). The editor uses it as a palette;
/// importers stay permissive (unknown labels are allowed, not rejected).
struct LabelSet {
  std::vector<std::string> labels;

  bool contains(const std::string& label) const;
};

/// True when instant `t` (seconds) falls inside `iv`. Half-open for
/// normal intervals; a point interval matches only `t == iv.start`.
bool interval_contains(const Interval& iv, double t);

/// True when `iv` overlaps the half-open range [a, b).
bool interval_overlaps(const Interval& iv, double a, double b);

struct Tier {
  std::string name;
  TierKind kind = TierKind::Span;
  LabelSet labels;
  /// Kept sorted by (start, end); maintained by Document::add_interval.
  std::vector<Interval> intervals;
};

/// Audio reference carried by a document. sample_rate == 0 means unknown.
struct AudioInfo {
  std::string path;
  int sample_rate = 0;
  double duration_sec = 0.0;
};

/// Annotation document: one audio file plus an ordered list of tiers.
class Document {
 public:
  // -- tiers ------------------------------------------------------------

  /// Appends a tier. Fails (InvalidArg) on empty or duplicate name.
  Status add_tier(Tier tier);
  /// Removes the tier with this name; false when not found.
  bool remove_tier(const std::string& name);
  Tier* find_tier(const std::string& name);
  const Tier* find_tier(const std::string& name) const;
  std::size_t tier_count() const { return tiers_.size(); }
  const std::vector<Tier>& tiers() const { return tiers_; }

  // -- intervals ----------------------------------------------------------

  /// Inserts `interval` into the named tier, keeping (start, end) order.
  /// Fails (InvalidArg) when the tier is missing or the interval is
  /// malformed (negative start, end < start). Labels are NOT checked
  /// against the tier's LabelSet (importers stay permissive).
  Status add_interval(const std::string& tier_name, Interval interval);
  /// Removes the interval at `index` within the tier; false when the tier
  /// or index is invalid.
  bool remove_interval(const std::string& tier_name, std::size_t index);
  /// Moves the interval at `index` so its start becomes `new_start`,
  /// preserving its length; re-sorts. Fails (InvalidArg) on a bad tier,
  /// index, or negative new_start.
  Status move_interval(const std::string& tier_name, std::size_t index,
                       double new_start);
  /// Direct access for iteration / painting; empty vector when the tier
  /// is missing.
  const std::vector<Interval>& intervals(const std::string& tier_name) const;

  // -- queries --------------------------------------------------------------

  /// Indices (into the tier's interval list) of intervals containing `t`.
  std::vector<std::size_t> intervals_at(const std::string& tier_name,
                                        double t) const;
  /// Indices of intervals overlapping [a, b).
  std::vector<std::size_t> spans_overlap(const std::string& tier_name,
                                         double a, double b) const;

  // -- sanity -----------------------------------------------------------------

  /// Structural checks: unique non-empty tier names, sorted intervals,
  /// non-negative times, end >= start. Returns the first problem as
  /// InvalidArg, or OK. Overlap between intervals is NOT an error (event
  /// tiers are polyphonic by design).
  Status validate() const;

  // -- audio info ---------------------------------------------------------------

  AudioInfo& audio() { return audio_; }
  const AudioInfo& audio() const { return audio_; }

 private:
  AudioInfo audio_;
  std::vector<Tier> tiers_;
};

}  // namespace annotation
}  // namespace oa