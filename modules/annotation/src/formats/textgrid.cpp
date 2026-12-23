// Praat TextGrid reader/writer for oa::annotation. Hand-rolled token
// scanner + recursive-descent parser (public format spec only — no GPL
// code). Reader: long + short form, IntervalTier + TextTier. Writer:
// long form only. The token scanner + parser live in textgrid_parser.hpp/.cpp
// (TASK-336 split).

#include <oa/annotation/formats/textgrid.hpp>

#include <oa_internal/atomic_write.hpp>

#include "textgrid_parser.hpp"

#include <fstream>
#include <iomanip>
#include <sstream>
#include <utility>
#include <vector>

namespace oa {
namespace annotation {

namespace {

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
