// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause
#include "Effect.h"

#include "Cuda.h"
#include "Host.h"
#include "Metal.h"

#include <ofxGPURender.h>
#include <openfx/host/ofxPropSetAccessors.h>
#include <openfx/ofxCoords.h>
#include <openfx/ofxExceptions.h>
#include <openfx/ofxLog.h>
#include <openfx/ofxMisc.h>
#include <openfx/ofxPropsAccess.h>
#include <openfx/ofxStatusStrings.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <sstream>
#include <stdexcept>

namespace testhost {

namespace {

std::string join(const std::vector<std::string>& v) {
  std::string out;
  for (size_t i = 0; i < v.size(); ++i) out += (i ? ", " : "") + v[i];
  return out;
}

// The host's preferred type if the clip supports it, else the first type the plugin
// lists.
Components pickComponents(const PropertySet& clipDesc,
                          std::optional<Components> preferred) {
  auto supported = clipDesc.getStrings(kOfxImageEffectPropSupportedComponents);
  if (preferred && std::find(supported.begin(), supported.end(),
                             openfx::pixelComponentsName(*preferred)) != supported.end())
    return *preferred;
  for (const auto& name : supported) {
    if (auto c = openfx::pixelComponentsFromName(name); c && *c != Components::None)
      return *c;
  }
  return Components::RGBA;
}

Depth pickDepth(const EffectDescriptor& desc, std::optional<Depth> preferred) {
  auto supported = desc.supportedDepths();
  if (preferred &&
      std::find(supported.begin(), supported.end(), *preferred) != supported.end())
    return *preferred;
  for (Depth d : {Depth::Float, Depth::Byte, Depth::Short})
    if (std::find(supported.begin(), supported.end(), d) != supported.end())
      return d;
  return Depth::Float;
}

// Canonical and pixel coordinates. There are no fields here, so the field
// scale is 1.
using openfx::intersection;
using openfx::isEmpty;
using openfx::toCanonical;
using openfx::toPixelEnclosing;

// Two frame times closer than this are the same frame.
constexpr double kFrameTolerance = 1e-9;

bool sameRect(const OfxRectI& a, const OfxRectI& b) {
  return a.x1 == b.x1 && a.y1 == b.y1 && a.x2 == b.x2 && a.y2 == b.y2;
}

std::string rectString(const OfxRectI& r) {
  std::ostringstream os;
  os << "(" << r.x1 << "," << r.y1 << ")-(" << r.x2 << "," << r.y2 << ")";
  return os.str();
}

// The project properties that openfx::host::EffectInstance sets on an instance.
// The extent is rooted at 0,0, while the project window starts at the image's
// origin.
openfx::host::InstanceProject instanceProject(const Project& p) {
  double w = p.width, h = p.height, ox = p.originX, oy = p.originY;
  openfx::host::InstanceProject ip;
  ip.size = {w, h};
  ip.offset = {ox, oy};
  ip.extent = {std::max(w, ox + w), std::max(h, oy + h)};
  ip.frameRate = p.frameRate;
  ip.duration = p.frames;
  ip.sequentialRender = p.sequential;
  return ip;
}

// The frame ranges of one clip, for a log line.
std::string rangesString(const std::vector<OfxRangeD>& ranges) {
  std::ostringstream os;
  for (size_t i = 0; i < ranges.size(); ++i)
    os << (i ? ", " : "") << ranges[i].min << ".." << ranges[i].max;
  return os.str();
}

// ---------------------------------------------------------------------------
// Colour management
// ---------------------------------------------------------------------------

using openfx::ColourManagementStyle;

// The colourspace of the input images that this host supplies, and the
// colourspace its viewport would use. Under Basic each is a family of
// colourspaces; under Core each is a particular colourspace from the config.
// The host converts nothing in either case, so these are only labels for the
// pixels it already has.
const char* defaultWorkingColourspace(ColourManagementStyle style) {
  return style == ColourManagementStyle::Basic ? kOfxColourspaceOfxSceneLinear
                                               : kOfxColourspaceACEScg;
}
const char* displayColourspace(ColourManagementStyle style) {
  return style == ColourManagementStyle::Basic ? kOfxColourspaceOfxDisplaySdr
                                               : kOfxColourspaceSrgbDisplay;
}

// Colour management does not apply to a mask, nor to a clip that carries a
// single alpha channel; kOfxImageClipPropColourspace stays unset on such clips.
bool colourManagementDisabled(const Clip& clip) {
  if (clip.props().getInt(kOfxImageClipPropIsMask))
    return true;
  auto supported = clip.props().getStrings(kOfxImageEffectPropSupportedComponents);
  return supported.size() == 1 && supported.front() == kOfxImageComponentAlpha;
}

// The style to use with one plugin. The specification orders the styles
// OCIO > Full > Core > Basic, and the host chooses the highest style that both
// the host and the plugin support. So a plugin that asks for more than this
// host offers gets the host's own style, whose colourspaces are a subset of
// the ones the plugin asked for.
ColourManagementStyle negotiateStyle(const EffectDescriptor& desc) {
  const ColourManagementStyle hostStyle = colourManagementStyle();
  if (hostStyle == ColourManagementStyle::None)
    return ColourManagementStyle::None;
  const std::string declared =
      desc.props().getString(kOfxImageEffectPropColourManagementStyle);
  if (declared.empty())
    return ColourManagementStyle::None;  // the plugin asked for no colour management
  const auto pluginStyle = openfx::colourManagementStyleFromName(declared);
  if (!pluginStyle) {
    openfx::Logger::warn(
        "plugin declares colour management style '{}', which is not one of the styles "
        "the specification names",
        declared);
    return ColourManagementStyle::None;
  }
  if (*pluginStyle > hostStyle)
    openfx::Logger::debug(
        "plugin asks for {} colour management; this host offers {} at most, whose "
        "colourspaces are a subset of the ones it asked for",
        declared, openfx::colourManagementStyleName(hostStyle));
  return std::min(*pluginStyle, hostStyle);
}

// Read and write channel c of the pixel at p. A row may start at any byte,
// because the host offers row padding that is not a multiple of the channel
// size, so a channel is copied rather than accessed through a pointer to its
// type.
template <class T>
T loadChannel(const std::byte* p, int c) {
  T value;
  std::memcpy(&value, p + static_cast<size_t>(c) * sizeof(T), sizeof(T));
  return value;
}

template <class T>
void storeChannel(std::byte* p, int c, T value) {
  std::memcpy(p + static_cast<size_t>(c) * sizeof(T), &value, sizeof(T));
}

}  // namespace

// ---------------------------------------------------------------------------
// Pixels
// ---------------------------------------------------------------------------

std::shared_ptr<ImageBuffer> ImageBuffer::create(OfxRectI bounds, Components components,
                                                 Depth depth, int rowPadding) {
  std::shared_ptr<ImageBuffer> img(new ImageBuffer);
  img->bounds_ = bounds;
  img->components_ = components;
  img->depth_ = depth;
  img->rowPadding_ = std::max(0, rowPadding);
  size_t pixels = static_cast<size_t>(img->rowBytes()) * std::max(0, img->height());
  img->data_.assign(pixels + 2 * kGuardBytes, kGuardPattern);
  std::fill_n(img->data_.begin() + kGuardBytes, pixels, std::byte{0});
  return img;
}

std::string ImageBuffer::checkGuards() const {
  auto intact = [&](size_t from) {
    for (size_t i = from; i < from + kGuardBytes; ++i)
      if (data_[i] != kGuardPattern)
        return false;
    return true;
  };
  bool before = !intact(0), after = !intact(data_.size() - kGuardBytes);
  if (before && after)
    return "before and after";
  return before ? "before" : after ? "after" : "";
}

int ImageBuffer::channels() const { return openfx::channelCount(components_); }

int ImageBuffer::bytesPerChannel() const { return openfx::bytesPerChannel(depth_); }

std::byte* ImageBuffer::pixelData(int x, int y) {
  return data() + static_cast<size_t>(y - bounds_.y1) * rowBytes() +
         static_cast<size_t>(x - bounds_.x1) * channels() * bytesPerChannel();
}

const std::byte* ImageBuffer::pixelData(int x, int y) const {
  return const_cast<ImageBuffer*>(this)->pixelData(x, y);
}

std::array<float, 4> ImageBuffer::pixel(int x, int y) const {
  const std::byte* p = pixelData(x, y);
  auto read = [&](int c) -> float {
    switch (depth_) {
      case Depth::Byte:
        return loadChannel<uint8_t>(p, c) / 255.f;
      case Depth::Short:
        return loadChannel<uint16_t>(p, c) / 65535.f;
      case Depth::Float:
        return loadChannel<float>(p, c);
      case Depth::Half:
        throw std::logic_error("this host has no half-float images");
      case Depth::None:
        break;
    }
    return 0.f;
  };
  switch (components_) {
    case Components::RGBA:
      return {read(0), read(1), read(2), read(3)};
    case Components::RGB:
      return {read(0), read(1), read(2), 1.f};
    case Components::Alpha: {
      float a = read(0);
      return {a, a, a, a};
    }
    case Components::None:
      break;
  }
  return {};
}

void ImageBuffer::setPixel(int x, int y, std::array<float, 4> rgba) {
  std::byte* p = pixelData(x, y);
  auto write = [&](int c, float v) {
    switch (depth_) {
      case Depth::Byte:
        storeChannel(p, c,
                     static_cast<uint8_t>(std::lround(std::clamp(v, 0.f, 1.f) * 255.f)));
        break;
      case Depth::Short:
        storeChannel(
            p, c, static_cast<uint16_t>(std::lround(std::clamp(v, 0.f, 1.f) * 65535.f)));
        break;
      case Depth::Float:
        storeChannel(p, c, v);
        break;
      case Depth::Half:
        throw std::logic_error("this host has no half-float images");
      case Depth::None:
        break;
    }
  };
  switch (components_) {
    case Components::RGBA:
      for (int c = 0; c < 4; ++c) write(c, rgba[c]);
      break;
    case Components::RGB:
      for (int c = 0; c < 3; ++c) write(c, rgba[c]);
      break;
    case Components::Alpha:
      write(0, rgba[3]);
      break;
    case Components::None:
      break;
  }
}

std::shared_ptr<ImageBuffer> ImageBuffer::converted(Components components,
                                                    Depth depth) const {
  auto out = create(bounds_, components, depth, rowPadding_);
  out->setScale(scale_, par_);
  for (int y = bounds_.y1; y < bounds_.y2; ++y)
    for (int x = bounds_.x1; x < bounds_.x2; ++x) out->setPixel(x, y, pixel(x, y));
  return out;
}

std::shared_ptr<ImageBuffer> ImageBuffer::reframed(OfxPointI origin,
                                                   int rowPadding) const {
  auto out = create({origin.x, origin.y, origin.x + width(), origin.y + height()},
                    components_, depth_, rowPadding);
  out->setScale(scale_, par_);
  for (int y = 0; y < height(); ++y)
    for (int x = 0; x < width(); ++x)
      out->setPixel(origin.x + x, origin.y + y, pixel(bounds_.x1 + x, bounds_.y1 + y));
  return out;
}

OfxRectD ImageBuffer::canonicalBounds() const {
  return toCanonical(bounds_, scale_, par_);
}

std::shared_ptr<ImageBuffer> ImageBuffer::resampled(OfxPointD scale, double par) const {
  OfxRectI b = toPixelEnclosing(canonicalBounds(), scale, par);
  b.x2 = std::max(b.x2, b.x1 + 1);  // a proxy of an image is never empty
  b.y2 = std::max(b.y2, b.y1 + 1);
  auto out = create(b, components_, depth_, rowPadding_);
  out->setScale(scale, par);
  if (width() <= 0 || height() <= 0)
    return out;
  for (int y = b.y1; y < b.y2; ++y)
    for (int x = b.x1; x < b.x2; ++x) {
      // The canonical point at the centre of the new pixel, and then the pixel
      // of this image that covers that point.
      double cx = (x + 0.5) * par / scale.x, cy = (y + 0.5) / scale.y;
      int sx = int(std::floor(cx * scale_.x / par_));
      int sy = int(std::floor(cy * scale_.y));
      out->setPixel(x, y,
                    pixel(std::clamp(sx, bounds_.x1, bounds_.x2 - 1),
                          std::clamp(sy, bounds_.y1, bounds_.y2 - 1)));
    }
  return out;
}

size_t ImageBuffer::nonFiniteCount() const {
  if (depth_ != Depth::Float)
    return 0;
  size_t n = 0;
  for (int y = bounds_.y1; y < bounds_.y2; ++y)
    for (int x = bounds_.x1; x < bounds_.x2; ++x)
      for (float v : pixel(x, y))
        if (!std::isfinite(v))
          ++n;
  return n;
}

// ---------------------------------------------------------------------------
// Parameter values on the command line, and pretty printing
// ---------------------------------------------------------------------------

bool parseParam(const Param& p, std::string_view text, ParamValue& value) {
  value = ParamValue();
  if (p.kind() == Param::Kind::String || p.kind() == Param::Kind::Bytes) {
    value.str = text;
    return true;
  }
  if (p.kind() == Param::Kind::None)
    return false;
  std::vector<std::string> parts;
  for (size_t start = 0; start <= text.size();) {
    size_t comma = text.find(',', start);
    if (comma == std::string_view::npos)
      comma = text.size();
    parts.emplace_back(text.substr(start, comma - start));
    start = comma + 1;
  }
  if (static_cast<int>(parts.size()) != p.arity())
    return false;
  value.doubles.assign(p.kind() == Param::Kind::Double ? p.arity() : 0, 0.0);
  value.ints.assign(p.kind() == Param::Kind::Int ? p.arity() : 0, 0);
  try {
    for (int i = 0; i < p.arity(); ++i) {
      const std::string& part = parts[i];
      if (p.kind() == Param::Kind::Double)
        value.doubles[i] = std::stod(part);
      else if (part == "true" || part == "on")
        value.ints[i] = 1;
      else if (part == "false" || part == "off")
        value.ints[i] = 0;
      else
        value.ints[i] = std::stoi(part);
    }
  } catch (const std::exception&) {
    return false;
  }
  return true;
}

std::string paramValueString(const Param& p, OfxTime time) {
  const ParamValue v = p.value(time);
  std::ostringstream os;
  switch (p.kind()) {
    case Param::Kind::Double:
      for (size_t i = 0; i < v.doubles.size(); ++i) os << (i ? "," : "") << v.doubles[i];
      break;
    case Param::Kind::Int:
      for (size_t i = 0; i < v.ints.size(); ++i) os << (i ? "," : "") << v.ints[i];
      break;
    case Param::Kind::String:
      os << '"' << v.str << '"';
      break;
    case Param::Kind::Bytes:
      os << v.str.size() << " bytes";
      break;
    case Param::Kind::None:
      os << "-";
      break;
  }
  return os.str();
}

std::string dumpEffectProps(const EffectDescriptor& desc) {
  std::ostringstream os;
  os << "  descriptor in context " << desc.context() << ":\n"
     << desc.props().dump("    ");
  for (const auto& c : desc.clips())
    os << "  clip " << c->name() << ":\n" << c->props().dump("    ");
  for (const auto& prm : desc.params().params())
    os << "  param " << prm->name() << ":\n" << prm->props().dump("    ");
  return os.str();
}

std::string describeEffect(const EffectDescriptor& desc) {
  std::ostringstream os;
  const PropertySet& p = desc.props();
  os << "  label:        " << p.getString(kOfxPropLabel) << "\n";
  os << "  grouping:     " << p.getString(kOfxImageEffectPluginPropGrouping) << "\n";
  os << "  contexts:     " << join(desc.supportedContexts()) << "\n";
  os << "  pixel depths: " << join(p.getStrings(kOfxImageEffectPropSupportedPixelDepths))
     << "\n";
  os << "  tiles: " << p.getInt(kOfxImageEffectPropSupportsTiles)
     << "  multires: " << p.getInt(kOfxImageEffectPropSupportsMultiResolution)
     << "  temporal: " << p.getInt(kOfxImageEffectPropTemporalClipAccess)
     << "  thread safety: " << p.getString(kOfxImageEffectPluginRenderThreadSafety)
     << "\n";
  if (!desc.context().empty()) {
    os << "  context " << desc.context() << ":\n";
    for (const auto& c : desc.clips()) {
      const PropertySet& cp = c->props();
      os << "    clip " << c->name() << ": "
         << join(cp.getStrings(kOfxImageEffectPropSupportedComponents))
         << (cp.getInt(kOfxImageClipPropOptional) ? " optional" : "")
         << (cp.getInt(kOfxImageClipPropIsMask) ? " mask" : "") << "\n";
    }
    for (const auto& prm : desc.params().params()) {
      const PropertySet& pp = prm->props();
      os << "    param " << prm->name() << " (" << prm->type() << ")";
      if (prm->kind() != Param::Kind::None) {
        Param tmp(prm->name(), prm->type(), &pp);
        tmp.initFromDefault();
        os << " default=" << paramValueString(tmp, 0);
      }
      if (std::string parent = pp.getString(kOfxParamPropParent); !parent.empty())
        os << " in " << parent;
      if (std::string hint = pp.getString(kOfxParamPropHint); !hint.empty())
        os << "  \"" << hint << '"';
      os << "\n";
    }
  }
  return os.str();
}

// ---------------------------------------------------------------------------
// EffectInstance
// ---------------------------------------------------------------------------

EffectInstance::EffectInstance(const EffectDescriptor& contextDescriptor,
                               const Project& project)
    : openfx::host::EffectInstance(contextDescriptor, instanceProject(project)),
      project_(project), depth_(pickDepth(contextDescriptor, project.preferredDepth)),
      colourStyle_(negotiateStyle(contextDescriptor)) {
  createClips();
  for (const auto& p : params().params()) scaleNormalisedDefault(*p);
  setUpColourManagement();
}

EffectInstance::~EffectInstance() {
  try {  // a sequence abandoned by an error still ends, for the plugin's sake
    endSequence();
    // A last chance for the plugin to flush its private state. A destructor
    // cannot stop anything, so a failure is only reported.
    if (const OfxStatus s = syncPrivateData(); !openfx::host::actionSucceeded(s))
      openfx::Logger::error("SyncPrivateData failed: {}", ofxStatusToString(s));
  } catch (...) {
    // A destructor may not throw. destroyInstance() reports its own failures.
    openfx::logCurrentException("end sequence or sync private data");
  }
  destroyInstance();
}

std::unique_ptr<Clip> EffectInstance::makeClip(const Clip& descriptorClip) {
  return std::make_unique<TestClip>(descriptorClip.name(), "ClipInstance",
                                    &descriptorClip.props());
}

openfx::host::ClipProperties EffectInstance::clipProperties(
    const Clip& descriptorClip) const {
  openfx::host::ClipProperties cp;
  cp.components = pickComponents(descriptorClip.props(), project_.preferredComponents);
  cp.depth = depth_;
  cp.frameRate = project_.frameRate;
  cp.frameRange = {project_.firstFrame, project_.firstFrame + project_.frames - 1};
  return cp;
}

// A spatial double param may declare its default in normalised coordinates.
// The host converts that default to canonical coordinates by scaling it by the
// project size, and adds the project offset to an absolute position.
void EffectInstance::scaleNormalisedDefault(Param& p) {
  if (p.kind() != Param::Kind::Double)
    return;
  if (p.props().getString(kOfxParamPropDefaultCoordinateSystem) !=
      kOfxParamCoordinatesNormalised)
    return;
  std::string type = p.props().getString(kOfxParamPropDoubleType);
  double w = project_.width, h = project_.height;
  double x0 = 0.0, y0 = 0.0;
  if (type == kOfxParamDoubleTypeXAbsolute || type == kOfxParamDoubleTypeYAbsolute ||
      type == kOfxParamDoubleTypeXYAbsolute) {
    x0 = project_.originX;
    y0 = project_.originY;
  }
  ParamValue v = p.value(0);
  if (type == kOfxParamDoubleTypeX || type == kOfxParamDoubleTypeXAbsolute)
    v.doubles[0] = x0 + v.doubles[0] * w;
  else if (type == kOfxParamDoubleTypeY || type == kOfxParamDoubleTypeYAbsolute)
    v.doubles[0] = y0 + v.doubles[0] * h;
  else if ((type == kOfxParamDoubleTypeXY || type == kOfxParamDoubleTypeXYAbsolute) &&
           v.doubles.size() >= 2) {
    v.doubles[0] = x0 + v.doubles[0] * w;
    v.doubles[1] = y0 + v.doubles[1] * h;
  } else {
    return;
  }
  p.setValue(v);
}

OfxRectI EffectInstance::projectRect() const {
  return {project_.originX, project_.originY, project_.originX + project_.width,
          project_.originY + project_.height};
}

double EffectInstance::pixelAspectRatio(const Clip& c) const {
  return c.props().getDouble(kOfxImagePropPixelAspectRatio, 0, 1.0);
}

void EffectInstance::connectInput(std::string_view clipName,
                                  std::shared_ptr<ImageBuffer> image) {
  Clip* c = clip(clipName);
  if (!c)
    throw std::runtime_error("no clip named " + std::string(clipName));
  if (c->isOutput())
    throw std::runtime_error("cannot connect an image to the output clip");
  pixels(*c).buffer = std::move(image);
  c->props().set(kOfxImageClipPropConnected, 0, 1);
  if (project_.colourspaceOnConnect && colourStyle_ != ColourManagementStyle::None &&
      !colourManagementDisabled(*c))
    c->props().set(kOfxImageClipPropColourspace, 0, inputColourspace_.c_str());
}

void EffectInstance::setParam(std::string_view name, std::string_view value,
                              std::optional<OfxTime> time) {
  Param* p = params().find(name);
  if (!p)
    throw std::runtime_error("no parameter named " + std::string(name));
  ParamValue v;
  if (!parseParam(*p, value, v))
    throw std::runtime_error("cannot parse \"" + std::string(value) + "\" for " +
                             p->type() + " parameter " + p->name());
  if (p->type() == kOfxParamTypeStrChoice) {
    // The spec leaves a value outside the declared enums undefined, and recommends
    // that the host use the default instead, as for a removed option in a project.
    auto enums = p->props().getStrings(kOfxParamPropChoiceEnum);
    if (std::find(enums.begin(), enums.end(), v.str) == enums.end()) {
      std::string fallback = p->props().getString(kOfxParamPropDefault, 0,
                                                  enums.empty() ? "" : enums.front());
      openfx::Logger::warn("{}: \"{}\" is not one of the declared enums; using \"{}\"",
                           p->name(), v.str, fallback);
      v.str = fallback;
    }
  }
  if (time)
    p->setValueAtTime(*time, v);
  else
    p->setValue(v);
  openfx::host::requireSuccess(
      paramChanged(*p, kOfxChangeUserEdited, time.value_or(currentTime()), {1.0, 1.0}),
      "changing parameter " + p->name() + " failed");
}

void EffectInstance::pressButton(std::string_view name, OfxTime time) {
  Param* p = params().find(name);
  if (!p)
    throw std::runtime_error("no parameter named " + std::string(name));
  if (p->type() != kOfxParamTypePushButton)
    throw std::runtime_error("cannot press " + p->type() + " parameter " + p->name() +
                             ": only a push button is pressed");
  openfx::host::requireSuccess(paramChanged(*p, kOfxChangeUserEdited, time, {1.0, 1.0}),
                               "pressing " + p->name() + " failed");
}

bool EffectInstance::connectsInputs() const {
  return inputsConnected_ && std::any_of(clips().begin(), clips().end(),
                                         [](const auto& c) { return !c->isOutput(); });
}

void EffectInstance::beforeAction(const char* action, PropertySet*,
                                  PropertySet* outArgs) {
  if (outArgs && std::string_view(action) == kOfxImageEffectActionGetClipPreferences &&
      !project_.outputComponents.empty() && !connectsInputs())
    outArgs->set(openfx::clipPrefComponentsProp(kOfxImageEffectOutputClipName), 0,
                 project_.outputComponents.c_str());
}

void EffectInstance::updateClipPreferences() {
  auto answer = queryClipPreferences();
  // An output left with no components, which a host may offer when there is no
  // input to follow, gets images with no pixels to render into.
  if (!project_.outputComponents.empty() && !connectsInputs()) {
    const std::string left =
        answer ? answer->outArgs.getString(
                     openfx::clipPrefComponentsProp(kOfxImageEffectOutputClipName))
               : project_.outputComponents;
    if (left == kOfxImageComponentNone)
      throw std::runtime_error(
          "the plugin left its output's components at OfxImageComponentNone, as "
          "this host offered (--output-components none): a host that offers it "
          "renders the plugin images with no pixels. An effect should ask for the "
          "output components it renders.");
  }
  if (answer) {
    refuseUnsupportedFormats(*answer);
    checkClipDepths(*answer);
  }
  applyClipPreferences(answer.value_or(defaultClipPreferences()));
  negotiateOutputColourspace();
}

// A host may refuse a format it can't supply by changing the reply. This one
// keeps what it offered instead.
void EffectInstance::refuseUnsupportedFormats(
    openfx::host::ClipPreferences& answer) const {
  const auto offered = defaultClipPreferences();
  for (auto& [name, preference] : answer.clips) {
    const openfx::host::ClipPreference& was = offered.clips.at(name);
    if (preference.depth == Depth::Half || preference.depth == Depth::None) {
      openfx::Logger::warn(
          "plugin asks for {} on clip {}, which this host does not supply",
          openfx::pixelDepthName(preference.depth), name);
      preference.depth = was.depth;
    }
    if (preference.components == Components::None && was.components != Components::None) {
      openfx::Logger::warn(
          "plugin asks for {} on clip {}, which this host does not supply",
          openfx::pixelComponentsName(preference.components), name);
      preference.components = was.components;
    }
  }
}

// A host that does not support multiple clip depths keeps every clip of an
// effect at one depth, and the plugin may not remap them. This host applies
// the plugin's answer regardless, as it always has, and warns about what the
// plugin did.
void EffectInstance::checkClipDepths(const openfx::host::ClipPreferences& answer) const {
  if (host().props().getInt(kOfxImageEffectPropSupportsMultipleClipDepths))
    return;
  std::vector<std::string> wanted;
  bool mixed = false;
  for (const auto& [name, preference] : answer.clips) {
    mixed = mixed || preference.depth != answer.clips.begin()->second.depth;
    wanted.push_back(name + " " + openfx::pixelDepthName(preference.depth));
  }
  if (mixed)
    openfx::Logger::warn(
        "plugin asks for clips of different depths ({}), but the host does not support "
        "multiple clip depths",
        join(wanted));
}

// ---------------------------------------------------------------------------
// Colour management (OFX 1.5): see TestHost/DESIGN.md for the negotiation
// ---------------------------------------------------------------------------

void EffectInstance::setUpColourManagement() {
  // Every instance must carry the style that the host settled on, even when the
  // style is None, because that is how a plugin learns there is no colour
  // management here.
  openfx::host::propsets::EffectInstance inst(props().handle(), PropertySet::hostSuite());
  inst.setColourManagementStyle(openfx::colourManagementStyleName(colourStyle_));
  if (colourStyle_ == ColourManagementStyle::None)
    return;

  inputColourspace_ = project_.colourspace.empty()
                          ? defaultWorkingColourspace(colourStyle_)
                          : project_.colourspace;
  // --colourspace is checked against the style that the host advertises, but
  // the plugin may have pinned the negotiation to a lower style. In that case
  // the host gives the generic colourspace that stands for its own colourspace,
  // which is what Basic means.
  if (!openfx::colourspaceAllowedIn(inputColourspace_, colourStyle_)) {
    const char* generic = openfx::basicColourspaceFor(inputColourspace_);
    openfx::Logger::debug(
        "the {} style does not offer {}, so the host calls its input images {}",
        openfx::colourManagementStyleName(colourStyle_), inputColourspace_,
        generic ? generic : defaultWorkingColourspace(colourStyle_));
    inputColourspace_ = generic ? generic : defaultWorkingColourspace(colourStyle_);
  }
  inst.setColourManagementConfig(kOfxConfigIdentifier)
      .setDisplayColourspace(displayColourspace(colourStyle_));
  openfx::Logger::debug("colour management: {} in {}, display {}",
                        openfx::colourManagementStyleName(colourStyle_),
                        kOfxConfigIdentifier, displayColourspace(colourStyle_));

  for (const auto& c : clips()) {
    openfx::host::propsets::ClipInstance ci(c->props().handle(),
                                            PropertySet::hostSuite());
    if (colourManagementDisabled(*c)) {
      openfx::Logger::debug("clip {}: colour management does not apply", c->name());
      continue;
    }
    if (c->isOutput()) {  // the plugin chooses the output colourspace, below
      const std::vector<std::string> preferred = preferredColourspaces();
      for (size_t i = 0; i < preferred.size(); ++i)
        ci.setPreferredColourspaces(preferred[i].c_str(), static_cast<int>(i));
    }
    if (project_.colourspaceOnConnect)
      c->props().define(kOfxImageClipPropColourspace, PropertySet::Type::String, 0);
    else if (!c->isOutput())
      ci.setColourspace(inputColourspace_.c_str());
  }
}

// The colourspaces the host would most like, best first. The specification
// recommends ending the list with a basic colourspace, so a plugin that cannot
// use the host's working space still has something generic to return.
std::vector<std::string> EffectInstance::preferredColourspaces() const {
  std::vector<std::string> spaces{inputColourspace_};
  if (inputColourspace_ != kOfxColourspaceOfxSceneLinear)
    spaces.emplace_back(kOfxColourspaceOfxSceneLinear);
  return spaces;
}

void EffectInstance::negotiateOutputColourspace() {
  if (colourStyle_ == ColourManagementStyle::None)
    return;
  Clip* output = clip(kOfxImageEffectOutputClipName);
  if (!output || colourManagementDisabled(*output))
    return;

  for (const auto& c : clips()) {
    if (c->isOutput())
      continue;
    auto wanted = c->props().getStrings(kOfxImageClipPropPreferredColourspaces);
    if (wanted.empty())
      continue;
    openfx::Logger::debug("clip {}: plugin prefers {}", c->name(), join(wanted));
    if (std::find(wanted.begin(), wanted.end(), inputColourspace_) == wanted.end())
      openfx::Logger::debug(
          "clip {}: this host converts nothing, so it supplies {} regardless", c->name(),
          inputColourspace_);
  }

  const std::vector<std::string> preferred = preferredColourspaces();
  const std::optional<std::string> answer = getOutputColourspace(preferred);
  std::string space;
  if (!answer) {
    // The default reply: the host uses the colourspace of the first input clip.
    space = inputColourspace_;
    for (const auto& c : clips())
      if (!c->isOutput())
        if (std::string s = c->props().getString(kOfxImageClipPropColourspace);
            !s.empty()) {
          space = s;
          break;
        }
    openfx::Logger::debug("output colourspace: plugin did not answer; using {}", space);
  } else {
    space = *answer;
    if (auto referenced = openfx::clipColourspaceRefTarget(space)) {
      Clip* source = clip(*referenced);
      if (!source || source->isOutput()) {
        openfx::Logger::warn(
            "plugin's output colourspace {} cross-references a clip it "
            "does not have",
            space);
        space = inputColourspace_;
      } else {
        space = source->props().getString(kOfxImageClipPropColourspace);
        openfx::Logger::debug("output colourspace: {} resolves to {}", *answer, space);
      }
    }
    if (!openfx::colourspaceAllowedIn(space, colourStyle_))
      openfx::Logger::warn(
          "plugin chose output colourspace '{}', which the {} style does not offer",
          space, openfx::colourManagementStyleName(colourStyle_));
    else if (std::find(preferred.begin(), preferred.end(), space) == preferred.end())
      openfx::Logger::debug("output colourspace {} is not one the host offered ({})",
                            space, join(preferred));
  }
  openfx::host::propsets::ClipInstance(output->props().handle(), PropertySet::hostSuite())
      .setColourspace(space.c_str());
  openfx::Logger::debug("clip {}: colourspace {}", output->name(), space);
}

void EffectInstance::checkDeclaredNeeds(const Clip& clip, OfxTime time) const {
  if (auto it = framesNeeded_.find(clip.name()); it != framesNeeded_.end()) {
    bool declared = false;
    for (const OfxRangeD& r : it->second)
      declared = declared ||
                 (time >= r.min - kFrameTolerance && time <= r.max + kFrameTolerance);
    if (!declared)
      openfx::Logger::warn("plugin fetched clip {} at time {} but said it needs only {}",
                           clip.name(), time, rangesString(it->second));
  }
  if (auto it = regionsOfInterest_.find(clip.name()); it != regionsOfInterest_.end()) {
    const OfxRectD& roi = it->second;
    if (roi.x2 <= roi.x1 || roi.y2 <= roi.y1)
      openfx::Logger::warn(
          "plugin fetched clip {} but declared an empty region of interest for it",
          clip.name());
  }
}

bool EffectInstance::clipRegionOfDefinition(Clip& clip, OfxTime time, OfxRectD& out) {
  if (const auto& buffer = pixels(clip).buffer) {
    out = buffer->canonicalBounds();
    return true;
  }
  return openfx::host::EffectInstance::clipRegionOfDefinition(clip, time, out);
}

// ---------------------------------------------------------------------------
// Render scale and tiles
// ---------------------------------------------------------------------------

OfxPointD EffectInstance::effectiveRenderScale() {
  if (!options_.scaled())
    return {1.0, 1.0};
  if (!descriptor().props().getInt(kOfxImageEffectPropSupportsMultiResolution)) {
    openfx::Logger::info(
        "plugin does not support multiple resolutions; rendering at scale 1");
    return {1.0, 1.0};
  }
  return options_.renderScale;
}

void EffectInstance::scaleInputs() {
  for (const auto& c : clips()) {
    TestClip& tc = pixels(*c);
    // In a chain, an input may already be at the render scale: the previous
    // plugin rendered it there.
    bool wanted = !c->isOutput() && tc.buffer &&
                  (tc.buffer->scale().x != renderScale_.x ||
                   tc.buffer->scale().y != renderScale_.y);
    tc.scaled =
        wanted ? tc.buffer->resampled(renderScale_, pixelAspectRatio(*c)) : nullptr;
  }
}

std::vector<OfxRectI> EffectInstance::tilesOf(const OfxRectI& window) {
  if (!options_.tiled())
    return {window};
  if (!descriptor().props().getInt(kOfxImageEffectPropSupportsTiles)) {
    openfx::Logger::info("plugin does not support tiles; rendering the frame whole");
    return {window};
  }
  int w = window.x2 - window.x1, h = window.y2 - window.y1;
  // A tile count splits the window as evenly as possible. A tile size fits as
  // many whole tiles as it can and leaves a short tile at the top and right,
  // which is the interesting case.
  auto edges = [](int from, int extent, int count, int size) {
    std::vector<int> e{from};
    if (size > 0)
      for (int at = size; at < extent; at += size) e.push_back(from + at);
    else
      for (int i = 1; i < count; ++i)
        e.push_back(from + int(int64_t(i) * extent / count));
    e.push_back(from + extent);
    return e;
  };
  std::vector<int> xs = edges(window.x1, w, options_.tiles, options_.tileWidth);
  std::vector<int> ys = edges(window.y1, h, options_.tiles, options_.tileHeight);
  std::vector<OfxRectI> tiles;
  for (size_t j = 0; j + 1 < ys.size(); ++j)
    for (size_t i = 0; i + 1 < xs.size(); ++i) {
      OfxRectI tile{xs[i], ys[j], xs[i + 1], ys[j + 1]};
      if (!isEmpty(tile))  // more tiles than pixels: the empty ones are not rendered
        tiles.push_back(tile);
    }
  if (tiles.empty())
    return {window};
  openfx::Logger::debug("rendering {} in {} tiles", rectString(window), tiles.size());
  return tiles;
}

OfxStatus EffectInstance::renderTiles(openfx::host::RenderArgs& args,
                                      const std::vector<OfxRectI>& tiles) {
  for (const OfxRectI& tile : tiles) {
    args.renderWindow = tile;
    tileWindow_ = tile;  // the view of the output that the plugin gets
    if (OfxStatus s = renderAction(args); s != kOfxStatOK)
      return s;
  }
  return kOfxStatOK;
}

void EffectInstance::compareWithWholeFrame(openfx::host::RenderArgs args,
                                           const OfxRectI& window, int rowPadding) {
  Clip* output = clip(kOfxImageEffectOutputClipName);
  std::shared_ptr<ImageBuffer> tiled = output_;
  output_ =
      ImageBuffer::create(window, output->components(), output->depth(), rowPadding);
  pixels(*output).buffer = output_;
  tileWindow_ = window;
  args.renderWindow = window;
  if (!sequence_)
    beginSequenceRender(args);
  OfxStatus s = renderAction(args);
  if (!sequence_)
    endSequenceRender(args);
  if (s != kOfxStatOK) {
    openfx::Logger::warn("the whole-frame render to compare the tiles against failed: {}",
                         ofxStatusToString(s));
  } else {
    if (std::string where = output_->checkGuards(); !where.empty())
      openfx::Logger::warn(
          "plugin wrote outside the bounds of the whole-frame {} image "
          "({} the pixel data)",
          output->name(), where);
    // Float rounding, not a difference worth reporting: absolute up to 1, and
    // relative beyond, since scene-linear values are unbounded and rounding
    // grows with them.
    constexpr float kTol = 5e-4f;
    auto differs = [&](int x, int y) {
      std::array<float, 4> a = tiled->pixel(x, y), b = output_->pixel(x, y);
      for (int ch = 0; ch < 4; ++ch)
        if (std::fabs(a[ch] - b[ch]) >
            kTol * std::max(1.0f, std::max(std::fabs(a[ch]), std::fabs(b[ch]))))
          return true;
      return false;
    };
    for (int y = window.y1, found = 0; y < window.y2 && !found; ++y)
      for (int x = window.x1; x < window.x2; ++x)
        if (differs(x, y)) {
          std::array<float, 4> a = tiled->pixel(x, y), b = output_->pixel(x, y);
          openfx::Logger::warn(
              "tiled render differs from the whole frame at ({},{}): "
              "{},{},{},{} vs {},{},{},{}",
              x, y, a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3]);
          ++tileMismatches_;
          found = 1;
          break;
        }
  }
  output_ = std::move(tiled);
  pixels(*output).buffer = output_;
}

// The render arguments for one frame. Inside a sequence they carry the whole
// range, its step, and the promise that the host renders the range in order.
openfx::host::RenderArgs EffectInstance::sequenceArgs(double time) const {
  openfx::host::RenderArgs args;
  args.time = time;
  args.frameRange = sequence_ ? sequence_->range : OfxRangeD{time, time};
  args.frameStep = sequence_ ? sequence_->step : 1.0;
  args.sequentialRender = sequence_.has_value();
  if (rendersWithMetal()) {
    args.metal = true;
    args.metalCommandQueue = metal::commandQueue();
  } else if (rendersWithCuda()) {
    args.cuda = true;
    if (takesCudaStream())
      args.cudaStream = cuda::stream();
  }
  return args;
}

std::optional<std::string> EffectInstance::pluginString(const char* property) const {
  // An instance inherits the descriptor's value until the plugin sets its own.
  if (props().has(property))
    return props().getString(property);
  return std::nullopt;
}

bool EffectInstance::rendersWithMetal() const {
  return metalRender() && metal::available() &&
         pluginString(kOfxImageEffectPropMetalRenderSupported) == "true";
}

bool EffectInstance::rendersWithCuda() const {
  const auto supported = pluginString(kOfxImageEffectPropCudaRenderSupported);
  return cudaRender() && cuda::available() &&
         (supported == "true" || supported == "needed");
}

bool EffectInstance::takesCudaStream() const {
  const auto supported = pluginString(kOfxImageEffectPropCudaStreamSupported);
  return supported == "true" || supported == "needed";
}

OfxStatus EffectInstance::renderAction(const openfx::host::RenderArgs& args) {
  const Gpu gpu = args.metal ? Gpu::Metal : args.cuda ? Gpu::Cuda : Gpu::None;
  const bool onMetal = gpu == Gpu::Metal;
  const char* gpuName = onMetal ? "Metal" : "CUDA";
  renderingOn_ = gpu;
  if (gpu != Gpu::None)
    openfx::Logger::debug("render {} with {}", rectString(args.renderWindow), gpuName);
  OfxStatus s = render(args);
  renderingOn_ = Gpu::None;
  if (gpu != Gpu::None) {
    // The plugin may return before its work completes, so a host reads the
    // output only after the GPU has finished writing the output.
    onMetal ? metal::finish() : cuda::finish();
    for (const GpuImage& m : gpuImages_) {
      if (m.output && s == kOfxStatOK) {
        const size_t row = static_cast<size_t>(m.pixels->rowBytes());
        const size_t width = static_cast<size_t>(m.bounds.x2 - m.bounds.x1) *
                             m.pixels->channels() * m.pixels->bytesPerChannel();
        for (int y = m.bounds.y1; y < m.bounds.y2; ++y) {
          const size_t offset = (y - m.bounds.y1) * row;
          auto* pixels = m.pixels->pixelData(m.bounds.x1, y);
          onMetal ? metal::download(m.buffer, offset, pixels, width)
                  : cuda::download(m.buffer, offset, pixels, width);
        }
      }
      onMetal ? metal::release(m.buffer) : cuda::release(m.buffer);
    }
    gpuImages_.clear();
    // The specification says that a host retries a failed GPU render on the CPU.
    if (s == kOfxStatGPURenderFailed || s == kOfxStatGPUOutOfMemory) {
      openfx::Logger::info("{} render failed ({}); rendering on the CPU", gpuName,
                           ofxStatusToString(s));
      openfx::host::RenderArgs cpu = args;
      cpu.metal = false;
      cpu.metalCommandQueue = nullptr;
      cpu.cuda = false;
      cpu.cudaStream = nullptr;
      return renderAction(cpu);
    }
  }
  return s;
}

void EffectInstance::beginSequence(OfxRangeD range, double frameStep) {
  sequence_ = Sequence{range, frameStep};
  if (sequentialRenderRequest() == 1)
    openfx::Logger::info("plugin needs sequential rendering; frames {} to {} in order",
                         range.min, range.max);
  if (frameVarying())
    openfx::Logger::info("plugin produces a different image at every frame");
  beginSequenceRender(sequenceArgs(range.min));
}

void EffectInstance::endSequence() {
  if (!sequence_)
    return;
  openfx::host::RenderArgs args = sequenceArgs(sequence_->range.max);
  sequence_.reset();
  endSequenceRender(args);
}

std::shared_ptr<ImageBuffer> EffectInstance::renderFrame(double time) {
  Clip* output = clip(kOfxImageEffectOutputClipName);
  if (!output)
    throw std::runtime_error("effect has no output clip");
  for (const auto& c : clips())
    if (!c->isOutput() && !pixels(*c).buffer &&
        !c->props().getInt(kOfxImageClipPropOptional))
      openfx::Logger::warn("input clip {} is not connected", c->name());

  renderScale_ = effectiveRenderScale();

  // Render the effect's region of definition clipped to the project: a
  // generator may declare an infinite region, and a host only asks for what it
  // needs. The region of definition and the project are in canonical
  // coordinates. The render window and all image bounds are in pixels, and the
  // render scale and the pixel aspect ratio map canonical coordinates to pixels.
  OfxRectD rod = regionOfDefinition(time, renderScale_);
  OfxRectI pr = projectRect();
  OfxRectD covered{std::max(rod.x1, double(pr.x1)), std::max(rod.y1, double(pr.y1)),
                   std::min(rod.x2, double(pr.x2)), std::min(rod.y2, double(pr.y2))};
  OfxRectI window = toPixelEnclosing(covered, renderScale_, pixelAspectRatio(*output));
  int padding = 0;
  for (const auto& c : clips())
    if (const auto& b = pixels(*c).buffer; !c->isOutput() && b)
      padding = std::max(
          padding, b->rowBytes() - b->width() * b->channels() * b->bytesPerChannel());
  if (isEmpty(window)) {
    // Nothing of the effect falls inside the project: the frame is empty, and
    // the plugin must not be asked to render outside its region of definition.
    openfx::Logger::info(
        "region of definition ({},{})-({},{}) is outside the project; rendering nothing",
        rod.x1, rod.y1, rod.x2, rod.y2);
    OfxRectI empty =
        toPixelEnclosing({double(pr.x1), double(pr.y1), double(pr.x2), double(pr.y2)},
                         renderScale_, pixelAspectRatio(*output));
    output_ = ImageBuffer::create(empty, output->components(), output->depth(), padding);
    output_->setScale(renderScale_, pixelAspectRatio(*output));
    pixels(*output).buffer = output_;
    return output_;
  }
  output_ = ImageBuffer::create(window, output->components(), output->depth(), padding);
  output_->setScale(renderScale_, pixelAspectRatio(*output));
  pixels(*output).buffer = output_;
  tileWindow_ = window;
  scaleInputs();  // the plugin sees its inputs at the render scale, not at 1

  // Ask what the plugin needs from its inputs to fill that window. The host
  // then holds the plugin to those needs when it fetches images.
  // The window is in pixels, but the region of interest that the action takes
  // is canonical.
  const OfxRectD windowRegion =
      toCanonical(window, renderScale_, pixelAspectRatio(*output));
  regionsOfInterest_ = getRegionsOfInterest(time, windowRegion, renderScale_);
  framesNeeded_ = getFramesNeeded(time);
  for (const auto& [name, roi] : regionsOfInterest_)
    openfx::Logger::debug("clip {}: region of interest ({},{})-({},{})", name, roi.x1,
                          roi.y1, roi.x2, roi.y2);
  for (const auto& [name, ranges] : framesNeeded_)
    openfx::Logger::debug("clip {}: frames needed {}", name, rangesString(ranges));

  const openfx::host::Identity identity =
      isIdentity(time, window, renderScale_, kOfxImageFieldNone);
  openfx::host::requireSuccess(identity.status, "IsIdentity failed");
  if (identity.isIdentity()) {
    copyIdentity(identity, time, window);
    return output_;
  }
  if (identity.status == kOfxStatOK)
    openfx::Logger::warn(
        "plugin answered IsIdentity with kOfxStatOK but named no clip; "
        "rendering");

  // Inside a sequence, the begin and end actions bracket the whole run, not each
  // frame. A frame rendered on its own is a one-frame sequence.
  openfx::host::RenderArgs args = sequenceArgs(time);
  args.renderWindow = window;
  args.renderScale = renderScale_;

  // Tiles: one Render action per tile, each with its own render window and its
  // own view of the output buffer. Without tiles, this is the single
  // whole-window Render that a host does by default.
  std::vector<OfxRectI> tiles = tilesOf(window);
  if (!sequence_)
    beginSequenceRender(args);
  OfxStatus s = renderTiles(args, tiles);
  if (!sequence_)
    endSequenceRender(args);
  if (s != kOfxStatOK)
    throw std::runtime_error("render failed: " + std::string(ofxStatusToString(s)));
  if (options_.checkTiles && tiles.size() > 1)
    compareWithWholeFrame(args, window, padding);

  for (const auto& c : clips()) {
    TestClip& tc = pixels(*c);
    if (!tc.liveImages.empty()) {
      openfx::Logger::warn("plugin left {} image(s) of clip {} unreleased",
                           tc.liveImages.size(), c->name());
      tc.liveImages.clear();
    }
    if (const auto& seen = tc.renderBuffer())
      if (std::string where = seen->checkGuards(); !where.empty())
        openfx::Logger::warn(
            "plugin wrote outside the bounds of the {} image ({} the pixel data)",
            c->name(), where);
  }
  if (size_t bad = output_->nonFiniteCount())
    openfx::Logger::warn("output has {} non-finite channel values", bad);
  // The frame is done: the plugin may drop whatever it cached for it.
  openfx::host::requireSuccess(purgeCaches(), "PurgeCaches failed");
  return output_;
}

// Copies the clip that the plugin gave, at the time it gave, over the render
// window into the output. The host holds only one frame per clip, the frame
// this render is for, so a plugin that gives a different time still gets that
// frame, as it would from fetchImage.
void EffectInstance::copyIdentity(const openfx::host::Identity& identity, OfxTime time,
                                  const OfxRectI& window) {
  Clip* src = clip(identity.clip);
  if (!src || src->isOutput()) {
    openfx::Logger::warn(
        "plugin reports identity from clip {}, which is not one of its inputs",
        identity.clip);
    return;
  }
  openfx::Logger::info("plugin reports identity from clip {}", identity.clip);
  if (std::fabs(identity.time - time) > kFrameTolerance)
    openfx::Logger::debug(
        "identity: clip {} at time {} is not a frame the host has; copying the one at {}",
        identity.clip, identity.time, time);
  if (const auto& buffer = pixels(*src).renderBuffer()) {
    OfxRectI copy = intersection(window, buffer->bounds());
    for (int y = copy.y1; y < copy.y2; ++y)
      for (int x = copy.x1; x < copy.x2; ++x)
        output_->setPixel(x, y, buffer->pixel(x, y));
  }
}

Image* EffectInstance::fetchImage(Clip& clip, OfxTime time, const OfxRectD* region) {
  checkDeclaredNeeds(clip, time);
  TestClip& tc = pixels(clip);
  std::shared_ptr<ImageBuffer>& slot = tc.scaled ? tc.scaled : tc.buffer;
  std::shared_ptr<ImageBuffer> buffer = slot;
  if (!buffer)
    return nullptr;
  if (buffer->components() != clip.components() || buffer->depth() != clip.depth()) {
    slot = buffer = buffer->converted(clip.components(),
                                      clip.depth());  // cache the negotiated format
  }

  // The plugin gets a view of the buffer, not the whole buffer. For the output
  // clip the view is the tile being rendered. For an input, the view is the
  // region the plugin asked for, which is canonical and so is scaled to pixels.
  // In both cases the region of definition stays the whole image, as the
  // specification describes.
  const OfxRectI& rod = buffer->bounds();
  OfxRectI b =
      clip.isOutput() && !isEmpty(tileWindow_) ? intersection(rod, tileWindow_) : rod;
  if (region && !clip.isOutput()) {
    OfxRectI want = intersection(
        rod, toPixelEnclosing(*region, renderScale_, pixelAspectRatio(clip)));
    if (isEmpty(want))
      openfx::Logger::debug(
          "clipGetImage {} asked for ({},{})-({},{}), which the clip does not cover",
          clip.name(), region->x1, region->y1, region->x2, region->y2);
    else
      b = want;
  }

  auto image = std::make_unique<TestImage>();
  image->buffer = buffer;
  image->clip = &clip;
  std::string id = clip.name() + "@" + std::to_string(time);
  if (!sameRect(b, rod))
    id += rectString(b);
  // In a Metal or CUDA render the image's data is a Metal buffer or device
  // memory holding a copy of the view's rows, from the view's first pixel to
  // its last.
  void* data = buffer->pixelData(b.x1, b.y1);
  if (renderingOn_ != Gpu::None) {
    const size_t pixel = static_cast<size_t>(buffer->channels()) *
                         static_cast<size_t>(buffer->bytesPerChannel());
    const size_t rows = static_cast<size_t>(std::max(0, b.y2 - b.y1));
    const size_t length = rows == 0
                              ? 0
                              : (rows - 1) * static_cast<size_t>(buffer->rowBytes()) +
                                    static_cast<size_t>(b.x2 - b.x1) * pixel;
    const auto* bytes = buffer->pixelData(b.x1, b.y1);
    data = renderingOn_ == Gpu::Metal ? metal::upload(bytes, length)
                                      : cuda::upload(bytes, length);
    gpuImages_.push_back({data, buffer, b, clip.isOutput()});
  }
  openfx::host::propsets::Image props(image->handle(), PropertySet::hostSuite());
  props.setType(kOfxTypeImage)
      .setPixelDepth(openfx::pixelDepthName(buffer->depth()))
      .setComponents(openfx::pixelComponentsName(buffer->components()))
      .setPreMultiplication(openfx::host::premultiplicationFor(buffer->components()))
      .setRenderScale(renderScale_)
      .setPixelAspectRatio(pixelAspectRatio(clip))
      .setData(data)
      .setBounds(b)
      .setRegionOfDefinition(rod)
      .setRowBytes(buffer->rowBytes())
      .setField(kOfxImageFieldNone)
      .setUniqueIdentifier(id.c_str());
  tc.liveImages.push_back(std::move(image));
  openfx::Logger::debug("clipGetImage {} -> {} ({} live)", clip.name(), id,
                        tc.liveImages.size());
  return tc.liveImages.back().get();
}

void EffectInstance::releaseImage(Image& image) {
  auto& live = pixels(*image.clip).liveImages;
  openfx::Logger::debug("clipReleaseImage {} ({} live)", image.clip->name(), live.size());
  live.erase(std::remove_if(live.begin(), live.end(),
                            [&](const auto& p) { return p.get() == &image; }),
             live.end());
}

}  // namespace testhost
