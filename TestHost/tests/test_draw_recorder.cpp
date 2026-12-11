// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// The test host's draw context (DrawRecorder.h): what it records of the draw
// suite's calls, the one-line summary of each command, and the pixels that
// rasterise() plots for each primitive.

#include <ofxDrawSuite.h>
#include <openfx/host/ofxDrawSuiteHost.h>

#include <array>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "DrawRecorder.h"
#include "harness.h"

using testhost::DrawCommand;
using testhost::RecordingDrawContext;
using testhost::ViewportMapping;

namespace {

const OfxDrawSuiteV1* suite() { return openfx::host::drawSuite(); }

void drawPoints(RecordingDrawContext& context, OfxDrawPrimitive primitive,
                std::vector<OfxPointD> points) {
  CHECK(suite()->draw(context.handle(), primitive, points.data(),
                      static_cast<int>(points.size())) == kOfxStatOK);
}

bool sameColour(const OfxRGBAColourF& a, const OfxRGBAColourF& b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

// The pixels that rasterise() plots, each with the colour of the last plot.
using Pixels = std::map<std::pair<int, int>, OfxRGBAColourF>;

Pixels plotted(const RecordingDrawContext& context, const ViewportMapping& mapping) {
  Pixels pixels;
  testhost::rasterise(context, mapping,
                      [&](int x, int y, const OfxRGBAColourF& c) { pixels[{x, y}] = c; });
  return pixels;
}

// A 16x16 viewport, one canonical unit to a pixel.
const ViewportMapping kViewport{{0, 0}, {1, 1}, {16, 16}};

// The pixels one primitive covers, drawn on its own in the 16x16 viewport.
Pixels plot(OfxDrawPrimitive primitive, std::vector<OfxPointD> points,
            OfxDrawLineStipplePattern stipple = kOfxDrawLineStipplePatternSolid) {
  RecordingDrawContext context;
  context.open();
  CHECK(suite()->setLineStipple(context.handle(), stipple) == kOfxStatOK);
  drawPoints(context, primitive, std::move(points));
  context.close();
  return plotted(context, kViewport);
}

// Whether the pixels are exactly those listed.
bool areExactly(const Pixels& pixels, const std::vector<std::pair<int, int>>& expected) {
  if (pixels.size() != expected.size())
    return false;
  for (const auto& xy : expected)
    if (!pixels.count(xy))
      return false;
  return true;
}

// The x of each pixel plotted in row y.
std::vector<int> row(const Pixels& pixels, int y) {
  std::vector<int> xs;
  for (const auto& [xy, colour] : pixels)
    if (xy.second == y)
      xs.push_back(xy.first);
  return xs;
}

}  // namespace

// ---------------------------------------------------------------------------
// Recording
// ---------------------------------------------------------------------------

// Each state call is recorded, and each geometry call records the state in
// force when it was made.
TEST_CASE(each_command_records_the_state_it_was_drawn_with) {
  RecordingDrawContext context;
  context.open();
  const OfxDrawContextHandle h = context.handle();
  const OfxRGBAColourF red{1, 0, 0, 1};
  const OfxPointD at{3, 4};
  CHECK(suite()->setColour(h, &red) == kOfxStatOK);
  CHECK(suite()->setLineWidth(h, 2) == kOfxStatOK);
  CHECK(suite()->setLineStipple(h, kOfxDrawLineStipplePatternDash) == kOfxStatOK);
  drawPoints(context, kOfxDrawPrimitiveRectangle, {{1, 2}, {5, 6}});
  CHECK(suite()->drawText(h, "label", &at, kOfxDrawTextAlignmentTop) == kOfxStatOK);
  context.close();

  const std::vector<DrawCommand>& commands = context.commands();
  CHECK(commands.size() == 5);
  if (commands.size() != 5)
    return;
  CHECK(commands[0].kind == DrawCommand::Kind::Colour);
  CHECK(commands[1].kind == DrawCommand::Kind::LineWidth);
  CHECK(commands[2].kind == DrawCommand::Kind::LineStipple);
  const DrawCommand& rectangle = commands[3];
  CHECK(rectangle.kind == DrawCommand::Kind::Primitive);
  CHECK(rectangle.primitive == kOfxDrawPrimitiveRectangle);
  CHECK(rectangle.points.size() == 2);
  CHECK(sameColour(rectangle.colour, red));
  CHECK(rectangle.lineWidth == 2);
  CHECK(rectangle.stipple == kOfxDrawLineStipplePatternDash);
  const DrawCommand& text = commands[4];
  CHECK(text.kind == DrawCommand::Kind::Text);
  CHECK(text.text == "label");
  CHECK(text.points.size() == 1 && text.points[0].x == 3 && text.points[0].y == 4);
  CHECK(text.alignment == kOfxDrawTextAlignmentTop);
  CHECK(sameColour(text.colour, red));
}

// Each Draw action starts a new list, and a refused call records nothing.
TEST_CASE(each_draw_action_starts_a_new_record) {
  RecordingDrawContext context;
  context.open();
  drawPoints(context, kOfxDrawPrimitiveLines, {{0, 0}, {1, 1}});
  context.close();
  CHECK(context.commands().size() == 1);
  context.open();
  CHECK(context.commands().empty());
  const OfxPointD one{0, 0};
  CHECK(suite()->draw(context.handle(), kOfxDrawPrimitiveLines, &one, 1) ==
        kOfxStatErrValue);
  CHECK(context.commands().empty());
  context.close();
}

TEST_CASE(the_palette_is_the_hosts_neutral_one) {
  RecordingDrawContext context;
  context.open();
  OfxRGBAColourF colour{};
  CHECK(suite()->getColour(context.handle(), kOfxStandardColourOverlayActive, &colour) ==
        kOfxStatOK);
  CHECK(sameColour(colour, {1, 1, 0, 1}));
  CHECK(suite()->getColour(context.handle(), kOfxStandardColourOverlayBackground,
                           &colour) == kOfxStatOK);
  CHECK(sameColour(colour, {0, 0, 0, 0}));
  CHECK(suite()->getColour(context.handle(), kOfxStandardColourOverlayText, &colour) ==
        kOfxStatOK);
  CHECK(sameColour(colour, {1, 1, 1, 1}));
  context.close();
}

TEST_CASE(a_summary_gives_the_call_its_points_and_its_colour) {
  DrawCommand line;
  line.primitive = kOfxDrawPrimitiveLineStrip;
  line.points = {{0, 0}, {2.5, 3}};
  line.colour = {1, 0.5f, 0, 1};
  CHECK(line.summary() == "line-strip x2 (0,0) (2.5,3) [1,0.5,0,1]");

  DrawCommand text;
  text.kind = DrawCommand::Kind::Text;
  text.text = "hi";
  text.points = {{1, 2}};
  CHECK(text.summary() == "text \"hi\" (1,2) [1,1,1,1]");

  DrawCommand colour;
  colour.kind = DrawCommand::Kind::Colour;
  colour.colour = {0, 0, 0, 0.5f};
  CHECK(colour.summary() == "colour [0,0,0,0.5]");

  DrawCommand width;
  width.kind = DrawCommand::Kind::LineWidth;
  width.lineWidth = 1.5f;
  CHECK(width.summary() == "line-width 1.5");

  DrawCommand stipple;
  stipple.kind = DrawCommand::Kind::LineStipple;
  stipple.stipple = kOfxDrawLineStipplePatternAltDash;
  CHECK(stipple.summary() == "line-stipple alt-dash");
}

TEST_CASE(each_primitive_and_stipple_has_a_name) {
  using testhost::drawPrimitiveName;
  using testhost::drawStippleName;
  CHECK(std::string(drawPrimitiveName(kOfxDrawPrimitiveLines)) == "lines");
  CHECK(std::string(drawPrimitiveName(kOfxDrawPrimitiveLineStrip)) == "line-strip");
  CHECK(std::string(drawPrimitiveName(kOfxDrawPrimitiveLineLoop)) == "line-loop");
  CHECK(std::string(drawPrimitiveName(kOfxDrawPrimitiveRectangle)) == "rectangle");
  CHECK(std::string(drawPrimitiveName(kOfxDrawPrimitivePolygon)) == "polygon");
  CHECK(std::string(drawPrimitiveName(kOfxDrawPrimitiveEllipse)) == "ellipse");
  CHECK(std::string(drawStippleName(kOfxDrawLineStipplePatternSolid)) == "solid");
  CHECK(std::string(drawStippleName(kOfxDrawLineStipplePatternDot)) == "dot");
  CHECK(std::string(drawStippleName(kOfxDrawLineStipplePatternDash)) == "dash");
  CHECK(std::string(drawStippleName(kOfxDrawLineStipplePatternAltDash)) == "alt-dash");
  CHECK(std::string(drawStippleName(kOfxDrawLineStipplePatternDotDash)) == "dot-dash");
}

// ---------------------------------------------------------------------------
// Rasterising
// ---------------------------------------------------------------------------

TEST_CASE(a_line_covers_the_pixels_between_its_ends) {
  CHECK(areExactly(plot(kOfxDrawPrimitiveLines, {{1, 2}, {5, 2}}),
                   {{1, 2}, {2, 2}, {3, 2}, {4, 2}, {5, 2}}));
  CHECK(areExactly(plot(kOfxDrawPrimitiveLines, {{3, 1}, {3, 4}}),
                   {{3, 1}, {3, 2}, {3, 3}, {3, 4}}));
  CHECK(areExactly(plot(kOfxDrawPrimitiveLines, {{4, 4}, {1, 1}}),
                   {{1, 1}, {2, 2}, {3, 3}, {4, 4}}));
}

// Lines joins each pair of points, a strip each point to the next, and a loop
// also the last point to the first.
TEST_CASE(lines_strips_and_loops_join_different_points) {
  const std::vector<OfxPointD> corners = {{0, 0}, {4, 0}, {4, 4}, {0, 4}};
  const Pixels lines = plot(kOfxDrawPrimitiveLines, corners);
  CHECK(row(lines, 0) == std::vector<int>({0, 1, 2, 3, 4}));
  CHECK(row(lines, 4) == std::vector<int>({0, 1, 2, 3, 4}));
  CHECK(row(lines, 2).empty());

  const Pixels strip = plot(kOfxDrawPrimitiveLineStrip, corners);
  CHECK(row(strip, 0) == std::vector<int>({0, 1, 2, 3, 4}));
  CHECK(row(strip, 2) == std::vector<int>({4}));
  CHECK(row(strip, 4) == std::vector<int>({0, 1, 2, 3, 4}));

  const Pixels loop = plot(kOfxDrawPrimitiveLineLoop, corners);
  CHECK(row(loop, 2) == std::vector<int>({0, 4}));
  CHECK(loop.size() == 16);
}

// A rectangle is filled, and covers both corners whichever order they come in.
TEST_CASE(a_rectangle_fills_the_pixels_between_its_corners) {
  const std::vector<std::pair<int, int>> filled = {{2, 3}, {3, 3}, {4, 3},
                                                   {2, 4}, {3, 4}, {4, 4}};
  CHECK(areExactly(plot(kOfxDrawPrimitiveRectangle, {{2, 3}, {4, 4}}), filled));
  CHECK(areExactly(plot(kOfxDrawPrimitiveRectangle, {{4, 4}, {2, 3}}), filled));
}

TEST_CASE(a_polygon_fills_its_inside) {
  const Pixels triangle = plot(kOfxDrawPrimitivePolygon, {{0, 0}, {10, 0}, {0, 10}});
  CHECK(triangle.count({1, 1}));
  CHECK(triangle.count({4, 4}));
  CHECK(triangle.count({8, 0}));
  CHECK(!triangle.count({6, 6}));
  CHECK(!triangle.count({9, 9}));
  for (const auto& [xy, colour] : triangle) CHECK(xy.first + xy.second <= 11);
}

// An ellipse is an outline inscribed in the rectangle of its two points.
TEST_CASE(an_ellipse_is_the_outline_inside_its_corners) {
  const Pixels ellipse = plot(kOfxDrawPrimitiveEllipse, {{2, 4}, {12, 10}});
  CHECK(ellipse.count({12, 7}));  // the ends of each axis
  CHECK(ellipse.count({2, 7}));
  CHECK(ellipse.count({7, 10}));
  CHECK(ellipse.count({7, 4}));
  CHECK(!ellipse.count({7, 7}));  // not filled
  for (const auto& [xy, colour] : ellipse) {
    CHECK(xy.first >= 2 && xy.first <= 12);
    CHECK(xy.second >= 4 && xy.second <= 10);
  }
}

// The stipple pattern decides which pixels along a line are drawn.
TEST_CASE(a_stipple_pattern_thins_a_line) {
  auto stippled = [](OfxDrawLineStipplePattern stipple) {
    return row(plot(kOfxDrawPrimitiveLines, {{0, 0}, {11, 0}}, stipple), 0);
  };
  CHECK(stippled(kOfxDrawLineStipplePatternSolid).size() == 12);
  CHECK(stippled(kOfxDrawLineStipplePatternDot) == std::vector<int>({0, 3, 6, 9}));
  CHECK(stippled(kOfxDrawLineStipplePatternDash) == std::vector<int>({0, 1, 2, 6, 7, 8}));
  CHECK(stippled(kOfxDrawLineStipplePatternAltDash) ==
        std::vector<int>({3, 4, 5, 9, 10, 11}));
  CHECK(stippled(kOfxDrawLineStipplePatternDotDash) ==
        std::vector<int>({0, 2, 3, 4, 5, 8, 10, 11}));
}

// Nothing is plotted outside the viewport.
TEST_CASE(rasterising_clips_to_the_viewport) {
  const Pixels line = plot(kOfxDrawPrimitiveLines, {{-3, 2}, {20, 2}});
  CHECK(row(line, 2).size() == 16);
  CHECK(line.size() == 16);
  const Pixels rectangle = plot(kOfxDrawPrimitiveRectangle, {{-5, -5}, {1, 20}});
  CHECK(rectangle.size() == 2 * 16);
  const Pixels polygon = plot(kOfxDrawPrimitivePolygon, {{-8, -8}, {60, -8}, {-8, 60}});
  CHECK(polygon.size() == 16 * 16);
  for (const auto& [xy, colour] : polygon)
    CHECK(xy.first >= 0 && xy.first < 16 && xy.second >= 0 && xy.second < 16);
}

// The mapping takes canonical coordinates to viewport pixels: subtract the
// origin, then divide by the pixel scale.
TEST_CASE(rasterising_maps_canonical_coordinates_to_the_viewport) {
  RecordingDrawContext context;
  context.open();
  drawPoints(context, kOfxDrawPrimitiveRectangle, {{14, 24}, {14, 24}});
  context.close();
  CHECK(areExactly(plotted(context, {{10, 20}, {2, 2}, {8, 8}}), {{2, 2}}));
  // A pixel scale of 0 counts as 1.
  CHECK(areExactly(plotted(context, {{10, 20}, {0, 0}, {8, 8}}), {{4, 4}}));
}

// Each primitive is plotted in its own colour, later primitives over earlier
// ones. Text plots nothing.
TEST_CASE(each_primitive_is_plotted_in_its_own_colour) {
  RecordingDrawContext context;
  context.open();
  const OfxRGBAColourF red{1, 0, 0, 1}, blue{0, 0, 1, 1};
  const OfxPointD at{8, 8};
  CHECK(suite()->setColour(context.handle(), &red) == kOfxStatOK);
  drawPoints(context, kOfxDrawPrimitiveRectangle, {{0, 0}, {3, 3}});
  CHECK(suite()->setColour(context.handle(), &blue) == kOfxStatOK);
  drawPoints(context, kOfxDrawPrimitiveLines, {{0, 0}, {3, 0}});
  CHECK(suite()->drawText(context.handle(), "text", &at, 0) == kOfxStatOK);
  context.close();
  const Pixels pixels = plotted(context, kViewport);
  CHECK(pixels.size() == 16);
  CHECK(sameColour(pixels.at({1, 1}), red));
  CHECK(sameColour(pixels.at({1, 0}), blue));
  CHECK(!pixels.count({8, 8}));
}
