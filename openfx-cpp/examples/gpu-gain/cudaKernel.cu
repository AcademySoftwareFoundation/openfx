// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#include "gainKernels.h"

__global__ void gain(GainArgs args, const float* input, float* output) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x;
  const int j = blockIdx.y * blockDim.y + threadIdx.y;
  if (i >= args.width || j >= args.height)
    return;

  float* out =
      output + (args.output.y + j) * args.output.stride + (args.output.x + i) * 4;
  const int x = args.input.x + i;
  const int y = args.input.y + j;
  const bool inside = x >= 0 && x < args.input.width && y >= 0 && y < args.input.height;
  const float* in = input + y * args.input.stride + x * 4;
  for (int c = 0; c < 4; ++c) out[c] = inside ? in[c] * args.gain[c] : 0.0f;
}

bool gainOnCuda(void* stream, const GainArgs& args, void* input, void* output) {
  const dim3 threads(128, 1, 1);
  const dim3 blocks((args.width + threads.x - 1) / threads.x, args.height, 1);
  const cudaStream_t cudaStream = static_cast<cudaStream_t>(stream);
  gain<<<blocks, threads, 0, cudaStream>>>(args, static_cast<const float*>(input),
                                           static_cast<float*>(output));
  if (cudaGetLastError() != cudaSuccess)
    return false;
  // With a stream, the host waits for the kernel. Without one, the plugin must.
  return stream || cudaStreamSynchronize(cudaStream) == cudaSuccess;
}
