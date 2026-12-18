// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <ofxColour.h>
#include <ofxCore.h>
#include <ofxImageEffect.h>
#include <ofxParam.h>
#include <openfx/host/ofxEffect.h>
#include <openfx/ofxColourspaces.h>
#include <openfx/ofxPixels.h>

#include <array>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace testhost {

// openfx-cpp's effect model, from which this host derives its own classes.
using openfx::host::Clip;
using openfx::host::EffectDescriptor;
using openfx::host::Image;
using openfx::host::Param;
using openfx::host::ParamSet;
using openfx::host::ParamValue;
using openfx::host::PropertySet;

// ---------------------------------------------------------------------------
// Pixels
// ---------------------------------------------------------------------------

using Depth = openfx::PixelDepth;
using Components = openfx::PixelComponents;

// Host-owned pixel storage: one image plane in an OFX layout (bottom-up rows).
class ImageBuffer {
 public:
  // rowPadding adds unused bytes to each row, as a host with aligned strides would.
  static std::shared_ptr<ImageBuffer> create(OfxRectI bounds, Components components,
                                             Depth depth, int rowPadding = 0);

  const OfxRectI& bounds() const { return bounds_; }
  int width() const { return bounds_.x2 - bounds_.x1; }
  int height() const { return bounds_.y2 - bounds_.y1; }
  Components components() const { return components_; }
  Depth depth() const { return depth_; }
  int channels() const;
  int bytesPerChannel() const;
  int rowBytes() const { return width() * channels() * bytesPerChannel() + rowPadding_; }
  std::byte* data() { return data_.data() + kGuardBytes; }
  const std::byte* data() const { return data_.data() + kGuardBytes; }
  // The pixel storage is surrounded by guard bytes. Returns a description of
  // any guard bytes that the plugin overwrote ("before"/"after"), or empty.
  std::string checkGuards() const;

  // Pixel access as RGBA floats in [0, 1], at absolute coordinates.
  std::array<float, 4> pixel(int x, int y) const;
  void setPixel(int x, int y, std::array<float, 4> rgba);

  // The first byte of the pixel at absolute (x, y), where a view rooted at that
  // pixel starts.
  std::byte* pixelData(int x, int y);
  const std::byte* pixelData(int x, int y) const;

  std::shared_ptr<ImageBuffer> converted(Components components, Depth depth) const;
  // The same pixels with the bounds moved to start at origin, and with the given
  // row padding.
  std::shared_ptr<ImageBuffer> reframed(OfxPointI origin, int rowPadding) const;
  // The render scale and pixel aspect ratio of the pixels, which map them to
  // canonical coordinates. An image that a plugin renders at a proxy scale
  // keeps that scale, so that the next plugin in a chain gets the image at the
  // right size. An image read or made by the host has scale 1 and aspect 1.
  OfxPointD scale() const { return scale_; }
  double par() const { return par_; }
  void setScale(OfxPointD scale, double par) {
    scale_ = scale;
    par_ = par;
  }
  // The region that the pixels cover, in canonical coordinates.
  OfxRectD canonicalBounds() const;
  // The same image at another render scale and pixel aspect ratio, by nearest
  // neighbour.
  std::shared_ptr<ImageBuffer> resampled(OfxPointD scale, double par) const;
  // Number of NaN or infinite channel values (always 0 for integer depths).
  size_t nonFiniteCount() const;

 private:
  static constexpr size_t kGuardBytes = 256;
  static constexpr std::byte kGuardPattern{0xA5};
  ImageBuffer() = default;
  OfxRectI bounds_{};
  OfxPointD scale_{1.0, 1.0};
  double par_ = 1.0;
  int rowPadding_ = 0;
  Components components_ = Components::RGBA;
  Depth depth_ = Depth::Float;
  std::vector<std::byte> data_;
};

// ---------------------------------------------------------------------------
// The host's own clips and images
// ---------------------------------------------------------------------------

// An image handle, together with the buffer that the handle describes.
struct TestImage : Image {
  std::shared_ptr<ImageBuffer> buffer;
};

// A clip instance: the pixels attached to it and the image handles the plugin
// currently holds for it.
class TestClip : public Clip {
 public:
  using Clip::Clip;

  std::shared_ptr<ImageBuffer> buffer;  // connected input, or the rendered output
  std::shared_ptr<ImageBuffer> scaled;  // buffer resampled to the render scale
  std::vector<std::unique_ptr<TestImage>> liveImages;

  // The pixels the plugin sees for the render in flight.
  const std::shared_ptr<ImageBuffer>& renderBuffer() const {
    return scaled ? scaled : buffer;
  }
};

// ---------------------------------------------------------------------------
// The project an effect renders in
// ---------------------------------------------------------------------------

struct Project {
  int width = 64;
  int height = 64;
  double frameRate = 24.0;
  double firstFrame = 0;
  int frames = 1;
  // Whether this run renders a sequence in frame order, which is what the
  // instance tells a plugin through kOfxImageEffectInstancePropSequentialRender.
  bool sequential = false;
  // Bottom-left of the project sub-window (kOfxImageEffectPropProjectOffset).
  int originX = 0;
  int originY = 0;
  // The component type and pixel depth to negotiate when the plugin supports
  // them. Otherwise the host takes the first type that each clip lists, and the
  // first supported depth of float, byte and short, in that order. Hosts differ
  // here, so these are options.
  std::optional<Components> preferredComponents;
  std::optional<Depth> preferredDepth;
  // The components, by name, that GetClipPreferences offers for the output of
  // an effect with no inputs, such as a generator. If empty, the host offers
  // the output clip's own components. Hosts differ here too: with no input to
  // follow, a host may offer kOfxImageComponentNone, and if the plugin keeps
  // that, the host renders no pixels for it.
  std::string outputComponents;
  // Colour management (OFX 1.5): the style the host advertises, and the
  // colourspace of the input images that the host supplies. An empty
  // colourspace means the host's default for the style.
  openfx::ColourManagementStyle colourManagement = openfx::ColourManagementStyle::None;
  std::string colourspace;
  // Whether the host holds each input clip's colourspace with no value until the
  // clip's input is connected, and the output's until the plugin chooses it, as
  // a host may that doesn't know a clip's colourspace when it creates the
  // instance.
  bool colourspaceOnConnect = false;
};

// ---------------------------------------------------------------------------
// How a frame is rendered
// ---------------------------------------------------------------------------

// Whether a frame renders in one Render action or several, and at what proxy
// scale. Each option needs the plugin to declare support: tiles need
// kOfxImageEffectPropSupportsTiles and a scale below 1 needs
// kOfxImageEffectPropSupportsMultiResolution.
struct RenderOptions {
  int tiles = 1;                      // tiles x tiles over the render window
  int tileWidth = 0, tileHeight = 0;  // a fixed tile size instead, if non-zero
  bool checkTiles = false;            // also render the whole frame, and compare
  OfxPointD renderScale{1.0, 1.0};

  bool tiled() const { return tiles > 1 || tileWidth > 0 || tileHeight > 0; }
  bool scaled() const { return renderScale.x != 1.0 || renderScale.y != 1.0; }
};

// ---------------------------------------------------------------------------
// The effect instance
// ---------------------------------------------------------------------------

class EffectInstance : public openfx::host::EffectInstance {
 public:
  EffectInstance(const EffectDescriptor& contextDescriptor, const Project& project);
  ~EffectInstance() override;

  void connectInput(std::string_view clipName, std::shared_ptr<ImageBuffer> image);
  // Sets a parameter's value, or a keyframe at time, with the InstanceChanged
  // actions around the change.
  void setParam(std::string_view name, std::string_view value,
                std::optional<OfxTime> time = std::nullopt);
  // Presses a push button at time, sending the InstanceChanged actions that a
  // user's click would send.
  void pressButton(std::string_view name, OfxTime time);
  // Runs GetClipPreferences, then GetOutputColourspace. The specification says
  // to recompute the output colourspace whenever anything colour-related
  // changes, and the plugin's colourspace preferences arrive with the clip
  // preferences.
  void updateClipPreferences();
  // Whether the host connects this effect's inputs. Set this to false before
  // the clip preferences for an effect whose inputs the host leaves unconnected.
  void setInputsConnected(bool connected) { inputsConnected_ = connected; }
  void setRenderOptions(const RenderOptions& options) { options_ = options; }
  std::shared_ptr<ImageBuffer> renderFrame(double time);
  // How many frames --check-tiles found to differ from the whole frame.
  int tileMismatches() const { return tileMismatches_; }

  // A sequence of frames: one BeginSequenceRender for the whole range, then a
  // renderFrame() per frame, then one EndSequenceRender. The host renders the
  // frames in order, so the renders carry the sequential render status.
  void beginSequence(OfxRangeD range, double frameStep);
  void endSequence();

 protected:
  std::unique_ptr<Clip> makeClip(const Clip& descriptorClip) override;
  openfx::host::ClipProperties clipProperties(const Clip& descriptorClip) const override;
  void beforeAction(const char* action, PropertySet* inArgs,
                    PropertySet* outArgs) override;

  Image* fetchImage(Clip& clip, OfxTime time, const OfxRectD* region) override;
  void releaseImage(Image& image) override;
  bool clipRegionOfDefinition(Clip& clip, OfxTime time, OfxRectD& out) override;

 private:
  // The range that beginSequence() opened, while the sequence is open.
  struct Sequence {
    OfxRangeD range;
    double step;
  };

  static TestClip& pixels(Clip& clip) { return static_cast<TestClip&>(clip); }
  OfxRectI projectRect() const;  // the project sub-window, in canonical coordinates
  void scaleNormalisedDefault(Param& p);
  double pixelAspectRatio(const Clip& clip) const;

  // The scale to render at: the requested one if the plugin supports multiple
  // resolutions, else 1, with an info line saying so.
  OfxPointD effectiveRenderScale();
  // Resample every connected input to the render scale, for the render in flight.
  void scaleInputs();
  // The render window split into tiles, in pixel coordinates. The result is the
  // whole window unless tiling is on and the plugin supports tiles.
  std::vector<OfxRectI> tilesOf(const OfxRectI& window);
  // One Render action per tile, each seeing only its own part of the output.
  OfxStatus renderTiles(openfx::host::RenderArgs& args,
                        const std::vector<OfxRectI>& tiles);
  // Runs one Render action. With Metal or CUDA, the plugin's images are Metal
  // buffers or device memory, and the output pixels are read back once the GPU
  // has finished.
  OfxStatus renderAction(const openfx::host::RenderArgs& args);
  // Whether the host offers Metal render and the plugin supports it.
  bool rendersWithMetal() const;
  // The same for CUDA, and whether the plugin takes the host's stream.
  bool rendersWithCuda() const;
  bool takesCudaStream() const;
  // A string property of the plugin: the instance's value, or else the
  // descriptor's.
  std::optional<std::string> pluginString(const char* property) const;
  // Renders the whole frame as well, and reports the first pixel that differs,
  // since an assembled tiled render must equal an untiled render. Leaves the
  // tiled frame as the result, so the output still comes from the tiled render.
  void compareWithWholeFrame(openfx::host::RenderArgs args, const OfxRectI& window,
                             int rowPadding);
  // The output of an effect that claimed identity, instead of a render.
  void copyIdentity(const openfx::host::Identity& identity, OfxTime time,
                    const OfxRectI& window);

  // Colour management. The style and the input colourspaces are settled before
  // the instance is created, because a plugin reads them from its first action
  // onwards. The output colourspace is negotiated after the clip preferences.
  void setUpColourManagement();
  void negotiateOutputColourspace();
  std::vector<std::string> preferredColourspaces() const;

  // Before the render, the plugin declared what it needs from each input. A
  // host that supplies only what was asked for would return nothing for a fetch
  // outside those needs, so this host warns about such a fetch instead.
  void checkDeclaredNeeds(const Clip& clip, OfxTime time) const;
  // The host declares no support for multiple clip depths, so the host warns
  // when a plugin's clip preferences put clips at different depths.
  void checkClipDepths(const openfx::host::ClipPreferences& answer) const;
  // The host has no half-float images, and gives a clip no components only
  // when it offers none, so it refuses a reply that asks for either.
  void refuseUnsupportedFormats(openfx::host::ClipPreferences& answer) const;
  // Whether the host will connect any input clip. A generator has no input
  // clips, and --no-input leaves an optional input unconnected.
  bool connectsInputs() const;
  bool inputsConnected_ = true;
  openfx::host::RenderArgs sequenceArgs(double time) const;

  Project project_;
  Depth depth_;  // the pixel depth negotiated for every clip of this instance
  RenderOptions options_;
  OfxPointD renderScale_{1.0, 1.0};  // in force for the render in flight
  OfxRectI tileWindow_{};            // the tile the output image is a view of
  int tileMismatches_ = 0;
  std::optional<Sequence> sequence_;
  std::shared_ptr<ImageBuffer> output_;
  // The GPU that the render in flight runs on, and the GPU images given to the
  // plugin. These are copies of the host's images, and an output image is read
  // back after the render.
  enum class Gpu { None, Metal, Cuda };
  struct GpuImage {
    void* buffer;  // id<MTLBuffer>, or CUdeviceptr
    std::shared_ptr<ImageBuffer> pixels;
    OfxRectI bounds;
    bool output;
  };
  Gpu renderingOn_ = Gpu::None;
  std::vector<GpuImage> gpuImages_;
  openfx::ColourManagementStyle colourStyle_ = openfx::ColourManagementStyle::None;
  std::string inputColourspace_;
  // Per input clip, as of the frame being rendered.
  std::map<std::string, OfxRectD> regionsOfInterest_;
  std::map<std::string, std::vector<OfxRangeD>> framesNeeded_;
};

// ---------------------------------------------------------------------------
// Command-line parameter values and pretty printing
// ---------------------------------------------------------------------------

// Parses "1.5", "0.2,0.4,0.6,1" or "true,false" for the numeric kinds, and a
// choice or string otherwise. Returns false if the text doesn't fit the parameter.
bool parseParam(const Param& p, std::string_view text, ParamValue& value);
// The parameter's value at a time, as parseParam would accept it, with strings
// quoted.
std::string paramValueString(const Param& p, OfxTime time);
// Human-readable summary of a descriptor's contexts, clips and params.
std::string describeEffect(const EffectDescriptor& desc);
// Every property of the descriptor in its context, and of each of its clips and
// params, one per line, so that two plugins' definitions can be compared.
std::string dumpEffectProps(const EffectDescriptor& desc);

}  // namespace testhost
