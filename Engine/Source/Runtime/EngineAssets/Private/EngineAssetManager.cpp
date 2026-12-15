#include <Core/Move.h>
#include <EngineAssets/EngineAssetManager.h>
#include <Platform/Atomics.h>

// 엔진 규칙의 AssetManager 만들기다(Docs/Design/AssetSystem 22.4.1 AS5e2, 11.8절 4).
namespace rocks {

namespace {

// 에셋 객체 Registry 문맥 id의 상위 값이다("ROCKSAST" — 엔진 문맥·World 문맥 상위 값과 다르다).
// 하위 값은 프로세스 안 순번이다(한 프로세스의 AssetManager가 여럿이어도 겹치지 않는다).
constexpr uint64 AssetContextHigh = 0x524f434b53415354ull;
uint64 NextAssetContext = 0;

} // namespace

Result<void> CreateEngineAssetManager(const EngineAssetManagerDesc& desc,
                                      UniquePtr<AssetManager>& out,
                                      AssetDiagnostic* diagnostic) noexcept {
    if (desc.allocator == nullptr || desc.types == nullptr || desc.names == nullptr ||
        desc.manifest == nullptr || desc.io == nullptr || desc.worker == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    AssetManagerConfig config;
    config.loader.allocator = desc.allocator;
    config.loader.types = desc.types;
    config.loader.manifest = desc.manifest;
    config.loader.cookedRoot = desc.cookedRoot;
    config.loader.runtimeProfile = desc.runtimeProfile;
    config.loader.io = desc.io;
    config.loader.worker = desc.worker;
    config.loader.limits.maxPackagesInFlight = desc.maxPackagesInFlight;
    config.loader.limits.maxTempBytes = desc.maxTempBytes;
    config.loader.inFrame = desc.inFrame;
    config.loader.inFrameContext = desc.inFrameContext;
    config.streamedIo = desc.streamedIo;
    config.preparer = desc.preparer;
    const uint64 sequence =
        platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&NextAssetContext, uint64{1});
    config.registryContext = ContextId{AssetContextHigh, sequence + 1};
    // 엔진 이름 pool을 같이 쓴다(11.8절 4 — 에셋·World 사이 Name 값이 같다).
    config.registryOptions.names = desc.names;
    auto made = UniquePtr<AssetManager>::TryMake(*desc.allocator, config);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto initialized = made.Value()->Initialize(diagnostic); !initialized) {
        return initialized;
    }

    out = Move(made.Value());
    return Result<void>::Success();
}

} // namespace rocks
