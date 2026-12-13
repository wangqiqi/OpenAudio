// Unit tests for oa::annotation JSON v2 format I/O + the legacy
// oa-gui-annotations v1 line-format compatibility reader: round-trips,
// string escaping, schema rejection, atomicity, and v1 → point-tier
// migration. Style mirrors the other tests: hand-rolled CHECK, no
// framework.

#include <oa/annotation/annotation.hpp>

#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

static int g_failures = 0;

// Variadic so conditions may contain braced-init commas.
#define CHECK(...)                                                                                  \
  do {                                                                                              \
    if (!(__VA_ARGS__)) {                                                                           \
      std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << " " << #__VA_ARGS__ << std::endl;      \
      ++g_failures;                                                                                 \
    }                                                                                               \
  } while (0)

namespace {

using oa::StatusCode;
using oa::annotation::Document;
using oa::annotation::Interval;
using oa::annotation::Tier;
using oa::annotation::TierKind;
using oa::annotation::load_json;
using oa::annotation::load_v1_annotations;
using oa::annotation::save_json;

/// Rich document used for round-trip tests.
Document rich_doc() {
  Document doc;
  doc.audio().path = "samples/testdata/speech/sample-speech-short.wav";
  doc.audio().sample_rate = 16000;
  doc.audio().duration_sec = 3.2;

  Tier events;
  events.name = "events";
  events.kind = TierKind::Span;
  events.labels.labels = {"speech", "noise"};
  doc.add_tier(events);

  Tier speaker;
  speaker.name = "speaker";
  speaker.kind = TierKind::Speaker;
  doc.add_tier(speaker);

  Tier words;
  words.name = "words";
  words.kind = TierKind::Transcription;
  doc.add_tier(words);

  Tier beep;
  beep.name = "beep";
  beep.kind = TierKind::Point;
  doc.add_tier(beep);

  Interval iv;
  iv.start = 0.2;
  iv.end = 1.8;
  iv.label = "speech";
  iv.meta["src"] = "vad";
  doc.add_interval("events", iv);

  Interval speech2;
  speech2.start = 2.0;
  speech2.end = 3.0;
  speech2.label = "noise";
  doc.add_interval("events", speech2);

  Interval turn;
  turn.start = 0.2;
  turn.end = 1.8;
  turn.label = "spk1";
  turn.meta["speaker"] = "spk1";
  turn.meta["confidence"] = "0.97";
  doc.add_interval("speaker", turn);

  Interval hello;
  hello.start = 0.3;
  hello.end = 0.6;
  hello.label = "hello";
  doc.add_interval("words", hello);

  Interval tick;
  tick.start = 2.5;
  tick.end = 2.5;
  tick.label = "beep";
  doc.add_interval("beep", tick);

  return doc;
}

void check_same(const Document& a, const Document& b) {
  CHECK(a.audio().path == b.audio().path);
  CHECK(a.audio().sample_rate == b.audio().sample_rate);
  CHECK(a.audio().duration_sec == b.audio().duration_sec);
  CHECK(a.tier_count() == b.tier_count());
  for (std::size_t i = 0; i < a.tier_count() && i < b.tier_count(); ++i) {
    const Tier& ta = a.tiers()[i];
    const Tier& tb = b.tiers()[i];
    CHECK(ta.name == tb.name);
    CHECK(static_cast<int>(ta.kind) == static_cast<int>(tb.kind));
    CHECK(ta.labels.labels == tb.labels.labels);
    CHECK(ta.intervals.size() == tb.intervals.size());
    for (std::size_t j = 0; j < ta.intervals.size() && j < tb.intervals.size();
         ++j) {
      const Interval& ia = ta.intervals[j];
      const Interval& ib = tb.intervals[j];
      CHECK(ia.start == ib.start);
      CHECK(ia.end == ib.end);
      CHECK(ia.label == ib.label);
      CHECK(ia.meta == ib.meta);
    }
  }
}

void write_file(const std::string& path, const std::string& content) {
  std::ofstream f(path, std::ios::binary);
  f << content;
}

std::string read_file(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(f)),
                     std::istreambuf_iterator<char>());
}

void test_round_trip() {
  const std::string path = "test_annotation_json_rt.tmp";
  const Document src = rich_doc();
  CHECK(save_json(path, src).ok());

  Document loaded;
  CHECK(load_json(path, loaded).ok());
  check_same(src, loaded);
  CHECK(loaded.validate().ok());

  // Deterministic output: same doc → identical bytes.
  const std::string path2 = "test_annotation_json_rt2.tmp";
  CHECK(save_json(path2, src).ok());
  CHECK(read_file(path) == read_file(path2));
  std::remove(path.c_str());
  std::remove(path2.c_str());
}

void test_round_trip_empty_and_edges() {
  const std::string path = "test_annotation_json_empty.tmp";

  // Completely empty document.
  Document empty;
  CHECK(save_json(path, empty).ok());
  Document loaded;
  CHECK(load_json(path, loaded).ok());
  CHECK(loaded.tier_count() == 0);
  CHECK(loaded.audio().path.empty());
  CHECK(loaded.audio().sample_rate == 0);
  CHECK(loaded.audio().duration_sec == 0.0);

  // Zero-length point + empty label + empty meta.
  Document doc;
  Tier t;
  t.name = "points";
  t.kind = TierKind::Point;
  doc.add_tier(t);
  Interval iv;  // start = end = 0, empty label
  CHECK(doc.add_interval("points", iv).ok());
  CHECK(save_json(path, doc).ok());
  CHECK(load_json(path, loaded).ok());
  check_same(doc, loaded);

  std::remove(path.c_str());
}

void test_escaping_round_trip() {
  const std::string path = "test_annotation_json_esc.tmp";
  Document doc;
  Tier t;
  t.name = "odd\"name\\\n";
  t.kind = TierKind::Span;
  doc.add_tier(t);

  Interval iv;
  iv.start = 0.0;
  iv.end = 1.0;
  iv.label = "quote\" back\\ nl\n tab\t ctrl\x01 uni中文";
  iv.meta["k\"ey"] = "v\nalue";
  CHECK(doc.add_interval("odd\"name\\\n", iv).ok());

  CHECK(save_json(path, doc).ok());
  Document loaded;
  CHECK(load_json(path, loaded).ok());
  check_same(doc, loaded);
  // The escaped file must be pure ASCII-safe JSON: control chars escaped.
  const std::string text = read_file(path);
  CHECK(text.find('\x01') == std::string::npos);
  CHECK(text.find("\\u0001") != std::string::npos);

  std::remove(path.c_str());
}

void test_load_rejects_bad_files() {
  const std::string path = "test_annotation_json_bad.tmp";

  struct Case {
    const char* name;
    std::string content;
  };
  const std::vector<Case> cases = {
      {"root array", "[1, 2]"},
      {"wrong format",
       "{\"format\": \"other\", \"version\": 2, \"tiers\": []}"},
      {"missing format", "{\"version\": 2}"},
      {"version 1", "{\"format\": \"oa-annotation\", \"version\": 1}"},
      {"version 3", "{\"format\": \"oa-annotation\", \"version\": 3}"},
      {"trailing garbage",
       "{\"format\": \"oa-annotation\", \"version\": 2} x"},
      {"unterminated string", "{\"format\": \"oa-annotation"},
      {"tier missing name",
       "{\"format\": \"oa-annotation\", \"version\": 2, \"tiers\": [{\"kind\": \"span\"}]}"},
      {"tier empty name",
       "{\"format\": \"oa-annotation\", \"version\": 2, \"tiers\": [{\"name\": \"\", \"kind\": \"span\"}]}"},
      {"tier unknown kind",
       "{\"format\": \"oa-annotation\", \"version\": 2, \"tiers\": [{\"name\": \"t\", \"kind\": \"vibes\"}]}"},
      {"tier missing kind",
       "{\"format\": \"oa-annotation\", \"version\": 2, \"tiers\": [{\"name\": \"t\"}]}"},
      {"labels not array",
       "{\"format\": \"oa-annotation\", \"version\": 2, \"tiers\": [{\"name\": \"t\", \"kind\": \"span\", \"labels\": 3}]}"},
      {"interval missing start",
       "{\"format\": \"oa-annotation\", \"version\": 2, \"tiers\": [{\"name\": \"t\", \"kind\": \"span\", \"intervals\": [{\"end\": 1.0}]}]}"},
      {"interval end < start",
       "{\"format\": \"oa-annotation\", \"version\": 2, \"tiers\": [{\"name\": \"t\", \"kind\": \"span\", \"intervals\": [{\"start\": 2.0, \"end\": 1.0}]}]}"},
      {"interval negative start",
       "{\"format\": \"oa-annotation\", \"version\": 2, \"tiers\": [{\"name\": \"t\", \"kind\": \"span\", \"intervals\": [{\"start\": -1.0, \"end\": 1.0}]}]}"},
      {"meta value not string",
       "{\"format\": \"oa-annotation\", \"version\": 2, \"tiers\": [{\"name\": \"t\", \"kind\": \"span\", \"intervals\": [{\"start\": 0, \"end\": 1, \"meta\": {\"a\": 1}}]}]}"},
      {"duplicate tier names",
       "{\"format\": \"oa-annotation\", \"version\": 2, \"tiers\": [{\"name\": \"t\", \"kind\": \"span\"}, {\"name\": \"t\", \"kind\": \"point\"}]}"},
      {"audio rate negative",
       "{\"format\": \"oa-annotation\", \"version\": 2, \"audio\": {\"sample_rate\": -5}}"},
  };

  for (const Case& c : cases) {
    write_file(path, c.content);
    Document doc;  // fresh, empty
    const oa::Status st = load_json(path, doc);
    CHECK(!st.ok());
    if (st.ok()) {
      std::cerr << "  (case passed unexpectedly: " << c.name << ")"
                << std::endl;
    }
    // Atomicity: a rejected file must leave the target document untouched.
    CHECK(doc.tier_count() == 0);
  }

  // Atomicity with pre-existing content.
  Document seeded = rich_doc();
  write_file(path, "{ not json");
  CHECK(!load_json(path, seeded).ok());
  CHECK(seeded.tier_count() == 4);  // rich_doc has 4 tiers
  check_same(rich_doc(), seeded);

  std::remove(path.c_str());
}

void test_load_missing_file() {
  Document doc;
  CHECK(!load_json("/nonexistent-dir/nope.json", doc).ok());
  CHECK(!save_json("/nonexistent-dir/nope.json", doc).ok());
}

void test_v1_migration() {
  const std::string path = "test_annotation_json_v1.tmp";
  // Hand-written v1 file: CRLF lines, comments, blanks, edge texts.
  const std::string v1 =
      "# oa-gui-annotations v1\r\n"
      "# a comment line\r\n"
      "\r\n"
      "0 first\r\n"
      "16000 second\r\n"
      "4800\r\n"                       // no text at all
      "32000  leading space text\r\n"  // text starts with a space
      "16000 dup frame ok\r\n";
  write_file(path, v1);

  Document doc;
  CHECK(load_v1_annotations(path, doc, 16000).ok());
  CHECK(doc.tier_count() == 1);
  const Tier* tier = doc.find_tier("markers");
  CHECK(tier != nullptr);
  if (tier != nullptr) {
    CHECK(tier->kind == TierKind::Point);
    CHECK(tier->intervals.size() == 5);
    // Sorted by time: 0, 4800/16000, 16000/16000 (x2), 32000/16000.
    CHECK(tier->intervals[0].start == 0.0);
    CHECK(tier->intervals[0].label == "first");
    CHECK(tier->intervals[1].start == 0.3);  // 4800 / 16000
    CHECK(tier->intervals[1].label.empty());
    CHECK(tier->intervals[2].start == 1.0);
    CHECK(tier->intervals[2].label == "second");
    CHECK(tier->intervals[3].start == 1.0);
    CHECK(tier->intervals[3].label == "dup frame ok");
    CHECK(tier->intervals[4].start == 2.0);
    CHECK(tier->intervals[4].label == " leading space text");
    // Point semantics + lossless frame info.
    for (const Interval& iv : tier->intervals) {
      CHECK(iv.start == iv.end);
      CHECK(iv.meta.count("frame") == 1);
    }
    CHECK(tier->intervals[0].meta.at("frame") == "0");
    CHECK(tier->intervals[4].meta.at("frame") == "32000");
  }
  CHECK(doc.audio().sample_rate == 16000);
  CHECK(doc.audio().duration_sec == 2.0);  // max frame / rate
  CHECK(doc.validate().ok());

  // Custom tier name.
  Document doc2;
  CHECK(load_v1_annotations(path, doc2, 16000, "clicks").ok());
  CHECK(doc2.find_tier("clicks") != nullptr);
  CHECK(doc2.find_tier("markers") == nullptr);

  std::remove(path.c_str());
}

void test_v1_rejects() {
  const std::string path = "test_annotation_json_v1bad.tmp";

  write_file(path, "no header here\n123\n");
  {
    Document d;
    CHECK(!load_v1_annotations(path, d, 16000).ok());
  }

  write_file(path, "# oa-gui-annotations v2\n123\n");
  {
    Document d;
    CHECK(!load_v1_annotations(path, d, 16000).ok());
  }

  write_file(path, "# oa-gui-annotations v1\nabc\n");
  {
    Document d;
    CHECK(!load_v1_annotations(path, d, 16000).ok());
  }

  write_file(path, "# oa-gui-annotations v1\n99999999999999999\n");
  {
    Document d;
    CHECK(!load_v1_annotations(path, d, 16000).ok());
  }

  // Bad sample rate / tier name.
  write_file(path, "# oa-gui-annotations v1\n0 x\n");
  {
    Document d;
    CHECK(!load_v1_annotations(path, d, 0).ok());
    CHECK(!load_v1_annotations(path, d, -1).ok());
    CHECK(!load_v1_annotations(path, d, 16000, "").ok());
  }

  // Empty file.
  write_file(path, "");
  {
    Document d;
    CHECK(!load_v1_annotations(path, d, 16000).ok());
  }

  std::remove(path.c_str());
}

void test_load_json_rejects_v1_with_hint() {
  const std::string path = "test_annotation_json_v1hint.tmp";
  write_file(path, "# oa-gui-annotations v1\n0 x\n");
  Document d;
  const oa::Status st = load_json(path, d);
  CHECK(!st.ok());
  CHECK(st.message().find("load_v1_annotations") != std::string::npos);
  std::remove(path.c_str());
}

void test_load_rejects_deep_nesting() {
  const std::string path = "test_annotation_json_deep.tmp";
  // parse_value/parse_object/parse_array are mutually recursive, so an
  // attacker-supplied deeply nested file used to overflow the native
  // stack (SIGSEGV). It must come back as an error Status instead.
  for (const int depth : {200000, 257}) {
    write_file(path, std::string(static_cast<std::size_t>(depth), '['));
    Document d;
    const oa::Status st = load_json(path, d);
    CHECK(!st.ok());
    CHECK(st.message().find("nesting depth") != std::string::npos);
    CHECK(d.tier_count() == 0);  // target document untouched
  }
  // Just under the cap does not trip the depth guard either: it walks
  // all 255 levels and fails with a plain parse error (unexpected end
  // of input — the file is only brackets), proving the guard sits
  // above legitimate nesting, not below it.
  write_file(path, std::string(255, '['));
  Document d;
  const oa::Status st = load_json(path, d);
  CHECK(!st.ok());
  CHECK(st.message().find("nesting depth") == std::string::npos);
  std::remove(path.c_str());
}

}  // namespace

/// Extension-dispatch entry points (io.hpp, review-2026-12.md P2): save
/// every format through save_doc_any, load them back, and pin the
/// unknown-extension rejections.
void test_doc_io_dispatch() {
  Document doc;
  doc.audio().path = "dispatch.wav";
  doc.audio().sample_rate = 16000;
  doc.audio().duration_sec = 3.2;
  Tier sp;
  sp.name = "speaker";
  sp.kind = TierKind::Span;
  sp.labels.labels = {"spk1"};
  doc.add_tier(std::move(sp));
  Interval sp_iv;
  sp_iv.start = 1.0;
  sp_iv.end = 2.0;
  sp_iv.label = "spk1";
  doc.add_interval("speaker", sp_iv);
  Tier words;
  words.name = "words";
  words.kind = TierKind::Transcription;
  doc.add_tier(std::move(words));
  Interval w_iv;
  w_iv.start = 0.5;
  w_iv.end = 0.8;
  w_iv.label = "hello";
  doc.add_interval("words", w_iv);

  const std::string base = "oa_test_dispatch";
  CHECK(save_doc_any(base + ".json", doc).ok());
  CHECK(save_doc_any(base + ".TextGrid", doc).ok());
  CHECK(save_doc_any(base + ".rttm", doc).ok());
  CHECK(save_doc_any(base + ".ctm", doc).ok());
  CHECK(save_doc_any(base, doc).ok());  // empty extension → JSON v2

  // Each dispatch target loads back with the tier count preserved
  // (rttm/ctm carry only their own tier — count 1 each).
  Document back;
  CHECK(load_doc_any(base, back, 16000).ok());
  CHECK(back.tier_count() == doc.tier_count());
  back = Document{};
  CHECK(load_doc_any(base + ".json", back, 16000).ok());
  CHECK(back.tier_count() == doc.tier_count());
  back = Document{};
  CHECK(load_doc_any(base + ".TextGrid", back, 0).ok());
  CHECK(back.tier_count() == doc.tier_count());
  back = Document{};
  CHECK(load_doc_any(base + ".rttm", back, 0).ok());
  CHECK(back.tier_count() == 1);
  back = Document{};
  CHECK(load_doc_any(base + ".ctm", back, 0).ok());
  CHECK(back.tier_count() == 1);

  // .txt dispatches to the v1 line format (needs a sample rate).
  write_file(base + ".txt", "# oa-gui-annotations v1\n16000 hello dispatch\n");
  back = Document{};
  CHECK(load_doc_any(base + ".txt", back, 16000).ok());
  const Tier* markers = back.find_tier("markers");
  CHECK(markers != nullptr && markers->intervals.size() == 1);
  if (markers != nullptr && markers->intervals.size() == 1) {
    CHECK(markers->intervals[0].start == 1.0);
    CHECK(markers->intervals[0].label == "hello dispatch");
  }

  // Unknown extensions are InvalidArg in both directions.
  CHECK(load_doc_any(base + ".weird", back, 16000).code() == StatusCode::InvalidArg);
  CHECK(save_doc_any(base + ".weird", doc).code() == StatusCode::InvalidArg);

  std::remove(base.c_str());
  std::remove((base + ".json").c_str());
  std::remove((base + ".TextGrid").c_str());
  std::remove((base + ".rttm").c_str());
  std::remove((base + ".ctm").c_str());
  std::remove((base + ".txt").c_str());
}

int main() {
  test_round_trip();
  test_round_trip_empty_and_edges();
  test_escaping_round_trip();
  test_load_rejects_bad_files();
  test_load_missing_file();
  test_v1_migration();
  test_v1_rejects();
  test_load_json_rejects_v1_with_hint();
  test_load_rejects_deep_nesting();
  test_doc_io_dispatch();

  if (g_failures != 0) {
    std::cerr << g_failures << " failure(s)" << std::endl;
    return 1;
  }
  std::printf("test_annotation_json OK\n");
  return 0;
}