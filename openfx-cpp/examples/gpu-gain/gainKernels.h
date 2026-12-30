// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

// The kernels, one file for each GPU API. They all calculate output = input * gain for
// float RGBA images, and give transparent black where the input has no pixels.

// Where the render window's pixels are in an image. A kernel finds pixel (i, j) of the
// window at (x + i, y + j) in the image, and the image has pixels at 0 to width - 1 and 0
// to height - 1. A missing image has a width and height of 0.
struct GainImage {
  int x, y;
  int width, height;
  int stride;  // the number of floats from one row to the next, for an image in a buffer
};

// A kernel's arguments, apart from the images. The Metal and OpenCL kernels declare the
// same struct in their own languages, so keep them all the same. Every member is 4 bytes,
// so its layout is the same everywhere.
struct GainArgs {
  int width, height;  // of the render window
  float gain[4];
  GainImage input, output;
};

// Each function adds the kernel to the host's queue, and returns without waiting for it.
// They return false if they can't. `queue` and the images are the API's own objects.
#ifdef __APPLE__
bool gainOnMetal(void* queue, const GainArgs& args, void* input, void* output);
#endif
#ifdef OFX_SUPPORTS_OPENCLRENDER
bool gainOnOpenCLBuffers(void* queue, const GainArgs& args, void* input, void* output);
bool gainOnOpenCLImages(void* queue, const GainArgs& args, void* input, void* output);
#endif
#ifdef OFX_SUPPORTS_CUDARENDER
// If the host gives no stream, this one does wait.
bool gainOnCuda(void* stream, const GainArgs& args, void* input, void* output);
#endif
