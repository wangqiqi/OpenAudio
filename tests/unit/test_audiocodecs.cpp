#include <oa/audiocodecs/audiocodecs.hpp>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <algorithm>
#include <string>
#include <vector>

#ifndef OA_TESTDATA_DIR
#define OA_TESTDATA_DIR ""
#endif

static int g_failures = 0;
#define CHECK(cond)                                                                          \
  do {                                                                                       \
    if (!(cond)) {                                                                           \
      std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << " " << #cond << std::endl;      \
      ++g_failures;                                                                          \
    }                                                                                        \
  } while (0)

namespace {

// Build a minimal in-memory RIFF/WAVE file for decode tests.
std::vector<std::uint8_t> make_wav_bytes(std::uint16_t audio_format, std::uint32_t fmt_size,
                                         std::uint16_t bits_per_sample,
                                         const std::vector<std::uint8_t>& pcm) {
  std::vector<std::uint8_t> out;
  const std::uint32_t riff_size = 4 + (8 + fmt_size) + (8 + static_cast<std::uint32_t>(pcm.size()));
  out.reserve(12 + 8 + fmt_size + 8 + pcm.size());
  const char riff_id[4] = {'R', 'I', 'F', 'F'};
  const char wave_id[4] = {'W', 'A', 'V', 'E'};
  const char fmt_id[4] = {'f', 'm', 't', ' '};
  const char data_id[4] = {'d', 'a', 't', 'a'};
  out.insert(out.end(), riff_id, riff_id + 4);
  out.push_back(static_cast<std::uint8_t>(riff_size));
  out.push_back(static_cast<std::uint8_t>(riff_size >> 8));
  out.push_back(static_cast<std::uint8_t>(riff_size >> 16));
  out.push_back(static_cast<std::uint8_t>(riff_size >> 24));
  out.insert(out.end(), wave_id, wave_id + 4);
  out.insert(out.end(), fmt_id, fmt_id + 4);
  for (int i = 0; i < 4; ++i) {
    out.push_back(static_cast<std::uint8_t>((fmt_size >> (8 * i)) & 0xFF));
  }
  // Base 16-byte fmt fields (little-endian assembly).
  const std::uint16_t channels = 1;
  const std::uint32_t rate = 8000;
  const std::uint16_t block_align = static_cast<std::uint16_t>(channels * (bits_per_sample / 8));
  const std::uint32_t byte_rate = rate * block_align;
  auto u16 = [&](std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v));
    out.push_back(static_cast<std::uint8_t>(v >> 8));
  };
  auto u32 = [&](std::uint32_t v) {
    for (int i = 0; i < 4; ++i) {
      out.push_back(static_cast<std::uint8_t>((v >> (8 * i)) & 0xFF));
    }
  };
  u16(audio_format);
  u16(channels);
  u32(rate);
  u32(byte_rate);
  u16(block_align);
  u16(bits_per_sample);
  if (fmt_size == 40) {
    // WAVE_FORMAT_EXTENSIBLE extension: cbSize=22, valid bits, channel mask,
    // SubFormat GUID (first two bytes carry the effective format code).
    u16(22);               // cbSize
    u16(bits_per_sample);  // valid bits
    u32(4);                // channel mask (mono)
    u16(1);                // SubFormat placeholder — patch via patch_subformat_code
    const std::uint8_t guid_tail[14] = {0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80,
                                        0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71};
    out.insert(out.end(), guid_tail, guid_tail + 14);
  }
  out.insert(out.end(), data_id, data_id + 4);
  const std::uint32_t data_size = static_cast<std::uint32_t>(pcm.size());
  for (int i = 0; i < 4; ++i) {
    out.push_back(static_cast<std::uint8_t>((data_size >> (8 * i)) & 0xFF));
  }
  out.insert(out.end(), pcm.begin(), pcm.end());
  return out;
}

void patch_subformat_code(std::vector<std::uint8_t>& wav, std::uint16_t code) {
  // SubFormat code sits at offset 12 (RIFF) + 8 (fmt hdr) + 16 (base) + 2+2+4 = 44.
  wav[44] = static_cast<std::uint8_t>(code & 0xFF);
  wav[45] = static_cast<std::uint8_t>(code >> 8);
}

void put_u24(std::vector<std::uint8_t>& v, std::int32_t x) {
  const std::uint32_t u = static_cast<std::uint32_t>(x) & 0xFFFFFFu;
  v.push_back(static_cast<std::uint8_t>(u));
  v.push_back(static_cast<std::uint8_t>(u >> 8));
  v.push_back(static_cast<std::uint8_t>(u >> 16));
}

void test_wav_24bit() {
  std::vector<std::uint8_t> pcm;
  put_u24(pcm, 0);
  put_u24(pcm, 8388607);    // max positive
  put_u24(pcm, -8388608);   // min negative
  put_u24(pcm, 12345);
  const auto wav = make_wav_bytes(1, 16, 24, pcm);
  auto buf = oa::audiocodecs::decodeMemory(wav.data(), wav.size(), ".wav");
  CHECK(buf.ok());
  if (!buf.ok()) {
    return;
  }
  CHECK(buf->num_frames() == 4);
  CHECK(buf->sample_rate() == 8000);
  CHECK(std::fabs(buf->data()[0]) < 1e-9f);
  CHECK(std::fabs(buf->data()[1] - 8388607.f / 8388608.f) < 1e-6f);
  CHECK(std::fabs(buf->data()[2] + 1.f) < 1e-6f);
  CHECK(std::fabs(buf->data()[3] - 12345.f / 8388608.f) < 1e-6f);
}

void test_wav_extensible_pcm16() {
  std::vector<std::uint8_t> pcm;
  const std::int16_t s0 = 3276;
  const std::int16_t s1 = -3276;
  pcm.push_back(static_cast<std::uint8_t>(s0 & 0xFF));
  pcm.push_back(static_cast<std::uint8_t>((s0 >> 8) & 0xFF));
  pcm.push_back(static_cast<std::uint8_t>(s1 & 0xFF));
  pcm.push_back(static_cast<std::uint8_t>((s1 >> 8) & 0xFF));
  auto wav = make_wav_bytes(0xFFFE, 40, 16, pcm);
  patch_subformat_code(wav, 1);  // PCM
  auto buf = oa::audiocodecs::decodeMemory(wav.data(), wav.size(), ".wav");
  CHECK(buf.ok());
  if (!buf.ok()) {
    return;
  }
  CHECK(buf->num_frames() == 2);
  CHECK(std::fabs(buf->data()[0] - 3276.f / 32768.f) < 1e-6f);
  CHECK(std::fabs(buf->data()[1] + 3276.f / 32768.f) < 1e-6f);
}

void test_wav_extensible_float32() {
  std::vector<std::uint8_t> pcm(8);
  const float v0 = 0.25f;
  const float v1 = -0.5f;
  std::memcpy(pcm.data(), &v0, 4);
  std::memcpy(pcm.data() + 4, &v1, 4);
  auto wav = make_wav_bytes(0xFFFE, 40, 32, pcm);
  patch_subformat_code(wav, 3);  // IEEE float
  auto buf = oa::audiocodecs::decodeMemory(wav.data(), wav.size(), ".wav");
  CHECK(buf.ok());
  if (!buf.ok()) {
    return;
  }
  CHECK(buf->num_frames() == 2);
  CHECK(buf->data()[0] == 0.25f);
  CHECK(buf->data()[1] == -0.5f);
}

void test_wav_extensible_rejects() {
  std::vector<std::uint8_t> pcm = {0x00, 0x00, 0x00, 0x00};

  // Unknown SubFormat code must be rejected.
  auto wav_bad_code = make_wav_bytes(0xFFFE, 40, 16, pcm);
  patch_subformat_code(wav_bad_code, 0x0055);  // not PCM/float
  auto buf1 = oa::audiocodecs::decodeMemory(wav_bad_code.data(), wav_bad_code.size(), ".wav");
  CHECK(!buf1.ok());

  // EXTENSIBLE with a truncated (16-byte) fmt chunk must be rejected.
  auto wav_bad_size = make_wav_bytes(0xFFFE, 16, 16, pcm);
  auto buf2 = oa::audiocodecs::decodeMemory(wav_bad_size.data(), wav_bad_size.size(), ".wav");
  CHECK(!buf2.ok());
}

void test_format_detection() {
  using FF = oa::audiocodecs::FileFormat;
  // Extension mapping (case-insensitive, path or bare extension).
  CHECK(oa::audiocodecs::format_from_extension("a/b/song.MP3") == FF::kMp3);
  CHECK(oa::audiocodecs::format_from_extension("x.WaV") == FF::kWav);
  CHECK(oa::audiocodecs::format_from_extension("x.ogg") == FF::kOggVorbis);
  CHECK(oa::audiocodecs::format_from_extension("x.OGA") == FF::kOggVorbis);
  CHECK(oa::audiocodecs::format_from_extension("x.flac") == FF::kFlac);
  CHECK(oa::audiocodecs::format_from_extension("x.opus") == FF::kOpus);
  CHECK(oa::audiocodecs::format_from_extension("no_ext") == FF::kUnknown);
  CHECK(oa::audiocodecs::format_from_extension("x.txt") == FF::kUnknown);

  // Magic-byte sniffing.
  const auto wav = make_wav_bytes(1, 16, 16, std::vector<std::uint8_t>(4, 0x00));
  CHECK(oa::audiocodecs::sniff_format(wav.data(), wav.size()) == FF::kWav);
  const std::uint8_t id3[10] = {'I', 'D', '3', 3, 0, 0, 0, 0, 0, 0};
  CHECK(oa::audiocodecs::sniff_format(id3, sizeof(id3)) == FF::kMp3);
  const std::uint8_t sync[4] = {0xFF, 0xFB, 0x90, 0x00};
  CHECK(oa::audiocodecs::sniff_format(sync, sizeof(sync)) == FF::kMp3);
  std::uint8_t ogg_vorbis[40] = {'O', 'g', 'g', 'S', 0};
  ogg_vorbis[28] = 0x01;
  std::memcpy(ogg_vorbis + 29, "vorbis", 6);
  CHECK(oa::audiocodecs::sniff_format(ogg_vorbis, sizeof(ogg_vorbis)) == FF::kOggVorbis);
  std::uint8_t ogg_opus[40] = {'O', 'g', 'g', 'S', 0};
  std::memcpy(ogg_opus + 28, "OpusHead", 8);
  CHECK(oa::audiocodecs::sniff_format(ogg_opus, sizeof(ogg_opus)) == FF::kOpus);
  const std::uint8_t flac[4] = {'f', 'L', 'a', 'C'};
  CHECK(oa::audiocodecs::sniff_format(flac, sizeof(flac)) == FF::kFlac);
  const std::uint8_t junk[8] = {1, 2, 3, 4, 5, 6, 7, 8};
  CHECK(oa::audiocodecs::sniff_format(junk, sizeof(junk)) == FF::kUnknown);
  CHECK(oa::audiocodecs::sniff_format(nullptr, 0) == FF::kUnknown);
}

void test_decode_memory_dispatch() {
  // Guardrails: empty/null input is InvalidArg, never a crash.
  auto e0 = oa::audiocodecs::decodeMemory(nullptr, 0, ".wav");
  CHECK(!e0.ok());
  CHECK(e0.status().code() == oa::StatusCode::InvalidArg);

  // Unrecognized bytes with no usable hint: InvalidArg.
  const std::uint8_t junk[6] = {1, 2, 3, 4, 5, 6};
  auto junk_buf = oa::audiocodecs::decodeMemory(junk, sizeof(junk), "");
  CHECK(!junk_buf.ok());
  CHECK(junk_buf.status().code() == oa::StatusCode::InvalidArg);

  // Sniffing wins over a wrong hint: WAV bytes tagged ".mp3" still decode.
  const auto wav = make_wav_bytes(1, 16, 16, std::vector<std::uint8_t>(4, 0x00));
  auto buf = oa::audiocodecs::decodeMemory(wav.data(), wav.size(), ".mp3");
  CHECK(buf.ok());
  if (buf.ok()) {
    CHECK(buf->num_frames() == 2);
    CHECK(buf->sample_rate() == 8000);
  }
}

}  // namespace

int main() {
  oa::AudioBuffer buf(320, oa::AudioFormat{16000, 1});
  for (int i = 0; i < buf.num_frames(); ++i) {
    buf.data()[i] = 0.25f * std::sin(2.f * 3.14159265f * 440.f * i / 16000.f);
  }

  const std::string path = "oa_test_roundtrip.wav";
  auto st = oa::audiocodecs::write(path, buf);
  CHECK(st.ok());

  auto loaded = oa::audiocodecs::read(path);
  CHECK(loaded.ok());
  CHECK(loaded->sample_rate() == 16000);
  CHECK(loaded->num_channels() == 1);
  CHECK(loaded->num_frames() == buf.num_frames());

  double err = 0.0;
  for (int i = 0; i < buf.num_frames(); ++i) {
    err += std::fabs(loaded->data()[i] - buf.data()[i]);
  }
  err /= buf.num_frames();
  CHECK(err < 1e-3);
  std::remove(path.c_str());

  // 24-bit PCM write + read roundtrip (max quantization error is 1 LSB).
  {
    const std::string path24 = "oa_test_roundtrip24.wav";
    auto st24 = oa::audiocodecs::write(path24, buf, oa::audiocodecs::EncodeParams{24});
    CHECK(st24.ok());
    auto loaded24 = oa::audiocodecs::read(path24);
    CHECK(loaded24.ok());
    double err24 = 0.0;
    for (int i = 0; i < buf.num_frames(); ++i) {
      err24 += std::fabs(loaded24->data()[i] - buf.data()[i]);
    }
    err24 /= buf.num_frames();
    CHECK(err24 < 2e-7);
    std::remove(path24.c_str());
  }

  // In-memory decode paths: 24-bit PCM + WAVE_FORMAT_EXTENSIBLE.
  test_wav_24bit();
  test_wav_extensible_pcm16();
  test_wav_extensible_float32();
  test_wav_extensible_rejects();

  // Format dispatch skeleton: detection + error contract.
  test_format_detection();
  test_decode_memory_dispatch();

  // File-level two-level dispatch: unknown extension falls back to sniffing.
  {
    const auto wav_payload = make_wav_bytes(1, 16, 16, std::vector<std::uint8_t>(8, 0x00));
    const std::string sniff_path = "oa_test_sniff.dat";
    {
      std::ofstream ofs(sniff_path, std::ios::binary);
      ofs.write(reinterpret_cast<const char*>(wav_payload.data()),
                static_cast<std::streamsize>(wav_payload.size()));
    }
    auto via_sniff = oa::audiocodecs::read(sniff_path);
    CHECK(via_sniff.ok());
    if (via_sniff.ok()) {
      CHECK(via_sniff->num_frames() == 4);
      CHECK(via_sniff->sample_rate() == 8000);
    }
    std::remove(sniff_path.c_str());

    const std::string junk_path = "oa_test_junk.xyz";
    {
      std::ofstream ofs(junk_path, std::ios::binary);
      ofs << "definitely not audio";
    }
    auto junk = oa::audiocodecs::read(junk_path);
    CHECK(!junk.ok());
    CHECK(junk.status().code() == oa::StatusCode::InvalidArg);
    std::remove(junk_path.c_str());
  }

  if (OA_TESTDATA_DIR[0] != '\0') {
    const std::string tone = std::string(OA_TESTDATA_DIR) + "/synthetic/tone_440_16k_mono.wav";
    auto fixture = oa::audiocodecs::read(tone);
    CHECK(fixture.ok());
    CHECK(fixture->sample_rate() == 16000);
    CHECK(fixture->num_frames() > 0);

    // sample.mp3 is a near-silent demux smoke fixture (ffmpeg volumedetect:
    // max -91 dB, 2026-12-19) — assert container facts, not audio content.
    // Content-level assertions live on the generated tone fixture below.
    const std::string mp3 = std::string(OA_TESTDATA_DIR) + "/formats/sample.mp3";
    auto mp3_buf = oa::audiocodecs::read(mp3);
    CHECK(mp3_buf.ok());  // TASK-250: dr_mp3 decode live
    if (mp3_buf.ok()) {
      CHECK(mp3_buf->sample_rate() == 44100);
      CHECK(mp3_buf->num_channels() == 1);
      // Raw MPEG frames as counted by the pinned dr_mp3 (2026-12-19 probe).
      CHECK(mp3_buf->num_frames() == 44100);
    }

    // Generated audible tone (PD, ffmpeg sine lavfi @ 96 kbps): content-level
    // decode assertions, frozen against the pinned fixture (SHA256SUMS).
    {
      const std::string tone =
          std::string(OA_TESTDATA_DIR) + "/formats/tone_440_44100_mono.mp3";
      auto tone_buf = oa::audiocodecs::read(tone);
      CHECK(tone_buf.ok());
      if (tone_buf.ok()) {
        CHECK(tone_buf->sample_rate() == 44100);
        CHECK(tone_buf->num_channels() == 1);
        CHECK(tone_buf->num_frames() == 44100);
        float peak = 0.f;
        bool all_zero = true;
        for (int i = 0; i < tone_buf->num_frames(); ++i) {
          const float v = tone_buf->data()[i];
          if (std::fabs(v) > peak) {
            peak = std::fabs(v);
          }
          if (v != 0.f) {
            all_zero = false;
          }
        }
        CHECK(!all_zero);
        CHECK(peak > 0.05f);
        CHECK(peak < 1.5f);
      }
    }

    // In-memory path on the same fixture: sniff -> mp3 decoder end to end.
    {
      std::ifstream mp3_file(mp3, std::ios::binary);
      std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(mp3_file)),
                                      std::istreambuf_iterator<char>());
      CHECK(!bytes.empty());
      auto mem_buf = oa::audiocodecs::decodeMemory(bytes.data(), bytes.size(), ".mp3");
      CHECK(mem_buf.ok());
      if (mem_buf.ok()) {
        CHECK(mem_buf->sample_rate() == 44100);
        CHECK(mem_buf->num_channels() == 1);
      }
    }

    // Malformed MP3 (ID3 header + garbage body): clean Status, message set.
    {
      std::vector<std::uint8_t> bad = {'I', 'D', '3', 3, 0, 0, 0, 0, 0, 0};
      bad.insert(bad.end(), 200, 0xAB);
      auto bad_buf = oa::audiocodecs::decodeMemory(bad.data(), bad.size(), ".mp3");
      CHECK(!bad_buf.ok());
      CHECK(!bad_buf.status().message().empty());
    }

    // sample.ogg is another near-silent demux smoke fixture (max -91 dB) —
    // container facts only; content assertions on the generated tone below.
    const std::string ogg = std::string(OA_TESTDATA_DIR) + "/formats/sample.ogg";
    auto ogg_buf = oa::audiocodecs::read(ogg);
    CHECK(ogg_buf.ok());  // TASK-251: stb_vorbis decode live
    if (ogg_buf.ok()) {
      CHECK(ogg_buf->sample_rate() == 44100);
      CHECK(ogg_buf->num_channels() == 1);
      CHECK(ogg_buf->num_frames() == 44100);
    }

    // Generated audible tone (PD, ffmpeg libvorbis -q:a 4), frozen values
    // from the 2026-12-19 stb_vorbis probe.
    {
      const std::string tone =
          std::string(OA_TESTDATA_DIR) + "/formats/tone_440_44100_mono.ogg";
      auto tone_buf = oa::audiocodecs::read(tone);
      CHECK(tone_buf.ok());
      if (tone_buf.ok()) {
        CHECK(tone_buf->sample_rate() == 44100);
        CHECK(tone_buf->num_channels() == 1);
        CHECK(tone_buf->num_frames() == 44100);
        float peak = 0.f;
        bool all_zero = true;
        for (int i = 0; i < tone_buf->num_frames(); ++i) {
          const float v = tone_buf->data()[i];
          if (std::fabs(v) > peak) {
            peak = std::fabs(v);
          }
          if (v != 0.f) {
            all_zero = false;
          }
        }
        CHECK(!all_zero);
        CHECK(peak > 0.05f);
        CHECK(peak < 1.5f);
      }
    }

    // Malformed Ogg (magic + garbage body): clean Status, message set.
    {
      std::vector<std::uint8_t> bad_ogg = {'O', 'g', 'g', 'S', 0};
      bad_ogg.insert(bad_ogg.end(), 200, 0x21);
      auto bad_buf = oa::audiocodecs::decodeMemory(bad_ogg.data(), bad_ogg.size(), "");
      CHECK(!bad_buf.ok());
      CHECK(!bad_buf.status().message().empty());
    }

#ifdef OA_HAVE_FLAC
    // FLAC is lossless: decode of the generated fixture must match the
    // source WAV bit-exactly (same float scaling as the WAV PCM paths).
    {
      const std::string src =
          std::string(OA_TESTDATA_DIR) + "/synthetic/tone_440_16k_mono.wav";
      const std::string flac =
          std::string(OA_TESTDATA_DIR) + "/formats/tone_440_16k_mono.flac";
      auto wav_buf = oa::audiocodecs::read(src);
      auto flac_buf = oa::audiocodecs::read(flac);
      CHECK(wav_buf.ok());
      CHECK(flac_buf.ok());
      if (wav_buf.ok() && flac_buf.ok()) {
        CHECK(flac_buf->sample_rate() == wav_buf->sample_rate());
        CHECK(flac_buf->num_channels() == wav_buf->num_channels());
        CHECK(flac_buf->num_frames() == wav_buf->num_frames());
        const int n = flac_buf->num_frames() * flac_buf->num_channels();
        bool same = true;
        for (int i = 0; i < n; ++i) {
          if (flac_buf->data()[i] != wav_buf->data()[i]) {
            same = false;
            break;
          }
        }
        CHECK(same);
      }

      // Malformed FLAC (magic + garbage body): clean Status, message set.
      std::vector<std::uint8_t> bad_flac = {'f', 'L', 'a', 'C'};
      bad_flac.insert(bad_flac.end(), 200, 0x66);
      auto bad_buf = oa::audiocodecs::decodeMemory(bad_flac.data(), bad_flac.size(), "");
      CHECK(!bad_buf.ok());
      CHECK(!bad_buf.status().message().empty());
    }

    // TASK-254: FLAC encode roundtrip must be bit-exact for 16-bit PCM
    // (same symmetric 2^(bps-1) scaling on both sides).
    {
      const std::string src =
          std::string(OA_TESTDATA_DIR) + "/synthetic/tone_440_16k_mono.wav";
      auto src_buf = oa::audiocodecs::read(src);
      CHECK(src_buf.ok());
      if (src_buf.ok()) {
        const std::string out = "oa_test_roundtrip.flac";
        auto st = oa::audiocodecs::write(out, *src_buf);
        CHECK(st.ok());
        auto back = oa::audiocodecs::read(out);
        CHECK(back.ok());
        if (back.ok()) {
          CHECK(back->sample_rate() == src_buf->sample_rate());
          CHECK(back->num_channels() == src_buf->num_channels());
          CHECK(back->num_frames() == src_buf->num_frames());
          const int n = back->num_frames() * back->num_channels();
          bool same = true;
          for (int i = 0; i < n; ++i) {
            if (back->data()[i] != src_buf->data()[i]) {
              same = false;
              break;
            }
          }
          CHECK(same);
        }
        std::remove(out.c_str());

        // Invalid FLAC bit depth: clean Status, message set.
        auto bad_bits =
            oa::audiocodecs::write("oa_test_bad.flac", *src_buf, oa::audiocodecs::EncodeParams{8});
        CHECK(!bad_bits.ok());
        CHECK(!bad_bits.message().empty());
      }
    }
#endif  // OA_HAVE_FLAC

#ifdef OA_HAVE_OPUS
    // Opus always decodes at 48 kHz (lossy). The 440 Hz tone must survive:
    // zero-crossing frequency within ±10%, amplitude in a frozen range.
    {
      const std::string opus_path =
          std::string(OA_TESTDATA_DIR) + "/formats/tone_440_44100_mono.opus";
      auto opus_buf = oa::audiocodecs::read(opus_path);
      CHECK(opus_buf.ok());
      if (opus_buf.ok()) {
        CHECK(opus_buf->sample_rate() == 48000);
        CHECK(opus_buf->num_channels() == 1);
        // Exact via granule trim: last-page granule 48312 - pre-skip 312
        // (pinned fixture + encoder settings, 2026-12-19 probe).
        CHECK(opus_buf->num_frames() == 48000);
        float peak = 0.f;
        bool all_zero = true;
        int crossings = 0;
        float prev = opus_buf->data()[0];
        for (int i = 1; i < opus_buf->num_frames(); ++i) {
          const float v = opus_buf->data()[i];
          if ((v >= 0.f) != (prev >= 0.f)) {
            ++crossings;
          }
          if (std::fabs(v) > peak) {
            peak = std::fabs(v);
          }
          if (v != 0.f) {
            all_zero = false;
          }
          prev = v;
        }
        CHECK(!all_zero);
        CHECK(peak > 0.05f);
        CHECK(peak < 1.5f);
        const double secs = static_cast<double>(opus_buf->num_frames()) / 48000.0;
        const double freq = static_cast<double>(crossings) / 2.0 / secs;
        CHECK(freq > 396.0 && freq < 484.0);  // 440 Hz ±10%
      }

      // Malformed Opus (OggS header + OpusHead magic + garbage body):
      // clean Status, message set.
      std::vector<std::uint8_t> bad_opus = {'O', 'g', 'g', 'S', 0};
      bad_opus.insert(bad_opus.end(), 200, 0x77);
      const std::uint8_t head[8] = {'O', 'p', 'u', 's', 'H', 'e', 'a', 'd'};
      bad_opus.insert(bad_opus.end(), head, head + 8);
      auto bad_buf = oa::audiocodecs::decodeMemory(bad_opus.data(), bad_opus.size(), "");
      CHECK(!bad_buf.ok());
      CHECK(!bad_buf.status().message().empty());
    }

    // TASK-255: Opus encode roundtrip (lossy; frozen thresholds: exact
    // 16k->48k x3 frame count, 440 Hz +/-10% via zero crossings, SNR > 20 dB
    // against an in-test linear reference, RMS within +/-30% of reference).
    {
      const std::string src =
          std::string(OA_TESTDATA_DIR) + "/synthetic/tone_440_16k_mono.wav";
      auto src_buf = oa::audiocodecs::read(src);
      CHECK(src_buf.ok());
      if (src_buf.ok()) {
        const std::string out = "oa_test_roundtrip.opus";
        auto st = oa::audiocodecs::write(out, *src_buf);
        CHECK(st.ok());
        auto back = oa::audiocodecs::read(out);
        CHECK(back.ok());
        if (back.ok()) {
          CHECK(back->sample_rate() == 48000);
          CHECK(back->num_channels() == 1);
          // 16000 -> 48000 is an exact x3: granule (312 + 3n) minus the
          // 312-sample pre-skip leaves exactly 3n frames.
          const int expect = src_buf->num_frames() * 3;
          CHECK(back->num_frames() == expect);

          float peak = 0.f;
          int crossings = 0;
          float prev = back->data()[0];
          double sig = 0.0, noise = 0.0, dec_sq = 0.0;
          for (int j = 0; j < back->num_frames(); ++j) {
            const float v = back->data()[j];
            if ((v >= 0.f) != (prev >= 0.f)) {
              ++crossings;
            }
            if (std::fabs(v) > peak) {
              peak = std::fabs(v);
            }
            prev = v;
            // Linear 3x reference: sample k/3 of the source, interpolated.
            const int si = j / 3;
            const float frac = static_cast<float>(j % 3) / 3.0f;
            const int i1 = std::min(si + 1, src_buf->num_frames() - 1);
            const float ref =
                src_buf->data()[si] * (1.0f - frac) + src_buf->data()[i1] * frac;
            const double d = static_cast<double>(v) - static_cast<double>(ref);
            sig += static_cast<double>(ref) * ref;
            dec_sq += static_cast<double>(v) * v;
            noise += d * d;
          }
          CHECK(peak > 0.05f);
          CHECK(peak < 1.5f);
          const double secs = static_cast<double>(back->num_frames()) / 48000.0;
          const double freq = static_cast<double>(crossings) / 2.0 / secs;
          CHECK(freq > 396.0 && freq < 484.0);
          CHECK(noise > 0.0);
          CHECK(10.0 * std::log10(sig / noise) > 20.0);
          const double rms_dec = std::sqrt(dec_sq / back->num_frames());
          const double rms_ref = std::sqrt(sig / back->num_frames());
          CHECK(rms_dec > 0.7 * rms_ref);
          CHECK(rms_dec < 1.3 * rms_ref);
        }
        std::remove(out.c_str());

        // Out-of-range bitrate: clean Status, message set.
        auto bad_br = oa::audiocodecs::write("oa_test_bad.opus", *src_buf,
                                             oa::audiocodecs::EncodeParams{16, 0});
        CHECK(!bad_br.ok());
        CHECK(!bad_br.message().empty());
      }
    }
#endif  // OA_HAVE_OPUS
  }

  // ── wav frame_layout: uint32 sample_rate narrowing to negative int ──────
  // libFuzzer SPIKE TASK-A: a WAV whose fmt.sample_rate has bit 31 set
  // (e.g. 0x80000000) narrows to a negative int in frame_layout and used to
  // slip past the `== 0` guard, crashing downstream. Both read() and
  // decodeMemory() share the validation — a clean Status, never a throw.
  {
    auto make_hostile_wav = []() {
      std::vector<std::uint8_t> w(46, 0);  // 44-byte header + 2 data bytes
      auto put32 = [&](std::size_t off, std::uint32_t v) {
        w[off] = static_cast<std::uint8_t>(v & 0xFF);
        w[off + 1] = static_cast<std::uint8_t>((v >> 8) & 0xFF);
        w[off + 2] = static_cast<std::uint8_t>((v >> 16) & 0xFF);
        w[off + 3] = static_cast<std::uint8_t>((v >> 24) & 0xFF);
      };
      auto put16 = [&](std::size_t off, std::uint16_t v) {
        w[off] = static_cast<std::uint8_t>(v & 0xFF);
        w[off + 1] = static_cast<std::uint8_t>((v >> 8) & 0xFF);
      };
      std::memcpy(w.data() + 0, "RIFF", 4);
      put32(4, 36);                    // riff_size (rest of file)
      std::memcpy(w.data() + 8, "WAVE", 4);
      std::memcpy(w.data() + 12, "fmt ", 4);
      put32(16, 16);                   // fmt chunk size
      put16(20, 1);                    // PCM
      put16(22, 1);                    // mono
      put32(24, 0x80000000u);          // sample_rate: bit 31 set -> negative int
      put32(28, 8000);                 // byte rate (ignored by the guard)
      put16(32, 1);                    // block align
      put16(34, 16);                   // bits per sample
      std::memcpy(w.data() + 36, "data", 4);
      put32(40, 2);                    // data_size
      return w;
    };
    const auto w = make_hostile_wav();

    auto mem = oa::audiocodecs::decodeMemory(w.data(), w.size(), ".wav");
    CHECK(!mem.ok());
    CHECK(mem.status().message().find("bad format") != std::string::npos);

    const std::string hostile = "oa_test_hostile_sr.wav";
    {
      std::ofstream ofs(hostile, std::ios::binary);
      ofs.write(reinterpret_cast<const char*>(w.data()),
                static_cast<std::streamsize>(w.size()));
    }
    auto file = oa::audiocodecs::read(hostile);
    CHECK(!file.ok());
    CHECK(file.status().message().find("bad format") != std::string::npos);
    std::remove(hostile.c_str());
    std::cout << "test_audiocodecs: hostile sample_rate rejected via Status (mem+file)"
              << std::endl;
  }

  if (g_failures) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "test_audiocodecs OK\n";
  return 0;
}
