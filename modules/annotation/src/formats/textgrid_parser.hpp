#pragma once

// Module-private Praat TextGrid tokenizer + parser (TASK-336 split out of
// formats/textgrid.cpp). Not installed and not part of the public ABI:
// include from a module .cpp only. Hand-rolled token scanner +
// recursive-descent parser (public format spec only — no GPL code).

#include <oa/annotation/types.hpp>
#include <oa/core/status.hpp>

#include <cstddef>
#include <string>
#include <vector>

namespace oa {
namespace annotation {

// ---------------------------------------------------------------------------
// Tokenizer
// ---------------------------------------------------------------------------

struct Token {
  enum class Kind { Word, Number, String, Punct };
  Kind kind = Kind::Word;
  std::string text;  // Word / String (decoded) / Punct (single char)
  double num = 0.0;  // Number
};

Status tokenize(const std::string& s, std::vector<Token>& out);

// ---------------------------------------------------------------------------
// Parser
// ---------------------------------------------------------------------------

class TGParser {
 public:
  explicit TGParser(std::vector<Token> toks);

  Status parse(Document& doc);

 private:
  std::vector<Token> t_;
  std::size_t p_ = 0;

  const Token* peek() const;
  bool at_end() const;

  Status err(const std::string& msg) const;

  Status expect_word(const char* w);
  Status expect_punct(char c);
  Status expect_number(double& out);
  Status expect_string(std::string& out);
  bool accept_word(const char* w);
  bool at_item_or_end() const;

  Status parse_intervals(Tier& tier);
  Status parse_points(Tier& tier);
  Status parse_item(Document& built);
};

}  // namespace annotation
}  // namespace oa
