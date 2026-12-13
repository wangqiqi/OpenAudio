#pragma once

// oa::annotation — built-in speech / audio annotation.
//
// Umbrella header. The data model (Document / Tier / Interval) lives in
// types.hpp; format readers/writers are added incrementally:
//   formats/json.hpp      — native JSON v2 (+ v1 line-format compat)
//   formats/textgrid.hpp  — Praat TextGrid long/short read, long write
//   formats/rttm.hpp      — NIST RTTM
//   formats/ctm.hpp       — NIST CTM

#include <oa/annotation/types.hpp>