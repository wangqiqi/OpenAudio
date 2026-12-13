// Unit tests for oa::annotation — the pure data model (Document / Tier /
// Interval / LabelSet): tier CRUD, sorted interval insertion, move,
// point-vs-span query semantics, validation, and multi-kind documents.
// Style mirrors the other tests: hand-rolled CHECK, no framework.

#include <oa/annotation/annotation.hpp>

#include <cmath>
#include <cstdio>
#include <iostream>
#include <limits>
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

// Test setup helper: adds a Span tier named "t" to a fresh Document.
#define ASSERT_TIER(doc)                                           \
  do {                                                             \
    if (!(doc).add_tier(mk_tier("t", TierKind::Span)).ok()) {      \
      std::cerr << "FAIL " << __FILE__ << ":" << __LINE__          \
                << " setup: add_tier failed" << std::endl;         \
      ++g_failures;                                                \
    }                                                              \
  } while (0)

namespace {

using oa::StatusCode;
using oa::annotation::AudioInfo;
using oa::annotation::Document;
using oa::annotation::Interval;
using oa::annotation::LabelSet;
using oa::annotation::Tier;
using oa::annotation::TierKind;
using oa::annotation::interval_contains;
using oa::annotation::interval_overlaps;
using oa::annotation::tier_kind_name;

Interval mk(double start, double end, std::string label) {
  Interval iv;
  iv.start = start;
  iv.end = end;
  iv.label = std::move(label);
  return iv;
}

Tier mk_tier(std::string name, TierKind kind) {
  Tier t;
  t.name = std::move(name);
  t.kind = kind;
  return t;
}

void test_tier_kind_names() {
  CHECK(std::string(tier_kind_name(TierKind::Span)) == "span");
  CHECK(std::string(tier_kind_name(TierKind::Speaker)) == "speaker");
  CHECK(std::string(tier_kind_name(TierKind::Transcription)) == "transcription");
  CHECK(std::string(tier_kind_name(TierKind::Point)) == "point");
}

void test_label_set() {
  LabelSet free_form;  // empty = anything goes
  CHECK(free_form.contains("anything"));
  CHECK(free_form.contains(""));

  LabelSet vocab;
  vocab.labels = {"speech", "noise"};
  CHECK(vocab.contains("speech"));
  CHECK(vocab.contains("noise"));
  CHECK(!vocab.contains("dog"));
  CHECK(!vocab.contains(""));
}

void test_interval_semantics() {
  const Interval iv = mk(1.0, 2.0, "x");
  CHECK(interval_contains(iv, 1.0));   // start inclusive
  CHECK(interval_contains(iv, 1.5));
  CHECK(!interval_contains(iv, 2.0));  // end exclusive
  CHECK(!interval_contains(iv, 0.9));

  const Interval point = mk(1.0, 1.0, "tick");
  CHECK(interval_contains(point, 1.0));
  CHECK(!interval_contains(point, 1.0001));
  CHECK(!interval_contains(point, 0.9));

  CHECK(interval_overlaps(iv, 1.5, 3.0));
  CHECK(interval_overlaps(iv, 0.0, 1.5));
  CHECK(!interval_overlaps(iv, 2.0, 3.0));  // touching is not overlap
  CHECK(!interval_overlaps(iv, 0.0, 1.0));

  CHECK(interval_overlaps(point, 1.0, 2.0));
  CHECK(!interval_overlaps(point, 0.0, 1.0));
  CHECK(!interval_overlaps(point, 2.0, 3.0));
}

void test_tier_crud() {
  Document doc;
  CHECK(doc.tier_count() == 0);

  CHECK(doc.add_tier(mk_tier("events", TierKind::Span)).ok());
  CHECK(doc.add_tier(mk_tier("spk", TierKind::Speaker)).ok());
  CHECK(doc.tier_count() == 2);

  // Empty name and duplicates are rejected.
  CHECK(doc.add_tier(mk_tier("", TierKind::Span)).code() ==
        StatusCode::InvalidArg);
  CHECK(doc.add_tier(mk_tier("spk", TierKind::Point)).code() ==
        StatusCode::InvalidArg);
  CHECK(doc.tier_count() == 2);

  CHECK(doc.find_tier("events") != nullptr);
  CHECK(doc.find_tier("events")->kind == TierKind::Span);
  CHECK(doc.find_tier("nope") == nullptr);
  const Document& cdoc = doc;  // exercise the const overload too
  CHECK(cdoc.find_tier("nope") == nullptr);
  CHECK(cdoc.find_tier("events") != nullptr);

  CHECK(doc.remove_tier("events"));
  CHECK(!doc.remove_tier("events"));
  CHECK(doc.tier_count() == 1);
  CHECK(doc.find_tier("events") == nullptr);
}

void test_add_interval_sorted() {
  Document doc;
  ASSERT_TIER(doc);
  // Out-of-order inserts must land sorted by (start, end).
  CHECK(doc.add_interval("t", mk(2.0, 3.0, "b")).ok());
  CHECK(doc.add_interval("t", mk(0.5, 1.0, "a")).ok());
  CHECK(doc.add_interval("t", mk(1.0, 1.5, "c")).ok());
  CHECK(doc.add_interval("t", mk(2.0, 2.5, "d")).ok());  // same start, earlier end

  const auto& ivs = doc.intervals("t");
  CHECK(ivs.size() == 4);
  CHECK(ivs[0].label == "a");
  CHECK(ivs[1].label == "c");
  CHECK(ivs[2].label == "d");
  CHECK(ivs[3].label == "b");
  CHECK(doc.validate().ok());
}

void test_add_interval_rejects() {
  Document doc;
  ASSERT_TIER(doc);
  CHECK(doc.add_interval("nope", mk(0, 1, "x")).code() ==
        StatusCode::InvalidArg);
  CHECK(doc.add_interval("t", mk(1.0, 0.5, "backwards")).code() ==
        StatusCode::InvalidArg);
  CHECK(doc.add_interval("t", mk(-1.0, 0.5, "negative")).code() ==
        StatusCode::InvalidArg);

  // Non-finite times would serialize as "inf"/"nan" tokens into
  // Praat/NIST files downstream — rejected at the insert chokepoint.
  CHECK(doc.add_interval("t", mk(std::numeric_limits<double>::infinity(), 2.0,
                                 "inf-start"))
            .code() == StatusCode::InvalidArg);
  CHECK(doc.add_interval(
            "t", mk(0.0, std::numeric_limits<double>::quiet_NaN(), "nan-end"))
            .code() == StatusCode::InvalidArg);
  CHECK(doc.intervals("t").empty());

  // Zero-length (point) intervals are legal.
  CHECK(doc.add_interval("t", mk(1.0, 1.0, "tick")).ok());
  CHECK(doc.intervals("t").size() == 1);
}

void test_remove_and_move() {
  Document doc;
  ASSERT_TIER(doc);
  CHECK(doc.add_interval("t", mk(0.0, 1.0, "a")).ok());
  CHECK(doc.add_interval("t", mk(2.0, 3.0, "b")).ok());

  CHECK(!doc.remove_interval("nope", 0));
  CHECK(!doc.remove_interval("t", 5));
  CHECK(doc.remove_interval("t", 0));
  CHECK(doc.intervals("t").size() == 1);
  CHECK(doc.intervals("t")[0].label == "b");

  // Move preserves length and re-sorts.
  CHECK(doc.add_interval("t", mk(0.5, 1.0, "c")).ok());
  CHECK(doc.move_interval("t", 1, 0.1).ok());  // "b" [2,3) -> [0.1,1.1)
  const auto& ivs = doc.intervals("t");
  CHECK(ivs.size() == 2);
  CHECK(ivs[0].label == "b");
  CHECK(ivs[0].start == 0.1);
  CHECK(ivs[0].end == 1.1);  // length 1.0 preserved
  CHECK(ivs[1].label == "c");
  CHECK(doc.validate().ok());

  CHECK(doc.move_interval("nope", 0, 0).code() == StatusCode::InvalidArg);
  CHECK(doc.move_interval("t", 9, 0).code() == StatusCode::InvalidArg);
  CHECK(doc.move_interval("t", 0, -1.0).code() == StatusCode::InvalidArg);
  CHECK(doc.move_interval("t", 0, std::numeric_limits<double>::infinity())
            .code() == StatusCode::InvalidArg);
  CHECK(doc.move_interval("t", 0, std::numeric_limits<double>::quiet_NaN())
            .code() == StatusCode::InvalidArg);

  // All-finite inputs can still overflow the preserved length: a move must
  // be rejected before the erase, leaving the document untouched.
  CHECK(doc.add_interval("t", mk(5.0, 1.7e308, "huge")).ok());
  CHECK(doc.move_interval("t", 2, 0.5e308).code() == StatusCode::InvalidArg);
  CHECK(doc.intervals("t").size() == 3);
  CHECK(doc.intervals("t")[2].start == 5.0 && doc.intervals("t")[2].end == 1.7e308);
  CHECK(doc.validate().ok());
}

void test_queries() {
  Document doc;
  ASSERT_TIER(doc);
  CHECK(doc.add_interval("t", mk(1.0, 2.0, "speech")).ok());
  CHECK(doc.add_interval("t", mk(2.0, 3.0, "music")).ok());
  CHECK(doc.add_interval("t", mk(4.0, 4.0, "tick")).ok());

  auto at = doc.intervals_at("t", 1.5);
  CHECK(at.size() == 1 && at[0] == 0);
  at = doc.intervals_at("t", 2.0);  // end-exclusive: music only
  CHECK(at.size() == 1 && at[0] == 1);
  at = doc.intervals_at("t", 1.0);
  CHECK(at.size() == 1 && at[0] == 0);
  at = doc.intervals_at("t", 4.0);  // point matches
  CHECK(at.size() == 1 && at[0] == 2);
  at = doc.intervals_at("t", 9.9);
  CHECK(at.empty());
  CHECK(doc.intervals_at("nope", 0.5).empty());

  auto ov = doc.spans_overlap("t", 1.5, 2.5);
  CHECK(ov.size() == 2);  // speech + music
  ov = doc.spans_overlap("t", 0.0, 1.0);  // touching, no overlap
  CHECK(ov.empty());
  ov = doc.spans_overlap("t", 3.9, 4.1);
  CHECK(ov.size() == 1 && ov[0] == 2);  // point inside range
  CHECK(doc.spans_overlap("nope", 0, 10).empty());

  // Missing tier: empty, never a crash.
  CHECK(doc.intervals("nope").empty());
}

void test_validate_catches_corruption() {
  // Healthy document validates.
  Document doc;
  ASSERT_TIER(doc);
  CHECK(doc.add_interval("t", mk(0.0, 1.0, "a")).ok());
  CHECK(doc.validate().ok());

  // Unsorted intervals (hand-corrupted past the API).
  Document bad1;
  ASSERT_TIER(bad1);
  bad1.find_tier("t")->intervals.push_back(mk(2.0, 3.0, "b"));
  bad1.find_tier("t")->intervals.push_back(mk(1.0, 2.0, "a"));
  CHECK(bad1.validate().code() == StatusCode::InvalidArg);

  // Negative time.
  Document bad2;
  ASSERT_TIER(bad2);
  bad2.find_tier("t")->intervals.push_back(mk(-0.5, 1.0, "a"));
  CHECK(bad2.validate().code() == StatusCode::InvalidArg);

  // end < start.
  Document bad3;
  ASSERT_TIER(bad3);
  bad3.find_tier("t")->intervals.push_back(mk(1.0, 0.5, "a"));
  CHECK(bad3.validate().code() == StatusCode::InvalidArg);

  // Duplicate tier names (hand-corrupted past add_tier's guard).
  Document bad4;
  CHECK(bad4.add_tier(mk_tier("dup", TierKind::Span)).ok());
  auto& tiers = const_cast<std::vector<Tier>&>(bad4.tiers());
  tiers.push_back(mk_tier("dup", TierKind::Point));
  CHECK(bad4.validate().code() == StatusCode::InvalidArg);

  // Negative duration.
  Document bad5;
  bad5.audio().duration_sec = -1.0;
  CHECK(bad5.validate().code() == StatusCode::InvalidArg);
}

void test_multi_tier_document() {
  Document doc;
  doc.audio().path = "samples/testdata/speech/sample-speech-short.wav";
  doc.audio().sample_rate = 16000;
  doc.audio().duration_sec = 3.2;

  CHECK(doc.add_tier(mk_tier("events", TierKind::Span)).ok());
  doc.find_tier("events")->labels.labels = {"speech", "noise"};
  CHECK(doc.add_tier(mk_tier("speaker", TierKind::Speaker)).ok());
  CHECK(doc.add_tier(mk_tier("words", TierKind::Transcription)).ok());
  CHECK(doc.add_tier(mk_tier("beep", TierKind::Point)).ok());

  CHECK(doc.add_interval("events", mk(0.2, 1.8, "speech")).ok());
  Interval turn = mk(0.2, 1.8, "spk1");
  turn.meta["speaker"] = "spk1";
  CHECK(doc.add_interval("speaker", turn).ok());
  CHECK(doc.add_interval("words", mk(0.3, 0.6, "hello")).ok());
  CHECK(doc.add_interval("beep", mk(2.5, 2.5, "beep")).ok());

  CHECK(doc.validate().ok());
  CHECK(doc.tier_count() == 4);
  CHECK(doc.find_tier("events")->labels.contains("speech"));
  CHECK(!doc.find_tier("events")->labels.contains("dog"));
  CHECK(doc.find_tier("speaker")->labels.contains("anything"));  // free-form
  CHECK(doc.intervals("speaker")[0].meta.at("speaker") == "spk1");

  // Tiers are independent: removing one leaves the others intact.
  CHECK(doc.remove_tier("beep"));
  CHECK(doc.tier_count() == 3);
  CHECK(doc.intervals("events").size() == 1);
}

}  // namespace

int main() {
  test_tier_kind_names();
  test_label_set();
  test_interval_semantics();
  test_tier_crud();
  test_add_interval_sorted();
  test_add_interval_rejects();
  test_remove_and_move();
  test_queries();
  test_validate_catches_corruption();
  test_multi_tier_document();

  if (g_failures != 0) {
    std::cerr << g_failures << " failure(s)" << std::endl;
    return 1;
  }
  std::printf("test_annotation OK\n");
  return 0;
}