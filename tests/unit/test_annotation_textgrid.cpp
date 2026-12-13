// Unit tests for oa::annotation TextGrid I/O: round-trips (long form),
// hand-written Praat-style long/short fixtures, TextTier points, string
// escaping, duration fallback, malformed rejection + atomicity. Style
// mirrors the other tests: hand-rolled CHECK, no framework.

#include <oa/annotation/annotation.hpp>

#include <cstdio>
#include <fstream>
#include <iostream>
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
using oa::annotation::load_textgrid;
using oa::annotation::save_textgrid;

void write_file(const std::string& path, const std::string& content) {
  std::ofstream f(path, std::ios::binary);
  f << content;
}

Document rich_doc() {
  Document doc;
  doc.audio().path = "a.wav";
  doc.audio().sample_rate = 16000;
  doc.audio().duration_sec = 3.2;

  Tier events;
  events.name = "events";
  events.kind = TierKind::Span;
  events.labels.labels = {"speech", "noise"};  // lossy on TextGrid export
  doc.add_tier(events);

  Interval speech;
  speech.start = 0.2;
  speech.end = 1.8;
  speech.label = "speech";
  speech.meta["src"] = "vad";  // lossy on TextGrid export
  doc.add_interval("events", speech);

  Interval noise;
  noise.start = 2.0;
  noise.end = 3.0;
  noise.label = "noise";
  doc.add_interval("events", noise);

  Tier beep;
  beep.name = "beep";
  beep.kind = TierKind::Point;
  doc.add_tier(beep);

  Interval tick;
  tick.start = 2.5;
  tick.end = 2.5;
  tick.label = "beep";
  doc.add_interval("beep", tick);

  return doc;
}

/// TextGrid-comparable equality: name + mapped kind + intervals.
/// (LabelSet / meta / kind refinement are dropped by design.)
void check_tg_same(const Document& a, const Document& b) {
  CHECK(a.tier_count() == b.tier_count());
  for (std::size_t i = 0; i < a.tier_count() && i < b.tier_count(); ++i) {
    const Tier& ta = a.tiers()[i];
    const Tier& tb = b.tiers()[i];
    CHECK(ta.name == tb.name);
    const bool a_point = (ta.kind == TierKind::Point);
    const bool b_point = (tb.kind == TierKind::Point);
    CHECK(a_point == b_point);
    CHECK(ta.intervals.size() == tb.intervals.size());
    for (std::size_t j = 0; j < ta.intervals.size() &&
                        j < tb.intervals.size();
         ++j) {
      CHECK(ta.intervals[j].start == tb.intervals[j].start);
      CHECK(ta.intervals[j].end == tb.intervals[j].end);
      CHECK(ta.intervals[j].label == tb.intervals[j].label);
    }
  }
}

void test_round_trip() {
  const std::string path = "test_annotation_tg_rt.tmp";
  const Document src = rich_doc();
  CHECK(save_textgrid(path, src).ok());

  Document loaded;
  CHECK(load_textgrid(path, loaded).ok());
  check_tg_same(src, loaded);
  CHECK(loaded.audio().duration_sec == 3.2);  // from top-level xmax
  // Lossy by design: LabelSet and meta do not survive.
  CHECK(loaded.find_tier("events")->labels.labels.empty());
  CHECK(loaded.intervals("events")[0].meta.empty());

  std::remove(path.c_str());
}

void test_round_trip_empty() {
  const std::string path = "test_annotation_tg_empty.tmp";
  Document empty;
  CHECK(save_textgrid(path, empty).ok());
  Document loaded;
  CHECK(load_textgrid(path, loaded).ok());
  CHECK(loaded.tier_count() == 0);
  std::remove(path.c_str());
}

void test_duration_fallback() {
  // duration_sec = 0 but intervals reach 5.0 → xmax must be 5.0.
  const std::string path = "test_annotation_tg_dur.tmp";
  Document doc;
  Tier t;
  t.name = "t";
  t.kind = TierKind::Span;
  doc.add_tier(t);
  Interval iv;
  iv.start = 1.0;
  iv.end = 5.0;
  iv.label = "x";
  doc.add_interval("t", iv);
  CHECK(save_textgrid(path, doc).ok());

  Document loaded;
  CHECK(load_textgrid(path, loaded).ok());
  CHECK(loaded.audio().duration_sec == 5.0);
  std::remove(path.c_str());
}

void test_escaping_round_trip() {
  const std::string path = "test_annotation_tg_esc.tmp";
  Document doc;
  Tier t;
  t.name = "q\"uote\\name";
  t.kind = TierKind::Span;
  doc.add_tier(t);
  Interval iv;
  iv.start = 0.0;
  iv.end = 1.0;
  iv.label = "say \"hi\"\nnext\tline";
  doc.add_interval(t.name, iv);
  CHECK(save_textgrid(path, doc).ok());

  Document loaded;
  CHECK(load_textgrid(path, loaded).ok());
  check_tg_same(doc, loaded);
  CHECK(loaded.find_tier(t.name) != nullptr);

  std::remove(path.c_str());
}

void test_handwritten_long_form() {
  // Praat-style long form, trailing spaces and all.
  const std::string path = "test_annotation_tg_long.tmp";
  const std::string tg =
      "File type = \"ooTextFile\"\n"
      "Object class = \"TextGrid\"\n"
      "\n"
      "xmin = 0 \n"
      "xmax = 3.2 \n"
      "tiers? <exists> \n"
      "size = 2 \n"
      "item []:\n"
      "    item [1]:\n"
      "        class = \"IntervalTier\" \n"
      "        name = \"events\" \n"
      "        xmin = 0 \n"
      "        xmax = 3.2 \n"
      "        intervals: size = 2 \n"
      "        intervals [1]:\n"
      "            xmin = 0.2 \n"
      "            xmax = 1.8 \n"
      "            text = \"speech\" \n"
      "        intervals [2]:\n"
      "            xmin = 2 \n"
      "            xmax = 3 \n"
      "            text = \"noise\" \n"
      "    item [2]:\n"
      "        class = \"TextTier\" \n"
      "        name = \"beep\" \n"
      "        xmin = 0 \n"
      "        xmax = 3.2 \n"
      "        points: size = 1 \n"
      "        points [1]:\n"
      "            number = 2.5 \n"
      "            mark = \"beep\" \n";
  write_file(path, tg);

  Document doc;
  CHECK(load_textgrid(path, doc).ok());
  CHECK(doc.tier_count() == 2);
  CHECK(doc.audio().duration_sec == 3.2);
  CHECK(doc.validate().ok());

  const Tier* events = doc.find_tier("events");
  CHECK(events != nullptr);
  if (events != nullptr) {
    CHECK(events->kind == TierKind::Span);
    CHECK(events->intervals.size() == 2);
    CHECK(events->intervals[0].start == 0.2);
    CHECK(events->intervals[0].end == 1.8);
    CHECK(events->intervals[0].label == "speech");
    CHECK(events->intervals[1].label == "noise");
  }
  const Tier* beep = doc.find_tier("beep");
  CHECK(beep != nullptr);
  if (beep != nullptr) {
    CHECK(beep->kind == TierKind::Point);
    CHECK(beep->intervals.size() == 1);
    CHECK(beep->intervals[0].start == 2.5);
    CHECK(beep->intervals[0].end == 2.5);
    CHECK(beep->intervals[0].label == "beep");
  }

  std::remove(path.c_str());
}

void test_handwritten_short_form() {
  const std::string path = "test_annotation_tg_short.tmp";
  const std::string tg =
      "File type = \"ooTextFile\"\n"
      "Object class = \"TextGrid\"\n"
      "xmin = 0\n"
      "xmax = 2\n"
      "tiers? <exists>\n"
      "size = 2\n"
      "item []:\n"
      "    item [1]:\n"
      "        class = \"IntervalTier\"\n"
      "        name = \"events\"\n"
      "        xmin = 0\n"
      "        xmax = 2\n"
      "        intervals: 0 0.5 \"a\" 0.5 1 \"b\" 1 2 \"c\"\n"
      "    item [2]:\n"
      "        class = \"TextTier\"\n"
      "        name = \"ticks\"\n"
      "        xmin = 0\n"
      "        xmax = 2\n"
      "        points: 0.5 \"t1\" 1.5 \"t2\"\n";
  write_file(path, tg);

  Document doc;
  CHECK(load_textgrid(path, doc).ok());
  CHECK(doc.tier_count() == 2);
  const Tier* events = doc.find_tier("events");
  CHECK(events != nullptr);
  if (events != nullptr) {
    CHECK(events->intervals.size() == 3);
    CHECK(events->intervals[0].label == "a");
    CHECK(events->intervals[1].label == "b");
    CHECK(events->intervals[2].label == "c");
    CHECK(events->intervals[1].start == 0.5);
    CHECK(events->intervals[1].end == 1.0);
  }
  const Tier* ticks = doc.find_tier("ticks");
  CHECK(ticks != nullptr);
  if (ticks != nullptr) {
    CHECK(ticks->kind == TierKind::Point);
    CHECK(ticks->intervals.size() == 2);
    CHECK(ticks->intervals[0].start == 0.5);
    CHECK(ticks->intervals[1].label == "t2");
  }

  std::remove(path.c_str());
}

void test_load_rejects() {
  const std::string path = "test_annotation_tg_bad.tmp";

  const std::vector<std::string> bad = {
      // Wrong File type.
      "File type = \"ooByteArray\"\nObject class = \"TextGrid\"\n"
      "xmin = 0\nxmax = 1\ntiers? <exists>\nsize = 0\nitem []:\n",
      // Wrong Object class.
      "File type = \"ooTextFile\"\nObject class = \"PitchTier\"\n"
      "xmin = 0\nxmax = 1\ntiers? <exists>\nsize = 0\nitem []:\n",
      // Unsupported item class.
      "File type = \"ooTextFile\"\nObject class = \"TextGrid\"\n"
      "xmin = 0\nxmax = 1\ntiers? <exists>\nsize = 1\nitem []:\n"
      "    item [1]:\n        class = \"MorseTier\"\n        name = \"x\"\n"
      "        xmin = 0\n        xmax = 1\n        intervals: size = 0\n",
      // Missing name.
      "File type = \"ooTextFile\"\nObject class = \"TextGrid\"\n"
      "xmin = 0\nxmax = 1\ntiers? <exists>\nsize = 1\nitem []:\n"
      "    item [1]:\n        class = \"IntervalTier\"\n"
      "        xmin = 0\n        xmax = 1\n        intervals: size = 0\n",
      // size says 2 but only one item present.
      "File type = \"ooTextFile\"\nObject class = \"TextGrid\"\n"
      "xmin = 0\nxmax = 1\ntiers? <exists>\nsize = 2\nitem []:\n"
      "    item [1]:\n        class = \"IntervalTier\"\n        name = \"t\"\n"
      "        xmin = 0\n        xmax = 1\n        intervals: size = 0\n",
      // Unterminated string.
      "File type = \"ooTextFile\"\nObject class = \"TextGrid\"\n"
      "xmin = 0\nxmax = 1\ntiers? <exists>\nsize = 1\nitem []:\n"
      "    item [1]:\n        class = \"IntervalTier\n",
      // Interval end < start (rejected by the model layer).
      "File type = \"ooTextFile\"\nObject class = \"TextGrid\"\n"
      "xmin = 0\nxmax = 1\ntiers? <exists>\nsize = 1\nitem []:\n"
      "    item [1]:\n        class = \"IntervalTier\"\n        name = \"t\"\n"
      "        xmin = 0\n        xmax = 1\n        intervals: size = 1\n"
      "        intervals [1]:\n            xmin = 2\n            xmax = 1\n"
      "            text = \"x\"\n",
      // Non-finite times (strtod accepts them; they would leak into the
      // output as corrupt times).
      "File type = \"ooTextFile\"\nObject class = \"TextGrid\"\n"
      "xmin = 0\nxmax = 1\ntiers? <exists>\nsize = 1\nitem []:\n"
      "    item [1]:\n        class = \"IntervalTier\"\n        name = \"t\"\n"
      "        xmin = 0\n        xmax = 1\n        intervals: size = 1\n"
      "        intervals [1]:\n            xmin = 0\n            xmax = +inf\n"
      "            text = \"x\"\n",
      "File type = \"ooTextFile\"\nObject class = \"TextGrid\"\n"
      "xmin = 0\nxmax = 1\ntiers? <exists>\nsize = 1\nitem []:\n"
      "    item [1]:\n        class = \"IntervalTier\"\n        name = \"t\"\n"
      "        xmin = 0\n        xmax = 1\n        intervals: size = 1\n"
      "        intervals [1]:\n            xmin = 0\n            xmax = +nan\n"
      "            text = \"x\"\n",
      // Duplicate tier names.
      "File type = \"ooTextFile\"\nObject class = \"TextGrid\"\n"
      "xmin = 0\nxmax = 1\ntiers? <exists>\nsize = 2\nitem []:\n"
      "    item [1]:\n        class = \"IntervalTier\"\n        name = \"t\"\n"
      "        xmin = 0\n        xmax = 1\n        intervals: size = 0\n"
      "    item [2]:\n        class = \"IntervalTier\"\n        name = \"t\"\n"
      "        xmin = 0\n        xmax = 1\n        intervals: size = 0\n",
      // Truncated header.
      "File type = \"ooTextFile\"\n",
  };

  for (const std::string& content : bad) {
    write_file(path, content);
    Document doc;
    CHECK(!load_textgrid(path, doc).ok());
    CHECK(doc.tier_count() == 0);  // atomicity
  }

  // Atomicity with pre-existing content.
  Document seeded = rich_doc();
  write_file(path, "garbage");
  CHECK(!load_textgrid(path, seeded).ok());
  CHECK(seeded.tier_count() == 2);

  std::remove(path.c_str());
}

void test_missing_file() {
  Document doc;
  CHECK(!load_textgrid("/nonexistent-dir/nope.TextGrid", doc).ok());
  CHECK(!save_textgrid("/nonexistent-dir/nope.TextGrid", doc).ok());
}

}  // namespace

int main() {
  test_round_trip();
  test_round_trip_empty();
  test_duration_fallback();
  test_escaping_round_trip();
  test_handwritten_long_form();
  test_handwritten_short_form();
  test_load_rejects();
  test_missing_file();

  if (g_failures != 0) {
    std::cerr << g_failures << " failure(s)" << std::endl;
    return 1;
  }
  std::printf("test_annotation_textgrid OK\n");
  return 0;
}