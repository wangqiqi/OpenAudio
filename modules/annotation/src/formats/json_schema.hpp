#pragma once

// Module-private JSON v2 schema mapping (TASK-328 split out of formats/json.cpp):
// the only layer that knows the annotation schema on top of the generic
// JSON value/parser. Not installed and not part of the public ABI: include
// from a module .cpp only.

#include <oa/annotation/types.hpp>
#include <oa/core/status.hpp>

#include <string>

#include "json_parser.hpp"

namespace oa {
namespace annotation {

Status document_to_json(const Document& doc, std::string& out);

Status json_to_document(const JValue& root, Document& doc);

}  // namespace annotation
}  // namespace oa