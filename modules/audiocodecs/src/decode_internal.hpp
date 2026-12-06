#pragma once

#include <oa/core/core.hpp>

#include <cstddef>
#include <cstdint>

namespace oa {
namespace audiocodecs {

StatusOr<AudioBuffer> decode_with_miniaudio(const std::uint8_t* data, std::size_t size);

}  // namespace audiocodecs
}  // namespace oa
