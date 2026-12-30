// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

__global__ void GainAdjustKernel(int p_Width, int p_Height,
                                 int p_SrcX, int p_SrcY, int p_SrcWidth, int p_SrcHeight, int p_SrcStride,
                                 int p_DstX, int p_DstY, int p_DstStride,
                                 float p_GainR, float p_GainG, float p_GainB, float p_GainA, const float* p_Input, float* p_Output)
{
   const int x = blockIdx.x * blockDim.x + threadIdx.x;
   const int y = blockIdx.y * blockDim.y + threadIdx.y;

   if ((x < p_Width) && (y < p_Height))
   {
       const int srcX = x + p_SrcX;
       const int srcY = y + p_SrcY;
       float* out = p_Output + (y + p_DstY) * p_DstStride + (x + p_DstX) * 4;

       if ((srcX >= 0) && (srcX < p_SrcWidth) && (srcY >= 0) && (srcY < p_SrcHeight))
       {
           const float* in = p_Input + srcY * p_SrcStride + srcX * 4;
           out[0] = in[0] * p_GainR;
           out[1] = in[1] * p_GainG;
           out[2] = in[2] * p_GainB;
           out[3] = in[3] * p_GainA;
       }
       else
       {
           out[0] = out[1] = out[2] = out[3] = 0.0f;
       }
   }
}

bool RunCudaKernel(void* p_Stream, int p_Width, int p_Height,
                   int p_SrcX, int p_SrcY, int p_SrcWidth, int p_SrcHeight, int p_SrcStride,
                   int p_DstX, int p_DstY, int p_DstStride,
                   float* p_Gain, const float* p_Input, float* p_Output)
{
    dim3 threads(128, 1, 1);
    dim3 blocks(((p_Width + threads.x - 1) / threads.x), p_Height, 1);
    cudaStream_t stream = static_cast<cudaStream_t>(p_Stream);

    GainAdjustKernel<<<blocks, threads, 0, stream>>>(p_Width, p_Height, p_SrcX, p_SrcY, p_SrcWidth, p_SrcHeight, p_SrcStride,
                                                     p_DstX, p_DstY, p_DstStride,
                                                     p_Gain[0], p_Gain[1], p_Gain[2], p_Gain[3], p_Input, p_Output);
    return cudaGetLastError() == cudaSuccess;
}
