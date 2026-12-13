// annotator — the end-to-end speech annotation flow on oa::annotation +
// oa::gui (SPRINT-10 TASK-006).
//
//   WAV ──► Document (tiers) ──► [VAD/ASR pre-label] ──► editor render
//        └──► JSON v2 / TextGrid / RTTM / CTM export
//
// The starter document covers the three annotation shapes a speech corpus
// needs:
//   events (Span)          segment / event classification — "speech", "noise"
//   speaker (Speaker)      speaker turns (RTTM semantics) — "spk1", "spk2"
//   words (Transcription)  word / character level tokens — free-form
//
// Pre-labeling is assistive, never authoritative:
//   --vad  energy VAD (oa::analysis) cuts speech segments into the events
//          tier (label "speech", meta src=vad).
//   --asr  whisper-tiny (oa::asr, build-ort only) transcribes and distributes
//          the words over the VAD speech time, character-count weighted with
//          boundaries snapped to energy valleys (meta src=asr). oa::asr
//          returns text without token timestamps, so this is a heuristic
//          prefill for correction — forced alignment is out of scope here;
//          see research/spikes/forced-alignment.md.
//
// --demo runs the AnnotationEditor headlessly: every interaction is an
// injected Message (gutter click, drag-create, drag-move, number keys, Tab,
// Space/Timer transport), exactly like the unit tests do — deterministic,
// CI-friendly, no window system required. --out writes the final frame as a
// PPM image (the gui module's only built-in surface encoder).
//
// --window runs the same editor interactively through the X11 window backend
// (oa::gui::run_x11): real mouse drags and keyboard, no injection. The window
// closes via the window manager (WM_DELETE); --save/--export then persist
// whatever the session produced. Without a display it reports the backend
// error and exits non-zero (the CLI pipeline itself stays headless-safe).
//
// Usage:
//   annotator [wav] [options]
//     --vad                prefill 'events' with VAD speech segments
//     --asr                prefill 'words' via ASR (needs a build with asr;
//                          soft-skipped otherwise or without a model bundle)
//     --model <dir>        whisper ONNX bundle for --asr
//                          (default: $OPENAUDIO_ASR_MODEL_DIR)
//     --load <path>        load an existing document: .json / .txt (v1 line
//                          format) / .TextGrid / .rttm / .ctm, by extension
//     --save <path>        save the document; format by extension, .json
//                          default (.TextGrid / .rttm / .ctm also accepted)
//     --export <fmt> [p]   export textgrid | rttm | ctm | json; [p] defaults
//                          to <wav-name>.<ext> next to the input
//     --demo               scripted, deterministic editor run
//     --window             interactive editor window (needs an X display)
//     --out <path.ppm>     write the demo's final frame (needs --demo)
//
// Defaults: samples/testdata/speech/sample-speech-short.wav. --demo and
// --window are alternative session modes (not combinable); --load/--vad/
// --asr prefill and --save/--export persist compose with both.

#include <oa/annotation/annotation.hpp>
#include <oa/analysis/analysis.hpp>
#include <oa/audiocodecs/io.hpp>
#include <oa/gui/gui.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#ifdef OA_SAMPLE_HAVE_ASR
#include <oa/asr/asr.hpp>
#endif

namespace {

using oa::annotation::Document;
using oa::annotation::Interval;
using oa::annotation::Tier;
using oa::annotation::TierKind;
namespace gui = oa::gui;

constexpr const char* kEventsTier = "events";
constexpr const char* kSpeakerTier = "speaker";
constexpr const char* kWordsTier = "words";

// --asr word-boundary snapping (SPRINT-13): an internal boundary may move to
// an energy valley at most this far from its character-weighted position.
constexpr double kSnapRadiusSec = 0.15;

// ---- small path helpers ----------------------------------------------------

std::string lower_ext(const std::string& path) {
  const auto dot = path.find_last_of('.');
  const auto sep = path.find_last_of("/\\");
  if (dot == std::string::npos || (sep != std::string::npos && dot < sep)) {
    return {};
  }
  std::string ext = path.substr(dot + 1);
  for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return ext;
}

/// Basename without extension — the default stem for --export paths.
std::string stem_name(const std::string& path) {
  const auto sep = path.find_last_of("/\\");
  const std::string base = sep == std::string::npos ? path : path.substr(sep + 1);
  const auto dot = base.find_last_of('.');
  return dot == std::string::npos ? base : base.substr(0, dot);
}

// ---- document I/O dispatch (format by extension) ----------------------------

oa::Status load_doc_any(const std::string& path, Document& doc, int sample_rate) {
  const std::string ext = lower_ext(path);
  if (ext == "json") return oa::annotation::load_json(path, doc);
  if (ext == "txt") {
    // Legacy oa-gui-annotations v1 line format → point tier.
    return oa::annotation::load_v1_annotations(path, doc, sample_rate, "markers");
  }
  if (ext == "textgrid") return oa::annotation::load_textgrid(path, doc);
  if (ext == "rttm") return oa::annotation::load_rttm(path, doc);
  if (ext == "ctm") return oa::annotation::load_ctm(path, doc);
  return oa::Status{oa::StatusCode::InvalidArg,
                    "annotator: unknown annotation format for '" + path +
                        "' (expected .json/.txt/.TextGrid/.rttm/.ctm)"};
}

oa::Status save_doc_any(const std::string& path, const Document& doc) {
  const std::string ext = lower_ext(path);
  if (ext == "json" || ext.empty()) return oa::annotation::save_json(path, doc);
  if (ext == "textgrid") return oa::annotation::save_textgrid(path, doc);
  if (ext == "rttm") return oa::annotation::save_rttm(path, doc);
  if (ext == "ctm") return oa::annotation::save_ctm(path, doc);
  return oa::Status{oa::StatusCode::InvalidArg,
                    "annotator: unknown save format for '" + path +
                        "' (expected .json/.TextGrid/.rttm/.ctm)"};
}

// ---- tier helpers ------------------------------------------------------------

void ensure_tier(Document& doc, const std::string& name, TierKind kind,
                 std::vector<std::string> labels) {
  if (doc.find_tier(name)) return;
  Tier t;
  t.name = name;
  t.kind = kind;
  t.labels.labels = std::move(labels);
  doc.add_tier(std::move(t));  // starter names cannot collide; ignore Status
}

Document make_starter_doc(const std::string& wav_path, int rate, double dur) {
  Document doc;
  doc.audio().path = wav_path;
  doc.audio().sample_rate = rate;
  doc.audio().duration_sec = dur;
  ensure_tier(doc, kEventsTier, TierKind::Span, {"speech", "noise"});
  ensure_tier(doc, kSpeakerTier, TierKind::Speaker, {"spk1", "spk2"});
  ensure_tier(doc, kWordsTier, TierKind::Transcription, {});
  return doc;
}

// ---- pre-labeling: VAD ---------------------------------------------------------

/// Cuts speech segments into the events tier (label "speech"). Returns the
/// segment count, or -1 on failure; the segments are also handed back so
/// --asr can lay words over the speech time.
int prefill_vad(Document& doc, const oa::AudioBuffer& wav,
                std::vector<oa::analysis::TimeSegment>* segs_out) {
  auto vad = oa::analysis::vadEnergy(wav);
  if (!vad.ok()) {
    std::cerr << "  --vad: VAD failed: " << vad.status().message() << "\n";
    return -1;
  }
  const std::vector<oa::analysis::TimeSegment> segs =
      oa::analysis::speechSegments(vad.value());
  ensure_tier(doc, kEventsTier, TierKind::Span, {"speech", "noise"});
  int n = 0;
  for (const auto& s : segs) {
    Interval iv;
    iv.start = s.start_sec;
    iv.end = s.end_sec;
    iv.label = "speech";
    iv.meta["src"] = "vad";
    if (!doc.add_interval(kEventsTier, std::move(iv)).ok()) return -1;
    ++n;
  }
  if (segs_out) *segs_out = segs;
  std::cout << "  --vad: prefilled " << n << " speech segments on '"
            << kEventsTier << "'\n";
  return n;
}

// ---- pre-labeling: ASR ------------------------------------------------------------

#ifdef OA_SAMPLE_HAVE_ASR
std::vector<std::string> split_words(const std::string& text) {
  std::vector<std::string> words;
  std::string cur;
  for (const char c : text) {
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
      if (!cur.empty()) words.push_back(cur);
      cur.clear();
    } else {
      cur += c;
    }
  }
  if (!cur.empty()) words.push_back(cur);
  return words;
}

/// Transcribes and distributes the words over the VAD speech time, weighted
/// by character count. oa::asr has no token timestamps, so this is a
/// correction aid, not an alignment (see the file header).
int prefill_asr(Document& doc, const oa::AudioBuffer& wav,
                const std::vector<oa::analysis::TimeSegment>& vad_segs,
                const std::string& model_dir) {
  if (model_dir.empty()) {
    std::cout << "  --asr: no model bundle (pass --model <dir> or set"
              << " OPENAUDIO_ASR_MODEL_DIR) — skipped\n";
    return 0;
  }
  oa::asr::Options opt;
  opt.model_path = model_dir;
  opt.language = "en";
  auto rec = oa::asr::Recognizer::create(opt);
  if (!rec.ok()) {
    std::cerr << "  --asr: recognizer load failed: " << rec.status().message()
              << "\n";
    return -1;
  }
  auto res = rec.value().transcribe(wav);
  if (!res.ok()) {
    std::cerr << "  --asr: transcription failed: " << res.status().message()
              << "\n";
    return -1;
  }
  const std::string text = res.value().text;
  std::cout << "  --asr transcript: \"" << text << "\"\n";

  const std::vector<std::string> words = split_words(text);
  if (words.empty()) {
    std::cout << "  --asr: empty transcript — nothing to prefill\n";
    return 0;
  }
  const std::size_t n_words = words.size();

  // Timeline = concatenated VAD speech spans; without --vad, the whole clip.
  std::vector<oa::analysis::TimeSegment> windows = vad_segs;
  if (windows.empty()) {
    windows.push_back(oa::analysis::TimeSegment{0.0, doc.audio().duration_sec});
  }
  double total = 0.0;
  for (const auto& w : windows) {
    total += std::max(0.0, w.end_sec - w.start_sec);
  }
  if (!(total > 0.0)) {
    std::cerr << "  --asr: no positive speech window to lay words over\n";
    return -1;
  }
  ensure_tier(doc, kWordsTier, TierKind::Transcription, {});

  double total_chars = 0.0;
  for (const auto& w : words) total_chars += static_cast<double>(w.size());
  if (total_chars <= 0.0) total_chars = 1.0;

  // Position along the concatenated timeline → real seconds.
  auto map_pos = [&](double p) {
    double acc = 0.0;
    for (const auto& w : windows) {
      const double len = std::max(0.0, w.end_sec - w.start_sec);
      if (p <= acc + len) return w.start_sec + (p - acc);
      acc += len;
    }
    return windows.back().end_sec;
  };

  // Character-weighted boundaries b[0..N] along the concatenated timeline.
  std::vector<double> b(n_words + 1, 0.0);
  {
    double cursor = 0.0;
    for (std::size_t i = 0; i < n_words; ++i) {
      b[i] = map_pos(cursor);
      cursor += static_cast<double>(words[i].size()) / total_chars * total;
    }
    b[n_words] = map_pos(cursor);
  }

  // Energy-aware snapping (SPRINT-13, route B): candidate pauses are valleys
  // of the smoothed frame energy inside each speech window; an internal
  // boundary moves to the nearest valley within kSnapRadiusSec, provided it
  // stays strictly after the previous boundary. View state and word order are
  // never touched — this only nudges where the correction aid lands.
  int snapped = 0;
  if (n_words > 1) {
    auto vad = oa::analysis::vadEnergy(wav);
    if (!vad.ok()) {
      std::cerr << "  --asr: energy VAD failed (" << vad.status().message()
                << ") — boundaries stay character-weighted\n";
    } else {
      std::vector<double> valleys;
      for (const auto& w : windows) {
        auto vs = oa::analysis::energyValleys(vad.value(), w);
        valleys.insert(valleys.end(), vs.begin(), vs.end());
      }
      std::sort(valleys.begin(), valleys.end());
      std::vector<double> snapped_b = b;
      for (std::size_t i = 1; i < n_words; ++i) {
        double best = b[i];
        double best_d = kSnapRadiusSec;
        for (const double v : valleys) {
          const double d = std::fabs(v - b[i]);
          if (d < best_d) {
            best_d = d;
            best = v;
          }
        }
        if (best != b[i] && best > snapped_b[i - 1]) {
          snapped_b[i] = best;
          ++snapped;
        }
      }
      // Degenerate guard: a span shorter than the snap radius can cross;
      // clamp so intervals stay well-formed (end == start is allowed).
      for (std::size_t i = 1; i < n_words; ++i) {
        if (snapped_b[i] < snapped_b[i - 1]) snapped_b[i] = snapped_b[i - 1];
      }
      b.swap(snapped_b);
    }
  }

  for (std::size_t i = 0; i < n_words; ++i) {
    Interval iv;
    iv.start = b[i];
    iv.end = b[i + 1];
    iv.label = words[i];
    iv.meta["src"] = "asr";
    if (!doc.add_interval(kWordsTier, std::move(iv)).ok()) return -1;
  }
  std::cout << "  --asr: prefilled " << n_words << " word intervals ("
            << (vad_segs.empty() ? "full duration" : "VAD speech")
            << ", character-weighted";
  if (snapped > 0) {
    std::cout << ", " << snapped << " boundar" << (snapped == 1 ? "y" : "ies")
              << " snapped to energy valleys";
  }
  std::cout << " — correct them in the editor)\n";
  return static_cast<int>(n_words);
}
#endif  // OA_SAMPLE_HAVE_ASR

// ---- headless demo run -----------------------------------------------------------

bool write_ppm(const std::string& path, const gui::RasterSurface& s) {
  std::FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) return false;
  std::fprintf(f, "P6\n%d %d\n255\n", s.width(), s.height());
  const std::uint8_t* px = s.data();
  const std::size_t n = static_cast<std::size_t>(s.width()) * s.height();
  for (std::size_t i = 0; i < n; ++i) {
    const std::uint8_t rgb[3] = {px[i * 4 + 0], px[i * 4 + 1], px[i * 4 + 2]};
    std::fwrite(rgb, 1, 3, f);
  }
  std::fclose(f);
  return true;
}

/// Scripted, deterministic editor session: every interaction is an injected
/// Message dispatched through the App queue (the GuiLite way — nothing calls
/// the editor directly). The script is content-independent: it only touches
/// the (always empty) speaker lane plus tier activation / labels / transport,
/// so it behaves identically whatever the VAD prefilled.
int run_demo(Document& doc, const oa::AudioBuffer& wav,
             const std::string& frame_path) {
  if (!(doc.audio().duration_sec > 0.0)) {
    std::cerr << "  --demo: document has no positive duration — cannot lay lanes\n";
    return 1;
  }
  ensure_tier(doc, kSpeakerTier, TierKind::Speaker, {"spk1", "spk2"});

  constexpr int kWidth = 640;
  constexpr int kHeight = 400;
  auto editor = std::make_unique<gui::AnnotationEditor>(&doc);
  editor->set_waveform(&wav);
  gui::App app(std::move(editor));
  auto* ed = static_cast<gui::AnnotationEditor*>(app.root());
  gui::RasterSurface surface(kWidth, kHeight);
  app.step(surface);  // first paint

  auto post = [&app](const gui::Message& m) { app.queue().post(m); };
  auto lane_mid_y = [&ed](std::size_t i) {
    const gui::Rect b = ed->lane(i)->bounds();
    return b.y + b.height / 2;
  };
  auto lane_x = [&ed, &doc](std::size_t i, double t) {
    const gui::Rect b = ed->lane(i)->bounds();
    const int map_w = b.width - gui::kTierGutterWidth;
    const int col = gui::time_to_col(t, map_w, doc.audio().duration_sec);
    return b.x + gui::kTierGutterWidth + col;
  };
  auto drag = [&](std::size_t i, double t0, double t1) {
    const int x0 = lane_x(i, t0), x1 = lane_x(i, t1);
    const int y = lane_mid_y(i);
    post(gui::Message{gui::MessageType::MouseDown, gui::Point{x0, y}});
    app.step(surface);
    post(gui::Message{gui::MessageType::MouseMove, gui::Point{x1, y}});
    app.step(surface);
    post(gui::Message{gui::MessageType::MouseUp, gui::Point{x1, y}});
    app.step(surface);
  };
  auto click_at = [&](int x, int y) {
    post(gui::Message{gui::MessageType::MouseDown, gui::Point{x, y}});
    app.step(surface);
    post(gui::Message{gui::MessageType::MouseUp, gui::Point{x, y}});
    app.step(surface);
  };
  auto key = [&](int k) {
    post(gui::Message{gui::MessageType::KeyDown, gui::Point{0, 0}, 0, k});
    app.step(surface);
  };
  auto tick = [&] {
    post(gui::Message{gui::MessageType::Timer});
    app.step(surface);
  };

  std::cout << "  [demo] scripted message run (" << ed->lane_count()
            << " lanes, " << kWidth << "x" << kHeight << ")\n";

  // The scripted drags target the speaker lane; find it by name (the tier
  // order depends on the document). With pre-loaded speaker turns the
  // scripted press may land on an existing block — the run stays safe, the
  // printed state is whatever actually happened.
  std::size_t spk = 0;
  for (std::size_t i = 0; i < ed->lane_count(); ++i) {
    if (ed->lane(i)->tier_name() == kSpeakerTier) spk = i;
  }
  // 1. Gutter click activates the speaker tier.
  click_at(ed->lane(spk)->bounds().x + 10, lane_mid_y(spk));
  std::cout << "    gutter click  -> active tier '" << ed->active_tier_name()
            << "'\n";

  // 2. Drag-create a turn 0.5–1.5 s (label falls back to the tier's first,
  //    "spk1"). A pure drag: press → move → release, one App step each.
  drag(spk, 0.5, 1.5);
  std::cout << "    drag-create   -> 'speaker' now "
            << doc.intervals(kSpeakerTier).size() << " interval(s), sel="
            << ed->selected_index() << "\n";

  // 3. Number key picks the second label ("spk2") for what comes next.
  key('2');
  std::cout << "    key '2'       -> label '" << ed->active_label() << "'\n";

  // 4. Drag-move the created turn (the drag-create left it selected):
  //    press on the block body, away from the 4px edge grab zones.
  if (ed->selected_index() != gui::AnnotationEditor::kNoSelection) {
    const double before =
        doc.intervals(kSpeakerTier)[ed->selected_index()].start;
    const int mx = lane_x(spk, before + 0.5);  // block mid (0.5s-wide turn)
    const int my = lane_mid_y(spk);
    post(gui::Message{gui::MessageType::MouseDown, gui::Point{mx, my}});
    app.step(surface);
    post(gui::Message{gui::MessageType::MouseMove, gui::Point{mx + 30, my}});
    app.step(surface);
    post(gui::Message{gui::MessageType::MouseUp, gui::Point{mx + 30, my}});
    app.step(surface);
    if (ed->selected_index() != gui::AnnotationEditor::kNoSelection) {
      const double after =
          doc.intervals(kSpeakerTier)[ed->selected_index()].start;
      std::cout << "    drag-move     -> turn start " << before << " -> "
                << after << " s\n";
    }
  }

  // 5. Tab cycles back to the events tier; '1' picks "speech".
  key(gui::keys::kTab);
  key(gui::keys::kTab);
  key('1');
  std::cout << "    Tab Tab '1'   -> tier '" << ed->active_tier_name()
            << "', label '" << ed->active_label() << "'\n";

  // 6. Transport: Space plays, Timer ticks advance the playhead (0.1 s each),
  //    Space stops. The frame below shows the red playhead at 0.3 s.
  key(gui::keys::kSpace);
  tick();
  tick();
  tick();
  key(gui::keys::kSpace);
  std::cout << "    Space+3 ticks -> cursor " << ed->cursor_sec() << " s (stopped)\n";

  if (!frame_path.empty()) {
    if (write_ppm(frame_path, surface)) {
      std::cout << "    frame written: " << frame_path << "\n";
    } else {
      std::cerr << "    NOTE: cannot write '" << frame_path << "'\n";
      return 1;
    }
  }
  return 0;
}

// ---- interactive window session ------------------------------------------------

int64_t steady_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

/// Interactive editor run through the X11 window backend: the real mouse and
/// keyboard drive the same widgets the --demo script injects into. run_x11
/// owns the event loop and returns when the window closes (WM_DELETE) — the
/// document keeps whatever edits the session made, so --save/--export below
/// persist them. No display → the backend's NotImplemented propagates as a
/// non-zero exit (the headless CLI path stays the default).
int run_window(Document& doc, const oa::AudioBuffer& wav,
               const std::string& save_path) {
  if (!(doc.audio().duration_sec > 0.0)) {
    std::cerr << "  --window: document has no positive duration — cannot lay lanes\n";
    return 1;
  }
  ensure_tier(doc, kSpeakerTier, TierKind::Speaker, {"spk1", "spk2"});

  constexpr int kWidth = 960;
  constexpr int kHeight = 600;
  auto editor = std::make_unique<gui::AnnotationEditor>(&doc);
  editor->set_waveform(&wav);
  gui::App app(std::move(editor));

  std::cout << "  [window] interactive session (" << kWidth << "x" << kHeight << "): "
            << "drag lanes to create/move/resize, Tab/1-9/Del/Space keys, "
            << "close the window to finish\n";
  // Space toggles the editor's playing_ flag, but the playhead only moves
  // when Timer messages arrive — the backend posts none unless run_x11 gets
  // a tick hook. Same ~30 Hz throttle as the player sample (audio_player.cpp)
  // so the advertised Space transport actually advances (review-2026-12
  // FB-7). The hook runs on the event-loop thread, the only sanctioned
  // posting path outside dispatch.
  // In-session save (Ctrl+S) + unsaved-changes close guard. Destination:
  // the --save path when given, otherwise a default next to the input WAV
  // (same stem rule as --export). The status line shows the destination
  // and a * while dirty; the first close with unsaved edits is deferred
  // and the editor explains the escape hatch until saved or re-closed.
  auto* ed_edit = static_cast<gui::AnnotationEditor*>(app.root());
  std::string session_save = save_path;
  if (session_save.empty()) {
    session_save = doc.audio().path.empty()
                       ? std::string("annotator-session.json")
                       : doc.audio().path + ".session.json";
  }
  ed_edit->set_save_hint(session_save);
  ed_edit->set_on_save([&doc, session_save] {
    const oa::Status st = save_doc_any(session_save, doc);
    if (!st.ok()) {
      std::cerr << "  [window] save failed: " << st.message() << "\n";
      return false;
    }
    std::cout << "  [window] saved " << session_save << "\n";
    return true;
  });
  app.set_quit_guard([ed_edit] {
    if (!ed_edit->dirty() || ed_edit->close_pending()) return false;
    ed_edit->flag_close_requested();
    return true;
  });

  int64_t last_post_ms = 0;
  auto tick = [&] {
    const int64_t now = steady_ms();
    if (now - last_post_ms >= 33) {
      last_post_ms = now;
      app.queue().post(gui::Message{gui::MessageType::Timer});
    }
  };
  const oa::Status st = gui::run_x11(app, "OpenAudio annotator", kWidth, kHeight, tick);
  if (!st.ok()) {
    std::cerr << "  --window: " << st.message() << "\n";
    return 1;
  }

  auto* ed = static_cast<gui::AnnotationEditor*>(app.root());
  std::cout << "  [window] session ended — active tier '" << ed->active_tier_name()
            << "', cursor " << ed->cursor_sec() << " s\n";
  for (const auto& t : doc.tiers()) {
    std::cout << "    tier '" << t.name << "': " << t.intervals.size() << " interval(s)\n";
  }
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  std::string wav_path =
      std::string(OA_TESTDATA_DIR) + "/speech/sample-speech-short.wav";
  bool want_vad = false;
  bool want_asr = false;
  bool demo = false;
  bool window = false;
  std::string load_path;
  std::string save_path;
  std::string out_path;
  std::string export_fmt;
  std::string export_path;
  std::string model_dir;
  if (const char* env = std::getenv("OPENAUDIO_ASR_MODEL_DIR")) model_dir = env;

  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--vad") {
      want_vad = true;
    } else if (a == "--asr") {
      want_asr = true;
    } else if (a == "--demo") {
      demo = true;
    } else if (a == "--window") {
      window = true;
    } else if (a == "--load" && i + 1 < argc) {
      load_path = argv[++i];
    } else if (a == "--save" && i + 1 < argc) {
      save_path = argv[++i];
    } else if (a == "--out" && i + 1 < argc) {
      out_path = argv[++i];
    } else if (a == "--model" && i + 1 < argc) {
      model_dir = argv[++i];
    } else if (a == "--export" && i + 1 < argc) {
      export_fmt = argv[++i];
      // Optional path: the next arg, unless it is another flag.
      if (i + 1 < argc && argv[i + 1][0] != '-') export_path = argv[++i];
    } else {
      wav_path = a;
    }
  }

  if (!export_fmt.empty() && export_fmt != "json" && export_fmt != "textgrid" &&
      export_fmt != "rttm" && export_fmt != "ctm") {
    std::cerr << "annotator: --export expects json|textgrid|rttm|ctm, got '"
              << export_fmt << "'\n";
    return 1;
  }
  if (!out_path.empty() && !demo) {
    std::cerr << "annotator: --out renders a frame and needs --demo\n";
    return 1;
  }
  if (demo && window) {
    std::cerr << "annotator: --demo and --window are alternative session modes\n";
    return 1;
  }

  auto loaded = oa::audiocodecs::read(wav_path);
  if (!loaded.ok()) {
    std::cerr << "annotator: cannot read '" << wav_path << "': "
              << loaded.status().message() << "\n";
    return 1;
  }
  const oa::AudioBuffer& wav = loaded.value();
  const int rate = wav.sample_rate();
  const double dur =
      rate > 0 ? static_cast<double>(wav.num_frames()) / rate : 0.0;
  std::cout << "annotator: " << wav_path << "  (" << wav.num_frames()
            << " frames @ " << rate << " Hz, " << dur << " s)\n";

  // ---- document: load or starter -------------------------------------------
  Document doc;
  if (!load_path.empty()) {
    const auto lst = load_doc_any(load_path, doc, rate);
    if (!lst.ok()) {
      std::cerr << "annotator: " << lst.message() << "\n";
      return 1;
    }
    // The audio on disk is the ground truth for geometry; formats may only
    // guess (RTTM/CTM carry no sample rate, TextGrid only xmax).
    doc.audio().path = wav_path;
    doc.audio().sample_rate = rate;
    doc.audio().duration_sec = dur;
    std::cout << "  loaded " << load_path << " (" << doc.tier_count()
              << " tier(s))\n";
  } else {
    doc = make_starter_doc(wav_path, rate, dur);
  }

  // ---- pre-labeling ----------------------------------------------------------
  std::vector<oa::analysis::TimeSegment> vad_segs;
  if (want_vad && prefill_vad(doc, wav, &vad_segs) < 0) return 1;
  if (want_asr) {
#ifdef OA_SAMPLE_HAVE_ASR
    if (prefill_asr(doc, wav, vad_segs, model_dir) < 0) return 1;
#else
    std::cout << "  NOTE: this build has no oa::asr — --asr soft-skipped\n";
#endif
  }

  auto vst = doc.validate();
  if (!vst.ok()) {
    std::cerr << "annotator: document invalid: " << vst.message() << "\n";
    return 1;
  }
  for (const auto& t : doc.tiers()) {
    std::cout << "  tier '" << t.name << "' (" << oa::annotation::tier_kind_name(t.kind)
              << "): " << t.intervals.size() << " interval(s)\n";
  }

  // ---- editor session ----------------------------------------------------------
  if (demo && run_demo(doc, wav, out_path) != 0) return 1;
  if (window && run_window(doc, wav, save_path) != 0) return 1;

  // ---- save / export -----------------------------------------------------------
  int rc = 0;
  if (!save_path.empty()) {
    const auto sst = save_doc_any(save_path, doc);
    if (!sst.ok()) {
      std::cerr << "annotator: " << sst.message() << "\n";
      rc = 1;
    } else {
      std::cout << "  saved " << save_path << "\n";
    }
  }
  if (!export_fmt.empty()) {
    std::string path = export_path;
    if (path.empty()) {
      static const std::pair<const char*, const char*> kExt[] = {
          {"json", ".json"},       {"textgrid", ".TextGrid"},
          {"rttm", ".rttm"},       {"ctm", ".ctm"},
      };
      std::string ext = ".json";
      for (const auto& kv : kExt) {
        if (export_fmt == kv.first) ext = kv.second;
      }
      path = stem_name(wav_path) + ext;
    }
    oa::Status st;
    if (export_fmt == "json") {
      st = oa::annotation::save_json(path, doc);
    } else if (export_fmt == "textgrid") {
      st = oa::annotation::save_textgrid(path, doc);
    } else if (export_fmt == "rttm") {
      st = oa::annotation::save_rttm(path, doc);
    } else {
      st = oa::annotation::save_ctm(path, doc);
    }
    if (!st.ok()) {
      std::cerr << "annotator: export failed: " << st.message() << "\n";
      rc = 1;
    } else {
      std::cout << "  exported " << export_fmt << " -> " << path << "\n";
    }
  }

  std::cout << (demo ? "annotator demo OK\n" : "annotator OK\n");
  return rc;
}