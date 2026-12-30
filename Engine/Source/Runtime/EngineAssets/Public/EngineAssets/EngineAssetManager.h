#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetManager.h>
#include <Core/Memory/UniquePtr.h>

// 엔진 규칙의 AssetManager 만들기다(Docs/Design/AssetSystem 22.4.1 AS5e2). EngineAssetsSubsystem과
// 에디터 셸 viewport가 같은 규칙(Registry 문맥은 프로세스 순번, 이름 pool 공유, 매니페스트 모드와
// 준비자 모드)으로 AssetManager를 만든다.
//
// 사용 예(준비자 모드 — 에디터 원천):
//   EngineAssetManagerDesc desc;
//   desc.allocator = &allocator; desc.types = &types; desc.names = &names;
//   desc.manifest = &service.Manifest(); desc.cookedRoot = service.CookedRoot();
//   desc.runtimeProfile = service.Manifest().profileId.View();
//   desc.io = &packageIo; desc.worker = &worker;
//   desc.preparer = preparer;                         // service.CreatePreparer()가 준 것
//   UniquePtr<AssetManager> manager;
//   AssetDiagnostic diagnostic;
//   if (auto made = CreateEngineAssetManager(desc, manager, &diagnostic); !made) { ... }
namespace rocks {

class NamePool;

// CreateEngineAssetManager 입력이다(모두 빌림 — 만든 AssetManager보다 오래 산다).
struct EngineAssetManagerDesc {
    // 필수다(null이면 InvalidArgument).
    Allocator* allocator = nullptr;
    TypeRegistry* types = nullptr;
    // 에셋 객체 Registry가 쓰는 이름 pool이다(엔진 이름 pool — 에셋·World 사이 Name 값이 같다).
    NamePool* names = nullptr;
    // 매니페스트 모드는 읽은 쿠킹 매니페스트, 준비자 모드는 원천 매니페스트 머리다.
    const CookedManifest* manifest = nullptr;
    CookedPackageIo* io = nullptr;
    AssetLoaderWorker* worker = nullptr;
    // 로더 설정 값이다(AssetLoaderConfig와 같은 뜻 — 검사는 AssetManager Initialize가 한다).
    StringView cookedRoot{};
    StringView runtimeProfile{};
    // null이면 OpenStreamedBulk가 Unsupported다.
    StreamedBulkIo* streamedIo = nullptr;
    uint32 maxPackagesInFlight = AssetLoaderLimits::DefaultMaxPackagesInFlight;
    uint64 maxTempBytes = AssetLoaderLimits::DefaultMaxTempBytes;
    // 프레임 안 판정이다(LoadBlocking — AssetLoaderConfig::inFrame).
    bool (*inFrame)(void* context) noexcept = nullptr;
    void* inFrameContext = nullptr;
    // null이면 매니페스트 모드다. 빌릴 뿐 놓지 않는다(놓기는 부른 쪽 — AssetManager 파괴 뒤).
    AssetPackagePreparer* preparer = nullptr;
};

// desc로 AssetManagerConfig를 채워 AssetManager를 만들고 Initialize(diagnostic)한다. 성공하면 out에
// 둔다. 오류: 필수 칸(allocator·types·names·manifest·io·worker) null InvalidArgument, 만들기 할당
// 실패, Initialize의 오류(프로필 다름 IncompatibleCook 등 — diagnostic에 진단). 실패하면 out은
// 그대로이고 만든 AssetManager는 파괴한다. diagnostic은 null이어도 된다.
ROCKS_ENGINEASSETS_API Result<void> CreateEngineAssetManager(const EngineAssetManagerDesc& desc,
                                                             UniquePtr<AssetManager>& out,
                                                             AssetDiagnostic* diagnostic) noexcept;

} // namespace rocks
