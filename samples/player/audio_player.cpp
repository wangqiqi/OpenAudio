// audio_player — the first GUI application built on oa::gui (TASK-004).
//
// Loads a WAV with the in-tree audiocodecs module, shows its waveform with
// an annotation layer on top, and drives transport controls (Play / Pause /
// Stop + seek slider) entirely through posted messages: widget callbacks
// post into the App queue, the root widget interprets them, Timer messages
// refresh the playhead. Nothing calls anything directly — the GuiLite idea.
//
// Playback tradeoff (recorded in .growing/plan.md): oa::audioio::AudioPlayer
// exposes write()/drain() but no position, pause or stop API, so:
//   * the playhead is a wall-clock estimate (steady clock since the last
//     play/seek), and
//   * pause/seek are best-effort: a background feed thread writes the WAV
//     in chunks and re-reads the play cursor at every chunk boundary, so
//     audio already handed to the device still plays out.
// Changing audioio's API is deliberately out of scope for this branch.
//
// Headless: when no playback device is available (or audioio is not built
// into this binary — OA_SAMPLE_HAVE_AUDIOIO), playback is soft-skipped and
// the UI, playhead and annotations keep working, so the demo always runs.
//
// Usage:
//   player [wav] [--demo] [--out frame.ppm] [--save ann.txt] [--load ann.txt]
//   player [wav] --window  interactive X11 window (needs a display; Space
//                          toggles play/pause, transport by mouse)
//   player [wav]            interactive: stdin commands (see banner)
//     p=play u=pause s=stop k <sec>=seek a <sec>=annotate r=remove-last
//     t=tick w=save-annotations l=load-annotations q=quit
//   --demo        scripted, deterministic run with a fake clock (CI-friendly)
//   --window      interactive X11 window session (run_x11 owns the loop;
//                 --demo and --window are mutually exclusive)
//   --out <path>  also write the final frame as a PPM image
//   --save <path>  write annotations on exit (interactive w/l default to
//                  <wav>.ann.txt when no path is given)
//   --load <path>  read annotations before the first frame

#include <oa/audiocodecs/io.hpp>
#include <oa/gui/gui.hpp>

#include "common/write_ppm.hpp"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <thread>

#ifdef OA_SAMPLE_HAVE_AUDIOIO
#include <oa/audioio/audioio.hpp>
#endif

namespace {

using oa::AudioBuffer;
using oa::AudioFormat;
using oa::samples::write_ppm;
namespace gui = oa::gui;
using gui::Annotation;
using gui::Button;
using gui::Label;
using gui::Message;
using gui::MessageType;
using gui::Point;
using gui::Rect;
using gui::Slider;

constexpr int kWidth = 480;
constexpr int kWaveHeight = 100;
constexpr int kTransportY = 108;
constexpr int kTransportH = 24;
constexpr int kHeight = kTransportY + kTransportH + 8;

// User-message action ids (Message::user_int). Seek/annotate carry a frame
// offset in Message::user_data.
enum Action {
  kActPlay = 1,
  kActPause = 2,
  kActStop = 3,
  kActSeek = 4,
  kActAnnotate = 5,
  kActRemoveLast = 6,
};

int64_t steady_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

/// Bottom-bar key help for the interactive window (draw_help_overlay),
/// toggled by '?' — the window surface now carries what the stdout line
/// only printed once at startup (review-2026-12 P2).
constexpr gui::HelpEntry kHelpEntries[] = {
    {"Space", "play/pause"}, {"drag", "seek"}, {"?", "toggle this help"},
};

std::string fmt_time(int64_t frames, int rate) {
  const int sec = rate > 0 ? static_cast<int>(frames / rate) : 0;
  char out[32];
  std::snprintf(out, sizeof(out), "%02d:%02d", sec / 60, sec % 60);
  return out;
}

/// Root widget: owns playback state, interprets User/Timer messages and
/// refreshes slider + time label + waveform cursor. The clock is
/// injectable so the --demo run is fully deterministic.
class PlayerRoot : public gui::Container {
 public:
  explicit PlayerRoot(const AudioBuffer& wav) : wav_(wav) {
    total_ = wav.num_frames();
    rate_ = wav.sample_rate();
    clock_ = &steady_ms;
  }

  // Child widgets, wired by main() after construction.
  gui::WaveformView* waveform = nullptr;
  gui::AnnotationLayer* layer = nullptr;
  Slider* seek = nullptr;
  Label* time_label = nullptr;

  void set_time_provider(std::function<int64_t()> fn) { clock_ = std::move(fn); }

  // The root paints its own background every frame: paint_tree() never
  // clears the surface, so without this a moving cursor or slider handle
  // would leave ghost lines from previous frames on the persistent buffer.
  void paint(gui::Surface& s) override {
    s.fill_rect(bounds_, gui::colors::white);
  }

  // Help overlay paints last so it sits on top of every child; '?' toggles.
  void paint_children(gui::Surface& s) override {
    gui::Container::paint_children(s);
    if (show_help_) {
      gui::draw_help_overlay(s, kHelpEntries,
                             sizeof(kHelpEntries) / sizeof(kHelpEntries[0]));
    }
  }

  bool is_playing() const { return playing_.load(); }
  /// Wall-clock playhead estimate: the anchor is re-set at every
  /// play/seek, so no accumulation across segments is needed.
  int64_t current_frame() const {
    if (!playing_.load()) return position_;
    const int64_t elapsed_ms = clock_() - play_start_ms_;
    const int64_t f = play_start_frame_ + elapsed_ms * rate_ / 1000;
    return f > total_ ? total_ : f;
  }
  int64_t total_frames() const { return total_; }

  // Feed-thread handles (see DeviceFeed): the thread only ever reads the
  // cursor and the playing flag; the UI thread owns both otherwise.
  std::atomic<bool>& playing_flag() { return playing_; }
  std::atomic<int64_t>& feed_cursor() { return feed_cursor_; }
  /// Set once by the feed thread when a device write fails: the feed is
  /// dead from that point, so transport is disabled and the status line
  /// reports the truth instead of a frozen "playing" cursor.
  std::atomic<bool>& device_failed_flag() { return device_failed_; }
  bool device_failed() const { return device_failed_.load(); }

  bool handle_message(const Message& msg) override {
    if (msg.type == MessageType::User) {
      switch (msg.user_int) {
        case kActPlay:
          play();
          refresh();
          return true;
        case kActPause:
          pause();
          refresh();
          return true;
        case kActStop:
          stop();
          refresh();
          return true;
        case kActSeek:
          seek_to(msg.user_data);
          refresh();
          return true;
        case kActAnnotate:
          annotate(msg.user_data);
          return true;
        case kActRemoveLast:
          remove_last_annotation();
          return true;
      }
      return true;  // other User messages: consumed, nothing to do
    }
    if (msg.type == MessageType::Timer) {
      refresh();
      return true;
    }
    if (msg.type == MessageType::KeyDown && msg.key == gui::keys::kSpace) {
      // Window-mode transport: Space toggles play/pause (the stdin loop and
      // the buttons cover the rest). After a device write failure the feed
      // thread is gone — do not resurrect a playhead nothing advances.
      if (device_failed_.load()) {
        refresh();
        return true;
      }
      if (playing_.load()) {
        pause();
      } else {
        play();
      }
      refresh();
      return true;
    }
    if (msg.type == MessageType::KeyDown && msg.key == gui::keys::kQuestion) {
      show_help_ = !show_help_;
      return true;
    }
    return gui::Container::handle_message(msg);
  }

 private:
  void play() {
    if (playing_.load()) return;
    if (device_failed_.load()) {
      // Feed thread is dead: playing_ would flip true with nothing
      // advancing it — the ghost playhead the write-failure fix exists to
      // prevent. The status line already reports the failure.
      position_ = feed_cursor_.load();  // show the real last-decoded frame
      return;
    }
    if (position_ >= total_) position_ = 0;  // replay from the top
    play_start_frame_ = position_;
    play_start_ms_ = clock_();
    feed_cursor_.store(position_);
    playing_.store(true);
  }

  void pause() {
    if (!playing_.load()) return;
    position_ = current_frame();  // freeze the estimate
    playing_.store(false);
  }

  void stop() {
    playing_.store(false);
    position_ = 0;
    feed_cursor_.store(0);
  }

  void seek_to(int64_t frame) {
    if (frame < 0) frame = 0;
    if (frame > total_) frame = total_;
    position_ = frame;
    play_start_frame_ = frame;
    play_start_ms_ = clock_();
    feed_cursor_.store(frame);
  }

  void annotate(int64_t frame) {
    if (!layer || frame < 0 || frame >= total_) return;
    layer->add(Annotation{static_cast<int>(frame), "note"});
    refresh();
  }

  void remove_last_annotation() {
    if (!layer || layer->size() == 0) return;
    layer->remove_at(static_cast<int>(layer->size()) - 1);
    refresh();
  }

  /// Pull state into the widgets. set_value() is silent (no on_change),
  /// so refreshing the slider cannot feed back into seek_to().
  void refresh() {
    if (playing_.load() && current_frame() >= total_) pause();  // end of audio
    const int64_t f = current_frame();
    if (seek) seek->set_value(static_cast<int>(f));
    if (time_label) {
      time_label->set_text(fmt_time(f, rate_) + " / " + fmt_time(total_, rate_));
    }
    if (waveform) waveform->set_cursor_frame(static_cast<int>(f));
  }

  const AudioBuffer& wav_;
  int64_t total_ = 0;
  int rate_ = 0;
  int64_t position_ = 0;          ///< frozen playhead in frames
  int64_t play_start_frame_ = 0;  ///< frame at the last play/seek (anchor)
  int64_t play_start_ms_ = 0;     ///< clock reading at the last play/seek
  std::atomic<bool> playing_{false};
  std::atomic<bool> device_failed_{false};
  std::atomic<int64_t> feed_cursor_{0};  ///< next frame the device feed writes
  std::function<int64_t()> clock_;       ///< injectable for deterministic demos
  bool show_help_ = false;               ///< '?'-toggled key-help overlay
};

#ifdef OA_SAMPLE_HAVE_AUDIOIO
/// Best-effort device feed: writes the WAV in chunks while the root says
/// "playing". Pause takes effect at chunk boundaries and seek re-aims the
/// cursor for the next chunk; audio already inside the device still plays
/// out (AudioPlayer has no flush). Blocking writes pace the feed at the
/// hardware rate.
class DeviceFeed {
 public:
  DeviceFeed(oa::audioio::AudioPlayer* player, const AudioBuffer& wav,
             std::atomic<bool>* playing, std::atomic<int64_t>* cursor,
             std::atomic<bool>* device_failed)
      : player_(player),
        wav_(wav),
        playing_(playing),
        cursor_(cursor),
        device_failed_(device_failed) {}

  void start() { thread_ = std::thread([this] { loop(); }); }

  void stop_and_join() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
  }

 private:
  void loop() {
    constexpr int kChunkFrames = 2048;
    while (!stop_) {
      if (!playing_->load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        continue;
      }
      const int64_t total = wav_.num_frames();
      const int64_t pos = cursor_->load();
      if (pos >= total) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        continue;
      }
      const int n = static_cast<int>(std::min<int64_t>(kChunkFrames, total - pos));
      // view_shared: zero-copy ROI; the source buffer outlives this thread
      // (stopped and joined before main() tears the player down).
      AudioBuffer chunk = wav_.view_shared(static_cast<int>(pos), n);
      if (!player_->write(chunk)) {
        // Ghost-play fix: flip the shared state first (UI pauses and the
        // status line reports the failure), then stop this thread.
        device_failed_->store(true);
        playing_->store(false);
        std::cerr << "player: device write failed — stopping feed\n";
        return;
      }
      cursor_->store(pos + n);
    }
  }

  oa::audioio::AudioPlayer* player_;
  const AudioBuffer& wav_;
  std::atomic<bool>* playing_;
  std::atomic<int64_t>* cursor_;
  std::atomic<bool>* device_failed_;
  std::atomic<bool> stop_ = false;
  std::thread thread_;
};
#endif  // OA_SAMPLE_HAVE_AUDIOIO

}  // namespace

int main(int argc, char** argv) {
  std::string wav_path = std::string(OA_TESTDATA_DIR) + "/speech/sample-speech-short.wav";
  bool demo = false;
  bool window = false;
  std::string out_path;
  std::string save_path;
  std::string load_path;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--demo") {
      demo = true;
    } else if (a == "--window") {
      window = true;
    } else if (a == "--out" && i + 1 < argc) {
      out_path = argv[++i];
    } else if (a == "--save" && i + 1 < argc) {
      save_path = argv[++i];
    } else if (a == "--load" && i + 1 < argc) {
      load_path = argv[++i];
    } else {
      wav_path = a;
    }
  }
  if (demo && window) {
    std::cerr << "player: --demo and --window are alternative session modes\n";
    return 1;
  }

  auto loaded = oa::audiocodecs::read(wav_path);
  if (!loaded.ok()) {
    std::cerr << "player: cannot read '" << wav_path << "': "
              << loaded.status().message() << "\n";
    return 1;
  }
  const AudioBuffer& wav = loaded.value();
  const int64_t total = wav.num_frames();
  const int rate = wav.sample_rate();

  std::cout << "player: " << wav_path << "\n"
            << "  " << total << " frames @ " << rate << " Hz, " << wav.num_channels()
            << " ch (" << fmt_time(total, rate) << ")\n";
  if (total == 0) {
    // Zero-frame wavs are legal but every transport action is a no-op —
    // say so instead of leaving the user to discover it by pressing keys
    // (review-2026-12.md P2, empty-state feedback).
    std::cout << "  NOTE: zero frames — play/seek/annotate will have no "
                 "visible effect\n";
  }

  // ---- device (optional, soft-skipped when unavailable) ----
#ifdef OA_SAMPLE_HAVE_AUDIOIO
  oa::audioio::AudioPlayer device;
  const auto ost = device.open(AudioFormat{rate, wav.num_channels()});
  const bool device_ok = ost.ok();
  if (!device_ok) {
    std::cout << "  NOTE: no playback device (" << ost.message()
              << ") — playback soft-skipped; UI/playhead/annotations still run.\n";
  }
#endif

  // ---- UI ----
  auto root = std::make_unique<PlayerRoot>(wav);
  auto* wv = static_cast<gui::WaveformView*>(
      root->add(std::make_unique<gui::WaveformView>(&wav)));
  wv->set_bounds(Rect{0, 0, kWidth, kWaveHeight});
  auto* layer = static_cast<gui::AnnotationLayer*>(
      root->add(std::make_unique<gui::AnnotationLayer>(&wav)));
  layer->set_bounds(Rect{0, 0, kWidth, kWaveHeight});
  auto* play_btn = static_cast<Button*>(root->add(std::make_unique<Button>("Play")));
  play_btn->set_bounds(Rect{4, kTransportY, 56, kTransportH});
  auto* pause_btn = static_cast<Button*>(root->add(std::make_unique<Button>("Pause")));
  pause_btn->set_bounds(Rect{64, kTransportY, 56, kTransportH});
  auto* stop_btn = static_cast<Button*>(root->add(std::make_unique<Button>("Stop")));
  stop_btn->set_bounds(Rect{124, kTransportY, 56, kTransportH});
  auto* seek = static_cast<Slider*>(
      root->add(std::make_unique<Slider>(0, total > 0 ? static_cast<int>(total) : 1)));
  seek->set_bounds(Rect{188, kTransportY, 180, kTransportH});
  auto* label = static_cast<Label*>(root->add(std::make_unique<Label>("00:00 / 00:00")));
  label->set_bounds(Rect{376, kTransportY + 4, 100, 16});

  gui::App app(std::move(root));
  auto* pr = static_cast<PlayerRoot*>(app.root());
  pr->waveform = wv;
  pr->layer = layer;
  pr->seek = seek;
  pr->time_label = label;

  // Widget callbacks never touch playback state directly — they post.
  gui::RasterSurface surface(kWidth, kHeight);
  surface.fill_rect(Rect{0, 0, kWidth, kHeight}, gui::colors::white);
  auto post_action = [&app](int action, std::int64_t data = 0) {
    Message m;
    m.type = MessageType::User;
    m.user_int = action;
    m.user_data = data;
    app.queue().post(m);
  };
  play_btn->set_on_click([&] { post_action(kActPlay); });
  pause_btn->set_on_click([&] { post_action(kActPause); });
  stop_btn->set_on_click([&] { post_action(kActStop); });
  seek->set_on_change([&](int v) { post_action(kActSeek, v); });

  // ---- optional initial annotation load ----
  if (!load_path.empty()) {
    const auto lst = load_annotations(load_path, *layer);
    if (!lst.ok()) {
      std::cerr << "player: " << lst.message() << "\n";
      return 1;
    }
    std::cout << "  loaded " << layer->size() << " annotations from " << load_path << "\n";
  }
  // Interactive w/l fall back to a sidecar next to the wav.
  const std::string ann_path = save_path.empty() ? (wav_path + ".ann.txt") : save_path;

#ifdef OA_SAMPLE_HAVE_AUDIOIO
  std::unique_ptr<DeviceFeed> feed;
  if (device_ok) {
    feed = std::make_unique<DeviceFeed>(&device, wav, &pr->playing_flag(),
                                        &pr->feed_cursor(),
                                        &pr->device_failed_flag());
    feed->start();
  }
#endif

  auto state_line = [&] {
    const int64_t f = pr->current_frame();
    if (pr->device_failed()) {
      return std::string("DEVICE ERROR (write failed)  pos=") + fmt_time(f, rate) +
             " (frame " + std::to_string(f) + ")  playback stopped";
    }
    return std::string(pr->is_playing() ? "playing" : "paused ") + "  pos=" +
           fmt_time(f, rate) + " (frame " + std::to_string(f) + ")" +
           "  annots=" + std::to_string(layer->size());
  };

  if (window) {
    // ---- interactive window -------------------------------------------------
    // run_x11 owns the event loop on this thread. The tick hook fires on that
    // same thread every iteration and posts Timer messages (~30 Hz) so the
    // wall-clock playhead repaints in real time — the message queue has no
    // mutex, so this hook is the only sanctioned posting path outside dispatch
    // (DeviceFeed stays atomic-only, still safe).
    int64_t last_post_ms = 0;
    auto tick = [&] {
      const int64_t now = steady_ms();
      if (now - last_post_ms >= 33) {
        last_post_ms = now;
        app.queue().post(Message{MessageType::Timer});
      }
    };
    std::cout << "  [window] interactive window (" << kWidth << "x" << kHeight
              << "): Space = play/pause, mouse for buttons/seek/annotate, "
                 "? toggles the key-help overlay, close the window to finish\n";
    const auto wst = gui::run_x11(app, "OpenAudio player", kWidth, kHeight, tick);
    if (!wst.ok()) {
      std::cerr << "player: --window: " << wst.message() << "\n";
#ifdef OA_SAMPLE_HAVE_AUDIOIO
      if (feed) feed->stop_and_join();
      if (device_ok) {
        device.drain();
        device.release();
      }
#endif
      return 1;
    }
    std::cout << "  [window] session ended — " << state_line() << "\n";
  } else if (demo) {
    // ---- scripted, deterministic run (fake clock) ----
    int64_t fake_now = 1000;
    pr->set_time_provider([&fake_now] { return fake_now; });

    auto click = [&](Point p) {
      app.queue().post(Message{MessageType::MouseDown, p});
      app.queue().post(Message{MessageType::MouseUp, p});
      app.step(surface);  // widget handles press/release; its callback posts
      app.step(surface);  // the action message — dispatched next round
    };
    auto tick = [&](int64_t advance_ms) {
      fake_now += advance_ms;
      app.queue().post(Message{MessageType::Timer});
      app.step(surface);
    };

    std::cout << "  [demo] scripted run with a fake clock\n";
    tick(0);
    std::cout << "  start:     " << state_line() << "\n";
    click(Point{32, kTransportY + 12});  // Play
    std::cout << "  play:      " << state_line() << "\n";
    tick(1500);
    std::cout << "  +1.5s:     " << state_line() << "\n";
    click(Point{278, kTransportY + 12});  // seek slider middle
    std::cout << "  seek 50%:  " << state_line() << "\n";
    click(Point{100, 10});  // annotate on the waveform
    std::cout << "  annotate:  " << state_line() << "\n";
    tick(1000);
    std::cout << "  +1.0s:     " << state_line() << "\n";
    click(Point{92, kTransportY + 12});  // Pause
    std::cout << "  pause:     " << state_line() << "\n";
    tick(2000);
    std::cout << "  +2.0s:     " << state_line() << "  (frozen while paused)\n";
    click(Point{152, kTransportY + 12});  // Stop
    std::cout << "  stop:      " << state_line() << "\n";

    if (!out_path.empty()) {
      if (write_ppm(out_path, surface)) {
        std::cout << "  frame written: " << out_path << "\n";
      } else {
        std::cerr << "  NOTE: cannot write '" << out_path << "'\n";
      }
    }
  } else {
    // ---- interactive: one stdin command per line ----
    std::cout << "  commands: p=play u=pause s=stop k <sec>=seek"
                 " a <sec>=annotate r=remove-last t=tick"
                 " w=save l=load q=quit\n";
    std::string line;
    while (std::getline(std::cin, line)) {
      if (line.empty()) continue;
      const char cmd = line[0];
      if (cmd == 'q') break;
      // Numeric arguments are validated, not atoi'd: "k abc" used to seek
      // to 0, an overflowing value was UB, and negatives were silently
      // dropped — all three now answer with an error line
      // (review-2026-12.md P2).
      long long arg = 0;
      bool arg_ok = false;
      if (cmd == 'k' || cmd == 'a') {
        const char* num = line.c_str() + 1;
        while (*num == ' ') ++num;
        errno = 0;
        char* endp = nullptr;
        const long long v = std::strtoll(num, &endp, 10);
        while (*endp == ' ') ++endp;
        if (endp == num || *endp != '\0') {
          std::cout << "  ? '" << cmd << "' needs a plain seconds value "
                       "(integer), e.g. '" << cmd << " 12'\n";
          continue;
        }
        if (errno == ERANGE || v < 0) {
          std::cout << "  ? '" << cmd << "' needs a non-negative seconds "
                       "value in range\n";
          continue;
        }
        arg = v;
        arg_ok = true;
      }
      switch (cmd) {
        case 'p':
          post_action(kActPlay);
          break;
        case 'u':
          post_action(kActPause);
          break;
        case 's':
          post_action(kActStop);
          break;
        case 'k':
          if (arg_ok) post_action(kActSeek, static_cast<int64_t>(arg) * rate);
          break;
        case 'a':
          if (arg_ok) post_action(kActAnnotate, static_cast<int64_t>(arg) * rate);
          break;
        case 'r':
          post_action(kActRemoveLast);
          break;
        case 't':
          app.queue().post(Message{MessageType::Timer});
          break;
        case 'w': {
          const auto sst = save_annotations(ann_path, *layer);
          std::cout << (sst.ok()
                            ? "  saved " + std::to_string(layer->size()) +
                                  " annotations to " + ann_path
                            : std::string("  save failed: ") + sst.message())
                    << "\n";
          break;
        }
        case 'l': {
          const auto lst = load_annotations(ann_path, *layer);
          if (lst.ok()) {
            std::cout << "  loaded " << layer->size() << " annotations from "
                      << ann_path << "\n";
          } else {
            std::cout << "  " << lst.message()
                      << " (keeping current annotations)\n";
          }
          break;
        }
        default:
          std::cout << "  ? unknown command '" << cmd << "'\n";
          continue;
      }
      app.step(surface);
      std::cout << "  " << state_line() << "\n";
    }
  }

  // ---- teardown ----
#ifdef OA_SAMPLE_HAVE_AUDIOIO
  if (feed) feed->stop_and_join();
  if (device_ok) {
    device.drain();
    device.release();
  }
#endif

  // ---- optional annotation save ----
  int rc = 0;
  if (!save_path.empty()) {
    const auto sst = save_annotations(save_path, *layer);
    if (!sst.ok()) {
      std::cerr << "player: " << sst.message() << "\n";
      rc = 1;
    } else {
      std::cout << "  annotations saved: " << save_path << " (" << layer->size()
                << ")\n";
    }
  }

  std::cout << (demo ? "player demo OK\n" : "player: bye\n");
  return rc;
}