# Homebrew formula template for OpenAudio.
#
# For a tap: create github.com/wangqiqi/homebrew-tap, copy this file to
# Formula/openaudio.rb, and fill in the release tarball sha256
# (`shasum -a 256 openaudio-1.7.0.tar.gz`). Bump url/sha256 with each
# release; the version line tracks the tag. Note: the v1.7.0 tarball itself
# predates the 1.7.0 CMake project() bump (frozen by the tag), so binaries
# built from it report 1.5.0 — self-consistency resumes from the next tag.
class Openaudio < Formula
  desc "OpenCV-style C++17 speech/audio library (in-tree dsp, stable C API)"
  homepage "https://github.com/wangqiqi/OpenAudio"
  url "https://github.com/wangqiqi/OpenAudio/archive/refs/tags/v1.7.0.tar.gz"
  sha256 "37a089d56ad92df6a4feaf1045a64ae9320cb3c15935a8ee5aedf6d824615993"
  license "MIT"
  version "1.7.0"

  depends_on "cmake" => :build

  def install
    # The default module list; CoreAudio is provided by macOS itself.
    system "cmake", "-S", ".", "-B", "build",
                    "-DBUILD_OA_TESTS=OFF",
                    "-DBUILD_OA_SAMPLES=OFF",
                    "-DBUILD_OA_BENCH=OFF",
                    "-DOPENAUDIO_BUILD_LIST=core,dsp,audiocodecs,features,analysis,capi",
                    *std_cmake_args
    system "cmake", "--install", "build"
  end

  test do
    (testpath/"test.cpp").write <<~CPP
      #include <oa/core/core.hpp>
      int main() { return oa::getNumThreads() == 1 ? 0 : 1; }
    CPP
    system ENV.cxx, "-std=c++17", "test.cpp", "-I#{include}",
                    "-L#{lib}", "-loa_core", "-o", "test"
    system "./test"
  end
end
