#pragma once

#include <oa/core/core.hpp>

#include <string>
#include <utility>
#include <vector>

namespace oa {
namespace dnn {

/// Parsed bundle MANIFEST: a text file of "key = value" lines with '#'
/// comments, living at <bundle_dir>/MANIFEST. Required keys: schema_version
/// ("1"), name, license; unknown keys are preserved in `extra` for forward
/// compatibility; known keys take the last duplicate.
struct BundleManifest {
  std::string schema_version;
  std::string name;
  std::string license;      /// SPDX-style id, checked against the policy
  std::string source_url;   /// provenance; required for CC-BY-4.0 weights
  std::string attribution;  /// credit line; required for CC-BY-4.0 weights
  std::vector<std::pair<std::string, std::string>> extra;

  /// Lookup across known and extra keys; empty string when absent.
  std::string get(const std::string& key) const;

  /// Resolve a MANIFEST-declared file (`key`) against `bundle_dir` as
  /// `<bundle_dir>/<value>`, rejecting anything that escapes the bundle: an
  /// empty value, an absolute path, a path separator (`/` or `\`), or a `..`
  /// component. Returns an error Status when the value is unsafe or absent, so
  /// callers never concatenate untrusted MANIFEST strings onto a filesystem path
  /// (FB-5). A plain file name (e.g. `encoder_model.onnx`) resolves cleanly.
  StatusOr<std::string> resolveInBundle(const std::string& bundle_dir,
                                        const std::string& key) const;
};

/// License admission for model-weight bundles: default-reject with an
/// explicit allowlist (owner decision 2026-12-19). The default allowlist is
/// MIT / Apache-2.0 / BSD-2-Clause / BSD-3-Clause / CC-BY-4.0; CC-BY-4.0
/// weights additionally require source_url + attribution in the MANIFEST.
/// CC-BY-NC, CPML and custom community licenses are never admitted.
class BundleLicensePolicy {
 public:
  static BundleLicensePolicy defaultPolicy();

  explicit BundleLicensePolicy(std::vector<std::string> allowed);

  /// Case-insensitive exact match against the allowlist; empty -> false.
  bool allows(const std::string& license) const;
  const std::vector<std::string>& allowed() const { return allowed_; }

 private:
  std::vector<std::string> allowed_;
};

/// Parse <bundle_dir>/MANIFEST. Missing file, a line without '=' or a
/// missing required key return a Status error.
StatusOr<BundleManifest> loadBundleManifest(const std::string& bundle_dir);

/// Validate schema version, license policy and (for CC-BY-4.0) attribution.
Status validateBundle(const BundleManifest& manifest, const BundleLicensePolicy& policy);
Status validateBundle(const BundleManifest& manifest);  /// defaultPolicy()

}  // namespace dnn
}  // namespace oa
