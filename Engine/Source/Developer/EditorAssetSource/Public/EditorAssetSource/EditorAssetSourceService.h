#pragma once

#include <AssetRuntime/AssetPrepareService.h>
#include <Core/Containers/Array.h>
#include <EditorAssetSource/EditorAssetSource.h>

// 에디터 원천을 호스트 서비스(AssetPrepareService)로 올리는 구현이다(Docs/Design/AssetSystem 22.4.1
// AS5e2). 셸이 원천을 Initialize한 뒤 하나 만들어 모듈 로더 서비스 표에 올리면 EngineAssets가 그
// 원천에서 에셋을 읽는다.
//
// 사용 예(셸):
//   EditorAssetSourceService service(source);                     // source는 Initialize 뒤
//   (void)modules.Services().Register<AssetPrepareService>(service);
//   ... Engine 수명(EngineAssets가 CreatePreparer·DestroyPreparer) ...
//   modules.Services().Unregister<AssetPrepareService>(service);  // Engine을 끝낸 뒤
//
// 규칙: 모든 호출은 원천의 스레드에서다(원천 규칙 — CreatePreparer는 원천 CreateClient의 오류,
// DestroyPreparer는 원천 DestroyClient의 Fatal). 수명: 원천은 서비스보다 오래 산다. 서비스를 파괴할
// 때 내준 준비자가 남았으면 platform::Fatal이다(그 준비자를 쓰는 AssetManager가 매달린다).
namespace rocks {

class EditorAssetSourceClient;

class ROCKS_EDITORASSETSOURCE_API EditorAssetSourceService final : public AssetPrepareService {
public:
    // source를 빌린다. Initialize한 원천이어야 한다(아니면 platform::Fatal — 원천 접근자 규칙).
    // 내준 준비자 목록은 원천 allocator(EditorAssetSourceConfig::allocator)를 쓴다.
    explicit EditorAssetSourceService(EditorAssetSource& source) noexcept;
    // 내준 준비자가 남았으면 platform::Fatal("EditorAssetSourceService destroyed while {Count}
    // preparers remain")이다.
    ~EditorAssetSourceService();
    EditorAssetSourceService(const EditorAssetSourceService&) = delete;
    EditorAssetSourceService& operator=(const EditorAssetSourceService&) = delete;

    // 원천 Header()다(profileId = 원천 프로필 id = 호스트 프로필 id).
    const CookedManifest& Manifest() const noexcept override;
    // 원천 CookedRoot()다.
    StringView CookedRoot() const noexcept override;
    // 원천 client를 하나 만든다. 목록 용량을 먼저 잡는다(실패하면 client를 만들지 않고
    // OutOfMemory). 그 밖의 오류는 원천 CreateClient와 같다.
    Result<AssetPackagePreparer*> CreatePreparer() noexcept override;
    // 목록에서 preparer를 주소로 찾아(형 변환 전) 원천 DestroyClient한다. 목록에 없으면
    // platform::Fatal("AssetPackagePreparer was not created by this EditorAssetSourceService")이다.
    void DestroyPreparer(AssetPackagePreparer& preparer) noexcept override;

    // 내준 뒤 아직 놓지 않은 준비자 수다(시험·진단). 다른 스레드에서 부르면 원천 접근자와 같은
    // Fatal이다.
    usize LivePreparers() const noexcept;

private:
    EditorAssetSource& source_;
    Array<EditorAssetSourceClient*> clients_;
};

} // namespace rocks
