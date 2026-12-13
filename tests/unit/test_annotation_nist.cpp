// Unit tests for oa::annotation NIST format I/O — RTTM (speaker turns)
// and CTM (word timestamps): round-trips, hand-written fixtures
// (comments, CRLF, short/long records, extra fields), flattening,
// sorting, malformed rejection + atomicity. Style mirrors the other
// tests: hand-rolled CHECK, no framework.

#include <oa/annotation/annotation.hpp>

#include <cmath>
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

using oa::annotation::Document;
using oa::annotation::Interval;
using oa::annotation::Tier;
using oa::annotation::TierKind;
using oa::annotation::load_ctm;
using oa::annotation::load_rttm;
using oa::annotation::save_ctm;
using oa::annotation::save_rttm;

bool near(double a, double b) { return std::fabs(a - b) < 1e-9; }

void write_file(const std::string& path, const std::string& content) {
  std::ofstream f(path, std::ios::binary);
  f << content;
}

std::string read_file(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(f)),
                     std::istreambuf_iterator<char>());
}

// ---------------------------------------------------------------------------
// RTTM
// ---------------------------------------------------------------------------

void test_rttm_round_trip() {
  const std::string path = "test_annotation_nist_rttm.tmp";
  Document doc;
  doc.audio().path = "dir/call.wav";
  doc.audio().sample_rate = 16000;  // lost on RTTM export

  Tier speaker;
  speaker.name = "speaker";
  speaker.kind = TierKind::Speaker;
  doc.add_tier(speaker);

  Interval a;
  a.start = 0.2;
  a.end = 1.8;
  a.label = "spk1";
  a.meta["side"] = "O";
  doc.add_interval("speaker", a);

  Interval b;
  b.start = 2.0;
  b.end = 3.0;
  b.label = "spk2";
  doc.add_interval("speaker", b);

  CHECK(save_rttm(path, doc).ok());

  Document loaded;
  CHECK(load_rttm(path, loaded).ok());
  CHECK(loaded.tier_count() == 1);
  const Tier* t = loaded.find_tier("speaker");
  CHECK(t != nullptr);
  if (t != nullptr) {
    CHECK(t->kind == TierKind::Speaker);
    CHECK(t->intervals.size() == 2);
    CHECK(t->intervals[0].label == "spk1");
    CHECK(near(t->intervals[0].start, 0.2));
    CHECK(near(t->intervals[0].end, 1.8));
    CHECK(t->intervals[0].meta.count("side") == 1);
    CHECK(t->intervals[0].meta.at("side") == "O");
    CHECK(t->intervals[1].label == "spk2");
    CHECK(near(t->intervals[1].start, 2.0));
    CHECK(near(t->intervals[1].end, 3.0));
    CHECK(t->intervals[1].meta.count("side") == 0);  // was NA
  }
  CHECK(loaded.audio().path == "call.wav");  // basename of the source path
  CHECK(loaded.audio().sample_rate == 0);    // not represented
  CHECK(near(loaded.audio().duration_sec, 3.0));
  CHECK(loaded.validate().ok());

  std::remove(path.c_str());
}

void test_rttm_handwritten() {
  const std::string path = "test_annotation_nist_rttm_hw.tmp";
  const std::string rttm =
      "# diarization output\r\n"
      "\r\n"
      "SPEAKER call1 1 spk_A 0.00 5.23 NA NA NA O\r\n"
      "SPEAKER call1 1 spk_B 5.23 2.10 NA NA NA NA\r\n"
      "CONTACT call1 1 other-record 0 0 NA NA NA NA\r\n"  // skipped
      "SPEAKER call1 2 spk_C 7.33 0.50 NA NA NA I\r\n";
  write_file(path, rttm);

  Document doc;
  CHECK(load_rttm(path, doc).ok());
  CHECK(doc.tier_count() == 1);
  CHECK(doc.audio().path == "call1");
  CHECK(near(doc.audio().duration_sec, 7.83));
  const Tier* t = doc.find_tier("speaker");
  CHECK(t != nullptr);
  if (t != nullptr) {
    CHECK(t->intervals.size() == 3);  // CONTACT skipped
    CHECK(t->intervals[0].label == "spk_A");
    CHECK(near(t->intervals[0].start, 0.0));
    CHECK(near(t->intervals[0].end, 5.23));
    CHECK(t->intervals[0].meta.at("channel") == "1");
    CHECK(t->intervals[0].meta.at("side") == "O");
    CHECK(t->intervals[1].label == "spk_B");
    CHECK(t->intervals[1].meta.count("side") == 0);
    CHECK(t->intervals[2].label == "spk_C");
    CHECK(t->intervals[2].meta.at("channel") == "2");
    CHECK(t->intervals[2].meta.at("side") == "I");
  }
  CHECK(doc.validate().ok());

  // Custom tier name.
  Document doc2;
  CHECK(load_rttm(path, doc2, "turns").ok());
  CHECK(doc2.find_tier("turns") != nullptr);
  CHECK(doc2.find_tier("speaker") == nullptr);

  std::remove(path.c_str());
}

void test_rttm_minimal_and_sorting() {
  const std::string path = "test_annotation_nist_rttm_min.tmp";
  // 6-field records, out of order → must come out sorted.
  write_file(path,
             "SPEAKER c 1 b 2.0 1.0 NA NA NA NA\n"
             "SPEAKER c 1 a 0.0 2.0 NA NA NA NA\n");
  Document doc;
  CHECK(load_rttm(path, doc).ok());
  const Tier* t = doc.find_tier("speaker");
  CHECK(t != nullptr);
  if (t != nullptr) {
    CHECK(t->intervals.size() == 2);
    CHECK(t->intervals[0].label == "a");
    CHECK(t->intervals[1].label == "b");
  }
  std::remove(path.c_str());
}

void test_rttm_flattening_and_custom_tier() {
  const std::string path = "test_annotation_nist_rttm_flat.tmp";
  Document doc;
  doc.audio().path = "x.wav";
  Tier speaker;
  speaker.name = "turns";
  speaker.kind = TierKind::Speaker;
  doc.add_tier(speaker);
  Interval iv;
  iv.start = 0.0;
  iv.end = 1.0;
  iv.label = "spk one";  // whitespace → '_'
  doc.add_interval("turns", iv);

  CHECK(save_rttm(path, doc, "turns").ok());
  const std::string text = read_file(path);
  CHECK(text.find("spk_one") != std::string::npos);
  CHECK(text.find("spk one") == std::string::npos);

  Document loaded;
  CHECK(load_rttm(path, loaded, "turns").ok());
  CHECK(loaded.find_tier("turns")->intervals[0].label == "spk_one");

  // Unknown tier on save.
  CHECK(!save_rttm(path, doc, "nope").ok());

  std::remove(path.c_str());
}

void test_rttm_rejects() {
  const std::string path = "test_annotation_nist_rttm_bad.tmp";

  const std::vector<std::string> bad = {
      "SPEAKER call1 1 spk 0.0\n",                                // 5 fields
      "SPEAKER call1 1 spk abc 1.0 NA NA NA NA\n",                // bad start
      "SPEAKER call1 1 spk -1.0 1.0 NA NA NA NA\n",               // negative
      "SPEAKER call1 1 spk 0.0 xyz NA NA NA NA\n",                // bad duration
      "SPEAKER call1 1 spk inf 1.0 NA NA NA NA\n",                // inf start
      "SPEAKER call1 1 spk 0.0 inf NA NA NA NA\n",                // inf duration
      "SPEAKER call1 1 spk nan 1.0 NA NA NA NA\n",                // nan start
  };
  for (const std::string& content : bad) {
    write_file(path, content);
    Document doc;
    CHECK(!load_rttm(path, doc).ok());
    CHECK(doc.tier_count() == 0);  // atomicity
  }

  // Atomicity with pre-existing content.
  Document seeded;
  Tier t;
  t.name = "speaker";
  t.kind = TierKind::Speaker;
  seeded.add_tier(t);
  Interval iv;
  iv.start = 0;
  iv.end = 1;
  iv.label = "x";
  seeded.add_interval("speaker", iv);
  write_file(path, "SPEAKER c 1 s bad\n");
  CHECK(!load_rttm(path, seeded).ok());
  CHECK(seeded.intervals("speaker").size() == 1);

  // Missing file / empty tier name.
  Document d;
  CHECK(!load_rttm("/nonexistent-dir/x.rttm", d).ok());
  write_file(path, "SPEAKER c 1 s 0.0 1.0 NA NA NA NA\n");
  CHECK(!load_rttm(path, d, "").ok());

  // Empty file → empty tier, no crash.
  write_file(path, "");
  Document empty;
  CHECK(load_rttm(path, empty).ok());
  CHECK(empty.tier_count() == 1);
  CHECK(empty.intervals("speaker").empty());

  std::remove(path.c_str());
}

// ---------------------------------------------------------------------------
// CTM
// ---------------------------------------------------------------------------

void test_ctm_round_trip() {
  const std::string path = "test_annotation_nist_ctm.tmp";
  Document doc;
  doc.audio().path = "a.wav";

  Tier words;
  words.name = "words";
  words.kind = TierKind::Transcription;
  doc.add_tier(words);

  Interval hello;
  hello.start = 0.3;
  hello.end = 0.6;
  hello.label = "hello";
  hello.meta["confidence"] = "0.95";
  doc.add_interval("words", hello);

  Interval world;
  world.start = 0.6;
  world.end = 1.0;
  world.label = "world";
  doc.add_interval("words", world);

  CHECK(save_ctm(path, doc).ok());

  Document loaded;
  CHECK(load_ctm(path, loaded).ok());
  const Tier* t = loaded.find_tier("words");
  CHECK(t != nullptr);
  if (t != nullptr) {
    CHECK(t->kind == TierKind::Transcription);
    CHECK(t->intervals.size() == 2);
    CHECK(t->intervals[0].label == "hello");
    CHECK(near(t->intervals[0].start, 0.3));
    CHECK(near(t->intervals[0].end, 0.6));
    CHECK(t->intervals[0].meta.at("confidence") == "0.95");
    CHECK(t->intervals[1].label == "world");
    CHECK(t->intervals[1].meta.count("confidence") == 0);  // was NA
  }
  CHECK(loaded.audio().path == "a.wav");
  CHECK(near(loaded.audio().duration_sec, 1.0));
  CHECK(loaded.validate().ok());

  std::remove(path.c_str());
}

void test_ctm_handwritten() {
  const std::string path = "test_annotation_nist_ctm_hw.tmp";
  const std::string ctm =
      "# ASR output\r\n"
      "call1 1 0.00 0.50 0.95 hello\r\n"
      "call1 1 0.50 0.40 NA world\r\n"
      "call1 1 0.90 0.10 0.80 again trailing junk ignored\r\n";
  write_file(path, ctm);

  Document doc;
  CHECK(load_ctm(path, doc).ok());
  CHECK(doc.audio().path == "call1");
  CHECK(near(doc.audio().duration_sec, 1.0));
  const Tier* t = doc.find_tier("words");
  CHECK(t != nullptr);
  if (t != nullptr) {
    CHECK(t->intervals.size() == 3);
    CHECK(t->intervals[0].label == "hello");
    CHECK(t->intervals[0].meta.at("confidence") == "0.95");
    CHECK(t->intervals[1].label == "world");
    CHECK(t->intervals[1].meta.count("confidence") == 0);
    CHECK(t->intervals[2].label == "again");  // extras ignored
    CHECK(t->intervals[2].meta.at("confidence") == "0.80");
  }
  CHECK(doc.validate().ok());

  // Custom tier name.
  Document doc2;
  CHECK(load_ctm(path, doc2, "chars").ok());
  CHECK(doc2.find_tier("chars") != nullptr);

  std::remove(path.c_str());
}

void test_ctm_flattening_and_rejects() {
  const std::string path = "test_annotation_nist_ctm_flat.tmp";

  // Label whitespace flattens to '_'.
  Document doc;
  doc.audio().path = "";  // → fileid "audio"
  Tier words;
  words.name = "words";
  words.kind = TierKind::Transcription;
  doc.add_tier(words);
  Interval iv;
  iv.start = 0.0;
  iv.end = 0.5;
  iv.label = "two words";
  doc.add_interval("words", iv);
  CHECK(save_ctm(path, doc).ok());
  const std::string text = read_file(path);
  CHECK(text.find("audio 1 0 0.5 NA two_words") != std::string::npos);

  // Malformed records.
  const std::vector<std::string> bad = {
      "a 1 0.0 0.5 0.9\n",                // 5 fields
      "a 1 abc 0.5 0.9 hello\n",          // bad start
      "a 1 0.0 -0.5 0.9 hello\n",         // negative duration
      "a 1 0.0 0.5 0.9\n",                // missing token field
  };
  for (const std::string& content : bad) {
    write_file(path, content);
    Document d;
    CHECK(!load_ctm(path, d).ok());
    CHECK(d.tier_count() == 0);  // atomicity
  }

  // Unknown tier on save; missing file; empty tier name.
  CHECK(!save_ctm(path, doc, "nope").ok());
  Document d;
  CHECK(!load_ctm("/nonexistent-dir/x.ctm", d).ok());
  write_file(path, "a 1 0.0 0.5 NA hello\n");
  CHECK(!load_ctm(path, d, "").ok());

  std::remove(path.c_str());
}

}  // namespace

int main() {
  test_rttm_round_trip();
  test_rttm_handwritten();
  test_rttm_minimal_and_sorting();
  test_rttm_flattening_and_custom_tier();
  test_rttm_rejects();
  test_ctm_round_trip();
  test_ctm_handwritten();
  test_ctm_flattening_and_rejects();

  if (g_failures != 0) {
    std::cerr << g_failures << " failure(s)" << std::endl;
    return 1;
  }
  std::printf("test_annotation_nist OK\n");
  return 0;
}