// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#ifdef OFX_SUPPORTS_OPENCLRENDER

#  ifdef __APPLE__
#    include <OpenCL/cl.h>
#  else
#    ifndef CL_TARGET_OPENCL_VERSION
#      define CL_TARGET_OPENCL_VERSION 120
#    endif
#    include <CL/cl.h>
#  endif

#  include <cstddef>
#  include <map>
#  include <mutex>

#  include "gainKernels.h"
#  include "openfx/ofxLog.h"

namespace {

const char* const kSource = R"(
// The same as in gainKernels.h.
typedef struct {
  int x, y;
  int width, height;
  int stride;
} GainImage;
typedef struct {
  int width, height;
  float gain[4];
  GainImage input, output;
} GainArgs;

bool inside(GainImage image, int x, int y) {
  return x >= 0 && x < image.width && y >= 0 && y < image.height;
}

kernel void gainBuffers(GainArgs args, global const float* input, global float* output) {
  const int i = get_global_id(0);
  const int j = get_global_id(1);
  global float* out =
      output + (args.output.y + j) * args.output.stride + (args.output.x + i) * 4;
  const int x = args.input.x + i;
  const int y = args.input.y + j;
  const bool found = inside(args.input, x, y);
  for (int c = 0; c < 4; ++c)
    out[c] = found ? input[y * args.input.stride + x * 4 + c] * args.gain[c] : 0.0f;
}

constant sampler_t nearest =
    CLK_NORMALIZED_COORDS_FALSE | CLK_ADDRESS_CLAMP | CLK_FILTER_NEAREST;

kernel void gainImages(GainArgs args, read_only image2d_t input,
                       write_only image2d_t output) {
  const int i = get_global_id(0);
  const int j = get_global_id(1);
  const int2 from = (int2)(args.input.x + i, args.input.y + j);
  float4 pixel = (float4)(0.0f);
  if (inside(args.input, from.x, from.y))
    pixel = read_imagef(input, nearest, from) * vload4(0, args.gain);
  write_imagef(output, (int2)(args.output.x + i, args.output.y + j), pixel);
}
)";

bool succeeded(cl_int status, const char* what) {
  if (status != CL_SUCCESS)
    openfx::Logger::error("OpenCL: {} failed with status {}", what, status);
  return status == CL_SUCCESS;
}

// The compiled kernels for a queue's context, or null if they don't compile. Compiling is
// slow, so each context's program is kept for later renders, which may be on any thread.
// A program holds a reference to its context, so a new context can't have the same
// address.
cl_program programFor(cl_command_queue queue) {
  cl_context context = nullptr;
  if (!succeeded(clGetCommandQueueInfo(queue, CL_QUEUE_CONTEXT, sizeof(context), &context,
                                       nullptr),
                 "getting the context"))
    return nullptr;

  static std::mutex mutex;
  static std::map<cl_context, cl_program> programs;
  const std::lock_guard<std::mutex> lock(mutex);
  if (const auto found = programs.find(context); found != programs.end())
    return found->second;

  cl_int status = CL_SUCCESS;
  const char* source = kSource;
  cl_program program = clCreateProgramWithSource(context, 1, &source, nullptr, &status);
  if (!succeeded(status, "creating the program"))
    return nullptr;
  if (!succeeded(clBuildProgram(program, 0, nullptr, nullptr, nullptr, nullptr),
                 "building the program")) {
    clReleaseProgram(program);
    return nullptr;
  }
  programs[context] = program;
  return program;
}

bool run(const char* name, cl_command_queue queue, const GainArgs& args, void* input,
         void* output) {
  cl_program program = programFor(queue);
  if (!program)
    return false;
  // Each render has its own kernel object. Setting a kernel's arguments changes the
  // object, so two threads that shared one could each run with the other's arguments.
  cl_int status = CL_SUCCESS;
  cl_kernel kernel = clCreateKernel(program, name, &status);
  if (!succeeded(status, "creating the kernel"))
    return false;

  cl_mem inputMemory = static_cast<cl_mem>(input);
  cl_mem outputMemory = static_cast<cl_mem>(output);
  const std::size_t size[2] = {static_cast<std::size_t>(args.width),
                               static_cast<std::size_t>(args.height)};
  const bool ok =
      succeeded(clSetKernelArg(kernel, 0, sizeof(args), &args), "setting arguments") &&
      succeeded(clSetKernelArg(kernel, 1, sizeof(cl_mem), &inputMemory),
                "setting the input") &&
      succeeded(clSetKernelArg(kernel, 2, sizeof(cl_mem), &outputMemory),
                "setting the output") &&
      succeeded(clEnqueueNDRangeKernel(queue, kernel, 2, nullptr, size, nullptr, 0,
                                       nullptr, nullptr),
                "running the kernel");
  // OpenCL deletes the kernel after it has run.
  clReleaseKernel(kernel);
  return ok;
}

}  // namespace

bool gainOnOpenCLBuffers(void* queue, const GainArgs& args, void* input, void* output) {
  return run("gainBuffers", static_cast<cl_command_queue>(queue), args, input, output);
}

bool gainOnOpenCLImages(void* queue, const GainArgs& args, void* input, void* output) {
  // A kernel's buffer can be null but its image can't, so with no input, clear the
  // output.
  if (!input) {
    const cl_float4 black = {{0, 0, 0, 0}};
    const std::size_t origin[3] = {static_cast<std::size_t>(args.output.x),
                                   static_cast<std::size_t>(args.output.y), 0};
    const std::size_t size[3] = {static_cast<std::size_t>(args.width),
                                 static_cast<std::size_t>(args.height), 1};
    return succeeded(clEnqueueFillImage(static_cast<cl_command_queue>(queue),
                                        static_cast<cl_mem>(output), &black, origin, size,
                                        0, nullptr, nullptr),
                     "clearing the output");
  }
  return run("gainImages", static_cast<cl_command_queue>(queue), args, input, output);
}

#endif  // OFX_SUPPORTS_OPENCLRENDER
