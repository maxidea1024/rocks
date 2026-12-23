// Copyright 2018 Intel Corporation
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "core/engine.h"
#include "cpu_device.h"

OIDN_NAMESPACE_BEGIN

  class CPUEngine : public Engine
  {
    friend class CPUDevice;

  public:
    explicit CPUEngine(CPUDevice* device);

    Device* getDevice() const override { return device; }

    // Ops
    bool isConvSupported(Fusion fusion) const override;
    bool isConcatConvSupported(Fusion fusion) const override;
  #if !defined(OIDN_BNNS)
    Ref<Conv> newConv(const ConvDesc& desc) override;
  #endif
    Ref<ConcatConv> newConcatConv(const ConcatConvDesc& desc) override;
    Ref<Pool> newPool(const PoolDesc& desc) override;
    Ref<Upsample> newUpsample(const UpsampleDesc& desc) override;
    Ref<Autoexposure> newAutoexposure(const ImageDesc& srcDesc) override;
    Ref<InputProcess> newInputProcess(const InputProcessDesc& desc) override;
    Ref<OutputProcess> newOutputProcess(const OutputProcessDesc& desc) override;
    Ref<ImageCopy> newImageCopy() override;

    // Unified shared memory (USM)
    void* usmAlloc(size_t byteSize, Storage storage) override;
    void usmFree(void* ptr, Storage storage) override;
    void usmCopy(void* dstPtr, const void* srcPtr, size_t byteSize) override;
    void submitUSMCopy(void* dstPtr, const void* srcPtr, size_t byteSize) override;

    // Rocks: runs a function on the calling thread before it returns
    void submitFunc(std::function<void()>&& f, const Ref<CancellationToken>& ct = nullptr);

    // Runs a host function in the same way
    void submitHostFunc(std::function<void()>&& f, const Ref<CancellationToken>& ct) override;

    void wait() override;

  protected:
    CPUDevice* device;
  };

OIDN_NAMESPACE_END
