#include "deflate.hpp"

#include <algorithm>
#include <cstring>
#include <limits>

namespace oa {
namespace highgui {
namespace internal {
namespace {

constexpr std::int32_t kWindowBits = 15;
constexpr std::size_t kWindowSize = std::size_t{1} << kWindowBits;
constexpr std::size_t kWindowMask = kWindowSize - 1;
constexpr int kHashBits = 15;
constexpr std::size_t kHashSize = std::size_t{1} << kHashBits;
constexpr std::size_t kNone = static_cast<std::size_t>(-1);  // end of a hash chain
constexpr std::size_t kMinMatch = 3;
constexpr std::size_t kMaxMatch = 258;
constexpr int kMaxChain = 128;            // candidates examined per position
constexpr std::size_t kGoodLength = 8;    // a match this long waiting one position back quarters the search
constexpr std::size_t kNiceLength = 128;  // ... and one this long ends the search
constexpr std::size_t kMaxLazy = 16;      // no lazy step once the pending match is this long
// Bytes kept unparsed at the end of a piece: a match starting there runs to
// full length, and so does every position inside it (what zlib calls
// MIN_LOOKAHEAD).
constexpr std::size_t kLookahead = kMaxMatch + kMinMatch + 1;
constexpr std::size_t kTooFar = 4096;     // a 3-byte match further back costs more than it saves
constexpr std::size_t kBlockTokens = 32768;  // keeps a block's input under the 64 KiB a stored block holds

constexpr int kLitCodes = 286;
constexpr int kDistCodes = 30;
constexpr int kCodeLengthCodes = 19;
constexpr int kMaxCodeLen = 15;  // literal/length and distance alphabets
constexpr int kMaxClLen = 7;     // code-length alphabet
constexpr std::uint16_t kEndOfBlock = 256;

constexpr std::uint16_t kLenBase[29] = {3,  4,  5,  6,  7,  8,  9,  10,  11,  13,  15,  17,  19,  23, 27,
                                        31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr std::uint8_t kLenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                        2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr std::uint16_t kDistBase[30] = {1,    2,    3,    4,    5,    7,    9,    13,   17,   25,
                                         33,   49,   65,   97,   129,  193,  257,  385,  513,  769,
                                         1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr std::uint8_t kDistExtra[30] = {0, 0, 0,  0,  1,  1,  2,  2,  3,  3,  4,  4,  5,  5,  6,
                                         6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
// Order in which the code-length code lengths are sent.
constexpr std::uint8_t kClOrder[kCodeLengthCodes] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

// Largest code whose base is <= value.
int code_for(std::uint32_t value, const std::uint16_t* base, int n) {
  int lo = 0;
  int hi = n - 1;
  while (lo < hi) {
    const int mid = (lo + hi + 1) / 2;
    if (base[mid] <= value) {
      lo = mid;
    } else {
      hi = mid - 1;
    }
  }
  return lo;
}

std::uint32_t hash3(const std::uint8_t* p) {
  std::uint32_t h = (static_cast<std::uint32_t>(p[0]) << 16) | (static_cast<std::uint32_t>(p[1]) << 8) | p[2];
  h *= 2654435761u;
  return (h ^ (h >> kHashBits)) & (kHashSize - 1);
}

inline std::uint64_t load64(const std::uint8_t* p) {
  std::uint64_t v;
  std::memcpy(&v, p, sizeof(v));
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
  v = __builtin_bswap64(v);
#endif
  return v;
}

inline int ctz64(std::uint64_t x) {
#if defined(_MSC_VER)
  unsigned long index;
  _BitScanForward64(&index, x);
  return static_cast<int>(index);
#else
  return __builtin_ctzll(x);
#endif
}

// Length of the common prefix of a and b, at most `max` (8 bytes at a time).
std::size_t common_length(const std::uint8_t* a, const std::uint8_t* b, std::size_t max) {
  std::size_t n = 0;
  while (n + 8 <= max) {
    const std::uint64_t diff = load64(a + n) ^ load64(b + n);
    if (diff != 0) {
      return n + static_cast<std::size_t>(ctz64(diff)) / 8;
    }
    n += 8;
  }
  while (n < max && a[n] == b[n]) {
    ++n;
  }
  return n;
}

void adler32_update(std::uint32_t& adler, const std::uint8_t* data, std::size_t n) {
  std::uint32_t a = adler & 0xFFFFu;
  std::uint32_t b = adler >> 16;
  while (n > 0) {  // 5552 bytes is the most one pair of 32-bit accumulators can take
    const std::size_t k = std::min<std::size_t>(n, 5552);
    for (std::size_t i = 0; i < k; ++i) {
      a += data[i];
      b += a;
    }
    a %= 65521u;
    b %= 65521u;
    data += k;
    n -= k;
  }
  adler = (b << 16) | a;
}

/// Length-limited Huffman code lengths (package-merge): an optimal complete
/// code for the symbols with a nonzero frequency, 0 for the others.
void code_lengths(const std::uint32_t* freq, int n, int max_len, std::uint8_t* len) {
  std::fill(len, len + n, std::uint8_t{0});
  int leaves[kLitCodes];  // used symbols, least frequent first
  int m = 0;
  for (int s = 0; s < n; ++s) {
    if (freq[s] > 0) {
      leaves[m++] = s;
    }
  }
  if (m == 0) {
    return;
  }
  std::sort(leaves, leaves + m, [freq](int a, int b) {
    return freq[a] != freq[b] ? freq[a] < freq[b] : a < b;
  });
  if (m == 1) {
    len[leaves[0]] = 1;
    return;
  }

  struct Node {
    std::uint64_t weight;
    std::int32_t left;  // -1 marks a leaf, whose symbol is `right`
    std::int32_t right;
  };
  // Each level packages the previous list two by two and merges the packages
  // with the leaves; the first 2m-2 items of the last level are the code.
  std::vector<Node> nodes;
  std::vector<std::int32_t> items;
  std::vector<std::int32_t> next;
  const std::size_t keep = 2u * static_cast<std::size_t>(m) - 2;
  for (int level = 0; level < max_len; ++level) {
    next.clear();
    std::size_t leaf = 0;
    std::size_t pair = 0;
    for (;;) {  // until the list is long enough or both sources are used up
      const bool has_leaf = leaf < static_cast<std::size_t>(m);
      const bool has_pair = pair + 1 < items.size();
      if (!has_leaf && !has_pair) {
        break;
      }
      const std::uint64_t leaf_w = has_leaf ? freq[leaves[leaf]] : std::numeric_limits<std::uint64_t>::max();
      const std::uint64_t pair_w =
          has_pair ? nodes[static_cast<std::size_t>(items[pair])].weight +
                         nodes[static_cast<std::size_t>(items[pair + 1])].weight
                   : std::numeric_limits<std::uint64_t>::max();
      if (leaf_w <= pair_w) {
        nodes.push_back({leaf_w, -1, leaves[leaf]});
        ++leaf;
      } else {
        nodes.push_back({pair_w, items[pair], items[pair + 1]});
        pair += 2;
      }
      next.push_back(static_cast<std::int32_t>(nodes.size()) - 1);
      if (next.size() == keep) {
        break;
      }
    }
    items.swap(next);
  }
  std::vector<std::int32_t> stack(items.begin(), items.end());
  while (!stack.empty()) {
    const Node& node = nodes[static_cast<std::size_t>(stack.back())];
    stack.pop_back();
    if (node.left < 0) {
      ++len[node.right];
    } else {
      stack.push_back(node.left);
      stack.push_back(node.right);
    }
  }
}

/// A code with fewer than two symbols is incomplete, which decoders reject:
/// give an unused neighbour the same length so the code has two leaves.
void complete_single(std::uint8_t* len, int n) {
  int used = 0;
  int last = -1;
  for (int s = 0; s < n; ++s) {
    if (len[s] != 0) {
      ++used;
      last = s;
    }
  }
  if (used == 0) {
    len[0] = 1;
    len[1] = 1;
  } else if (used == 1) {
    len[last == 0 ? 1 : 0] = len[last];
  }
}

/// Canonical codes for a set of code lengths (RFC 1951 section 3.2.2).
void canonical_codes(const std::uint8_t* len, int n, std::uint16_t* code) {
  int count[kMaxCodeLen + 1] = {};
  for (int s = 0; s < n; ++s) {
    ++count[len[s]];
  }
  count[0] = 0;
  std::uint32_t next[kMaxCodeLen + 1] = {};
  std::uint32_t c = 0;
  for (int bits = 1; bits <= kMaxCodeLen; ++bits) {
    c = (c + static_cast<std::uint32_t>(count[bits - 1])) << 1;
    next[bits] = c;
  }
  for (int s = 0; s < n; ++s) {
    code[s] = len[s] != 0 ? static_cast<std::uint16_t>(next[len[s]]++) : 0;
  }
}

DeflateToken literal(std::uint8_t byte) {
  return DeflateToken{byte, 0, 0, 0};
}

DeflateToken match(std::size_t len, std::size_t dist) {
  const int lc = code_for(static_cast<std::uint32_t>(len), kLenBase, 29);
  const int dc = code_for(static_cast<std::uint32_t>(dist), kDistBase, kDistCodes);
  return DeflateToken{static_cast<std::uint16_t>(257 + lc), static_cast<std::uint16_t>(dc),
                      static_cast<std::uint16_t>(len - kLenBase[lc]),
                      static_cast<std::uint16_t>(dist - kDistBase[dc])};
}

/// Run-length encodes code lengths with the code-length alphabet (16-18).
void rle_lengths(const std::uint8_t* len, int n, std::vector<DeflateClSym>& out) {
  int i = 0;
  while (i < n) {
    const std::uint8_t value = len[i];
    int run = 1;
    while (i + run < n && len[i + run] == value) {
      ++run;
    }
    i += run;
    if (value == 0) {
      while (run > 0) {
        if (run < 3) {
          for (; run > 0; --run) {
            out.push_back({0, 0, 0});
          }
        } else if (run <= 10) {
          out.push_back({17, static_cast<std::uint8_t>(run - 3), 3});
          run = 0;
        } else {
          int k = std::min(run, 138);
          if (run - k == 1 || run - k == 2) {
            k = run - 3;  // leave the next code a run it can express
          }
          out.push_back({18, static_cast<std::uint8_t>(k - 11), 7});
          run -= k;
        }
      }
    } else {
      out.push_back({value, 0, 0});
      --run;
      while (run > 0) {
        if (run < 3) {
          for (; run > 0; --run) {
            out.push_back({value, 0, 0});
          }
        } else {
          const int k = std::min(run, 6);
          out.push_back({16, static_cast<std::uint8_t>(k - 3), 2});
          run -= k;
        }
      }
    }
  }
}

}  // namespace

Deflater::Deflater() : head_(kHashSize, -1), prev_(kWindowSize, -1) {
  out_.reserve(4096);
  out_.push_back(0x78);  // CMF: deflate, 32K window
  out_.push_back(0x9C);  // FLG: default level, check bits
}

std::size_t Deflater::insert(std::size_t pos) {
  const std::uint32_t h = hash3(window_.data() + pos);
  const std::size_t slot = pos & kWindowMask;
  const std::int32_t older = head_[h];
  prev_[slot] = older;
  head_[h] = static_cast<std::int32_t>(pos);
  return older >= 0 ? static_cast<std::size_t>(older) : kNone;
}

// The longest match for `pos`, nearest one among equals, within `chain`
// candidates. A short match close by must not hide a long one further back,
// so the budget is not cut while the search runs.
void Deflater::find(std::size_t pos, std::size_t candidate, int chain, std::size_t max_len,
                    std::size_t& len, std::size_t& dist) const {
  const std::uint8_t* const cur = window_.data() + pos;
  const std::size_t limit = pos > kWindowSize ? pos - kWindowSize : 0;  // inside the window only
  std::size_t best_len = kMinMatch - 1;
  std::size_t best = kNone;
  for (; candidate != kNone && candidate >= limit && chain > 0; --chain) {
    const std::uint8_t* const other = window_.data() + candidate;
    // One compare on the last byte of the current best rules most candidates
    // out. It is only read where the input has got that far: a candidate
    // whose match would run past the end cannot beat the best anyway.
    if (pos + best_len < window_.size() && other[best_len] == cur[best_len]) {
      const std::size_t l = common_length(other, cur, max_len);
      if (l > best_len) {
        best = candidate;
        best_len = l;
        if (l >= kNiceLength) {
          break;
        }
      }
    }
    const std::int32_t older = prev_[candidate & kWindowMask];
    candidate = older >= 0 ? static_cast<std::size_t>(older) : kNone;
  }
  if (best_len >= kMinMatch && !(best_len == kMinMatch && pos - best > kTooFar)) {
    len = best_len;
    dist = pos - best;
  } else {
    len = 0;
    dist = 0;
  }
}

// A whole window of input must stay in front of `pos_` — matches reach that
// far back — and every chain entry lives in the slot `pos & kWindowMask`, so
// the window may only move by whole window sizes: any other shift would move
// each entry to another slot and take the chains apart. Returns the shift.
std::size_t Deflater::slide() {
  const std::size_t shift = (pos_ - kWindowSize) & ~kWindowMask;
  window_.erase(window_.begin(), window_.begin() + static_cast<std::ptrdiff_t>(shift));
  for (std::int32_t& p : head_) {  // whatever left the window is out of reach
    p = p < static_cast<std::int32_t>(shift) ? -1 : p - static_cast<std::int32_t>(shift);
  }
  for (std::int32_t& p : prev_) {
    p = p < static_cast<std::int32_t>(shift) ? -1 : p - static_cast<std::int32_t>(shift);
  }
  pos_ -= shift;
  return shift;
}

void Deflater::process(std::size_t hash_limit, bool final) {
  const std::uint8_t* in = window_.data();
  std::size_t end = window_.size();
  // Positions that have all their bytes: where the chains may reach so far.
  std::size_t hashable = end >= kMinMatch ? end - (kMinMatch - 1) : 0;
  const auto emit_literal = [&](std::size_t p) {
    block_.push_back(in[p]);
    tokens_.push_back(literal(in[p]));
  };
  while (pos_ < hash_limit) {
    std::size_t cur_len = 0;
    std::size_t cur_dist = 0;
    const std::size_t head = insert(pos_);
    // A long match is already waiting one position back and will only be
    // given up for a longer one: not worth a full search.
    if (pending_len_ < kMaxLazy) {
      find(pos_, head, pending_len_ >= kGoodLength ? kMaxChain / 4 : kMaxChain,
           std::min(kMaxMatch, end - pos_), cur_len, cur_dist);
    }
    if (pending_ && pending_len_ != 0 && cur_len <= pending_len_) {
      tokens_.push_back(match(pending_len_, pending_dist_));  // the match at pos_-1
      extra_bits_ += kLenExtra[tokens_.back().sym - 257] + kDistExtra[tokens_.back().dist];
      block_.insert(block_.end(), in + pos_ - 1, in + pos_ - 1 + pending_len_);
      // The match starts at pos_-1 and covers pending_len_ bytes; pos_-1 and
      // pos_ are already in the chains, this adds the rest of them. Inside
      // the look-ahead a match never reaches a position without its bytes,
      // so only at the very end of the input is the run cut short.
      for (std::size_t p = pos_ + 1, stop = std::min(pos_ + pending_len_ - 1, hashable); p < stop; ++p) {
        insert(p);
      }
      pos_ += pending_len_ - 1;  // the first position after the match
      pending_ = false;
      pending_len_ = 0;
    } else {
      if (pending_) {
        emit_literal(pos_ - 1);
      }
      pending_ = true;
      pending_len_ = cur_len;
      pending_dist_ = cur_dist;
      ++pos_;
    }
    // Blocks are cut by symbol count alone, so they do not depend on how
    // the input was split between calls.
    if (tokens_.size() >= kBlockTokens) {
      flush_block(false);
    }
    // A window to spare behind the parse: its front goes, what is still
    // unparsed stays, and nothing the matches may refer to is dropped.
    if (pos_ >= 2 * kWindowSize) {
      const std::size_t shift = slide();
      in = window_.data();
      end -= shift;
      hash_limit -= shift;
      hashable -= shift;
    }
  }
  if (!final) {
    return;
  }
  // What is left cannot start a match: the literal held back, if any, then
  // the last bytes, of which no three have been hashed.
  if (pending_) {
    emit_literal(pos_ - 1);
    pending_ = false;
    pending_len_ = 0;
  }
  for (; pos_ < end; ++pos_) {
    emit_literal(pos_);
  }
}

void Deflater::append(const std::uint8_t* data, std::size_t n) {
  if (n == 0) {
    return;
  }
  window_.insert(window_.end(), data, data + n);
  adler32_update(adler_, data, n);
  // A position needs all three of its bytes, and a match found at it the
  // kLookahead bytes that may follow: only the part before this is parsed now.
  const std::size_t end = window_.size();
  process(end > kLookahead ? end - kLookahead : 0, false);
}

std::vector<std::uint8_t> Deflater::finish() {
  const std::size_t end = window_.size();
  process(end >= kMinMatch ? end - (kMinMatch - 1) : 0, true);
  flush_block(true);
  align();
  out_.push_back(static_cast<std::uint8_t>(adler_ >> 24));
  out_.push_back(static_cast<std::uint8_t>(adler_ >> 16));
  out_.push_back(static_cast<std::uint8_t>(adler_ >> 8));
  out_.push_back(static_cast<std::uint8_t>(adler_));
  return std::move(out_);
}

void Deflater::put_bits(std::uint32_t value, int n) {
  bit_acc_ |= (static_cast<std::uint64_t>(value) & ((std::uint64_t{1} << n) - 1)) << bit_count_;
  bit_count_ += n;
  while (bit_count_ >= 8) {
    out_.push_back(static_cast<std::uint8_t>(bit_acc_));
    bit_acc_ >>= 8;
    bit_count_ -= 8;
  }
}

void Deflater::put_huff(std::uint16_t code, int len) {
  std::uint32_t reversed = 0;  // Huffman codes go most significant bit first
  for (int k = 0; k < len; ++k) {
    reversed |= static_cast<std::uint32_t>((code >> (len - 1 - k)) & 1u) << k;
  }
  put_bits(reversed, len);
}

void Deflater::align() {
  if (bit_count_ > 0) {
    put_bits(0, 8 - bit_count_);
  }
}

void Deflater::put_bytes(const std::uint8_t* data, std::size_t n) {
  out_.insert(out_.end(), data, data + n);
}

void Deflater::flush_block(bool final) {
  const std::size_t nbytes = block_.size();

  std::uint32_t lit_freq[kLitCodes] = {};
  std::uint32_t dist_freq[kDistCodes] = {};
  for (const DeflateToken& t : tokens_) {
    ++lit_freq[t.sym];
    if (t.sym > kEndOfBlock) {
      ++dist_freq[t.dist];
    }
  }
  ++lit_freq[kEndOfBlock];

  std::uint8_t lit_len[kLitCodes];
  std::uint8_t dist_len[kDistCodes];
  code_lengths(lit_freq, kLitCodes, kMaxCodeLen, lit_len);
  code_lengths(dist_freq, kDistCodes, kMaxCodeLen, dist_len);
  // A block of literals alone has no distance at all, a block holding just
  // the end-of-block symbol has one literal code: neither is a complete code.
  complete_single(lit_len, kLitCodes);
  complete_single(dist_len, kDistCodes);

  int hlit = kLitCodes;
  while (hlit > 257 && lit_len[hlit - 1] == 0) {
    --hlit;
  }
  int hdist = kDistCodes;
  while (hdist > 1 && dist_len[hdist - 1] == 0) {
    --hdist;
  }

  cls_.clear();
  rle_lengths(lit_len, hlit, cls_);
  rle_lengths(dist_len, hdist, cls_);
  std::uint32_t cl_freq[kCodeLengthCodes] = {};
  for (const DeflateClSym& c : cls_) {
    ++cl_freq[c.sym];
  }
  std::uint8_t cl_len[kCodeLengthCodes];
  code_lengths(cl_freq, kCodeLengthCodes, kMaxClLen, cl_len);
  complete_single(cl_len, kCodeLengthCodes);
  int hclen = kCodeLengthCodes;
  while (hclen > 4 && cl_len[kClOrder[hclen - 1]] == 0) {
    --hclen;
  }

  std::uint16_t lit_code[kLitCodes];
  std::uint16_t dist_code[kDistCodes];
  std::uint16_t cl_code[kCodeLengthCodes];
  canonical_codes(lit_len, kLitCodes, lit_code);
  canonical_codes(dist_len, kDistCodes, dist_code);
  canonical_codes(cl_len, kCodeLengthCodes, cl_code);

  // Price both block types (header bit included) and send the cheaper.
  std::uint64_t dynamic = 3 + 5 + 5 + 4 + 3u * static_cast<std::uint64_t>(hclen) + extra_bits_;
  for (const DeflateClSym& c : cls_) {
    dynamic += cl_len[c.sym] + c.nbits;
  }
  for (int s = 0; s < kLitCodes; ++s) {
    dynamic += static_cast<std::uint64_t>(lit_freq[s]) * lit_len[s];
  }
  for (int d = 0; d < kDistCodes; ++d) {
    dynamic += static_cast<std::uint64_t>(dist_freq[d]) * dist_len[d];
  }
  const std::uint64_t stored = 3 + (8 - bit_count_ % 8) % 8 + 32 + 8u * nbytes;

  if (stored < dynamic) {
    std::size_t off = 0;
    do {  // at least one, empty when the stream ends on a block boundary
      const std::size_t n = std::min<std::size_t>(nbytes - off, 65535);
      put_bits(off + n == nbytes && final ? 1u : 0u, 1);
      put_bits(0, 2);  // BTYPE 00: stored
      align();
      put_bits(static_cast<std::uint32_t>(n), 16);
      put_bits(static_cast<std::uint32_t>(~n) & 0xFFFFu, 16);
      put_bytes(block_.data() + off, n);
      off += n;
    } while (off < nbytes);
  } else {
    put_bits(final ? 1u : 0u, 1);
    put_bits(2, 2);  // BTYPE 10: dynamic Huffman
    put_bits(static_cast<std::uint32_t>(hlit - 257), 5);
    put_bits(static_cast<std::uint32_t>(hdist - 1), 5);
    put_bits(static_cast<std::uint32_t>(hclen - 4), 4);
    for (int k = 0; k < hclen; ++k) {
      put_bits(cl_len[kClOrder[k]], 3);
    }
    for (const DeflateClSym& c : cls_) {
      put_huff(cl_code[c.sym], cl_len[c.sym]);
      if (c.nbits != 0) {
        put_bits(c.extra, c.nbits);
      }
    }
    for (const DeflateToken& t : tokens_) {
      put_huff(lit_code[t.sym], lit_len[t.sym]);
      if (t.sym > kEndOfBlock) {
        put_bits(t.len_extra, kLenExtra[t.sym - 257]);
        put_huff(dist_code[t.dist], dist_len[t.dist]);
        put_bits(t.dist_extra, kDistExtra[t.dist]);
      }
    }
    put_huff(lit_code[kEndOfBlock], lit_len[kEndOfBlock]);
  }
  tokens_.clear();
  block_.clear();
  extra_bits_ = 0;
}

}  // namespace internal
}  // namespace highgui
}  // namespace oa
