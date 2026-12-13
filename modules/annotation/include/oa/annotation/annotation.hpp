#pragma once

// oa::annotation — built-in speech / audio annotation.
//
// Umbrella header. The data model (Document / Tier / Interval) lives in
// types.hpp; format readers/writers:
//   formats/json.hpp      — native JSON v2 (+ v1 line-format compat)
//   formats/textgrid.hpp  — Praat TextGrid long/short read, long write
//   formats/rttm.hpp      — NIST RTTM (speaker turns)
//   formats/ctm.hpp       — NIST CTM (word timestamps)
//   io.hpp                — extension-dispatched load/save entry points

#include <oa/annotation/types.hpp>
#include <oa/annotation/io.hpp>
#include <oa/annotation/formats/json.hpp>
#include <oa/annotation/formats/textgrid.hpp>
#include <oa/annotation/formats/rttm.hpp>
#include <oa/annotation/formats/ctm.hpp>