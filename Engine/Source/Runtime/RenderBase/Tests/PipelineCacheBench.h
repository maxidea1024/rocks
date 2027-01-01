#pragma once

#include "RecordingDevice.h"
#include "RegistryShaderSet.h"

#include <Core/Memory/SystemAllocator.h>
#include <Platform/Atomics.h>
#include <Platform/Thread.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <ShaderCore/ShaderTypeRegistry.h>

// 파이프라인 캐시와 컴파일러의 시험이 함께 쓰는 준비물이다.
namespace rocks::render::testing::pipeline_cache {

inline SystemAllocator& Heap() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// 엔진 셰이더로 집합을 여러 개 열고 전체 화면 pass의 요청을 만든다.
struct CacheBench {
    CacheBench() noexcept : device(Heap()), registry(Heap()) {
        ready = registry.Register(EngineShaderTypes()) &&
                registry.RegisterVertexInputTypes(EngineVertexInputTypes()) && registry.Freeze();
    }

    ShaderSetDesc Desc(PipelineCreationLog* log = nullptr) noexcept {
        ShaderSetDesc desc = RegistryShaderSet::Desc(Heap(), device, registry);
        desc.pipelineLog = log;
        return desc;
    }

    // changedType의 코드만 다른 라이브러리로 연다(0이면 모두 같다).
    bool Open(ShaderSet& set, uint64 changedType = 0) noexcept {
        Array<uint8> bytes(Heap());
        return RegistryShaderSet::BuildLibrary(Heap(), registry, bytes,
                                               shader::ShaderLibraryKind::Engine, 0, false, nullptr,
                                               0, changedType) &&
               set.OpenCooked(Move(bytes));
    }

    // pixelType으로 그리는 전체 화면 요청이다. 셰이더가 없으면 집합이 빈 요청이다.
    static GraphicsPipelineRequest
    Request(ShaderSet& set, uint64 pixelType = CopyTexturePixelType.hash,
            graphics::PixelFormat format = graphics::PixelFormat::RGBA8Unorm) noexcept {
        const auto entry = set.FindEntry(pixelType);
        auto request = entry ? FullscreenPipelineRequest(set, entry.Value(), format)
                             : Result<GraphicsPipelineRequest>::Failure(entry.Error());
        return request ? request.Value() : GraphicsPipelineRequest{};
    }

    RecordingDevice device;
    shader::ShaderTypeRegistry registry;
    bool ready = false;
};

// 다른 스레드에서 파이프라인 하나를 청한다.
struct Maker {
    PipelineCache* cache = nullptr;
    GraphicsPipelineRequest request;
    Result<graphics::PipelineHandle> result =
        Result<graphics::PipelineHandle>::Failure(ErrorCode::None);
    platform::Atomic<uint32> done;

    static void Run(void* context) noexcept {
        Maker& self = *static_cast<Maker*>(context);
        self.result = self.cache->FindOrCreate(self.request);
        self.done.Store<platform::MemoryOrder::Release>(1);
    }
};

// 캐시가 count번 기다리기 시작하거나 finished가 1이 될 때까지 본다. 기다려야 할 쪽이 기다리지 않고
// 끝나도 시험이 멈추지 않는다.
inline void WaitForWaiter(const PipelineCache& cache, uint64 count,
                          const platform::Atomic<uint32>& finished) noexcept {
    while (cache.Waits() < count && finished.Load<platform::MemoryOrder::Acquire>() == 0) {
        platform::YieldThread();
    }
}

} // namespace rocks::render::testing::pipeline_cache
