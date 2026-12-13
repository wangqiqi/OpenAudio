// NIST CTM (word-level timestamps) reader/writer for oa::annotation.
// Public format spec only; no third-party code.

#include <oa/annotation/formats/ctm.hpp>

#include "nist_common.hpp"

#include <fstream>
#include <utility>
#include <vector>

namespace oa {
namespace annotation {

Status save_ctm(const std::string& path, const Document& doc,
                const std::string& tier_name) {
  const Tier* tier = doc.find_tier(tier_name);
  if (tier == nullptr) {
    return Status::error(StatusCode::InvalidArg,
                         "save_ctm: unknown tier '" + tier_name + "'");
  }

  const std::string fileid = nist::basename_or(doc.audio().path, "audio");
  std::string out;
  for (const Interval& iv : tier->intervals) {
    std::string conf = "NA";
    auto it = iv.meta.find("confidence");
    if (it != iv.meta.end() && !it->second.empty()) {
      conf = nist::flatten(it->second);
    }
    out += fileid + " 1 " + nist::number(iv.start) + " " +
           nist::number(iv.end - iv.start) + " " + conf + " " +
           nist::flatten(iv.label) + "\n";
  }

  std::ofstream file(path, std::ios::binary);
  if (!file) {
    return Status::error(StatusCode::IoError,
                         "save_ctm: cannot open '" + path + "'");
  }
  file << out;
  file.flush();
  if (!file) {
    return Status::error(StatusCode::IoError,
                         "save_ctm: write failed for '" + path + "'");
  }
  return Status::OK();
}

Status load_ctm(const std::string& path, Document& doc,
                const std::string& tier_name) {
  if (tier_name.empty()) {
    return Status::error(StatusCode::InvalidArg,
                         "load_ctm: tier name must not be empty");
  }

  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return Status::error(StatusCode::IoError,
                         "load_ctm: cannot open '" + path + "'");
  }

  std::vector<Interval> parsed;
  std::string line;
  int line_no = 0;
  bool first = true;
  std::string fileid;
  double max_end = 0.0;

  while (std::getline(in, line)) {
    ++line_no;
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.empty() || line[0] == '#') {
      continue;
    }
    const std::vector<std::string> f = nist::split_ws(line);
    const std::string where = path + ":" + std::to_string(line_no);
    if (f.size() < 6) {
      return Status::error(
          StatusCode::InvalidArg,
          "load_ctm: " + where + ": CTM record needs 6 fields, got " +
              std::to_string(f.size()));
    }
    double start = 0.0;
    double dur = 0.0;
    if (!nist::parse_time(f[2], start)) {
      return Status::error(StatusCode::InvalidArg,
                           "load_ctm: " + where + ": bad start '" + f[2] +
                               "'");
    }
    if (!nist::parse_time(f[3], dur)) {
      return Status::error(StatusCode::InvalidArg,
                           "load_ctm: " + where + ": bad duration '" +
                               f[3] + "'");
    }
    Interval iv;
    iv.start = start;
    iv.end = start + dur;
    iv.label = f[5];  // single field by construction — no spaces inside
    if (f[4] != "NA") {
      iv.meta["confidence"] = f[4];
    }
    if (first) {
      fileid = f[0];
      first = false;
    }
    if (iv.end > max_end) {
      max_end = iv.end;
    }
    parsed.push_back(std::move(iv));
  }

  // Build atomically: tier first, then intervals.
  Document built;
  built.audio().path = fileid;
  built.audio().duration_sec = max_end;
  Tier tier;
  tier.name = tier_name;
  tier.kind = TierKind::Transcription;
  if (Status st = built.add_tier(std::move(tier)); !st.ok()) {
    return st;
  }
  for (Interval& iv : parsed) {
    if (Status st = built.add_interval(tier_name, std::move(iv)); !st.ok()) {
      return Status::error(st.code(), "load_ctm: " + st.message());
    }
  }

  doc = std::move(built);
  return Status::OK();
}

}  // namespace annotation
}  // namespace oa