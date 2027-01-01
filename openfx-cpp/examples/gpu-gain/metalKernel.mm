// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#import <Metal/Metal.h>

#include <map>
#include <mutex>

#include "gainKernels.h"
#include "openfx/ofxLog.h"

namespace {

const char* const kSource = R"(
#include <metal_stdlib>
using namespace metal;

// The same as in gainKernels.h.
struct GainImage {
  int x, y;
  int width, height;
  int stride;
};
struct GainArgs {
  int width, height;
  float gain[4];
  GainImage input, output;
};

kernel void gain(constant GainArgs& args [[buffer(0)]],
                 const device float* input [[buffer(1)]],
                 device float* output [[buffer(2)]],
                 uint2 id [[thread_position_in_grid]]) {
  const int i = id.x;
  const int j = id.y;
  if (i >= args.width || j >= args.height)
    return;

  device float* out =
      output + (args.output.y + j) * args.output.stride + (args.output.x + i) * 4;
  const int x = args.input.x + i;
  const int y = args.input.y + j;
  const bool inside = x >= 0 && x < args.input.width && y >= 0 && y < args.input.height;
  const device float* in = input + y * args.input.stride + x * 4;
  for (int c = 0; c < 4; ++c) out[c] = inside ? in[c] * args.gain[c] : 0.0f;
}
)";

// The compiled kernel for a device, or nil if it doesn't compile. Compiling is slow, so
// each device's kernel is kept for later renders, which may be on any thread.
id<MTLComputePipelineState> pipelineFor(id<MTLDevice> device) {
  static std::mutex mutex;
  static std::map<id<MTLDevice>, id<MTLComputePipelineState>> pipelines;
  const std::lock_guard<std::mutex> lock(mutex);
  if (const auto found = pipelines.find(device); found != pipelines.end())
    return found->second;

  NSError* error = nil;
  id<MTLLibrary> library = [device newLibraryWithSource:@(kSource)
                                                options:nil
                                                  error:&error];
  id<MTLFunction> function = [library newFunctionWithName:@"gain"];
  id<MTLComputePipelineState> pipeline =
      function ? [device newComputePipelineStateWithFunction:function error:&error] : nil;
  if (!pipeline) {
    openfx::Logger::error("cannot compile the Metal kernel: {}",
                          error ? error.localizedDescription.UTF8String : "no function");
    return nil;
  }
  pipelines[device] = pipeline;
  return pipeline;
}

}  // namespace

bool gainOnMetal(void* queue, const GainArgs& args, void* input, void* output) {
  // Metal's calls autorelease objects, and the host's thread may have no pool to free
  // them.
  @autoreleasepool {
    id<MTLCommandQueue> commandQueue = (__bridge id<MTLCommandQueue>)queue;
    id<MTLComputePipelineState> pipeline = pipelineFor(commandQueue.device);
    if (!pipeline)
      return false;

    id<MTLCommandBuffer> commands = [commandQueue commandBuffer];
    id<MTLComputeCommandEncoder> encoder = [commands computeCommandEncoder];
    if (!encoder)
      return false;
    id<MTLBuffer> outputBuffer = (__bridge id<MTLBuffer>)output;
    // The kernel doesn't read a missing input, but it has to be given some buffer.
    id<MTLBuffer> inputBuffer = input ? (__bridge id<MTLBuffer>)input : outputBuffer;
    [encoder setComputePipelineState:pipeline];
    [encoder setBytes:&args length:sizeof(args) atIndex:0];
    [encoder setBuffer:inputBuffer offset:0 atIndex:1];
    [encoder setBuffer:outputBuffer offset:0 atIndex:2];

    const NSUInteger width = pipeline.threadExecutionWidth;
    const auto columns = static_cast<NSUInteger>(args.width);
    const auto rows = static_cast<NSUInteger>(args.height);
    [encoder dispatchThreadgroups:MTLSizeMake((columns + width - 1) / width, rows, 1)
            threadsPerThreadgroup:MTLSizeMake(width, 1, 1)];
    [encoder endEncoding];
    [commands commit];
    return true;
  }
}
