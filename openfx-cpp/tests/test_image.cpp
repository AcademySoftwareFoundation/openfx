// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// The plugin-side Image: its properties, including those that a GPU render may
// leave out.

#include <ofxCore.h>
#include <ofxGPURender.h>
#include <ofxImageEffect.h>
#include <openfx/host/ofxEffect.h>
#include <openfx/host/ofxPropertySet.h>
#include <openfx/plugin/ofxImage.h>

#include "harness.h"

namespace plugin = openfx::plugin;
namespace host = openfx::host;

namespace {

// A host image that no clip gave out, seen through a plugin::Image. The Image
// hands the handle back before it is destroyed, since there is no clip to
// release the image to.
struct LooseImage {
  LooseImage()
      : props(image.handle(), host::PropertySet::hostSuite()),
        wrapped(image.handle(), host::effectSuite(), host::PropertySet::suite()) {
    props.setType(kOfxTypeImage)
        .setPixelDepth(kOfxBitDepthFloat)
        .setComponents(kOfxImageComponentRGBA)
        .setBounds({0, 0, 4, 2});
  }
  ~LooseImage() { (void)wrapped.release(); }
  LooseImage(const LooseImage&) = delete;
  LooseImage& operator=(const LooseImage&) = delete;

  host::Image image;
  host::propsets::Image props;
  plugin::Image wrapped;
};

}  // namespace

TEST_CASE(an_opencl_image_has_no_data_or_row_bytes) {
  LooseImage cl;
  int memory = 0;
  cl.props.setOpenCLImage(&memory);
  CHECK(cl.wrapped.openCLImage() == &memory);
  CHECK(cl.wrapped.data() == nullptr);
  CHECK(cl.wrapped.rowBytes() == 0);
}

TEST_CASE(a_cpu_image_has_data_and_no_opencl_image) {
  LooseImage cpu;
  float pixels[2][4][4] = {};
  cpu.props.setData(pixels).setRowBytes(static_cast<int>(sizeof pixels[0]));
  CHECK(cpu.wrapped.data() == pixels);
  CHECK(cpu.wrapped.rowBytes() == static_cast<int>(sizeof pixels[0]));
  CHECK(cpu.wrapped.openCLImage() == nullptr);
}
