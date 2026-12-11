// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// The configuration file that the test host and the test plugins share
// (ofxtest/Config.h): the subset of TOML it reads, and the errors it reports
// with their line numbers.

#include <ofxtest/Config.h>

#include <optional>
#include <stdexcept>
#include <string>

#include "harness.h"
#include "log_capture.h"
#include "temp_dir.h"

using ofxtest::Config;
using Level = openfx::Logger::Level;

namespace {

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

std::string parseError(const std::string& text) {
  return thrownMessage([&] { Config::parse(text, "test.toml"); });
}

}  // namespace

TEST_CASE(a_config_holds_each_type_of_value_by_section) {
  const Config config = Config::parse(R"(# a comment line
top = 1

[host]
name = "a # inside a string"   # a comment after the value
path = 'C:\no\escapes'
escaped = "tab\there \"quoted\" back\\slash\nline"
count = 1_000
negative = -42
ratio = 1.5
big = 2e3
on = true
off = false
[plugin.sub]
	key-name_2 = 'x'
)");
  CHECK(config.get<long long>("", "top") == 1LL);
  CHECK(config.get<std::string>("host", "name") == std::string("a # inside a string"));
  CHECK(config.get<std::string>("host", "path") == std::string("C:\\no\\escapes"));
  CHECK(config.get<std::string>("host", "escaped") ==
        std::string("tab\there \"quoted\" back\\slash\nline"));
  CHECK(config.get<long long>("host", "count") == 1000LL);
  CHECK(config.get<long long>("host", "negative") == -42LL);
  CHECK(config.get<double>("host", "ratio") == 1.5);
  CHECK(config.get<double>("host", "big") == 2000.0);
  CHECK(config.get<bool>("host", "on") == true);
  CHECK(config.get<bool>("host", "off") == false);
  CHECK(config.get<std::string>("plugin.sub", "key-name_2") == std::string("x"));
}

TEST_CASE(a_missing_key_or_section_has_no_value) {
  const Config config = Config::parse("[host]\nlog = 'info'\n");
  CHECK(!config.get<std::string>("host", "missing"));
  CHECK(!config.get<std::string>("plugin", "log"));
  CHECK(config.find("plugin", "log") == nullptr);
  CHECK(config.find("host", "log") != nullptr);
}

TEST_CASE(a_value_of_another_type_is_an_error) {
  const Config config = Config::parse("[host]\ncount = 3\n", "my.toml");
  const std::string error =
      thrownMessage([&] { config.get<std::string>("host", "count"); });
  CHECK(error == "my.toml: [host] count has the wrong type");
  // An integer is not a float, either.
  CHECK(!thrownMessage([&] { config.get<double>("host", "count"); }).empty());
}

// Each error gives the source and the line.
TEST_CASE(a_parse_error_gives_its_source_and_line) {
  CHECK(parseError("[host]\na = 1\na = 2\n") == "test.toml:3: duplicate key a");
  CHECK(parseError("\n\nkey 1\n") == "test.toml:3: expected '='");
  CHECK(parseError("key = maybe\n") ==
        "test.toml:1: expected a string, number, true or false, not 'maybe'");
  CHECK(parseError("key =\n") ==
        "test.toml:1: expected a string, number, true or false, not ''");
  CHECK(parseError("key = 1.2.3\n") ==
        "test.toml:1: expected a string, number, true or false, not '1.2.3'");
  CHECK(parseError("key = 'open\n") == "test.toml:1: unterminated string");
  CHECK(parseError("key = \"open\n") == "test.toml:1: expected '\"'");
  CHECK(parseError("key = \"ends in a backslash\\\n") == "test.toml:1: expected '\"'");
  CHECK(parseError("key = \"\\q\"\n") == "test.toml:1: unsupported escape \\q");
  CHECK(parseError("key = 1 2\n") == "test.toml:1: unexpected text after the value");
  CHECK(parseError("= 1\n") == "test.toml:1: expected a key");
  CHECK(parseError("[host\n") == "test.toml:1: expected ']'");
  CHECK(parseError("[]\n") == "test.toml:1: expected [section]");
  CHECK(parseError("[host] trailing\n") == "test.toml:1: expected [section]");
}

// A section may appear twice, but a key only once in a section.
TEST_CASE(a_section_may_be_continued_later) {
  const Config config = Config::parse("[host]\na = 1\n[plugin]\nb = 2\n[host]\nc = 3\n");
  CHECK(config.get<long long>("host", "a") == 1LL);
  CHECK(config.get<long long>("host", "c") == 3LL);
  CHECK(!parseError("[host]\na = 1\n[plugin]\n[host]\na = 2\n").empty());
}

TEST_CASE(the_log_setting_names_a_level) {
  CHECK(ofxtest::logLevelFromName("debug") == Level::Debug);
  CHECK(ofxtest::logLevelFromName("info") == Level::Info);
  CHECK(ofxtest::logLevelFromName("warning") == Level::Warning);
  CHECK(ofxtest::logLevelFromName("error") == Level::Error);
  CHECK(ofxtest::logLevelFromName("off") == Level::Off);
  CHECK(!ofxtest::logLevelFromName("Debug"));

  const Config config =
      Config::parse("[host]\nlog = 'warning'\n[plugin]\nlog = 'loud'\n", "c.toml");
  CHECK(config.logLevel("host") == Level::Warning);
  CHECK(!config.logLevel("other"));
  CHECK(thrownMessage([&] { config.logLevel("plugin"); }) ==
        "c.toml: [plugin] log must be debug, info, warning, error or off");
}

// A key that a reader does not know is most likely misspelt.
TEST_CASE(an_unknown_key_is_warned_about) {
  const Config config =
      Config::parse("[host]\nlog = 'info'\nstring-lifetim = 'x'\n", "c.toml");
  const tests::LogCapture log(Level::Warning);
  config.warnUnknownKeys("host", {"log", "string-lifetime"});
  config.warnUnknownKeys("plugin", {"log"});
  CHECK(log.messages == "c.toml: [host] has no setting string-lifetim\n");
}

TEST_CASE(a_config_file_is_read_with_its_path_as_the_source) {
  const tests::TempDir dir;
  const auto path = dir.write("test.toml", "[host]\nlog = 'debug'\n");
  const Config config = Config::load(path);
  CHECK(config.source() == path.string());
  CHECK(config.logLevel("host") == Level::Debug);
  CHECK(thrownMessage([&] { Config::load(dir / "missing.toml"); }) ==
        "cannot read config file " + (dir / "missing.toml").string());
}
