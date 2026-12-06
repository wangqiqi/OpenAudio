#include <oa/generation/generation.hpp>

namespace oa {
namespace generation {

StatusOr<AudioBuffer> generate(std::string_view /*prompt*/, const Options& /*options*/) {
  return Status::error(StatusCode::NotImplemented, "generation::generate not implemented");
}

}  // namespace generation
}  // namespace oa
