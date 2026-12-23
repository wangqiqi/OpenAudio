// Praat TextGrid reader/writer for oa::annotation. Hand-rolled token
// scanner + recursive-descent parser (public format spec only — no GPL
// code). Reader: long + short form, IntervalTier + TextTier. Writer:
// long form only.

#include <oa/annotation/formats/textgrid.hpp>

#include <oa_internal/atomic_write.hpp>

#include <cmath>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <utility>
#include <vector>

namespace oa {
namespace annotation {

namespace {

// ---------------------------------------------------------------------------
// Tokenizer
// ---------------------------------------------------------------------------

struct Token {
  enum class Kind { Word, Number, String, Punct };
  Kind kind = Kind::Word;
  std::string text;  // Word / String (decoded) / Punct (single char)
  double num = 0.0;  // Number
};

bool is_word_char(char c) {
  return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' ||
         c == '?' || c == '.' || c == '/' || c == '+' || c == '-';
}

bool looks_number(const std::string& w) {
  if (w.empty()) {
    return false;
  }
  const char c0 = w[0];
  if (!(std::isdigit(static_cast<unsigned char>(c0)) || c0 == '-' ||
        c0 == '.' || c0 == '+')) {
    return false;
  }
  char* endp = nullptr;
  const double v = std::strtod(w.c_str(), &endp);
  // "+inf"/"-inf"/"nan" scan as numbers to strtod; they would later leak
  // into TextGrid output as corrupt times (review-2026-12 S-1).
  return endp == w.c_str() + w.size() && std::isfinite(v);
}

Status tokenize(const std::string& s, std::vector<Token>& out) {
  out.clear();
  std::size_t i = 0;
  while (i < s.size()) {
    const char c = s[i];
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
      ++i;
      continue;
    }
    if (c == '"') {
      std::string str;
      ++i;
      bool closed = false;
      while (i < s.size()) {
        const char ch = s[i++];
        if (ch == '\\' && i < s.size()) {
          const char e = s[i++];
          switch (e) {
            case '"': str += '"'; break;
            case '\\': str += '\\'; break;
            case 'n': str += '\n'; break;
            case 'r': str += '\r'; break;
            case 't': str += '\t'; break;
            default: str += '\\'; str += e; break;  // permissive
          }
          continue;
        }
        if (ch == '"') {
          closed = true;
          break;
        }
        str += ch;
      }
      if (!closed) {
        return Status::error(StatusCode::InvalidArg,
                             "textgrid: unterminated quoted string");
      }
      Token t;
      t.kind = Token::Kind::String;
      t.text = std::move(str);
      out.push_back(std::move(t));
      continue;
    }
    if (c == '[' || c == ']' || c == ':' || c == '=' || c == '<' || c == '>') {
      Token t;
      t.kind = Token::Kind::Punct;
      t.text = std::string(1, c);
      out.push_back(std::move(t));
      ++i;
      continue;
    }
    const std::size_t start = i;
    while (i < s.size() && is_word_char(s[i])) {
      ++i;
    }
    const std::string word = s.substr(start, i - start);
    if (word.empty()) {
      // Not whitespace, not a quote, not one of the punct chars above,
      // and not a word char (e.g. '{' or ','): no token can be formed
      // here, and the loop must still make progress — without this
      // step any byte outside the TextGrid alphabet hangs the parser
      // in an unbounded token-vector growth (caught by the
      // test_fuzz_parsers guardrail, SPRINT-17 TASK-239).
      ++i;
      continue;
    }
    Token t;
    if (looks_number(word)) {
      t.kind = Token::Kind::Number;
      t.num = std::strtod(word.c_str(), nullptr);
    } else {
      t.kind = Token::Kind::Word;
      t.text = word;
    }
    out.push_back(std::move(t));
  }
  return Status::OK();
}

// ---------------------------------------------------------------------------
// Parser
// ---------------------------------------------------------------------------

class TGParser {
 public:
  explicit TGParser(std::vector<Token> toks) : t_(std::move(toks)) {}

  Status parse(Document& doc);

 private:
  std::vector<Token> t_;
  std::size_t p_ = 0;

  const Token* peek() const { return p_ < t_.size() ? &t_[p_] : nullptr; }
  bool at_end() const { return p_ >= t_.size(); }

  Status err(const std::string& msg) const {
    return Status::error(StatusCode::InvalidArg,
                         "textgrid: " + msg + " at token " +
                         std::to_string(p_));
  }

  Status expect_word(const char* w) {
    const Token* t = peek();
    if (t == nullptr || t->kind != Token::Kind::Word || t->text != w) {
      return err(std::string("expected '") + w + "'");
    }
    ++p_;
    return Status::OK();
  }

  Status expect_punct(char c) {
    const Token* t = peek();
    if (t == nullptr || t->kind != Token::Kind::Punct || t->text !=
                                                          std::string(1, c)) {
      return err(std::string("expected '") + c + "'");
    }
    ++p_;
    return Status::OK();
  }

  Status expect_number(double& out) {
    const Token* t = peek();
    if (t == nullptr || t->kind != Token::Kind::Number) {
      return err("expected a number");
    }
    out = t->num;
    ++p_;
    return Status::OK();
  }

  Status expect_string(std::string& out) {
    const Token* t = peek();
    if (t == nullptr || t->kind != Token::Kind::String) {
      return err("expected a quoted string");
    }
    out = t->text;
    ++p_;
    return Status::OK();
  }

  bool accept_word(const char* w) {
    const Token* t = peek();
    if (t != nullptr && t->kind == Token::Kind::Word && t->text == w) {
      ++p_;
      return true;
    }
    return false;
  }

  bool at_item_or_end() const {
    const Token* t = peek();
    return t == nullptr || (t->kind == Token::Kind::Word && t->text == "item");
  }

  // -- intervals (IntervalTier) -------------------------------------------

  Status parse_intervals(Tier& tier) {
    if (Status st = expect_word("intervals"); !st.ok()) {
      return st;
    }
    if (Status st = expect_punct(':'); !st.ok()) {
      return st;
    }
    std::vector<Interval> pending;
    const Token* next = peek();
    if (next != nullptr && next->kind == Token::Kind::Word &&
        next->text == "size") {
      // Long form: "size = N" then N blocks.
      ++p_;
      if (Status st = expect_punct('='); !st.ok()) {
        return st;
      }
      double n = 0;
      if (Status st = expect_number(n); !st.ok()) {
        return st;
      }
      for (double k = 0; k < n; ++k) {
        if (Status st = expect_word("intervals"); !st.ok()) {
          return st;
        }
        if (Status st = expect_punct('['); !st.ok()) {
          return st;
        }
        double idx = 0;
        if (Status st = expect_number(idx); !st.ok()) {
          return st;
        }
        if (Status st = expect_punct(']'); !st.ok()) {
          return st;
        }
        if (Status st = expect_punct(':'); !st.ok()) {
          return st;
        }
        Interval iv;
        if (Status st = expect_word("xmin"); !st.ok()) {
          return st;
        }
        if (Status st = expect_punct('='); !st.ok()) {
          return st;
        }
        if (Status st = expect_number(iv.start); !st.ok()) {
          return st;
        }
        if (Status st = expect_word("xmax"); !st.ok()) {
          return st;
        }
        if (Status st = expect_punct('='); !st.ok()) {
          return st;
        }
        if (Status st = expect_number(iv.end); !st.ok()) {
          return st;
        }
        if (Status st = expect_word("text"); !st.ok()) {
          return st;
        }
        if (Status st = expect_punct('='); !st.ok()) {
          return st;
        }
        if (Status st = expect_string(iv.label); !st.ok()) {
          return st;
        }
        pending.push_back(std::move(iv));
      }
    } else {
      // Short form: triples of (start end "text") until the next item.
      while (!at_item_or_end()) {
        Interval iv;
        if (Status st = expect_number(iv.start); !st.ok()) {
          return st;
        }
        if (Status st = expect_number(iv.end); !st.ok()) {
          return st;
        }
        if (Status st = expect_string(iv.label); !st.ok()) {
          return st;
        }
        pending.push_back(std::move(iv));
      }
    }
    tier.intervals = std::move(pending);  // validated at add_interval time
    return Status::OK();
  }

  // -- points (TextTier) ----------------------------------------------------

  Status parse_points(Tier& tier) {
    if (Status st = expect_word("points"); !st.ok()) {
      return st;
    }
    if (Status st = expect_punct(':'); !st.ok()) {
      return st;
    }
    std::vector<Interval> pending;
    const Token* next = peek();
    if (next != nullptr && next->kind == Token::Kind::Word &&
        next->text == "size") {
      ++p_;
      if (Status st = expect_punct('='); !st.ok()) {
        return st;
      }
      double n = 0;
      if (Status st = expect_number(n); !st.ok()) {
        return st;
      }
      for (double k = 0; k < n; ++k) {
        if (Status st = expect_word("points"); !st.ok()) {
          return st;
        }
        if (Status st = expect_punct('['); !st.ok()) {
          return st;
        }
        double idx = 0;
        if (Status st = expect_number(idx); !st.ok()) {
          return st;
        }
        if (Status st = expect_punct(']'); !st.ok()) {
          return st;
        }
        if (Status st = expect_punct(':'); !st.ok()) {
          return st;
        }
        Interval iv;
        if (Status st = expect_word("number"); !st.ok()) {
          return st;
        }
        if (Status st = expect_punct('='); !st.ok()) {
          return st;
        }
        if (Status st = expect_number(iv.start); !st.ok()) {
          return st;
        }
        iv.end = iv.start;
        if (Status st = expect_word("mark"); !st.ok()) {
          return st;
        }
        if (Status st = expect_punct('='); !st.ok()) {
          return st;
        }
        if (Status st = expect_string(iv.label); !st.ok()) {
          return st;
        }
        pending.push_back(std::move(iv));
      }
    } else {
      while (!at_item_or_end()) {
        Interval iv;
        if (Status st = expect_number(iv.start); !st.ok()) {
          return st;
        }
        iv.end = iv.start;
        if (Status st = expect_string(iv.label); !st.ok()) {
          return st;
        }
        pending.push_back(std::move(iv));
      }
    }
    tier.intervals = std::move(pending);
    return Status::OK();
  }

  // -- items -----------------------------------------------------------------

  Status parse_item(Document& built) {
    if (Status st = expect_word("item"); !st.ok()) {
      return st;
    }
    if (Status st = expect_punct('['); !st.ok()) {
      return st;
    }
    double idx = 0;
    if (Status st = expect_number(idx); !st.ok()) {
      return st;
    }
    if (Status st = expect_punct(']'); !st.ok()) {
      return st;
    }
    if (Status st = expect_punct(':'); !st.ok()) {
      return st;
    }
    if (Status st = expect_word("class"); !st.ok()) {
      return st;
    }
    if (Status st = expect_punct('='); !st.ok()) {
      return st;
    }
    std::string cls;
    if (Status st = expect_string(cls); !st.ok()) {
      return st;
    }

    Tier tier;
    if (cls == "IntervalTier") {
      tier.kind = TierKind::Span;
    } else if (cls == "TextTier") {
      tier.kind = TierKind::Point;
    } else {
      return Status::error(StatusCode::InvalidArg,
                           "textgrid: unsupported item class '" + cls +
                               "' (want IntervalTier/TextTier)");
    }

    if (Status st = expect_word("name"); !st.ok()) {
      return st;
    }
    if (Status st = expect_punct('='); !st.ok()) {
      return st;
    }
    if (Status st = expect_string(tier.name); !st.ok()) {
      return st;
    }
    // Per-tier bounds are informational; parse and ignore.
    if (Status st = expect_word("xmin"); !st.ok()) {
      return st;
    }
    if (Status st = expect_punct('='); !st.ok()) {
      return st;
    }
    double ignore = 0;
    if (Status st = expect_number(ignore); !st.ok()) {
      return st;
    }
    if (Status st = expect_word("xmax"); !st.ok()) {
      return st;
    }
    if (Status st = expect_punct('='); !st.ok()) {
      return st;
    }
    if (Status st = expect_number(ignore); !st.ok()) {
      return st;
    }

    if (tier.kind == TierKind::Span) {
      if (Status st = parse_intervals(tier); !st.ok()) {
        return st;
      }
    } else {
      if (Status st = parse_points(tier); !st.ok()) {
        return st;
      }
    }

    // Add the tier first, then its intervals (add_interval needs the tier
    // to exist and enforces sorted order + validity).
    const std::string tname = tier.name;
    std::vector<Interval> pending = std::move(tier.intervals);
    if (Status st = built.add_tier(std::move(tier)); !st.ok()) {
      return st;
    }
    for (Interval& iv : pending) {
      if (Status st = built.add_interval(tname, std::move(iv)); !st.ok()) {
        return Status::error(st.code(),
                             "textgrid: tier \"" + tname + "\": " +
                                 st.message());
      }
    }
    return Status::OK();
  }
};

Status TGParser::parse(Document& doc) {
  if (Status st = expect_word("File"); !st.ok()) {
    return st;
  }
  if (Status st = expect_word("type"); !st.ok()) {
    return st;
  }
  if (Status st = expect_punct('='); !st.ok()) {
    return st;
  }
  std::string filetype;
  if (Status st = expect_string(filetype); !st.ok()) {
    return st;
  }
  if (filetype != "ooTextFile") {
    return Status::error(StatusCode::InvalidArg,
                         "textgrid: File type must be \"ooTextFile\"");
  }
  if (Status st = expect_word("Object"); !st.ok()) {
    return st;
  }
  if (Status st = expect_word("class"); !st.ok()) {
    return st;
  }
  if (Status st = expect_punct('='); !st.ok()) {
    return st;
  }
  std::string objclass;
  if (Status st = expect_string(objclass); !st.ok()) {
    return st;
  }
  if (objclass != "TextGrid") {
    return Status::error(StatusCode::InvalidArg,
                         "textgrid: Object class must be \"TextGrid\"");
  }

  if (Status st = expect_word("xmin"); !st.ok()) {
    return st;
  }
  if (Status st = expect_punct('='); !st.ok()) {
    return st;
  }
  double xmin = 0;
  if (Status st = expect_number(xmin); !st.ok()) {
    return st;
  }
  if (Status st = expect_word("xmax"); !st.ok()) {
    return st;
  }
  if (Status st = expect_punct('='); !st.ok()) {
    return st;
  }
  double xmax = 0;
  if (Status st = expect_number(xmax); !st.ok()) {
    return st;
  }

  // tiers? <exists>
  if (Status st = expect_word("tiers?"); !st.ok()) {
    return st;
  }
  if (Status st = expect_punct('<'); !st.ok()) {
    return st;
  }
  if (Status st = expect_word("exists"); !st.ok()) {
    return st;
  }
  if (Status st = expect_punct('>'); !st.ok()) {
    return st;
  }

  if (Status st = expect_word("size"); !st.ok()) {
    return st;
  }
  if (Status st = expect_punct('='); !st.ok()) {
    return st;
  }
  double size = 0;
  if (Status st = expect_number(size); !st.ok()) {
    return st;
  }

  if (Status st = expect_word("item"); !st.ok()) {
    return st;
  }
  if (Status st = expect_punct('['); !st.ok()) {
    return st;
  }
  if (Status st = expect_punct(']'); !st.ok()) {
    return st;
  }
  if (Status st = expect_punct(':'); !st.ok()) {
    return st;
  }

  Document built;
  built.audio().duration_sec = (xmax > 0.0) ? xmax : 0.0;
  for (double k = 0; k < size; ++k) {
    if (Status st = parse_item(built); !st.ok()) {
      return st;
    }
  }
  if (!at_end()) {
    return err("trailing tokens after expected item count");
  }

  doc = std::move(built);
  return Status::OK();
}

// ---------------------------------------------------------------------------
// Writer helpers
// ---------------------------------------------------------------------------

std::string tg_escape(const std::string& in) {
  std::string out;
  out += '"';
  for (const char ch : in) {
    switch (ch) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (static_cast<unsigned char>(ch) < 0x20) {
          out += ' ';  // other control chars: flatten to space
        } else {
          out += ch;
        }
    }
  }
  out += '"';
  return out;
}

std::string tg_number(double v) {
  std::ostringstream ss;
  ss << std::setprecision(15) << v;
  return ss.str();
}

double document_duration(const Document& doc) {
  double dur = doc.audio().duration_sec;
  for (const Tier& tier : doc.tiers()) {
    for (const Interval& iv : tier.intervals) {
      if (iv.end > dur) {
        dur = iv.end;
      }
    }
  }
  return dur;
}

}  // namespace

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

Status save_textgrid(const std::string& path, const Document& doc) {
  const double dur = document_duration(doc);
  const auto& tiers = doc.tiers();

  std::string out;
  out += "File type = \"ooTextFile\"\n";
  out += "Object class = \"TextGrid\"\n";
  out += "\n";
  out += "xmin = 0\n";
  out += "xmax = " + tg_number(dur) + "\n";
  out += "tiers? <exists>\n";
  out += "size = " + std::to_string(tiers.size()) + "\n";
  out += "item []:\n";

  for (std::size_t i = 0; i < tiers.size(); ++i) {
    const Tier& tier = tiers[i];
    out += "    item [" + std::to_string(i + 1) + "]:\n";
    const bool points = (tier.kind == TierKind::Point);
    out += std::string("        class = ") +
           (points ? "\"TextTier\"\n" : "\"IntervalTier\"\n");
    out += "        name = " + tg_escape(tier.name) + "\n";
    out += "        xmin = 0\n";
    out += "        xmax = " + tg_number(dur) + "\n";
    out += std::string(points ? "        points: size = " : "        intervals: size = ") +
           std::to_string(tier.intervals.size()) + "\n";
    for (std::size_t j = 0; j < tier.intervals.size(); ++j) {
      const Interval& iv = tier.intervals[j];
      out += std::string(points ? "        points [" : "        intervals [") +
             std::to_string(j + 1) + "]:\n";
      if (points) {
        out += "            number = " + tg_number(iv.start) + "\n";
        out += "            mark = " + tg_escape(iv.label) + "\n";
      } else {
        out += "            xmin = " + tg_number(iv.start) + "\n";
        out += "            xmax = " + tg_number(iv.end) + "\n";
        out += "            text = " + tg_escape(iv.label) + "\n";
      }
    }
  }

  // Atomic replace — see internal/oa_internal/atomic_write.hpp.
  return internal::atomic_write_text(path, out, "save_textgrid");
}

Status load_textgrid(const std::string& path, Document& doc) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return Status::error(StatusCode::IoError,
                         "load_textgrid: cannot open '" + path + "'");
  }
  std::ostringstream ss;
  ss << in.rdbuf();
  const std::string content = ss.str();

  std::vector<Token> tokens;
  if (Status st = tokenize(content, tokens); !st.ok()) {
    return Status::error(StatusCode::InvalidArg,
                         "load_textgrid: '" + path + "': " + st.message());
  }

  TGParser parser(std::move(tokens));
  if (Status st = parser.parse(doc); !st.ok()) {
    return Status::error(st.code(),
                         "load_textgrid: '" + path + "': " + st.message());
  }
  return Status::OK();
}

}  // namespace annotation
}  // namespace oa