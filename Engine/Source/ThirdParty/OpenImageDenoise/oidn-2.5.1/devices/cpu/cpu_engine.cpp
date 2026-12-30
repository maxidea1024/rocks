// Copyright 2018 Intel Corporation
// SPDX-License-Identifier: Apache-2.0

#include "core/conv.h"
#include "core/concat_conv.h"
#include "cpu_engine.h"
#if !defined(OIDN_BNNS)
  #include "cpu_conv.h"
#endif
#include "cpu_pool.h"
#include "cpu_upsample.h"
#include "cpu_autoexposure.h"
#include "cpu_input_process.h"
#include "cpu_output_process.h"
#include "cpu_image_copy.h"

OIDN_NAMESPACE_BEGIN

  CPUEngine::CPUEngine(CPUDevice* device)
    : device(device)
  {}

  bool CPUEngine::isConvSupported(Fusion fusion) const
  {
    return fusion == Fusion::None;
  }

  bool CPUEngine::isConcatConvSupported(Fusion fusion) const
  {
    return fusion == Fusion::None;
  }

#if !defined(OIDN_BNNS)
  Ref<Conv> CPUEngine::newConv(const ConvDesc& desc)
  {
    return makeRef<CPUConv>(this, desc);
  }
#endif

  Ref<ConcatConv> CPUEngine::newConcatConv(const ConcatConvDesc& desc)
  {
    return makeRef<PreConcatConvCHW>(this, desc);
  }

  Ref<Pool> CPUEngine::newPool(const PoolDesc& desc)
  {
    return makeRef<CPUPool>(this, desc);
  }

  Ref<Upsample> CPUEngine::newUpsample(const UpsampleDesc& desc)
  {
    return makeRef<CPUUpsample>(this, desc);
  }

  Ref<Autoexposure> CPUEngine::newAutoexposure(const ImageDesc& srcDesc)
  {
    return makeRef<CPUAutoexposure>(this, srcDesc);
  }

  Ref<InputProcess> CPUEngine::newInputProcess(const InputProcessDesc& desc)
  {
    return makeRef<CPUInputProcess>(this, desc);
  }

  Ref<OutputProcess> CPUEngine::newOutputProcess(const OutputProcessDesc& desc)
  {
    return makeRef<CPUOutputProcess>(this, desc);
  }

  Ref<ImageCopy> CPUEngine::newImageCopy()
  {
    return makeRef<CPUImageCopy>(this);
  }

  void CPUEngine::submitFunc(std::function<void()>&& f, const Ref<CancellationToken>& ct)
  {
    if (ct && ct->isCancelled())
    {
      device->setAsyncError(Error::Cancelled, "execution was cancelled");
      return;
    }

    TaskingScope scope(device->getTasking());
    f();
  }

  void CPUEngine::submitHostFunc(std::function<void()>&& f, const Ref<CancellationToken>& ct)
  {
    submitFunc(std::move(f), ct);
  }

  // Rocks: every function has already run when submitFunc returns
  void CPUEngine::wait() {}

  void* CPUEngine::usmAlloc(size_t byteSize, Storage storage)
  {
    if (storage != Storage::Host && storage != Storage::Device && storage != Storage::Managed)
      throw Exception(Error::InvalidArgument, "invalid storage mode");

    if (byteSize == 0)
      return nullptr;
    return alignedMalloc(byteSize);
  }

  void CPUEngine::usmFree(void* ptr, Storage /*storage*/)
  {
    if (ptr != nullptr)
      alignedFree(ptr);
  }

  void CPUEngine::usmCopy(void* dstPtr, const void* srcPtr, size_t byteSize)
  {
    submitUSMCopy(dstPtr, srcPtr, byteSize);
    wait();
  }

  void CPUEngine::submitUSMCopy(void* dstPtr, const void* srcPtr, size_t byteSize)
  {
    submitFunc([=] { std::memcpy(dstPtr, srcPtr, byteSize); });
  }

OIDN_NAMESPACE_END
