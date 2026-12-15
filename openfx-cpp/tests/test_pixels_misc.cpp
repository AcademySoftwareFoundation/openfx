// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// The vocabulary shared by hosts and plugins: pixel formats, the enums for
// contexts, fields and change reasons, the rect and
// point converters, the per-clip property names, status strings, the colour
// management styles and colourspaces, and the logger.

#include <ofxColour.h>
#include <ofxCore.h>
#include <ofxGPURender.h>
#include <ofxImageEffect.h>
#include <openfx/host/ofxPlugin.h>
#include <openfx/ofxColourspaces.h>
#include <openfx/ofxCoords.h>
#include <openfx/ofxEnums.h>
#include <openfx/ofxLog.h>
#include <openfx/ofxMisc.h>
#include <openfx/ofxPixels.h>
#include <openfx/ofxPropsMetadata.h>
#include <openfx/ofxStatusStrings.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "harness.h"
#include "log_capture.h"

using openfx::PixelComponents;
using openfx::PixelDepth;

TEST_CASE(pixels_name_each_depth_and_round_trip) {
  CHECK(std::string_view(openfx::pixelDepthName(PixelDepth::Byte)) == kOfxBitDepthByte);
  CHECK(std::string_view(openfx::pixelDepthName(PixelDepth::Short)) == kOfxBitDepthShort);
  CHECK(std::string_view(openfx::pixelDepthName(PixelDepth::Float)) == kOfxBitDepthFloat);
  CHECK(std::string_view(openfx::pixelDepthName(PixelDepth::Half)) == kOfxBitDepthHalf);
  CHECK(std::string_view(openfx::pixelDepthName(PixelDepth::None)) == kOfxBitDepthNone);
  for (PixelDepth depth : {PixelDepth::Byte, PixelDepth::Short, PixelDepth::Float,
                           PixelDepth::Half, PixelDepth::None})
    CHECK(openfx::pixelDepthFromName(openfx::pixelDepthName(depth)) == depth);
  CHECK(!openfx::pixelDepthFromName("").has_value());
  CHECK(!openfx::pixelDepthFromName("MyHostBitDepth").has_value());
}

TEST_CASE(pixels_name_each_component_layout_and_round_trip) {
  CHECK(std::string_view(openfx::pixelComponentsName(PixelComponents::RGBA)) ==
        kOfxImageComponentRGBA);
  CHECK(std::string_view(openfx::pixelComponentsName(PixelComponents::RGB)) ==
        kOfxImageComponentRGB);
  CHECK(std::string_view(openfx::pixelComponentsName(PixelComponents::Alpha)) ==
        kOfxImageComponentAlpha);
  CHECK(std::string_view(openfx::pixelComponentsName(PixelComponents::None)) ==
        kOfxImageComponentNone);
  for (PixelComponents components : {PixelComponents::RGBA, PixelComponents::RGB,
                                     PixelComponents::Alpha, PixelComponents::None})
    CHECK(openfx::pixelComponentsFromName(openfx::pixelComponentsName(components)) ==
          components);
  // Two values that the enum doesn't cover give the same empty result.
  CHECK(openfx::pixelComponentsFromName("OfxImageComponentYUVA") ==
        openfx::pixelComponentsFromName("MyHostComponents"));
  CHECK(!openfx::pixelComponentsFromName("OfxImageComponentYUVA").has_value());
}

namespace {

// True if FromName converts every value that the metadata gives property `id`
// to an enum, and Name converts each back to the same value.
template <class FromName, class Name>
bool coversEveryValue(openfx::PropId id, FromName fromName, Name name) {
  bool covered = !openfx::prop_defs[id].enumValues.empty();
  for (const char* value : openfx::prop_defs[id].enumValues) {
    const auto e = fromName(value);
    covered = covered && e && std::string_view(name(*e)) == value;
  }
  return covered;
}

}  // namespace

// The enums cover every value that the specification lists for the
// properties that the accessors read as enums.
TEST_CASE(enums_cover_every_value_the_specification_lists) {
  using openfx::PropId;
  const auto context = [](std::string_view v) { return openfx::contextFromName(v); };
  const auto field = [](std::string_view v) { return openfx::fieldFromName(v); };
  const auto reason = [](std::string_view v) { return openfx::changeReasonFromName(v); };
  const auto depth = [](std::string_view v) { return openfx::pixelDepthFromName(v); };
  CHECK(
      coversEveryValue(PropId::OfxImageEffectPropContext, context, openfx::contextName));
  for (PropId id :
       {PropId::OfxImagePropField, PropId::OfxImageEffectPropFieldToRender,
        PropId::OfxImageClipPropFieldOrder, PropId::OfxImageClipPropFieldExtraction})
    CHECK(coversEveryValue(id, field, openfx::fieldName));
  CHECK(coversEveryValue(PropId::OfxPropChangeReason, reason, openfx::changeReasonName));
  CHECK(coversEveryValue(PropId::OfxImageEffectPropPixelDepth, depth,
                         openfx::pixelDepthName));
  CHECK(!openfx::contextFromName("MyHostContext").has_value());
  CHECK(!openfx::fieldFromName("").has_value());
  CHECK(openfx::contextFromName(kOfxImageEffectContextFilter) == openfx::Context::Filter);
  CHECK(openfx::fieldFromName(kOfxImageFieldLower) == openfx::Field::Lower);
  CHECK(openfx::changeReasonFromName(kOfxChangeTime) == openfx::ChangeReason::Time);
}

TEST_CASE(pixels_size_follows_from_the_depth_and_the_layout) {
  CHECK(openfx::channelCount(PixelComponents::RGBA) == 4);
  CHECK(openfx::channelCount(PixelComponents::RGB) == 3);
  CHECK(openfx::channelCount(PixelComponents::Alpha) == 1);
  CHECK(openfx::bytesPerChannel(PixelDepth::Byte) == 1);
  CHECK(openfx::bytesPerChannel(PixelDepth::Short) == 2);
  CHECK(openfx::bytesPerChannel(PixelDepth::Float) == 4);
  CHECK(openfx::bytesPerChannel(PixelDepth::Half) == 2);
  CHECK(openfx::bytesPerChannel(PixelDepth::None) == 0);
  CHECK(openfx::channelCount(PixelComponents::None) == 0);
  CHECK(openfx::bytesPerPixel(PixelComponents::RGBA, PixelDepth::Half) == 8);
  CHECK(openfx::bytesPerPixel(PixelComponents::RGBA, PixelDepth::Float) == 16);
  CHECK(openfx::bytesPerPixel(PixelComponents::RGB, PixelDepth::Byte) == 3);
  CHECK(openfx::bytesPerPixel(PixelComponents::Alpha, PixelDepth::Short) == 2);
  static_assert(openfx::bytesPerPixel(PixelComponents::RGBA, PixelDepth::Byte) == 4);
}

TEST_CASE(misc_converts_a_container_to_a_rect_or_a_point) {
  const std::array<int, 4> ints{1, 2, 3, 4};
  const OfxRectI recti = openfx::toOfxRectI(ints);
  CHECK(recti.x1 == 1);
  CHECK(recti.y1 == 2);
  CHECK(recti.x2 == 3);
  CHECK(recti.y2 == 4);

  const std::vector<double> doubles{1.5, 2.5, 3.5, 4.5};
  const OfxRectD rectd = openfx::toOfxRectD(doubles);
  CHECK(rectd.x1 == 1.5);
  CHECK(rectd.y2 == 4.5);

  const std::array<int, 2> pair{7, 8};
  const OfxPointI pointi = openfx::toOfxPointI(pair);
  CHECK(pointi.x == 7);
  CHECK(pointi.y == 8);

  const std::array<double, 2> scale{0.5, 0.25};
  const OfxPointD pointd = openfx::toOfxPointD(scale);
  CHECK(pointd.x == 0.5);
  CHECK(pointd.y == 0.25);
}

TEST_CASE(misc_rejects_a_container_with_too_few_elements) {
  const std::vector<int> two{1, 2};
  CHECK_THROWS_AS(openfx::toOfxRectI(two), openfx::OfxException);
  const std::vector<double> one{1.0};
  CHECK_THROWS_AS(openfx::toOfxPointD(one), openfx::OfxException);
  try {
    openfx::toOfxRectD(one);
  } catch (const openfx::OfxException& e) {
    CHECK(e.code() == kOfxStatErrValue);
  }
}

TEST_CASE(misc_names_the_per_clip_preference_properties) {
  CHECK(openfx::clipPrefComponentsProp("Source") == "OfxImageClipPropComponents_Source");
  CHECK(openfx::clipPrefDepthProp("Source") == "OfxImageClipPropDepth_Source");
  CHECK(openfx::clipPrefPARProp("Source") == "OfxImageClipPropPAR_Source");
  CHECK(openfx::clipPrefColourspacesProp("Source") ==
        "OfxImageClipPropPreferredColourspaces_Source");
  CHECK(openfx::clipPrefDepthProp("") == "OfxImageClipPropDepth_");
}

TEST_CASE(misc_names_the_per_clip_region_and_frame_range_properties) {
  CHECK(openfx::clipRoIProp("Mask") == "OfxImageClipPropRoI_Mask");
  CHECK(openfx::clipFrameRangeProp("Mask") == "OfxImageClipPropFrameRange_Mask");
}

TEST_CASE(misc_cross_references_another_clips_colourspace) {
  CHECK(openfx::clipColourspaceRef("Source") == "OfxColourspace_Source");
  const auto target = openfx::clipColourspaceRefTarget("OfxColourspace_Source");
  CHECK(target.has_value());
  CHECK(*target == "Source");
  CHECK(!openfx::clipColourspaceRefTarget(kOfxColourspaceACEScct).has_value());
  CHECK(!openfx::clipColourspaceRefTarget("").has_value());
  CHECK(openfx::clipColourspaceRefTarget(openfx::clipColourspaceRef("Mask")) == "Mask");
}

TEST_CASE(status_strings_name_the_status_codes) {
  CHECK(std::string_view(ofxStatusToString(kOfxStatOK)) == "kOfxStatOK");
  CHECK(std::string_view(ofxStatusToString(kOfxStatFailed)) == "kOfxStatFailed");
  CHECK(std::string_view(ofxStatusToString(kOfxStatErrBadIndex)) ==
        "kOfxStatErrBadIndex");
  CHECK(std::string_view(ofxStatusToString(kOfxStatReplyDefault)) ==
        "kOfxStatReplyDefault");
  CHECK(std::string_view(ofxStatusToString(kOfxStatUnlicensed)) == "kOfxStatUnlicensed");
  CHECK(std::string_view(ofxStatusToString(kOfxStatErrImageFormat)) ==
        "kOfxStatErrImageFormat");
  CHECK(std::string_view(ofxStatusToString(kOfxStatGPUOutOfMemory)) ==
        "kOfxStatGPUOutOfMemory");
  CHECK(std::string_view(ofxStatusToString(-12345)) == "Unknown OFX Status");
}

TEST_CASE(an_action_succeeds_when_it_is_handled_or_declined) {
  CHECK(openfx::host::actionSucceeded(kOfxStatOK));
  CHECK(openfx::host::actionSucceeded(kOfxStatReplyDefault));
  CHECK(!openfx::host::actionSucceeded(kOfxStatFailed));
  CHECK(!openfx::host::actionSucceeded(kOfxStatReplyNo));
  CHECK(!openfx::host::actionSucceeded(kOfxStatErrMemory));
}

TEST_CASE(colour_management_styles_are_named_and_ordered) {
  using Style = openfx::ColourManagementStyle;
  CHECK(std::string_view(openfx::colourManagementStyleName(Style::None)) ==
        kOfxImageEffectColourManagementNone);
  CHECK(std::string_view(openfx::colourManagementStyleName(Style::Basic)) ==
        kOfxImageEffectColourManagementBasic);
  CHECK(std::string_view(openfx::colourManagementStyleName(Style::OCIO)) ==
        kOfxImageEffectColourManagementOCIO);
  // The styles are in order of increasing capability, which is what comparing
  // two styles means.
  CHECK(Style::None < Style::Basic);
  CHECK(Style::Basic < Style::Core);
  CHECK(Style::Core < Style::Full);
  CHECK(Style::Full < Style::OCIO);
  for (Style style : {Style::None, Style::Basic, Style::Core, Style::Full, Style::OCIO})
    CHECK(openfx::colourManagementStyleFromName(
              openfx::colourManagementStyleName(style)) == style);
  CHECK(!openfx::colourManagementStyleFromName("OfxImageEffectColourManagementNever")
             .has_value());
}

TEST_CASE(colourspaces_are_found_by_name_with_the_style_they_belong_to) {
  using Style = openfx::ColourManagementStyle;
  const openfx::ColourspaceInfo* sceneLog =
      openfx::findColourspace(kOfxColourspaceOfxSceneLog);
  CHECK(sceneLog != nullptr);
  CHECK(sceneLog->isBasic);
  CHECK(openfx::colourspaceStyle(*sceneLog) == Style::Basic);
  CHECK(std::string_view(sceneLog->encoding) == "log");

  const openfx::ColourspaceInfo* acescct =
      openfx::findColourspace(kOfxColourspaceACEScct);
  CHECK(acescct != nullptr);
  CHECK(!acescct->isBasic);
  CHECK(acescct->isCore);
  CHECK(openfx::colourspaceStyle(*acescct) == Style::Core);

  // A role has no encoding of its own.
  const openfx::ColourspaceInfo* data = openfx::findColourspace(kOfxColourspaceRoleData);
  CHECK(data != nullptr);
  CHECK(std::string_view(data->encoding).empty());

  CHECK(openfx::findColourspace("no_such_colourspace") == nullptr);
}

TEST_CASE(a_colourspace_is_allowed_in_the_styles_that_reach_it) {
  using Style = openfx::ColourManagementStyle;
  CHECK(openfx::colourspaceAllowedIn(kOfxColourspaceOfxSceneLog, Style::Basic));
  CHECK(openfx::colourspaceAllowedIn(kOfxColourspaceOfxSceneLog, Style::Core));
  CHECK(!openfx::colourspaceAllowedIn(kOfxColourspaceACEScct, Style::Basic));
  CHECK(openfx::colourspaceAllowedIn(kOfxColourspaceACEScct, Style::Core));
  CHECK(openfx::colourspaceAllowedIn(kOfxColourspaceACEScct, Style::Full));
  // A name the config does not have belongs to the OCIO style alone.
  CHECK(!openfx::colourspaceAllowedIn("studio_colourspace", Style::Full));
  CHECK(openfx::colourspaceAllowedIn("studio_colourspace", Style::OCIO));
}

TEST_CASE(a_basic_colourspace_stands_for_one_with_the_same_encoding) {
  const char* basic = openfx::basicColourspaceFor(kOfxColourspaceACEScct);
  CHECK(basic != nullptr);
  CHECK(std::string_view(basic) == kOfxColourspaceOfxSceneLog);
  CHECK(std::string_view(openfx::findColourspace(basic)->encoding) ==
        std::string_view(openfx::findColourspace(kOfxColourspaceACEScct)->encoding));
  // A basic colourspace stands for itself.
  CHECK(std::string_view(openfx::basicColourspaceFor(kOfxColourspaceOfxSceneLog)) ==
        kOfxColourspaceOfxSceneLog);
  // A role has no encoding, and an unknown name is not in the config at all.
  CHECK(openfx::basicColourspaceFor(kOfxColourspaceRoleData) == nullptr);
  CHECK(openfx::basicColourspaceFor("no_such_colourspace") == nullptr);
}

TEST_CASE(every_colourspace_of_the_config_is_found_by_its_own_name) {
  bool allFound = true;
  bool anyRole = false;
  for (const openfx::ColourspaceInfo& info : openfx::kColourspaces) {
    allFound = allFound && openfx::findColourspace(info.name) != nullptr;
    anyRole = anyRole || std::string_view(info.encoding).empty();
  }
  CHECK(allFound);
  CHECK(anyRole);
  CHECK(std::size(openfx::kColourspaces) > 50);
}

// A log handler runs after the log mutex is released, so it may call back into
// the Logger. Were it called under the lock, the re-entrant getContext() here
// would deadlock on the non-recursive mutex. This test would then hang instead
// of failing, and hang the whole test binary with it.
TEST_CASE(log_handler_can_call_back_into_the_logger) {
  const tests::RestoreLogHandler restore;
  const openfx::Logger::Level level = openfx::Logger::getLevel();
  std::string message;
  std::string contextSeen;
  openfx::Logger::Level levelSeen = openfx::Logger::Level::Debug;
  openfx::Logger::setContext("reentrant");
  openfx::Logger::setLogHandler([&](openfx::Logger::Level,
                                    std::chrono::system_clock::time_point,
                                    const std::string& text) {
    contextSeen = openfx::Logger::getContext();
    levelSeen = openfx::Logger::getLevel();
    message = text;
  });

  openfx::Logger::error("handler sees this");

  CHECK(message == "[reentrant] handler sees this");
  CHECK(contextSeen == "reentrant");
  CHECK(levelSeen == level);

  openfx::Logger::setContext("");
}

namespace {

// An argument that counts how often it is formatted.
struct CountedArg {
  int* count;
};
std::ostream& operator<<(std::ostream& os, const CountedArg& arg) {
  ++*arg.count;
  return os << "counted";
}

// An argument that cannot be formatted.
struct UnformattableArg {};
std::ostream& operator<<(std::ostream&, const UnformattableArg&) {
  throw std::runtime_error("cannot format");
}

}  // namespace

// A message below the level is dropped before it is formatted.
TEST_CASE(log_checks_the_level_before_formatting) {
  const tests::LogCapture log(openfx::Logger::Level::Warning);
  int formatted = 0;
  openfx::Logger::debug("{}", CountedArg{&formatted});
  openfx::Logger::info("{}", CountedArg{&formatted});
  CHECK(formatted == 0);
  CHECK(log.messages.empty());
  openfx::Logger::warn("{}", CountedArg{&formatted});
  openfx::Logger::error("{}", CountedArg{&formatted});
  CHECK(formatted == 2);
  CHECK(log.messages == "counted\ncounted\n");
}

// Off is above every message, errors included.
TEST_CASE(log_level_off_silences_every_message) {
  const tests::LogCapture log(openfx::Logger::Level::Off);
  CHECK(openfx::Logger::getLevel() == openfx::Logger::Level::Off);
  int formatted = 0;
  openfx::Logger::error("{}", CountedArg{&formatted});
  openfx::Logger::error("an error");
  CHECK(formatted == 0);
  CHECK(log.messages.empty());
}

namespace {

// A file for a log test, removed before and after the test. Because it is
// declared before the test's LogCapture, the file outlives the handler that
// writes to it.
struct TempFile {
  explicit TempFile(const char* name)
      : path(std::filesystem::temp_directory_path() / name) {
    std::filesystem::remove(path);
  }
  ~TempFile() {
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
  }
  TempFile(const TempFile&) = delete;
  TempFile& operator=(const TempFile&) = delete;

  std::string read() const {
    std::ifstream in(path);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  }

  std::filesystem::path path;
};

void setEnvironment(const char* name, const char* value) {
#ifdef _WIN32
  _putenv_s(name, value);
#else
  setenv(name, value, 1);
#endif
}

}  // namespace

// One line per message, preceded by the time, the thread and the level.
TEST_CASE(log_to_file_appends_a_line_for_each_message) {
  const TempFile file("openfx-cpp-log-to-file.log");
  const tests::LogCapture level(openfx::Logger::Level::Info);
  CHECK(openfx::Logger::logToFile(file.path.string()));
  openfx::Logger::info("first {}", 1);
  openfx::Logger::debug("below the level");
  openfx::Logger::error("second");
  const std::string text = file.read();
  CHECK(text.size() > 4 && text[4] == '-');  // the year first
  CHECK(text.find(" info first 1\n") != std::string::npos);
  CHECK(text.find(" error second\n") != std::string::npos);
  CHECK(text.find("below") == std::string::npos);
  CHECK(text.find(" info first 1\n") < text.find(" error second\n"));
}

// Each thread has its own ID, which appears on every line the thread logs, in
// the format the system's debugger uses.
TEST_CASE(log_lines_carry_the_id_of_the_thread_that_logged) {
  const std::uint64_t mine = openfx::Logger::threadId();
  CHECK(mine != 0);
  CHECK(openfx::Logger::threadId() == mine);
  std::uint64_t theirs = 0;
  std::thread([&] { theirs = openfx::Logger::threadId(); }).join();
  CHECK(theirs != 0);
  CHECK(theirs != mine);

  const TempFile file("openfx-cpp-log-threads.log");
  const tests::LogCapture level(openfx::Logger::Level::Info);
  CHECK(openfx::Logger::logToFile(file.path.string()));
  openfx::Logger::info("from here");
  std::uint64_t there = 0;
  std::thread([&] {
    there = openfx::Logger::threadId();
    openfx::Logger::info("from there");
  }).join();
  const auto written = [](std::uint64_t id) {
    std::ostringstream label;
#ifdef __APPLE__
    label << "0x" << std::hex;
#endif
    label << id;
    return " " + label.str() + " info ";
  };
  const std::string text = file.read();
  CHECK(text.find(written(mine) + "from here\n") != std::string::npos);
  CHECK(text.find(written(there) + "from there\n") != std::string::npos);
}

// If the file can't be opened, the log keeps going where it was going before.
TEST_CASE(log_to_file_that_cannot_open_leaves_the_log_alone) {
  const tests::LogCapture log;
  CHECK(!openfx::Logger::logToFile("/no/such/directory/openfx.log"));
  openfx::Logger::error("still captured");
  CHECK(log.messages == "still captured\n");
}

// The log goes to a file only when the variable gives a path, and then at debug
// level.
TEST_CASE(log_to_file_from_environment_follows_the_variable) {
  const TempFile file("openfx-cpp-log-from-env.log");
  const tests::LogCapture log(openfx::Logger::Level::Info);
  setEnvironment("OPENFX_CPP_TEST_LOG_FILE", "");
  CHECK(!openfx::Logger::logToFileFromEnvironment("OPENFX_CPP_TEST_LOG_FILE"));
  CHECK(openfx::Logger::getLevel() == openfx::Logger::Level::Info);
  setEnvironment("OPENFX_CPP_TEST_LOG_FILE", file.path.string().c_str());
  CHECK(openfx::Logger::logToFileFromEnvironment("OPENFX_CPP_TEST_LOG_FILE"));
  CHECK(openfx::Logger::getLevel() == openfx::Logger::Level::Debug);
  openfx::Logger::debug("traced");
  CHECK(file.read().find(" debug traced\n") != std::string::npos);
  CHECK(log.messages.empty());
  setEnvironment("OPENFX_CPP_TEST_LOG_FILE", "");
}

// A log call may be made anywhere, including at a C boundary, so no exception
// may escape from a log call, whether from a message that fails to format or
// from a handler that throws.
TEST_CASE(log_calls_never_throw) {
  constexpr std::string_view text = "{}";
  static_assert(noexcept(openfx::Logger::debug(text)));
  static_assert(noexcept(openfx::Logger::error(text, 1)));

  const tests::LogCapture log(openfx::Logger::Level::Debug);
  openfx::Logger::error("{}", UnformattableArg{});
  CHECK(log.messages.empty());
  openfx::Logger::error("formatted after all");
  CHECK(log.messages == "formatted after all\n");

  bool called = false;
  openfx::Logger::setLogHandler([&](openfx::Logger::Level,
                                    std::chrono::system_clock::time_point,
                                    const std::string&) {
    called = true;
    throw std::runtime_error("the log handler threw");
  });
  openfx::Logger::error("to a handler that throws");
  CHECK(called);
}

TEST_CASE(format_fills_placeholders_past_a_brace_that_opens_none) {
  CHECK(openfx::format("{} and {}", 1, 2) == "1 and 2");
  CHECK(openfx::format("set {a} to {}", 5) == "set {a} to 5");
  CHECK(openfx::format("{x", 5) == "{x");  // more values than placeholders
  CHECK(openfx::format("{} {}", 5) == "5 {}");
}

TEST_CASE(coordinates_convert_between_canonical_and_pixels) {
  // Half scale, and pixels twice as wide as they are tall.
  const OfxPointD scale{0.5, 0.5};
  const double par = 2.0;
  const OfxPointD pixel = openfx::toPixel({100, 100}, scale, par);
  CHECK(pixel.x == 25 && pixel.y == 50);
  const OfxPointD back = openfx::toCanonical(pixel, scale, par);
  CHECK(back.x == 100 && back.y == 100);

  // Edges round outwards, so the pixels cover the region.
  const OfxRectI covered = openfx::toPixelEnclosing({1, 1, 9, 9}, scale, par);
  CHECK(covered.x1 == 0 && covered.y1 == 0 && covered.x2 == 3 && covered.y2 == 5);
  const OfxRectD canonical = openfx::toCanonical(covered, scale, par);
  CHECK(canonical.x1 == 0 && canonical.x2 == 12 && canonical.y2 == 10);

  // An infinite edge stays infinite both ways.
  const OfxRectD infinite{kOfxFlagInfiniteMin, 0, kOfxFlagInfiniteMax, 10};
  const OfxRectI pixels = openfx::toPixelEnclosing(infinite, scale, par);
  CHECK(pixels.x1 == kOfxFlagInfiniteMin && pixels.x2 == kOfxFlagInfiniteMax);
  CHECK(pixels.y2 == 5);
  CHECK(openfx::toCanonical(pixels, scale, par).x2 == kOfxFlagInfiniteMax);
}

TEST_CASE(rectangles_intersect_and_bound) {
  const OfxRectI a{0, 0, 10, 10};
  const OfxRectI b{5, 5, 20, 20};
  const OfxRectI shared = openfx::intersection(a, b);
  CHECK(shared.x1 == 5 && shared.y1 == 5 && shared.x2 == 10 && shared.y2 == 10);
  const OfxRectI apart = openfx::intersection(a, OfxRectI{30, 30, 40, 40});
  CHECK(openfx::isEmpty(apart));
  CHECK(apart.x1 == 0 && apart.x2 == 0);

  const OfxRectD box = openfx::boundingBox(OfxRectD{0, 0, 1, 1}, OfxRectD{2, -1, 3, 0.5});
  CHECK(box.x1 == 0 && box.y1 == -1 && box.x2 == 3 && box.y2 == 1);
  // An empty rectangle covers nothing.
  const OfxRectD one = openfx::boundingBox(OfxRectD{}, OfxRectD{2, 2, 3, 3});
  CHECK(one.x1 == 2 && one.y2 == 3);
}

namespace {
bool same(const OfxRectI& a, const OfxRectI& b) {
  return a.x1 == b.x1 && a.y1 == b.y1 && a.x2 == b.x2 && a.y2 == b.y2;
}
bool same(const OfxRectD& a, const OfxRectD& b) {
  return a.x1 == b.x1 && a.y1 == b.y1 && a.x2 == b.x2 && a.y2 == b.y2;
}
}  // namespace

// These are the results that openfx-supportext's ofxsCoords.h gives.
TEST_CASE(rectangles_that_share_no_area_intersect_as_the_support_library_does) {
  const OfxRectI a{0, 0, 10, 10};
  // Along an edge, or at a corner, the intersection is empty but stays there.
  CHECK(same(openfx::intersection(a, OfxRectI{10, 2, 20, 8}), {10, 2, 10, 8}));
  CHECK(same(openfx::intersection(a, OfxRectI{-5, 10, 5, 20}), {0, 10, 5, 10}));
  CHECK(same(openfx::intersection(a, OfxRectI{10, 10, 20, 20}), {10, 10, 10, 10}));
  CHECK(same(openfx::intersection(OfxRectD{0, 0, 1, 1}, OfxRectD{1, 0.5, 2, 2}),
             {1, 0.5, 1, 1}));
  // Apart, or with an empty rectangle, it is empty at the origin, even where the
  // empty rectangle lies inside the other.
  CHECK(same(openfx::intersection(a, OfxRectI{11, 0, 20, 10}), {0, 0, 0, 0}));
  CHECK(same(openfx::intersection(a, OfxRectI{0, -9, 10, -1}), {0, 0, 0, 0}));
  CHECK(same(openfx::intersection(a, OfxRectI{2, 2, 2, 8}), {0, 0, 0, 0}));
  CHECK(same(openfx::intersection(OfxRectI{5, 5, 3, 8}, a), {0, 0, 0, 0}));
  CHECK(same(openfx::intersection(OfxRectD{}, OfxRectD{-1, -1, 1, 1}), {0, 0, 0, 0}));

  // An infinite rectangle leaves the other one as it is.
  const OfxRectI infinite{kOfxFlagInfiniteMin, kOfxFlagInfiniteMin, kOfxFlagInfiniteMax,
                          kOfxFlagInfiniteMax};
  CHECK(same(openfx::intersection(infinite, a), a));
  CHECK(same(openfx::intersection(infinite, infinite), infinite));
  const OfxRectD infiniteD{kOfxFlagInfiniteMin, 0, kOfxFlagInfiniteMax, 4};
  CHECK(same(openfx::intersection(infiniteD, OfxRectD{-3, 1, 3, 9}), {-3, 1, 3, 4}));
}

TEST_CASE(an_empty_rectangle_converts_to_an_empty_one_at_the_origin) {
  const OfxPointD scale{0.5, 0.5};
  CHECK(same(openfx::toPixelEnclosing({4, 4, 4, 8}, scale, 1.0), {0, 0, 0, 0}));
  CHECK(same(openfx::toPixelEnclosing({4, 8, 6, 2}, scale, 1.0), {0, 0, 0, 0}));
  CHECK(same(openfx::toCanonical(OfxRectI{3, 3, 7, 3}, scale, 1.0), {0, 0, 0, 0}));
  // A thin rectangle that isn't empty still covers a pixel.
  CHECK(same(openfx::toPixelEnclosing({4.1, 4, 4.2, 8}, scale, 1.0), {2, 2, 3, 4}));
}
