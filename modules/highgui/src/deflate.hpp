#pragma once

// Internal DEFLATE (RFC 1951) encoder wrapped in a zlib stream (RFC 1950) —
// in-tree, no third-party code. LZ77 with hash chains and lazy matching,
// tuned like zlib's default level; one dynamic Huffman block per 32K
// symbols, or a stored block where that is smaller. Memory is bounded: a
// 32 KiB match window slides along the input, and apart from it only the
// symbols of the open block are kept.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace oa {
namespace highgui {
namespace internal {

// One LZ77 symbol: a literal byte, or a length code with its distance code.
struct DeflateToken {
  std::uint16_t sym;         // literal byte, or length code 257..285
  std::uint16_t dist;        // distance code 0..29 (length codes only)
  std::uint16_t len_extra;   // extra bits value of the length code
  std::uint16_t dist_extra;  // extra bits value of the distance code
};

// One symbol of the code-length alphabet (how a block header sends code lengths).
struct DeflateClSym {
  std::uint8_t sym;    // 0..18
  std::uint8_t extra;  // its extra bits value
  std::uint8_t nbits;  // how many extra bits it takes
};

class Deflater {
 public:
  Deflater();

  Deflater(const Deflater&) = delete;
  Deflater& operator=(const Deflater&) = delete;

  // Appends `n` bytes of input. Pieces of any size are accepted and need
  // not be kept afterwards: parsing stops a look-ahead short of the end and
  // resumes with the next piece, so the stream does not depend on how the
  // input is split.
  void append(const std::uint8_t* data, std::size_t n);

  // Closes the stream (final block, Adler-32) and returns it. Called once.
  std::vector<std::uint8_t> finish();

 private:
  std::size_t insert(std::size_t pos);
  void find(std::size_t pos, std::size_t candidate, int chain, std::size_t max_len,
            std::size_t& len, std::size_t& dist) const;
  std::size_t slide();  // drops what is out of reach from `window_`, returns how much
  void process(std::size_t hash_limit, bool final);  // parses up to `hash_limit`
  void flush_block(bool final);
  void put_bits(std::uint32_t value, int n);  // n <= 16, least significant bit first
  void put_huff(std::uint16_t code, int len);
  void align();  // pad with zero bits to the next byte
  void put_bytes(const std::uint8_t* data, std::size_t n);

  std::vector<std::uint8_t> window_;    // the most recent input: what matches may refer to
  std::vector<std::uint8_t> block_;     // input covered by the symbols of the open block
  std::vector<std::int32_t> head_;      // most recent window offset per hash, -1 when none
  std::vector<std::int32_t> prev_;      // previous offset with the same hash, by offset & window mask
  std::size_t pos_ = 0;                 // next window offset to parse
  bool pending_ = false;                // the literal at pos_-1 is not emitted yet
  std::size_t pending_len_ = 0;         // match held back for the lazy step, 0 when none
  std::size_t pending_dist_ = 0;
  std::vector<DeflateToken> tokens_;    // symbols of the open block
  std::uint64_t extra_bits_ = 0;        // extra bits carried by tokens_
  std::uint32_t adler_ = 1;             // Adler-32 of everything appended
  std::vector<std::uint8_t> out_;       // the zlib stream
  std::uint64_t bit_acc_ = 0;           // pending output bits, LSB first
  int bit_count_ = 0;
  std::vector<DeflateClSym> cls_;       // scratch for the block header
};

}  // namespace internal
}  // namespace highgui
}  // namespace oa
