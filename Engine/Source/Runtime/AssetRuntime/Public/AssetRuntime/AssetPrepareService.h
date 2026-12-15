#pragma once

#include <AssetRuntime/AssetPackagePreparer.h>
#include <AssetRuntime/CookedManifest.h>
#include <Core/Module/HostServiceKey.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// 패키지 준비자를 내주는 호스트 서비스다(Docs/Design/AssetSystem 22.4절 6·22.4.1 AS5e2). 에디터
// 셸(Rocks Strata)이 에디터 원천을 서비스로 올리면 EngineAssets가 그것을 찾아 쿠킹 매니페스트 대신
// 원천에서 에셋을 읽는다(EngineAssets는 Runtime 모듈이라 원천을 직접 알 수 없다 — 이 추상 형식이
// 경계다). 구현은 EditorAssetSourceService(EditorAssetSource 모듈)다.
//
// 사용 예(셸 — Engine을 만들기 전에 올리고, Engine을 끝낸 뒤 내린다):
//   EditorAssetSourceService service(source);
//   (void)modules.Services().Register<AssetPrepareService>(service);
//   ... Engine 수명 ...
//   modules.Services().Unregister<AssetPrepareService>(service);
//
// 사용 예(소비 쪽 — EngineAssets):
//   if (auto* service = engine.Modules()->Services().Find<AssetPrepareService>()) {
//       auto preparer = service->CreatePreparer();          // AssetManager마다 하나
//       config.preparer = preparer.Value();
//       ... AssetManager를 끝낸 뒤 ...
//       service->DestroyPreparer(*preparer.Value());
//   }
//
// 스레드: 모든 호출은 원천을 Initialize한 스레드(Game)에서다. 수명: 서비스는 그것으로 만든
// 준비자를 쓰는 AssetManager보다 오래 산다.
namespace rocks {

class AssetPrepareService {
public:
    AssetPrepareService(const AssetPrepareService&) = delete;
    AssetPrepareService& operator=(const AssetPrepareService&) = delete;

    // 원천 매니페스트 머리다(항목 없음 — profileId가 실행 프로필, backend·artifact 표는 원천의
    // 것). 서비스보다 오래 살지 않는다.
    virtual const CookedManifest& Manifest() const noexcept = 0;
    // 원천 쿠킹 루트다(로더 cookedRoot — 준비한 패키지를 그 아래에서 읽는다).
    virtual StringView CookedRoot() const noexcept = 0;
    // 준비자를 하나 만든다(AssetManager마다 — AssetManagerConfig::preparer). 오류는 구현의 client
    // 만들기와 같다(EditorAssetSource::CreateClient — 할당 실패, 다른 스레드 WrongThread, listener
    // 안 WrongContext 등).
    virtual Result<AssetPackagePreparer*> CreatePreparer() noexcept = 0;
    // CreatePreparer가 준 preparer를 놓는다. 그것을 쓴 AssetManager가 먼저 끝나야 한다. 이
    // 서비스가 주지 않은 것이면 platform::Fatal이다.
    virtual void DestroyPreparer(AssetPackagePreparer& preparer) noexcept = 0;

protected:
    AssetPrepareService() noexcept = default;
    ~AssetPrepareService() = default;
};

} // namespace rocks

ROCKS_DECLARE_HOST_SERVICE(rocks::AssetPrepareService, ROCKS_ASSETRUNTIME_API)
