// Bundle MANIFEST loader + license admission policy (see bundle.hpp).

#include <oa/dnn/bundle.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <string>

namespace oa {
namespace dnn {
namespace {

std::string trim(const std::string& s) {
  const auto begin = s.find_first_not_of(" \t\r\n");
  if (begin == std::string::npos) {
    return {};
  }
  const auto end = s.find_last_not_of(" \t\r\n");
  return s.substr(begin, end - begin + 1);
}

std::string lower(const std::string& s) {
  std::string out = s;
  std::transform(out.begin(), out.end(), out.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return out;
}

void set_field(BundleManifest& m, const std::string& key, const std::string& value) {
  if (key == "schema_version") {
    m.schema_version = value;
  } else if (key == "name") {
    m.name = value;
  } else if (key == "license") {
    m.license = value;
  } else if (key == "source_url") {
    m.source_url = value;
  } else if (key == "attribution") {
    m.attribution = value;
  } else {
    m.extra.emplace_back(key, value);
  }
}

}  // namespace

std::string BundleManifest::get(const std::string& key) const {
  if (key == "schema_version") {
    return schema_version;
  }
  if (key == "name") {
    return name;
  }
  if (key == "license") {
    return license;
  }
  if (key == "source_url") {
    return source_url;
  }
  if (key == "attribution") {
    return attribution;
  }
  for (const auto& kv : extra) {
    if (kv.first == key) {
      return kv.second;
    }
  }
  return {};
}

StatusOr<std::string> BundleManifest::resolveInBundle(const std::string& bundle_dir,
                                                      const std::string& key) const {
  const std::string value = get(key);
  if (value.empty()) {
    return Status::error(StatusCode::InvalidArg,
                         "bundle: MANIFEST key '" + key + "' is missing or empty");
  }
  // Reject anything that is not a plain file name: absolute paths, path
  // separators, or a `..` component would let a crafted MANIFEST read or parse
  // files outside the bundle directory (FB-5).
  if (value.front() == '/' || value.front() == '\\') {
    return Status::error(StatusCode::InvalidArg,
                         "bundle: MANIFEST key '" + key + "' must be a file name, not an "
                         "absolute path: " + value);
  }
  if (value.find('/') != std::string::npos || value.find('\\') != std::string::npos) {
    return Status::error(StatusCode::InvalidArg,
                         "bundle: MANIFEST key '" + key + "' must be a file name, not a path: " +
                             value);
  }
  // A single "." component check: reject ".." whether it stands alone or as a
  // full component (the separator check above already blocks "a/../b").
  if (value == ".." || value == ".") {
    return Status::error(StatusCode::InvalidArg,
                         "bundle: MANIFEST key '" + key + "' is not a usable file name: " + value);
  }
  return StatusOr<std::string>(bundle_dir + "/" + value);
}

BundleLicensePolicy BundleLicensePolicy::defaultPolicy() {
  return BundleLicensePolicy(
      {"MIT", "Apache-2.0", "BSD-2-Clause", "BSD-3-Clause", "CC-BY-4.0"});
}

BundleLicensePolicy::BundleLicensePolicy(std::vector<std::string> allowed)
    : allowed_(std::move(allowed)) {}

bool BundleLicensePolicy::allows(const std::string& license) const {
  const std::string want = lower(trim(license));
  if (want.empty()) {
    return false;
  }
  return std::any_of(allowed_.begin(), allowed_.end(),
                     [&](const std::string& allowed) { return lower(allowed) == want; });
}

StatusOr<BundleManifest> loadBundleManifest(const std::string& bundle_dir) {
  const std::string path = bundle_dir + "/MANIFEST";
  std::ifstream ifs(path);
  if (!ifs) {
    return Status::error(StatusCode::IoError, "bundle: cannot open " + path);
  }
  BundleManifest manifest;
  std::string line;
  int line_no = 0;
  while (std::getline(ifs, line)) {
    ++line_no;
    const std::string trimmed = trim(line);
    if (trimmed.empty() || trimmed[0] == '#') {
      continue;
    }
    const auto eq = trimmed.find('=');
    if (eq == std::string::npos || eq == 0) {
      return Status::error(StatusCode::IoError,
                           "bundle: malformed MANIFEST line " + std::to_string(line_no) +
                               " (expected key = value)");
    }
    set_field(manifest, trim(trimmed.substr(0, eq)), trim(trimmed.substr(eq + 1)));
  }
  for (const char* key : {"schema_version", "name", "license"}) {
    if (manifest.get(key).empty()) {
      return Status::error(StatusCode::IoError,
                           std::string("bundle: MANIFEST missing required key '") + key +
                               "'");
    }
  }
  return manifest;
}

Status validateBundle(const BundleManifest& manifest, const BundleLicensePolicy& policy) {
  if (manifest.schema_version != "1") {
    return Status::error(StatusCode::InvalidArg,
                         "bundle: unsupported schema_version '" + manifest.schema_version +
                             "' (expected 1)");
  }
  if (manifest.name.empty() || manifest.license.empty()) {
    return Status::error(StatusCode::InvalidArg, "bundle: name and license are required");
  }
  if (!policy.allows(manifest.license)) {
    std::string allowed;
    for (const std::string& a : policy.allowed()) {
      allowed += (allowed.empty() ? "" : ", ") + a;
    }
    return Status::error(StatusCode::InvalidArg,
                         "bundle: license '" + manifest.license +
                             "' is not in the admission allowlist [" + allowed +
                             "] (default-reject policy)");
  }
  if (lower(manifest.license) == "cc-by-4.0" &&
      (manifest.source_url.empty() || manifest.attribution.empty())) {
    return Status::error(StatusCode::InvalidArg,
                         "bundle: CC-BY-4.0 weights require source_url and attribution "
                         "in the MANIFEST");
  }
  return Status::OK();
}

Status validateBundle(const BundleManifest& manifest) {
  return validateBundle(manifest, BundleLicensePolicy::defaultPolicy());
}

}  // namespace dnn
}  // namespace oa
