// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// The test host's image files (ImageIO.h): PPM and PFM written and read back,
// files written by hand to check each format's layout, and the files that the
// reader refuses.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <sstream>
#include <stdexcept>
#include <string>

#include "ImageIO.h"
#include "harness.h"
#include "temp_dir.h"

using testhost::Components;
using testhost::Depth;
using testhost::ImageBuffer;

namespace {

using Pixel = std::array<float, 4>;

bool closeTo(const Pixel& a, const Pixel& b, float tolerance = 1e-6f) {
  for (size_t c = 0; c < 4; ++c)
    if (std::fabs(a[c] - b[c]) > tolerance)
      return false;
  return true;
}

std::string readFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream bytes;
  bytes << in.rdbuf();
  return bytes.str();
}

// Bytes of the given values, for the pixels of a PPM.
std::string raw(std::initializer_list<int> values) {
  std::string bytes;
  for (const int value : values) bytes += static_cast<char>(value);
  return bytes;
}

// A float's four bytes, least significant first or most significant first.
std::string floatBytes(float value, bool littleEndian) {
  std::uint32_t bits = 0;
  std::memcpy(&bits, &value, sizeof bits);
  std::string bytes(4, '\0');
  for (int i = 0; i < 4; ++i)
    bytes[littleEndian ? i : 3 - i] = static_cast<char>((bits >> (8 * i)) & 0xff);
  return bytes;
}

// The message of the std::runtime_error that f throws, or empty if f returns.
template <class F>
std::string thrownMessage(F&& f) {
  try {
    f();
  } catch (const std::runtime_error& e) {
    return e.what();
  }
  return {};
}

bool contains(const std::string& text, const std::string& part) {
  return text.find(part) != std::string::npos;
}

// A 3x2 float image whose pixels all differ, with values outside [0, 1] too.
std::shared_ptr<ImageBuffer> testImage(OfxRectI bounds = {0, 0, 3, 2}) {
  auto image = ImageBuffer::create(bounds, Components::RGBA, Depth::Float);
  for (int y = bounds.y1; y < bounds.y2; ++y)
    for (int x = bounds.x1; x < bounds.x2; ++x) {
      const float i = float(x - bounds.x1), j = float(y - bounds.y1);
      image->setPixel(x, y, {0.25f * i, 0.5f * j, 1.5f - i, 0.5f});
    }
  return image;
}

}  // namespace

// ---------------------------------------------------------------------------
// Writing and reading back
// ---------------------------------------------------------------------------

// PFM keeps every float value, including those outside [0, 1]. It has no alpha,
// so the alpha read back is 1.
TEST_CASE(a_pfm_keeps_the_float_values_of_each_pixel) {
  const tests::TempDir dir;
  const auto written = testImage();
  testhost::writeImage(dir / "image.pfm", *written);
  const auto read = testhost::readImage(dir / "image.pfm");
  CHECK(read->width() == 3);
  CHECK(read->height() == 2);
  for (int y = 0; y < 2; ++y)
    for (int x = 0; x < 3; ++x) {
      Pixel expected = written->pixel(x, y);
      expected[3] = 1;
      CHECK(closeTo(read->pixel(x, y), expected));
    }
}

// The PFM header gives the size and a negative scale for little-endian data,
// followed by three floats a pixel, the bottom row first.
TEST_CASE(a_pfm_is_written_bottom_row_first_in_little_endian_order) {
  const tests::TempDir dir;
  testhost::writeImage(dir / "image.pfm", *testImage());
  const std::string bytes = readFile(dir / "image.pfm");
  const std::string header = "PF\n3 2\n-1.0\n";
  CHECK(bytes.size() == header.size() + 3 * 2 * 3 * sizeof(float));
  CHECK(bytes.compare(0, header.size(), header) == 0);
  // The second pixel of the bottom row is (0.25, 0, 0.5).
  CHECK(bytes.compare(header.size() + 12, 4, floatBytes(0.25f, true)) == 0);
  CHECK(bytes.compare(header.size() + 20, 4, floatBytes(0.5f, true)) == 0);
}

// PPM stores 8 bits a channel, so values are rounded to the nearest 1/255 and
// clamped to [0, 1].
TEST_CASE(a_ppm_keeps_each_pixel_to_8_bits) {
  const tests::TempDir dir;
  const auto written = testImage();
  testhost::writeImage(dir / "image.ppm", *written);
  const auto read = testhost::readImage(dir / "image.ppm");
  CHECK(read->width() == 3);
  CHECK(read->height() == 2);
  for (int y = 0; y < 2; ++y)
    for (int x = 0; x < 3; ++x) {
      Pixel expected = written->pixel(x, y);
      for (int c = 0; c < 3; ++c) expected[c] = std::clamp(expected[c], 0.0f, 1.0f);
      expected[3] = 1;
      CHECK(closeTo(read->pixel(x, y), expected, 0.6f / 255));
    }
}

// PPM rows run top to bottom, so the top row of the image comes first.
TEST_CASE(a_ppm_is_written_top_row_first) {
  const tests::TempDir dir;
  auto image = ImageBuffer::create({0, 0, 1, 2}, Components::RGBA, Depth::Float);
  image->setPixel(0, 0, {0, 1, 0, 1});  // bottom: green
  image->setPixel(0, 1, {1, 0, 0, 1});  // top: red
  testhost::writeImage(dir / "image.ppm", *image);
  CHECK(readFile(dir / "image.ppm") == "P6\n1 2\n255\n" + raw({255, 0, 0, 0, 255, 0}));
}

// The file starts at the image's first pixel, wherever the bounds start.
TEST_CASE(an_image_is_written_from_its_bounds) {
  const tests::TempDir dir;
  const auto written = testImage({5, 7, 8, 9});
  testhost::writeImage(dir / "image.pfm", *written);
  const auto read = testhost::readImage(dir / "image.pfm");
  CHECK(read->bounds().x1 == 0 && read->bounds().y1 == 0);
  CHECK(read->width() == 3 && read->height() == 2);
  CHECK(closeTo(read->pixel(2, 1), {0.5f, 0.5f, -0.5f, 1}));
}

// Any extension but .pfm gives a PPM.
TEST_CASE(an_image_is_written_as_ppm_unless_its_extension_is_pfm) {
  const tests::TempDir dir;
  testhost::writeImage(dir / "image.img", *testImage());
  CHECK(readFile(dir / "image.img").compare(0, 3, "P6\n") == 0);
}

// ---------------------------------------------------------------------------
// Files written by hand
// ---------------------------------------------------------------------------

TEST_CASE(a_ppm_header_may_have_comments_and_any_maxval) {
  const tests::TempDir dir;
  const auto path = dir.write("image.ppm", "P6\n# written by hand\n2 1 # the size\n15\n" +
                                               raw({15, 0, 5, 3, 3, 3}));
  const auto image = testhost::readImage(path);
  CHECK(closeTo(image->pixel(0, 0), {1, 0, 1.0f / 3, 1}));
  CHECK(closeTo(image->pixel(1, 0), {0.2f, 0.2f, 0.2f, 1}));
}

TEST_CASE(a_ppm_is_read_top_row_first) {
  const tests::TempDir dir;
  const auto path =
      dir.write("image.ppm", "P6\n1 2\n255\n" + raw({255, 0, 0, 0, 255, 0}));
  const auto image = testhost::readImage(path);
  CHECK(closeTo(image->pixel(0, 1), {1, 0, 0, 1}));  // the top row, read first
  CHECK(closeTo(image->pixel(0, 0), {0, 1, 0, 1}));
}

// The sign of the scale in a PFM header gives the byte order: negative for
// little-endian, positive for big-endian. The rows run bottom to top.
TEST_CASE(a_pfm_is_read_in_the_byte_order_its_header_gives) {
  const tests::TempDir dir;
  for (const bool littleEndian : {true, false}) {
    std::string bytes = littleEndian ? "PF\n1 2\n-1.0\n" : "PF\n1 2\n1.0\n";
    for (const float value : {0.25f, 0.5f, 2.0f, 0.0f, 1.0f, -3.0f})
      bytes += floatBytes(value, littleEndian);
    const auto image = testhost::readImage(dir.write("image.pfm", bytes));
    CHECK(closeTo(image->pixel(0, 0), {0.25f, 0.5f, 2.0f, 1}));
    CHECK(closeTo(image->pixel(0, 1), {0.0f, 1.0f, -3.0f, 1}));
  }
}

// A greyscale PFM ("Pf") has one float a pixel, which goes to every channel
// but alpha.
TEST_CASE(a_greyscale_pfm_is_read_as_grey) {
  const tests::TempDir dir;
  const auto path = dir.write(
      "grey.pfm", "Pf\n2 1\n-1.0\n" + floatBytes(0.25f, true) + floatBytes(0.75f, true));
  const auto image = testhost::readImage(path);
  CHECK(closeTo(image->pixel(0, 0), {0.25f, 0.25f, 0.25f, 1}));
  CHECK(closeTo(image->pixel(1, 0), {0.75f, 0.75f, 0.75f, 1}));
}

// ---------------------------------------------------------------------------
// What the reader and writer refuse
// ---------------------------------------------------------------------------

TEST_CASE(the_reader_refuses_a_file_it_cannot_read) {
  const tests::TempDir dir;
  auto readError = [&](const std::string& bytes) {
    const auto path = dir.write("bad", bytes);
    return thrownMessage([&] { testhost::readImage(path); });
  };
  CHECK(contains(thrownMessage([&] { testhost::readImage(dir / "missing.ppm"); }),
                 "cannot open"));
  CHECK(contains(readError("P3\n1 1\n255\n0 0 0\n"), "unsupported format"));
  CHECK(contains(readError("P6\n0 4\n255\n"), "bad image size"));
  CHECK(contains(readError("P6\n4 -1\n255\n"), "bad image size"));
  CHECK(contains(readError("P6\n2 2\n255\n" + raw({1, 2, 3, 4, 5})),
                 "truncated image data"));
  CHECK(contains(readError("PF\n1 1\n-1.0\n" + floatBytes(1, true)),
                 "truncated image data"));
}

// The reader handles 8-bit PPM only. A maxval above 255 means two bytes a
// channel, and a maxval of 0 is no image at all, so the reader must refuse
// both rather than read pixels of the wrong values.
TEST_CASE(the_reader_refuses_a_ppm_maxval_outside_1_to_255) {
  const tests::TempDir dir;
  auto readError = [&](const std::string& bytes) {
    const auto path = dir.write("bad.ppm", bytes);
    return thrownMessage([&] { testhost::readImage(path); });
  };
  CHECK(!readError("P6\n1 1\n65535\n" + raw({255, 255, 128, 0, 0, 0})).empty());
  CHECK(!readError("P6\n1 1\n0\n" + raw({0, 0, 0})).empty());
}

TEST_CASE(the_writer_refuses_a_path_it_cannot_write) {
  const tests::TempDir dir;
  CHECK(contains(thrownMessage([&] {
                   testhost::writeImage(dir / "missing" / "image.ppm", *testImage());
                 }),
                 "cannot write"));
}

// ---------------------------------------------------------------------------
// Generated images
// ---------------------------------------------------------------------------

TEST_CASE(a_solid_image_has_one_colour) {
  const auto image = testhost::solidImage(3, 2, {0.1f, 0.2f, 0.3f, 0.4f});
  CHECK(image->width() == 3 && image->height() == 2);
  for (int y = 0; y < 2; ++y)
    for (int x = 0; x < 3; ++x) CHECK(closeTo(image->pixel(x, y), {0.1f, 0.2f, 0.3f, 0.4f}));
}

// Red runs from 0 to 1 across the image and green from 0 to 1 up it. An image
// one pixel wide or high has 0 in that direction.
TEST_CASE(a_ramp_image_runs_from_0_to_1_across_and_up) {
  const auto image = testhost::rampImage(5, 3);
  CHECK(closeTo(image->pixel(0, 0), {0, 0, 0.5f, 1}));
  CHECK(closeTo(image->pixel(4, 0), {1, 0, 0.5f, 1}));
  CHECK(closeTo(image->pixel(0, 2), {0, 1, 0.5f, 1}));
  CHECK(closeTo(image->pixel(2, 1), {0.5f, 0.5f, 0.5f, 1}));
  CHECK(closeTo(testhost::rampImage(1, 1)->pixel(0, 0), {0, 0, 0.5f, 1}));
}
