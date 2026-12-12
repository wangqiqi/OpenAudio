#pragma once

/**
 * OpenAudio C API umbrella — stable entry for language bindings.
 *
 *   #include <oa/capi/oa.h>
 *
 * Pure C opaque-handle facade over the C++ modules. Bindings should use this
 * header only (not the C++ headers under modules).
 */

#include <oa/capi/oa_status.h>
#include <oa/capi/oa_audio.h>
#include <oa/capi/oa_codecs.h>
#include <oa/capi/oa_dsp.h>
#include <oa/capi/oa_features.h>
#include <oa/capi/oa_analysis.h>
#include <oa/capi/oa_ops.h>
