// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#import <Metal/Metal.h>

#include <unordered_map>
#include <mutex>

const char* kernelSource =  \
"#include <metal_stdlib>                                                                                                                                 \n" \
"using namespace metal;                                                                                                                                  \n" \
"kernel void GainAdjustKernel(constant int& p_Width [[buffer (11)]], constant int& p_Height [[buffer (12)]], constant float& p_GainR [[buffer (13)]],    \n" \
"                             constant float& p_GainG [[buffer (14)]], constant float& p_GainB [[buffer (15)]], constant float& p_GainA [[buffer (16)]], \n" \
"                             constant int& p_SrcX [[buffer (17)]], constant int& p_SrcY [[buffer (18)]], constant int& p_SrcWidth [[buffer (19)]],      \n" \
"                             constant int& p_SrcHeight [[buffer (20)]], constant int& p_SrcStride [[buffer (21)]],                                      \n" \
"                             constant int& p_DstX [[buffer (22)]], constant int& p_DstY [[buffer (23)]], constant int& p_DstStride [[buffer (24)]],     \n" \
"                             const device float* p_Input [[buffer (0)]], device float* p_Output [[buffer (8)]], uint2 id [[ thread_position_in_grid ]]) \n" \
"{                                                                                                                                                       \n" \
"   const int x = id.x;                                                                                                                                  \n" \
"   const int y = id.y;                                                                                                                                  \n" \
"   if ((x < p_Width) && (y < p_Height))                                                                                                                 \n" \
"   {                                                                                                                                                    \n" \
"       const int srcX = x + p_SrcX;                                                                                                                     \n" \
"       const int srcY = y + p_SrcY;                                                                                                                     \n" \
"       device float* out = p_Output + (y + p_DstY) * p_DstStride + (x + p_DstX) * 4;                                                                    \n" \
"       if ((srcX >= 0) && (srcX < p_SrcWidth) && (srcY >= 0) && (srcY < p_SrcHeight))                                                                   \n" \
"       {                                                                                                                                                \n" \
"           const device float* in = p_Input + srcY * p_SrcStride + srcX * 4;                                                                            \n" \
"           out[0] = in[0] * p_GainR;                                                                                                                    \n" \
"           out[1] = in[1] * p_GainG;                                                                                                                    \n" \
"           out[2] = in[2] * p_GainB;                                                                                                                    \n" \
"           out[3] = in[3] * p_GainA;                                                                                                                    \n" \
"       }                                                                                                                                                \n" \
"       else                                                                                                                                             \n" \
"       {                                                                                                                                                \n" \
"           out[0] = out[1] = out[2] = out[3] = 0.0f;                                                                                                    \n" \
"       }                                                                                                                                                \n" \
"   }                                                                                                                                                    \n" \
"}                                                                                                                                                       \n";

std::mutex s_PipelineQueueMutex;
typedef std::unordered_map<id<MTLCommandQueue>, id<MTLComputePipelineState>> PipelineQueueMap;
PipelineQueueMap s_PipelineQueueMap;

static bool runKernel(void* p_CmdQ, int p_Width, int p_Height,
                      int p_SrcX, int p_SrcY, int p_SrcWidth, int p_SrcHeight, int p_SrcStride,
                      int p_DstX, int p_DstY, int p_DstStride,
                      float* p_Gain, const float* p_Input, float* p_Output)
{
    const char* kernelName = "GainAdjustKernel";

    id<MTLCommandQueue>            queue = static_cast<id<MTLCommandQueue> >(p_CmdQ);
    id<MTLDevice>                  device = queue.device;
    id<MTLLibrary>                 metalLibrary;     // Metal library
    id<MTLFunction>                kernelFunction;   // Compute kernel
    id<MTLComputePipelineState>    pipelineState;    // Metal pipeline
    NSError* err;

    std::unique_lock<std::mutex> lock(s_PipelineQueueMutex);

    const auto it = s_PipelineQueueMap.find(queue);
    if (it == s_PipelineQueueMap.end())
    {
        id<MTLLibrary>                 metalLibrary;     // Metal library
        id<MTLFunction>                kernelFunction;   // Compute kernel
        NSError* err;

        MTLCompileOptions* options = [MTLCompileOptions new];
        options.fastMathEnabled = YES;
        if (!(metalLibrary    = [device newLibraryWithSource:@(kernelSource) options:options error:&err]))
        {
            fprintf(stderr, "Failed to load metal library, %s\n", err.localizedDescription.UTF8String);
            return false;
        }
        [options release];
        if (!(kernelFunction  = [metalLibrary newFunctionWithName:[NSString stringWithUTF8String:kernelName]/* constantValues : constantValues */]))
        {
            fprintf(stderr, "Failed to retrieve kernel\n");
            [metalLibrary release];
            return false;
        }
        if (!(pipelineState   = [device newComputePipelineStateWithFunction:kernelFunction error:&err]))
        {
            fprintf(stderr, "Unable to compile, %s\n", err.localizedDescription.UTF8String);
            [metalLibrary release];
            [kernelFunction release];
            return false;
        }

        s_PipelineQueueMap[queue] = pipelineState;

        //Release resources
        [metalLibrary release];
        [kernelFunction release];
    }
    else
    {
        pipelineState = it->second;
    }

    id<MTLBuffer> dstDeviceBuf = reinterpret_cast<id<MTLBuffer> >(p_Output);
    // with no source, bind the output in its place; the kernel reads no source pixels
    id<MTLBuffer> srcDeviceBuf = p_Input ? reinterpret_cast<id<MTLBuffer> >(const_cast<float *>(p_Input)) : dstDeviceBuf;

    id<MTLCommandBuffer> commandBuffer = [queue commandBuffer];
    commandBuffer.label = [NSString stringWithFormat:@"GainAdjustKernel"];

    id<MTLComputeCommandEncoder> computeEncoder = [commandBuffer computeCommandEncoder];
    [computeEncoder setComputePipelineState:pipelineState];

    int exeWidth = [pipelineState threadExecutionWidth];
    MTLSize threadGroupCount = MTLSizeMake(exeWidth, 1, 1);
    MTLSize threadGroups     = MTLSizeMake((p_Width + exeWidth - 1)/exeWidth, p_Height, 1);

    [computeEncoder setBuffer:srcDeviceBuf offset: 0 atIndex: 0];
    [computeEncoder setBuffer:dstDeviceBuf offset: 0 atIndex: 8];
    [computeEncoder setBytes:&p_Width length:sizeof(int) atIndex:11];
    [computeEncoder setBytes:&p_Height length:sizeof(int) atIndex:12];
    [computeEncoder setBytes:&p_Gain[0] length:sizeof(float) atIndex:13];
    [computeEncoder setBytes:&p_Gain[1] length:sizeof(float) atIndex:14];
    [computeEncoder setBytes:&p_Gain[2] length:sizeof(float) atIndex:15];
    [computeEncoder setBytes:&p_Gain[3] length:sizeof(float) atIndex:16];
    [computeEncoder setBytes:&p_SrcX length:sizeof(int) atIndex:17];
    [computeEncoder setBytes:&p_SrcY length:sizeof(int) atIndex:18];
    [computeEncoder setBytes:&p_SrcWidth length:sizeof(int) atIndex:19];
    [computeEncoder setBytes:&p_SrcHeight length:sizeof(int) atIndex:20];
    [computeEncoder setBytes:&p_SrcStride length:sizeof(int) atIndex:21];
    [computeEncoder setBytes:&p_DstX length:sizeof(int) atIndex:22];
    [computeEncoder setBytes:&p_DstY length:sizeof(int) atIndex:23];
    [computeEncoder setBytes:&p_DstStride length:sizeof(int) atIndex:24];

    [computeEncoder dispatchThreadgroups:threadGroups threadsPerThreadgroup: threadGroupCount];

    [computeEncoder endEncoding];
    [commandBuffer commit];
    return true;
}

bool RunMetalKernel(void* p_CmdQ, int p_Width, int p_Height,
                    int p_SrcX, int p_SrcY, int p_SrcWidth, int p_SrcHeight, int p_SrcStride,
                    int p_DstX, int p_DstY, int p_DstStride,
                    float* p_Gain, const float* p_Input, float* p_Output)
{
    // Metal's calls autorelease objects, and the host's thread may have no pool to free them.
    @autoreleasepool
    {
        return runKernel(p_CmdQ, p_Width, p_Height, p_SrcX, p_SrcY, p_SrcWidth, p_SrcHeight, p_SrcStride,
                         p_DstX, p_DstY, p_DstStride, p_Gain, p_Input, p_Output);
    }
}
