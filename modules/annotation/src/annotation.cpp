#include <oa/annotation/types.hpp>

#include <algorithm>
#include <cmath>

namespace oa {
namespace annotation {

const char* tier_kind_name(TierKind kind) {
  switch (kind) {
    case TierKind::Span:
      return "span";
    case TierKind::Speaker:
      return "speaker";
    case TierKind::Transcription:
      return "transcription";
    case TierKind::Point:
      return "point";
  }
  return "span";
}

bool LabelSet::contains(const std::string& label) const {
  if (labels.empty()) {
    return true;  // free-form tier: anything goes
  }
  return std::find(labels.begin(), labels.end(), label) != labels.end();
}

bool interval_contains(const Interval& iv, double t) {
  if (iv.end <= iv.start) {
    return t == iv.start;  // point marker
  }
  return iv.start <= t && t < iv.end;
}

bool interval_overlaps(const Interval& iv, double a, double b) {
  if (iv.end <= iv.start) {
    return iv.start >= a && iv.start < b;  // point marker
  }
  return iv.start < b && iv.end > a;
}

namespace {

/// Sorted-insert position for a new interval. Ties on (start, end) keep
/// insertion order (upper_bound), so imported files preserve their own
/// ordering among equal-time items.
std::vector<Interval>::iterator sorted_insert_pos(std::vector<Interval>& v,
                                                  const Interval& iv) {
  auto cmp = [](const Interval& a, const Interval& b) {
    if (a.start != b.start) {
      return a.start < b.start;
    }
    return a.end < b.end;
  };
  return std::upper_bound(v.begin(), v.end(), iv, cmp);
}

bool interval_malformed(const Interval& iv) {
  // Non-finite times (inf/nan) would serialize as "inf"/"nan" tokens into
  // Praat/NIST files — corrupt documents downstream. This is the single
  // insert chokepoint (every format loader and the editor funnel through
  // add_interval); JSON's number parser already rejects them at parse time.
  return !std::isfinite(iv.start) || !std::isfinite(iv.end) ||
         iv.start < 0.0 || iv.end < iv.start;
}

}  // namespace

Status Document::add_tier(Tier tier) {
  if (tier.name.empty()) {
    return Status::error(StatusCode::InvalidArg, "tier name must not be empty");
  }
  if (find_tier(tier.name) != nullptr) {
    return Status::error(StatusCode::InvalidArg,
                         "duplicate tier name: " + tier.name);
  }
  tiers_.push_back(std::move(tier));
  return Status::OK();
}

bool Document::remove_tier(const std::string& name) {
  auto it = std::find_if(tiers_.begin(), tiers_.end(),
                         [&](const Tier& t) { return t.name == name; });
  if (it == tiers_.end()) {
    return false;
  }
  tiers_.erase(it);
  return true;
}

Tier* Document::find_tier(const std::string& name) {
  auto it = std::find_if(tiers_.begin(), tiers_.end(),
                         [&](const Tier& t) { return t.name == name; });
  return it == tiers_.end() ? nullptr : &*it;
}

const Tier* Document::find_tier(const std::string& name) const {
  auto it = std::find_if(tiers_.begin(), tiers_.end(),
                         [&](const Tier& t) { return t.name == name; });
  return it == tiers_.end() ? nullptr : &*it;
}

Status Document::add_interval(const std::string& tier_name, Interval interval) {
  Tier* tier = find_tier(tier_name);
  if (tier == nullptr) {
    return Status::error(StatusCode::InvalidArg,
                         "unknown tier: " + tier_name);
  }
  if (interval_malformed(interval)) {
    return Status::error(StatusCode::InvalidArg,
                         "malformed interval on tier " + tier_name);
  }
  tier->intervals.insert(sorted_insert_pos(tier->intervals, interval),
                         std::move(interval));
  return Status::OK();
}

bool Document::remove_interval(const std::string& tier_name,
                               std::size_t index) {
  Tier* tier = find_tier(tier_name);
  if (tier == nullptr || index >= tier->intervals.size()) {
    return false;
  }
  tier->intervals.erase(tier->intervals.begin() + static_cast<long>(index));
  return true;
}

Status Document::move_interval(const std::string& tier_name, std::size_t index,
                               double new_start) {
  Tier* tier = find_tier(tier_name);
  if (tier == nullptr) {
    return Status::error(StatusCode::InvalidArg,
                         "unknown tier: " + tier_name);
  }
  if (index >= tier->intervals.size()) {
    return Status::error(StatusCode::InvalidArg, "interval index out of range");
  }
  if (!std::isfinite(new_start) || new_start < 0.0) {
    return Status::error(StatusCode::InvalidArg,
                         "new_start must be finite and >= 0");
  }
  Interval iv = tier->intervals[index];
  const double length = iv.end - iv.start;
  iv.start = new_start;
  iv.end = new_start + length;
  if (interval_malformed(iv)) {
    // All-finite inputs can still land here: new_start + length overflows
    // DBL_MAX for near-limit times, and the erase must not have happened
    // for a move that is rejected.
    return Status::error(StatusCode::InvalidArg,
                         "moved interval would be malformed on tier " +
                             tier_name);
  }
  tier->intervals.erase(tier->intervals.begin() + static_cast<long>(index));
  tier->intervals.insert(sorted_insert_pos(tier->intervals, iv),
                         std::move(iv));
  return Status::OK();
}

const std::vector<Interval>& Document::intervals(
    const std::string& tier_name) const {
  static const std::vector<Interval> kEmpty;
  const Tier* tier = find_tier(tier_name);
  return tier == nullptr ? kEmpty : tier->intervals;
}

std::vector<std::size_t> Document::intervals_at(const std::string& tier_name,
                                                double t) const {
  std::vector<std::size_t> out;
  const Tier* tier = find_tier(tier_name);
  if (tier == nullptr) {
    return out;
  }
  for (std::size_t i = 0; i < tier->intervals.size(); ++i) {
    if (interval_contains(tier->intervals[i], t)) {
      out.push_back(i);
    }
  }
  return out;
}

std::vector<std::size_t> Document::spans_overlap(const std::string& tier_name,
                                                 double a, double b) const {
  std::vector<std::size_t> out;
  const Tier* tier = find_tier(tier_name);
  if (tier == nullptr) {
    return out;
  }
  for (std::size_t i = 0; i < tier->intervals.size(); ++i) {
    if (interval_overlaps(tier->intervals[i], a, b)) {
      out.push_back(i);
    }
  }
  return out;
}

Status Document::validate() const {
  if (audio_.duration_sec < 0.0) {
    return Status::error(StatusCode::InvalidArg, "negative audio duration");
  }
  for (std::size_t i = 0; i < tiers_.size(); ++i) {
    const Tier& tier = tiers_[i];
    if (tier.name.empty()) {
      return Status::error(StatusCode::InvalidArg, "empty tier name");
    }
    for (std::size_t j = 0; j < tiers_.size(); ++j) {
      if (j != i && tiers_[j].name == tier.name) {
        return Status::error(StatusCode::InvalidArg,
                             "duplicate tier name: " + tier.name);
      }
    }
    for (std::size_t k = 0; k < tier.intervals.size(); ++k) {
      const Interval& iv = tier.intervals[k];
      if (iv.start < 0.0 || iv.end < iv.start) {
        return Status::error(StatusCode::InvalidArg,
                             "malformed interval on tier " + tier.name);
      }
      if (k > 0) {
        const Interval& prev = tier.intervals[k - 1];
        if (iv.start < prev.start ||
            (iv.start == prev.start && iv.end < prev.end)) {
          return Status::error(StatusCode::InvalidArg,
                               "tier " + tier.name + " intervals not sorted");
        }
      }
    }
  }
  return Status::OK();
}

}  // namespace annotation
}  // namespace oa