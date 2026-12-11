// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// The OFX 1.5 draw suite from both sides: openfx::plugin::Draw calling the
// host's OfxDrawSuiteV1, which checks each call against the specification and
// passes it to a DrawContext. A small context that records each call stands in
// for a host's renderer.

#include <ofxCore.h>
#include <ofxDrawSuite.h>
#include <ofxInteract.h>
#include <openfx/host/ofxDrawSuiteHost.h>
#include <openfx/host/ofxInteract.h>
#include <openfx/ofxExceptions.h>
#include <openfx/plugin/ofxDraw.h>
#include <openfx/plugin/ofxInteract.h>

#include <array>
#include <functional>
#include <initializer_list>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

#include "fixture.h"
#include "harness.h"

namespace host = openfx::host;
namespace plugin = openfx::plugin;

namespace {

// One call that reached the host's side of the suite.
struct Call {
  std::string what;  // "colour", "width", "stipple", "draw" or "text"
  OfxDrawPrimitive primitive = kOfxDrawPrimitiveLines;
  std::vector<OfxPointD> points;
  std::string text;
  int alignment = 0;
};

// A host's draw context that records each call passed to it. If `fail` is
// set, each call runs it first, so a test can make the host's side throw.
class RecordingContext : public host::DrawContext {
 public:
  std::vector<Call> calls;
  int opens = 0;
  std::function<void()> fail;

  // A different grey for each standard colour, so a test can tell which colour
  // came back.
  static OfxRGBAColourF palette(OfxStandardColour which) {
    const float grey = 0.1f * static_cast<float>(which + 1);
    return {grey, grey, grey, 1};
  }

  OfxRGBAColourF standardColour(OfxStandardColour which) const override {
    if (fail)
      fail();
    return palette(which);
  }

 protected:
  void onOpen() override {
    ++opens;
    calls.clear();
  }
  void onSetColour(const OfxRGBAColourF&) override { record("colour"); }
  void onSetLineWidth(float) override { record("width"); }
  void onSetLineStipple(OfxDrawLineStipplePattern) override { record("stipple"); }
  void onDraw(OfxDrawPrimitive primitive, const OfxPointD* points, int count) override {
    Call& call = record("draw");
    call.primitive = primitive;
    call.points.assign(points, points + count);
  }
  void onDrawText(const char* text, const OfxPointD& pos, int alignment) override {
    Call& call = record("text");
    call.text = text;
    call.points = {pos};
    call.alignment = alignment;
  }

 private:
  Call& record(const char* what) {
    if (fail)
      fail();
    Call& call = calls.emplace_back();
    call.what = what;
    return call;
  }
};

bool samePoints(const std::vector<OfxPointD>& got,
                std::initializer_list<OfxPointD> expected) {
  if (got.size() != expected.size())
    return false;
  auto e = expected.begin();
  for (const OfxPointD& p : got) {
    if (p.x != e->x || p.y != e->y)
      return false;
    ++e;
  }
  return true;
}

bool sameColour(const OfxRGBAColourF& a, const OfxRGBAColourF& b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

// The status in the OfxException that f throws, or kOfxStatOK if f returns.
template <class F>
OfxStatus thrownStatus(F&& f) {
  try {
    f();
  } catch (const openfx::OfxException& e) {
    return e.code();
  }
  return kOfxStatOK;
}

const std::array<OfxPointD, 4> kSquare{{{0, 0}, {4, 0}, {4, 4}, {0, 4}}};

}  // namespace

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

TEST_CASE(draw_passes_each_primitive_and_its_points_to_the_host) {
  RecordingContext context;
  context.open();
  plugin::Draw draw(context.handle(), host::drawSuite());
  CHECK(draw.handle() == context.handle());

  draw.drawLine({0, 0}, {10, 5});
  draw.drawLines(kSquare);
  draw.drawLineStrip(kSquare);
  draw.drawLineLoop(kSquare);
  draw.drawRectangle({2, 3}, {4, 5});
  draw.drawPolygon(kSquare);
  draw.drawEllipse({-1, -2}, {1, 2});
  draw.draw(kOfxDrawPrimitiveLineStrip, kSquare.data(), 3);
  context.close();

  const std::vector<Call>& calls = context.calls;
  CHECK(calls.size() == 8);
  if (calls.size() != 8)
    return;
  for (const Call& call : calls) CHECK(call.what == "draw");
  CHECK(calls[0].primitive == kOfxDrawPrimitiveLines);
  CHECK(samePoints(calls[0].points, {{0, 0}, {10, 5}}));
  CHECK(calls[1].primitive == kOfxDrawPrimitiveLines);
  CHECK(samePoints(calls[1].points, {{0, 0}, {4, 0}, {4, 4}, {0, 4}}));
  CHECK(calls[2].primitive == kOfxDrawPrimitiveLineStrip);
  CHECK(calls[2].points.size() == 4);
  CHECK(calls[3].primitive == kOfxDrawPrimitiveLineLoop);
  CHECK(calls[3].points.size() == 4);
  CHECK(calls[4].primitive == kOfxDrawPrimitiveRectangle);
  CHECK(samePoints(calls[4].points, {{2, 3}, {4, 5}}));
  CHECK(calls[5].primitive == kOfxDrawPrimitivePolygon);
  CHECK(calls[5].points.size() == 4);
  CHECK(calls[6].primitive == kOfxDrawPrimitiveEllipse);
  CHECK(samePoints(calls[6].points, {{-1, -2}, {1, 2}}));
  CHECK(calls[7].primitive == kOfxDrawPrimitiveLineStrip);
  CHECK(samePoints(calls[7].points, {{0, 0}, {4, 0}, {4, 4}}));
}

// drawText takes a string_view, which need not end in a null character, and
// passes the suite a null-terminated copy.
TEST_CASE(draw_text_passes_the_text_its_position_and_alignment) {
  RecordingContext context;
  context.open();
  plugin::Draw draw(context.handle(), host::drawSuite());
  draw.drawText("label", {3, 4});
  const std::string_view centred("centred text", 7);
  draw.drawText(centred, {5, 6}, kOfxDrawTextAlignmentCenterH | kOfxDrawTextAlignmentTop);
  context.close();

  CHECK(context.calls.size() == 2);
  if (context.calls.size() != 2)
    return;
  CHECK(context.calls[0].what == "text");
  CHECK(context.calls[0].text == "label");
  CHECK(samePoints(context.calls[0].points, {{3, 4}}));
  CHECK(context.calls[0].alignment ==
        (kOfxDrawTextAlignmentLeft | kOfxDrawTextAlignmentBaseline));
  CHECK(context.calls[1].text == "centred");
  CHECK(samePoints(context.calls[1].points, {{5, 6}}));
  CHECK(context.calls[1].alignment ==
        (kOfxDrawTextAlignmentCenterH | kOfxDrawTextAlignmentTop));
}

// The context keeps the colour, line width and stipple for the host to read,
// and opening it for the next Draw action puts back the defaults.
TEST_CASE(the_draw_state_lasts_until_the_next_draw_action) {
  RecordingContext context;
  context.open();
  plugin::Draw draw(context.handle(), host::drawSuite());
  draw.setColour({0.25f, 0.5f, 0.75f, 0.5f});
  draw.setLineWidth(2.5f);
  draw.setLineStipple(kOfxDrawLineStipplePatternDash);
  CHECK(sameColour(context.colour(), {0.25f, 0.5f, 0.75f, 0.5f}));
  CHECK(context.lineWidth() == 2.5f);
  CHECK(context.stipple() == kOfxDrawLineStipplePatternDash);
  CHECK(context.calls.size() == 3);
  if (context.calls.size() == 3) {
    CHECK(context.calls[0].what == "colour");
    CHECK(context.calls[1].what == "width");
    CHECK(context.calls[2].what == "stipple");
  }
  context.close();

  context.open();
  CHECK(context.opens == 2);
  CHECK(context.calls.empty());
  CHECK(sameColour(context.colour(), {1, 1, 1, 1}));
  CHECK(context.lineWidth() == 0);
  CHECK(context.stipple() == kOfxDrawLineStipplePatternSolid);
  context.close();
}

TEST_CASE(get_colour_returns_the_hosts_standard_colours) {
  RecordingContext context;
  context.open();
  plugin::Draw draw(context.handle(), host::drawSuite());
  for (int i = kOfxStandardColourOverlayBackground; i <= kOfxStandardColourOverlayText;
       ++i) {
    const auto which = static_cast<OfxStandardColour>(i);
    CHECK(sameColour(draw.getColour(which), RecordingContext::palette(which)));
  }
  // One past the last standard colour, in the range the enumeration can hold.
  const auto notAColour =
      static_cast<OfxStandardColour>(kOfxStandardColourOverlayText + 1);
  CHECK(thrownStatus([&] { draw.getColour(notAColour); }) == kOfxStatErrValue);
  context.close();
}

// ---------------------------------------------------------------------------
// What the suite refuses
// ---------------------------------------------------------------------------

// The specification allows the suite's calls only during a Draw action, so a
// context is closed before the action and closed again after it.
TEST_CASE(the_draw_suite_refuses_every_call_outside_a_draw_action) {
  RecordingContext context;
  plugin::Draw draw(context.handle(), host::drawSuite());
  auto everyCallFails = [&] {
    CHECK(thrownStatus([&] { draw.getColour(kOfxStandardColourOverlayActive); }) ==
          kOfxStatFailed);
    CHECK(thrownStatus([&] { draw.setColour({1, 0, 0, 1}); }) == kOfxStatFailed);
    CHECK(thrownStatus([&] { draw.setLineWidth(3); }) == kOfxStatFailed);
    CHECK(thrownStatus([&] { draw.setLineStipple(kOfxDrawLineStipplePatternDot); }) ==
          kOfxStatFailed);
    CHECK(thrownStatus([&] { draw.drawLine({0, 0}, {1, 1}); }) == kOfxStatFailed);
    CHECK(thrownStatus([&] { draw.drawText("late", {0, 0}); }) == kOfxStatFailed);
  };
  everyCallFails();
  context.open();
  context.close();
  everyCallFails();
  CHECK(context.calls.empty());
  CHECK(sameColour(context.colour(), {1, 1, 1, 1}));
  CHECK(context.lineWidth() == 0);
  CHECK(context.stipple() == kOfxDrawLineStipplePatternSolid);
}

TEST_CASE(the_draw_suite_refuses_bad_arguments) {
  RecordingContext context;
  context.open();
  const OfxDrawSuiteV1* suite = host::drawSuite();
  const OfxDrawContextHandle h = context.handle();
  const OfxPointD* points = kSquare.data();
  const OfxPointD pos{1, 1};

  // One past the last pattern, in the range the enumeration can hold.
  const auto notAPattern =
      static_cast<OfxDrawLineStipplePattern>(kOfxDrawLineStipplePatternDotDash + 1);
  CHECK(suite->setLineStipple(h, notAPattern) == kOfxStatErrValue);
  CHECK(context.stipple() == kOfxDrawLineStipplePatternSolid);

  // Too few points for the primitive, an odd number for separate lines, or no
  // points at all.
  CHECK(suite->draw(h, kOfxDrawPrimitiveLines, points, 1) == kOfxStatErrValue);
  CHECK(suite->draw(h, kOfxDrawPrimitiveLines, points, 3) == kOfxStatErrValue);
  CHECK(suite->draw(h, kOfxDrawPrimitiveLineStrip, points, 1) == kOfxStatErrValue);
  CHECK(suite->draw(h, kOfxDrawPrimitiveLineLoop, points, 1) == kOfxStatErrValue);
  CHECK(suite->draw(h, kOfxDrawPrimitiveRectangle, points, 1) == kOfxStatErrValue);
  CHECK(suite->draw(h, kOfxDrawPrimitiveEllipse, points, 1) == kOfxStatErrValue);
  CHECK(suite->draw(h, kOfxDrawPrimitivePolygon, points, 2) == kOfxStatErrValue);
  CHECK(suite->draw(h, kOfxDrawPrimitiveLines, points, -2) == kOfxStatErrValue);
  CHECK(suite->draw(h, kOfxDrawPrimitiveLines, nullptr, 2) == kOfxStatErrValue);
  CHECK(suite->drawText(h, nullptr, &pos, 0) == kOfxStatErrValue);
  CHECK(suite->drawText(h, "text", nullptr, 0) == kOfxStatErrValue);

  // A null pointer where the suite is to read or write a colour.
  OfxRGBAColourF colour{};
  CHECK(suite->getColour(h, kOfxStandardColourOverlayActive, nullptr) ==
        kOfxStatErrBadHandle);
  CHECK(suite->setColour(h, nullptr) == kOfxStatErrBadHandle);

  // No context at all.
  CHECK(suite->getColour(nullptr, kOfxStandardColourOverlayActive, &colour) ==
        kOfxStatErrBadHandle);
  CHECK(suite->setColour(nullptr, &colour) == kOfxStatErrBadHandle);
  CHECK(suite->setLineWidth(nullptr, 1) == kOfxStatErrBadHandle);
  CHECK(suite->setLineStipple(nullptr, kOfxDrawLineStipplePatternDot) ==
        kOfxStatErrBadHandle);
  CHECK(suite->draw(nullptr, kOfxDrawPrimitiveLines, points, 2) == kOfxStatErrBadHandle);
  CHECK(suite->drawText(nullptr, "text", &pos, 0) == kOfxStatErrBadHandle);

  CHECK(context.calls.empty());
  context.close();
}

TEST_CASE(draw_throws_the_status_of_a_refused_call) {
  RecordingContext context;
  context.open();
  plugin::Draw draw(context.handle(), host::drawSuite());
  const std::array<OfxPointD, 3> three{{{0, 0}, {1, 1}, {2, 0}}};
  CHECK(thrownStatus([&] { draw.drawLines(three); }) == kOfxStatErrValue);
  CHECK(thrownStatus([&] { draw.drawPolygon({three.data(), 2}); }) == kOfxStatErrValue);
  CHECK(context.calls.empty());
  context.close();
}

// The host's side may throw. The plugin gets a status instead, and a host
// calling the member functions directly gets the exception.
TEST_CASE(the_draw_suite_turns_a_host_exception_into_a_status) {
  RecordingContext context;
  context.open();
  const OfxDrawSuiteV1* suite = host::drawSuite();
  const OfxDrawContextHandle h = context.handle();
  const OfxPointD pos{1, 1};
  OfxRGBAColourF colour{};

  context.fail = [] { throw openfx::OfxException(kOfxStatErrImageFormat, "renderer"); };
  CHECK(suite->setLineWidth(h, 1) == kOfxStatErrImageFormat);
  CHECK(suite->setLineStipple(h, kOfxDrawLineStipplePatternDot) ==
        kOfxStatErrImageFormat);
  context.fail = [] { throw std::bad_alloc(); };
  CHECK(suite->draw(h, kOfxDrawPrimitiveLines, kSquare.data(), 2) == kOfxStatErrMemory);
  CHECK(suite->setColour(h, &colour) == kOfxStatErrMemory);
  context.fail = [] { throw std::runtime_error("renderer"); };
  CHECK(suite->drawText(h, "text", &pos, 0) == kOfxStatFailed);
  CHECK(suite->getColour(h, kOfxStandardColourOverlayActive, &colour) == kOfxStatFailed);
  CHECK(context.calls.empty());

  CHECK_THROWS_AS(context.draw(kOfxDrawPrimitiveLines, kSquare.data(), 2),
                  std::runtime_error);
  context.close();
}

TEST_CASE(draw_needs_the_hosts_draw_suite) {
  const OfxDrawSuiteV1* none = nullptr;
  CHECK_THROWS_AS(plugin::Draw(nullptr, none), openfx::SuiteNotFoundException);
  const tests::Effect effect;  // a host with no draw suite
  CHECK(thrownStatus([&] { plugin::Draw draw(nullptr, effect.suites); }) ==
        kOfxStatErrMissingHostFeature);
}

// ---------------------------------------------------------------------------
// An overlay's Draw action
// ---------------------------------------------------------------------------

namespace {

// An overlay that draws a cross in the host's active colour, and keeps the
// draw context, which it must not use after the action.
class Cross : public plugin::InteractPlugin<Cross> {
 public:
  OfxDrawContextHandle kept = nullptr;

 protected:
  OfxStatus draw(plugin::Interact&, plugin::ActionArgs& in) override {
    plugin::Draw draw(in, suites());
    kept = draw.handle();
    draw.setColour(draw.getColour(kOfxStandardColourOverlayActive));
    draw.drawLine({-5, 0}, {5, 0});
    draw.drawLine({0, -5}, {0, 5});
    return kOfxStatOK;
  }
};

// An effect instance with the Cross overlay, whose suites include the draw
// suite only if asked to.
struct CrossOverlay {
  explicit CrossOverlay(bool withDrawSuite)
      : instance(*effect.contextDescriptor),
        descriptor(effect.plugin, entryPoint(effect, withDrawSuite), true),
        interact(descriptor, instance) {
    Cross::instance().kept = nullptr;
  }

  static OfxPluginEntryPoint* entryPoint(const tests::Effect& effect,
                                         bool withDrawSuite) {
    openfx::SuiteContainer suites = effect.suites;
    suites.add(kOfxInteractSuite, 1, host::interactSuite());
    if (withDrawSuite)
      suites.add(kOfxDrawSuite, 1, host::drawSuite());
    return reinterpret_cast<OfxPluginEntryPoint*>(Cross::entryPoint(suites));
  }

  tests::Effect effect;
  tests::Instance instance;
  host::InteractDescriptor descriptor;
  host::InteractInstance interact;
};

}  // namespace

TEST_CASE(an_overlay_draws_with_the_context_its_draw_action_gives_it) {
  CrossOverlay overlay(true);
  RecordingContext context;
  CHECK(overlay.interact.draw(context) == kOfxStatOK);
  CHECK(!context.isOpen());
  CHECK(Cross::instance().kept == context.handle());
  CHECK(context.calls.size() == 3);
  if (context.calls.size() == 3) {
    CHECK(context.calls[0].what == "colour");
    CHECK(samePoints(context.calls[1].points, {{-5, 0}, {5, 0}}));
    CHECK(samePoints(context.calls[2].points, {{0, -5}, {0, 5}}));
  }
  CHECK(sameColour(context.colour(),
                   RecordingContext::palette(kOfxStandardColourOverlayActive)));

  // The overlay kept the context, but the action is over.
  CHECK(host::drawSuite()->draw(Cross::instance().kept, kOfxDrawPrimitiveLines,
                                kSquare.data(), 2) == kOfxStatFailed);
  CHECK(context.calls.size() == 3);
}

TEST_CASE(an_overlay_without_the_draw_suite_reports_the_missing_feature) {
  CrossOverlay overlay(false);
  RecordingContext context;
  CHECK(overlay.interact.draw(context) == kOfxStatErrMissingHostFeature);
  CHECK(context.calls.empty());
}
