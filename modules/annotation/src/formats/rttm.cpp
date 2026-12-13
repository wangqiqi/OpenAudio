// NIST RTTM (speaker turns) reader/writer for oa::annotation. Public
// format spec only; no third-party code.

#include <oa/annotation/formats/rttm.hpp>

#include "nist_common.hpp"

#include <fstream>
#include <utility>
#include <vector>

namespace oa {
namespace annotation {

namespace {

Status write_lines(const std::string& path, const std::string& what,
                   const std::string& out) {
  std::ofstream file(path, std::ios::binary);
  if (!file) {
    return Status::error(StatusCode::IoError,
                         what + ": cannot open '" + path + "'");
  }
  file << out;
  file.flush();
  if (!file) {
    return Status::error(StatusCode::IoError,
                         what + ": write failed for '" + path + "'");
  }
  return Status::OK();
}

}  // namespace

Status save_rttm(const std::string& path, const Document& doc,
                 const std::string& tier_name) {
  const Tier* tier = doc.find_tier(tier_name);
  if (tier == nullptr) {
    return Status::error(StatusCode::InvalidArg,
                         "save_rttm: unknown tier '" + tier_name + "'");
  }

  const std::string fileid = nist::basename_or(doc.audio().path, "audio");
  std::string out;
  for (const Interval& iv : tier->intervals) {
    std::string side = "NA";
    auto it = iv.meta.find("side");
    if (it != iv.meta.end() && !it->second.empty()) {
      side = nist::flatten(it->second);
    }
    std::string channel = "1";
    auto ch = iv.meta.find("channel");
    if (ch != iv.meta.end() && !ch->second.empty()) {
      channel = nist::flatten(ch->second);
    }
    out += "SPEAKER " + fileid + " " + channel + " " +
           nist::flatten(iv.label) + " " + nist::number(iv.start) + " " +
           nist::number(iv.end - iv.start) + " NA NA NA " + side + "\n";
  }
  return write_lines(path, "save_rttm", out);
}

Status load_rttm(const std::string& path, Document& doc,
                 const std::string& tier_name) {
  if (tier_name.empty()) {
    return Status::error(StatusCode::InvalidArg,
                         "load_rttm: tier name must not be empty");
  }

  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return Status::error(StatusCode::IoError,
                         "load_rttm: cannot open '" + path + "'");
  }

  struct Record {
    Interval iv;
  };
  std::vector<Record> records;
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
    if (f.empty()) {
      continue;
    }
    if (f[0] != "SPEAKER") {
      continue;  // other record types: skipped (forward compatibility)
    }
    const std::string where = path + ":" + std::to_string(line_no);
    if (f.size() < 6) {
      return Status::error(
          StatusCode::InvalidArg,
          "load_rttm: " + where + ": SPEAKER record needs >= 6 fields, got " +
              std::to_string(f.size()));
    }
    double start = 0.0;
    double dur = 0.0;
    if (!nist::parse_time(f[4], start)) {
      return Status::error(StatusCode::InvalidArg,
                           "load_rttm: " + where + ": bad start '" + f[4] +
                               "'");
    }
    if (!nist::parse_time(f[5], dur)) {
      return Status::error(StatusCode::InvalidArg,
                           "load_rttm: " + where + ": bad duration '" +
                               f[5] + "'");
    }
    Interval iv;
    iv.start = start;
    iv.end = start + dur;
    iv.label = nist::flatten(f[3]);
    iv.meta["channel"] = f[2];
    if (f.size() >= 10 && f[9] != "NA") {
      iv.meta["side"] = f[9];
    }
    if (first) {
      fileid = f[1];
      first = false;
    }
    if (iv.end > max_end) {
      max_end = iv.end;
    }
    records.push_back(Record{std::move(iv)});
  }

  // Build atomically: tier first, then intervals (add_interval needs the
  // tier to exist).
  Document built;
  built.audio().path = fileid;
  built.audio().duration_sec = max_end;
  Tier tier;
  tier.name = tier_name;
  tier.kind = TierKind::Speaker;
  if (Status st = built.add_tier(std::move(tier)); !st.ok()) {
    return st;
  }
  for (Record& r : records) {
    if (Status st = built.add_interval(tier_name, std::move(r.iv)); !st.ok()) {
      return Status::error(st.code(), "load_rttm: " + st.message());
    }
  }

  doc = std::move(built);
  return Status::OK();
}

}  // namespace annotation
}  // namespace oa