// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#ifdef _WIN64
#include <Windows.h>
#else
#include <pthread.h>
#endif
#include <map>
#include <stdio.h>

#ifdef __APPLE__
#include <OpenCL/cl.h>
#else
#include <CL/cl.h>
#endif

const char *KernelSourceBuffers = "\n" \
"__kernel void GainAdjustKernelBuffers(                                                 \n" \
"   int p_Width,                                                                        \n" \
"   int p_Height,                                                                       \n" \
"   int p_SrcX,                                                                         \n" \
"   int p_SrcY,                                                                         \n" \
"   int p_SrcWidth,                                                                     \n" \
"   int p_SrcHeight,                                                                    \n" \
"   int p_SrcStride,                                                                    \n" \
"   int p_DstX,                                                                         \n" \
"   int p_DstY,                                                                         \n" \
"   int p_DstStride,                                                                    \n" \
"   float p_GainR,                                                                      \n" \
"   float p_GainG,                                                                      \n" \
"   float p_GainB,                                                                      \n" \
"   float p_GainA,                                                                      \n" \
"   __global const float* p_Input,                                                      \n" \
"   __global float* p_Output)                                                           \n" \
"{                                                                                      \n" \
"   const int x = get_global_id(0);                                                     \n" \
"   const int y = get_global_id(1);                                                     \n" \
"                                                                                       \n" \
"   if ((x < p_Width) && (y < p_Height))                                                \n" \
"   {                                                                                   \n" \
"       const int srcX = x + p_SrcX;                                                    \n" \
"       const int srcY = y + p_SrcY;                                                    \n" \
"       __global float* out = p_Output + (y + p_DstY) * p_DstStride + (x + p_DstX) * 4; \n" \
"                                                                                       \n" \
"       if ((srcX >= 0) && (srcX < p_SrcWidth) && (srcY >= 0) && (srcY < p_SrcHeight))  \n" \
"       {                                                                               \n" \
"           __global const float* in = p_Input + srcY * p_SrcStride + srcX * 4;         \n" \
"           out[0] = in[0] * p_GainR;                                                   \n" \
"           out[1] = in[1] * p_GainG;                                                   \n" \
"           out[2] = in[2] * p_GainB;                                                   \n" \
"           out[3] = in[3] * p_GainA;                                                   \n" \
"       }                                                                               \n" \
"       else                                                                            \n" \
"       {                                                                               \n" \
"           out[0] = out[1] = out[2] = out[3] = 0.0f;                                   \n" \
"       }                                                                               \n" \
"   }                                                                                   \n" \
"}                                                                                      \n" \
"\n";

const char *KernelSourceImages = "\n" \
"__constant sampler_t imageSampler = CLK_NORMALIZED_COORDS_FALSE | CLK_ADDRESS_CLAMP | CLK_FILTER_NEAREST; \n" \
"                                                                                                          \n" \
"__kernel void GainAdjustKernelImages(                                                                     \n" \
"   int p_Width,                                                                                           \n" \
"   int p_Height,                                                                                          \n" \
"   int p_SrcX,                                                                                            \n" \
"   int p_SrcY,                                                                                            \n" \
"   int p_SrcWidth,                                                                                        \n" \
"   int p_SrcHeight,                                                                                       \n" \
"   int p_DstX,                                                                                            \n" \
"   int p_DstY,                                                                                            \n" \
"   float p_GainR,                                                                                         \n" \
"   float p_GainG,                                                                                         \n" \
"   float p_GainB,                                                                                         \n" \
"   float p_GainA,                                                                                         \n" \
"   __read_only  image2d_t p_Input,                                                                        \n" \
"   __write_only image2d_t p_Output)                                                                       \n" \
"{                                                                                                         \n" \
"   const int x = get_global_id(0);                                                                        \n" \
"   const int y = get_global_id(1);                                                                        \n" \
"                                                                                                          \n" \
"   if ((x < p_Width) && (y < p_Height))                                                                   \n" \
"   {                                                                                                      \n" \
"       const int2 src = (int2)(x + p_SrcX, y + p_SrcY);                                                   \n" \
"       float4 out = (float4)(0.0f);                                                                       \n" \
"       if ((src.x >= 0) && (src.x < p_SrcWidth) && (src.y >= 0) && (src.y < p_SrcHeight))                 \n" \
"       {                                                                                                  \n" \
"           out = read_imagef(p_Input, imageSampler, src);                                                 \n" \
"           out *= (float4)(p_GainR, p_GainG, p_GainB, p_GainA);                                           \n" \
"       }                                                                                                  \n" \
"       write_imagef(p_Output, (int2)(x + p_DstX, y + p_DstY), out);                                       \n" \
"   }                                                                                                      \n" \
"}                                                                                                         \n" \
"\n";

// Prints a message for an error. Returns whether the call succeeded.
bool CheckError(cl_int p_Error, const char* p_Msg)
{
    if (p_Error != CL_SUCCESS)
    {
        fprintf(stderr, "%s [%d]\n", p_Msg, p_Error);
    }
    return p_Error == CL_SUCCESS;
}

class Locker
{
public:
    Locker()
    {
#ifdef _WIN64
        InitializeCriticalSection(&mutex);
#else
        pthread_mutex_init(&mutex, NULL);
#endif
    }

    ~Locker()
    {
#ifdef _WIN64
        DeleteCriticalSection(&mutex);
#else
        pthread_mutex_destroy(&mutex);
#endif
    }

    void Lock()
    {
#ifdef _WIN64
        EnterCriticalSection(&mutex);
#else
        pthread_mutex_lock(&mutex);
#endif
    }

    void Unlock()
    {
#ifdef _WIN64
        LeaveCriticalSection(&mutex);
#else
        pthread_mutex_unlock(&mutex);
#endif
    }

private:
#ifdef _WIN64
    CRITICAL_SECTION mutex;
#else
    pthread_mutex_t mutex;
#endif
};

// Locks a Locker until the end of the scope.
class Guard
{
public:
    explicit Guard(Locker& p_Locker) : locker(p_Locker) { locker.Lock(); }
    ~Guard() { locker.Unlock(); }

private:
    Guard(const Guard&);
    Guard& operator=(const Guard&);

    Locker& locker;
};

bool RunOpenCLKernelBuffers(void* p_CmdQ, int p_Width, int p_Height,
                            int p_SrcX, int p_SrcY, int p_SrcWidth, int p_SrcHeight, int p_SrcStride,
                            int p_DstX, int p_DstY, int p_DstStride,
                            float* p_Gain, const float* p_Input, float* p_Output)
{
    cl_int error;

    cl_command_queue cmdQ = static_cast<cl_command_queue>(p_CmdQ);

    // store device id and kernel per command queue (required for multi-GPU systems)
    static std::map<cl_command_queue, cl_device_id> deviceIdMap;
    static std::map<cl_command_queue, cl_kernel> kernelMap;

    static Locker locker; // simple lock to control access to the above maps and their kernels from multiple threads

    // hold the lock until the kernel is enqueued, since another render could change its arguments
    const Guard guard(locker);

    // find the device id corresponding to the command queue
    cl_device_id deviceId = NULL;
    if (deviceIdMap.find(cmdQ) == deviceIdMap.end())
    {
        error = clGetCommandQueueInfo(cmdQ, CL_QUEUE_DEVICE, sizeof(cl_device_id), &deviceId, NULL);
        CheckError(error, "Unable to get the device");

        deviceIdMap[cmdQ] = deviceId;
    }
    else
    {
        deviceId = deviceIdMap[cmdQ];
    }

    // find the program kernel corresponding to the command queue
    cl_kernel kernel = NULL;
    if (kernelMap.find(cmdQ) == kernelMap.end())
    {
        cl_context clContext = NULL;
        error = clGetCommandQueueInfo(cmdQ, CL_QUEUE_CONTEXT, sizeof(cl_context), &clContext, NULL);
        CheckError(error, "Unable to get the context");

        cl_program program = clCreateProgramWithSource(clContext, 1, (const char **)&KernelSourceBuffers, NULL, &error);
        CheckError(error, "Unable to create program");

        error = clBuildProgram(program, 0, NULL, NULL, NULL, NULL);
        CheckError(error, "Unable to build program");

        kernel = clCreateKernel(program, "GainAdjustKernelBuffers", &error);
        CheckError(error, "Unable to create kernel");

        kernelMap[cmdQ] = kernel;
    }
    else
    {
        kernel = kernelMap[cmdQ];
    }

    if (!kernel)
    {
        return false;
    }

    int count = 0;
    error  = clSetKernelArg(kernel, count++, sizeof(int), &p_Width);
    error |= clSetKernelArg(kernel, count++, sizeof(int), &p_Height);
    error |= clSetKernelArg(kernel, count++, sizeof(int), &p_SrcX);
    error |= clSetKernelArg(kernel, count++, sizeof(int), &p_SrcY);
    error |= clSetKernelArg(kernel, count++, sizeof(int), &p_SrcWidth);
    error |= clSetKernelArg(kernel, count++, sizeof(int), &p_SrcHeight);
    error |= clSetKernelArg(kernel, count++, sizeof(int), &p_SrcStride);
    error |= clSetKernelArg(kernel, count++, sizeof(int), &p_DstX);
    error |= clSetKernelArg(kernel, count++, sizeof(int), &p_DstY);
    error |= clSetKernelArg(kernel, count++, sizeof(int), &p_DstStride);
    error |= clSetKernelArg(kernel, count++, sizeof(float), &p_Gain[0]);
    error |= clSetKernelArg(kernel, count++, sizeof(float), &p_Gain[1]);
    error |= clSetKernelArg(kernel, count++, sizeof(float), &p_Gain[2]);
    error |= clSetKernelArg(kernel, count++, sizeof(float), &p_Gain[3]);
    error |= clSetKernelArg(kernel, count++, sizeof(cl_mem), &p_Input);
    error |= clSetKernelArg(kernel, count++, sizeof(cl_mem), &p_Output);
    if (!CheckError(error, "Unable to set kernel arguments"))
    {
        return false;
    }

    size_t localWorkSize[2], globalWorkSize[2];
    clGetKernelWorkGroupInfo(kernel, deviceId, CL_KERNEL_WORK_GROUP_SIZE, sizeof(size_t), localWorkSize, NULL);
    localWorkSize[1] = 1;
    globalWorkSize[0] = ((p_Width + localWorkSize[0] - 1) / localWorkSize[0]) * localWorkSize[0];
    globalWorkSize[1] = p_Height;

    error = clEnqueueNDRangeKernel(cmdQ, kernel, 2, NULL, globalWorkSize, localWorkSize, 0, NULL, NULL);
    return CheckError(error, "Unable to run the kernel");
}

bool RunOpenCLKernelImages(void* p_CmdQ, int p_Width, int p_Height,
                           int p_SrcX, int p_SrcY, int p_SrcWidth, int p_SrcHeight,
                           int p_DstX, int p_DstY,
                           float* p_Gain, const float* p_Input, float* p_Output)
{
    cl_int error;

    cl_command_queue cmdQ = static_cast<cl_command_queue>(p_CmdQ);

    // with no source image to bind, clear the render window of the output
    if (!p_Input)
    {
        const cl_float4 black = {{0.0f, 0.0f, 0.0f, 0.0f}};
        const size_t origin[3] = {static_cast<size_t>(p_DstX), static_cast<size_t>(p_DstY), 0};
        const size_t region[3] = {static_cast<size_t>(p_Width), static_cast<size_t>(p_Height), 1};
        error = clEnqueueFillImage(cmdQ, (cl_mem)p_Output, &black, origin, region, 0, NULL, NULL);
        return CheckError(error, "Unable to clear the output image");
    }

    // store device id and kernel per command queue (required for multi-GPU systems)
    static std::map<cl_command_queue, cl_device_id> deviceIdMap;
    static std::map<cl_command_queue, cl_kernel> kernelMap;

    static Locker locker; // simple lock to control access to the above maps and their kernels from multiple threads

    // hold the lock until the kernel is enqueued, since another render could change its arguments
    const Guard guard(locker);

    // find the device id corresponding to the command queue
    cl_device_id deviceId = NULL;
    if (deviceIdMap.find(cmdQ) == deviceIdMap.end())
    {
        error = clGetCommandQueueInfo(cmdQ, CL_QUEUE_DEVICE, sizeof(cl_device_id), &deviceId, NULL);
        CheckError(error, "Unable to get the device");

        deviceIdMap[cmdQ] = deviceId;
    }
    else
    {
        deviceId = deviceIdMap[cmdQ];
    }

    // find the program kernel corresponding to the command queue
    cl_kernel kernel = NULL;
    if (kernelMap.find(cmdQ) == kernelMap.end())
    {
        cl_context clContext = NULL;
        error = clGetCommandQueueInfo(cmdQ, CL_QUEUE_CONTEXT, sizeof(cl_context), &clContext, NULL);
        CheckError(error, "Unable to get the context");

        cl_program program = clCreateProgramWithSource(clContext, 1, (const char **)&KernelSourceImages, NULL, &error);
        CheckError(error, "Unable to create program");

        error = clBuildProgram(program, 0, NULL, NULL, NULL, NULL);
        CheckError(error, "Unable to build program");

        kernel = clCreateKernel(program, "GainAdjustKernelImages", &error);
        CheckError(error, "Unable to create kernel");

        kernelMap[cmdQ] = kernel;
    }
    else
    {
        kernel = kernelMap[cmdQ];
    }

    if (!kernel)
    {
        return false;
    }

    int count = 0;
    error = clSetKernelArg(kernel, count++, sizeof(int), &p_Width);
    error |= clSetKernelArg(kernel, count++, sizeof(int), &p_Height);
    error |= clSetKernelArg(kernel, count++, sizeof(int), &p_SrcX);
    error |= clSetKernelArg(kernel, count++, sizeof(int), &p_SrcY);
    error |= clSetKernelArg(kernel, count++, sizeof(int), &p_SrcWidth);
    error |= clSetKernelArg(kernel, count++, sizeof(int), &p_SrcHeight);
    error |= clSetKernelArg(kernel, count++, sizeof(int), &p_DstX);
    error |= clSetKernelArg(kernel, count++, sizeof(int), &p_DstY);
    error |= clSetKernelArg(kernel, count++, sizeof(float), &p_Gain[0]);
    error |= clSetKernelArg(kernel, count++, sizeof(float), &p_Gain[1]);
    error |= clSetKernelArg(kernel, count++, sizeof(float), &p_Gain[2]);
    error |= clSetKernelArg(kernel, count++, sizeof(float), &p_Gain[3]);
    error |= clSetKernelArg(kernel, count++, sizeof(cl_mem), &p_Input);
    error |= clSetKernelArg(kernel, count++, sizeof(cl_mem), &p_Output);
    if (!CheckError(error, "Unable to set kernel arguments"))
    {
        return false;
    }

    size_t localWorkSize[2], globalWorkSize[2];
    clGetKernelWorkGroupInfo(kernel, deviceId, CL_KERNEL_WORK_GROUP_SIZE, sizeof(size_t), localWorkSize, NULL);
    localWorkSize[1] = 1;
    globalWorkSize[0] = ((p_Width + localWorkSize[0] - 1) / localWorkSize[0]) * localWorkSize[0];
    globalWorkSize[1] = p_Height;

    error = clEnqueueNDRangeKernel(cmdQ, kernel, 2, NULL, globalWorkSize, localWorkSize, 0, NULL, NULL);
    return CheckError(error, "Unable to run the kernel");
}
