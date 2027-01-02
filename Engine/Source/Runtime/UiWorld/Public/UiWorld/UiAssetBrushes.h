#pragma once

#include <AssetRuntime/CookedManifest.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/AssetId.h>
#include <Object/TypeRegistry.h>
#include <UiFramework/Assets/UiAssetResolver.h>
#include <UiRender/LaneUiRenderer.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/Textures/RenderTargetRef.h>
#include <WorldIntegration/Materials/MaterialRenderCache.h>
#include <WorldIntegration/Materials/RuntimeMaterialRenderCache.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

namespace rocks::ui {

// 실행 중에 만든 render target을 에셋 브러시로 쓰는 키다(Docs/Design/RenderTargetTexture 6.1절).
// 번호를 그대로 담은 값이라 프로세스 안에서만 뜻이 있다 — 저장하지 않는다. 빈 번호는 빈 키다.
//
// 사용 예:
//   auto target = scene->RenderTargets().Create(desc);
//   image->SetAssetBrush(ui::UiAssetKeyOf(target.Value()));
//
// 브러시는 저장소의 사용자가 되지 않는다. 만든 쪽이 갖고 있는 동안 쓰고 모양을 바꿀 수 있고, 놓으면
// 이미 그리던 브러시만 마지막 내용을 그린다.
ROCKS_UIWORLD_API UiAssetKey UiAssetKeyOf(RuntimeRenderTargetId target) noexcept;

// UiAssetKeyOf가 만든 키의 번호다. 그런 키가 아니면 빈 번호다.
ROCKS_UIWORLD_API RuntimeRenderTargetId RuntimeRenderTargetOf(UiAssetKey key) noexcept;

// 런타임 머티리얼(RuntimeMaterialStore)을 에셋 브러시로 쓰는 키다(Docs/Design/ScreenCanvas 12.4절).
// 규칙은 render target의 키와 같다. 영역이 UserInterface인 머티리얼만 그려진다. 저장소의 값을
// 바꾸면 따라가므로 CreateDynamicMaterial을 쓰지 않는다.
//
// 사용 예:
//   auto paint = scene->RuntimeMaterials().Create(gaugeMaterial);
//   image->SetAssetBrush(ui::UiAssetKeyOf(paint.Value()));
ROCKS_UIWORLD_API UiAssetKey UiAssetKeyOf(RuntimeMaterialId material) noexcept;

// UiAssetKeyOf가 만든 키의 번호다. 그런 키가 아니면 빈 번호다.
ROCKS_UIWORLD_API RuntimeMaterialId RuntimeMaterialOf(UiAssetKey key) noexcept;

// 쿠킹 텍스처·머티리얼 에셋을 UI 렌더러 id로 푸는 해석기다(Docs/Design/UiToolkit 41.16절 7항 —
// UE Slate RHI 자원 관리자의 GetMaterialResource·MakeDynamicUTextureResource 자리).
//
// - 종류는 매니페스트 항목 타입으로 정한다(파생 포함 — IsA). Texture2D와 RenderTargetTexture2D는
//   텍스처, MaterialBase(Material·MaterialInstance)는 머티리얼이다. 매니페스트에 없는 키는
//   UiAssetKeyOf로 만든 실행 중 render target이면 텍스처, 런타임 머티리얼이면 머티리얼, 아니면
//   Failed(NotFound)다. 그 밖 타입은 Failed(InvalidArgument)다.
// - 텍스처: TextureRenderCache가 올린 장치 텍스처를 LaneUiRenderer::RegisterExternalTexture로
//   잇는다(픽셀 복사 없음 — 형식·mip 그대로). 2D가 아니거나 정수 형식이면 InvalidArgument, CPU
//   자리표시는 Unsupported로 Failed다.
// - 머티리얼: MaterialRenderCache 기술(인스턴스 사슬·parameter 단위 텍스처 표)을 쓰고, 표 칸의
//   텍스처는 같은 텍스처 기록(Image 키와 나눔)으로 잇는다. 모든 칸이 Ready일 때만 Ready이고,
//   하나라도 Failed면 Failed다(원인은 그 텍스처 오류). 캐시가 요청하지 못한 칸도 Failed다. 칸
//   텍스처도 2D만 받는다(UI 셰이더 — cube·배열·volume 칸은 InvalidArgument).
// - 실패는 키마다 Warning 한 번이고, 마지막 lease가 풀릴 때까지 다시 읽지 않는다. 에셋이 새 판이
//   되면 다시 판정한다.
// - 늦게 온 mip: Ready인 텍스처의 상주 mip이 바뀌면(읽지 못했던 선택 mip을 다시 올렸을 때) id와
//   handle은 그대로고, 그 텍스처를 그리는 창과 보관 표면이 다시 그려진다.
// - 새 판(Docs/Design/RocksStrata 49.3절 — 에디터에서 에셋을 다시 저장하거나 고칠 때): 두 캐시가
//   보이는 판을 바꾸면 다음 Update가 따라간다. 텍스처는 UI id가 그대로고 handle만 바뀐다.
//   머티리얼은 새 id로 다시 만든다(저장하지 않은 기본값이 바뀌어도 같다). 이미 만든 동적 인스턴스는
//   만들 때의 머티리얼 판으로 남고, 그 칸 텍스처는 마지막 lease까지 산다. 장면 연결은 옛 판의
//   놓기(ReleaseRetired)를 바꾼 프레임이 lane에서 끝난 뒤에 하고, 호스트는 프레임마다 그 앞에서
//   Update를 부른다 — UI가 놓인 handle을 쓰지 않는다.
// - render target(Docs/Design/RenderTargetTexture 6.1절): 크기나 형식을 바꾸면 새 판과 같은 길로
//   따라간다. 내용만 바뀌면 Revision을 올리지 않고 그 텍스처를 그리는 창만 다시 그린다.
// - 런타임 머티리얼(Docs/Design/ScreenCanvas 12.4절): 값과 텍스처는 AttachRuntimeMaterials로 이은
//   캐시가 푼다. 잇지 않았으면 Failed(Unsupported)다. 값만 바뀌면 id를 지키고 값만 보내므로
//   Revision이 오르지 않는다. 쓰지 않게 된 텍스처는 바로 놓는다. 정한 텍스처를 쓸 수 없으면
//   Failed(DependencyFailed)이고 값을 고치면 다시 본다. 렌더 lane에 직접 만든 텍스처를 쓰면
//   Failed(Unsupported)다. 저장소에서 지우면 마지막 값으로 남는다.
//
// 사용 예(게임 lane — 호스트 프레임마다 이 순서):
//   assets.Pump();                                   // 에셋 Pump(엔진 EndFrame)
//   lane.Notices().TakeAll(notices);
//   textures.HandleNotices(notices.View());
//   textures.Update();
//   materials.Update();
//   const bool loading = brushes.Update();           // 참이면 아직 읽는 키가 있다
//   // 장면 연결이 없으면 textures.Update() 뒤에 textures.PublishNext(...)를 부르고,
//   // brushes.Update() 뒤에 textures.ReleaseRetired(...)를 부른다. 있으면 연결이 부른다.
//   // 종료: windows.SetAssetResolver(nullptr); brushes.Shutdown(); materials.Shutdown();
//   //       textures.Shutdown();
//
// 수명: types·manifest·textures·materials·renderer는 이 객체보다 오래 산다. 호스트는 이 객체를
// 부수기 전에 모든 Application에서 뗀다(UiAssetResolver 계약). 스레드: 게임 lane.
class ROCKS_UIWORLD_API UiAssetBrushes final : public UiAssetResolver {
public:
    // types는 매니페스트 타입의 파생 판정에 쓴다(AssetManager가 쓰는 TypeRegistry).
    UiAssetBrushes(Allocator& allocator, TypeRegistry& types, const CookedManifest& manifest,
                   TextureRenderCache& textures, MaterialRenderCache& materials,
                   LaneUiRenderer& renderer) noexcept;
    // Shutdown을 부른다.
    ~UiAssetBrushes() noexcept override;

    UiAssetState Find(UiAssetKey key) const noexcept override;
    Result<SharedPtr<MaterialBrush>> CreateDynamicMaterial(UiAssetKey key) noexcept override;
    uint64 Revision() const noexcept override {
        return revision_;
    }

    // 런타임 머티리얼을 쓰면 그 캐시의 Update부터 부르므로, 장면 연결이 packet을 만드는 동안
    // (RenderSceneConnection::IsBuildOpen)에는 부르지 않는다.
    //
    // Loading 기록을 진행하고 새 판이 된 기록을 다시 맞춘다(캐시 Update 뒤 — 사용 예 순서). 상태나
    // id가 바뀌었으면 Revision을 한 번 올린다. 아직 읽는 기록이 남았으면 참이다(호스트가 대기를
    // 줄인다). Shutdown 뒤 거짓이다.
    bool Update() noexcept;

    // 런타임 머티리얼의 키를 풀 캐시를 잇는다. 장면 연결을 만든 뒤 잇고 없애기 전에 null로 뗀다
    // (먼저 Shutdown을 불러도 된다). 떼면 그 머티리얼들은 Failed(Unsupported)가 되고, 다시 이으면
    // 새로 푼다.
    //
    // 사용 예: brushes.AttachRuntimeMaterials(&connection.RuntimeMaterials());
    void AttachRuntimeMaterials(RuntimeMaterialRenderCache* materials) noexcept;

    // 생존 표지를 먼저 놓고(남은 lease는 무동작) 모든 기록을 놓는다: UI id → 머티리얼이 잡은 텍스처
    // → 캐시 Release. 엔진 종료 hook에서 캐시 Shutdown보다 먼저 부른다. 두 번째 호출은 무동작이다.
    void Shutdown() noexcept;

    // 기록 수다(lease와 머티리얼 의존 텍스처 — 시험·진단).
    uint32 RecordCount() const noexcept {
        return static_cast<uint32>(records_.Count());
    }

protected:
    Result<void> OnAcquire(UiAssetKey key) noexcept override;
    void OnRelease(UiAssetKey key) noexcept override;

private:
    struct AssetIdHash {
        uint64 operator()(const AssetId& id) const noexcept {
            return Hash<Guid>{}(id.value);
        }
    };

    struct Record {
        explicit Record(Allocator& allocator) noexcept
            : heldTextures(allocator), textureIds(allocator) {
        }

        // 텍스처 캐시에 묻는 이름이다(에셋이나 실행 중 render target — 텍스처만).
        RenderTargetRef source;
        UiAssetKind kind = UiAssetKind::Unknown;
        UiAssetStatus status = UiAssetStatus::Loading;
        ErrorCode error = ErrorCode::None;
        // Image lease 수다.
        uint32 leases = 0;
        // 이 텍스처를 칸으로 쓰는 머티리얼 기록 수다(텍스처만).
        uint32 dependents = 0;
        // 캐시 사용자를 잡았는지다(Release할 몫).
        bool cacheHeld = false;
        UiTextureId texture = NoUiTexture;
        Vec2 size{};
        // 텍스처의 거리장 메타다(거리장이 아니면 spread 0).
        UiAssetDistanceField distanceField{};
        // 마지막으로 판정한 캐시의 판이다(텍스처는 handle과 상태와 맨 위 mip, 머티리얼은
        // MaterialRenderInfo::version). 캐시 값이 이것과 다르면 다시 판정한다. 읽지 못했던 mip을
        // 다시 올려 성공하면 handle은 그대로다. 상태가 바뀌거나, 선택 mip이면 맨 위 mip만 바뀐다.
        render::RenderHandle seenHandle{};
        TextureRenderState seenState = TextureRenderState::Loading;
        uint32 seenBaseMip = 0;
        // UI 렌더러에 알린 텍스처 내용의 번호다(TextureRenderInfo::contentRevision).
        uint64 contentRevision = 0;
        uint64 seenVersion = 0;
        // 런타임 머티리얼이면 그 번호다.
        RuntimeMaterialId runtimeMaterial;
        // 마지막으로 판정한 값의 번호와, 그때 정한 텍스처를 쓸 수 없었는지다(런타임 머티리얼만).
        uint64 seenValues = 0;
        bool valuesRejected = false;
        // 이번 Update에서 상태가 바뀐 텍스처다(이것을 쓰는 머티리얼을 다시 판정한다).
        bool changed = false;
        UiMaterialId material = NoUiMaterial;
        // 사용을 잡은 칸 텍스처다(null 없음, 겹치지 않음). 새 판이 더 쓰지 않는 텍스처도 마지막
        // lease까지 남긴다 — 앞 판으로 만든 동적 인스턴스가 쓴다. 런타임 머티리얼은 동적 인스턴스를
        // 만들지 않으므로 바로 놓는다.
        Array<AssetId> heldTextures;
        // 지금 보이는 판의 칸마다 UI id다(CreateDynamicMaterial이 쓴다).
        Array<UiTextureId> textureIds;
    };

    Record* FindRecord(AssetId asset) const noexcept;
    // 새 기록을 만들어 캐시 사용을 잡는다(실패는 Failed 기록 — Warning).
    // source는 텍스처 캐시에 묻는 이름이다(머티리얼이면 asset 그대로).
    Result<Record*> CreateRecord(AssetId asset, UiAssetKind kind,
                                 const RenderTargetRef& source) noexcept;
    // 매니페스트에 없는 키가 실행 중에 만든 것이면 그 텍스처의 이름이다. 아니면 asset 그대로다.
    RenderTargetRef TextureSourceOf(AssetId asset) const noexcept;
    // 기록의 캐시 사용을 잡고 놓는다.
    Result<void> AcquireCache(AssetId asset, const Record& record) noexcept;
    Result<void> ReleaseCache(AssetId asset, const Record& record) noexcept;
    // 머티리얼 기록의 캐시 값이다. 항목이 없으면 거짓이다.
    bool FindMaterial(AssetId asset, const Record& record, MaterialRenderInfo& out) const noexcept;
    // 마지막으로 판정한 뒤 머티리얼의 판이나 값이 바뀌었는지다.
    bool HasNewMaterialValues(AssetId asset, const Record& record) const noexcept;
    // 런타임 머티리얼이 정한 텍스처를 쓸 수 없는지다.
    bool AreValuesRejected(const Record& record) const noexcept;
    // 칸마다 텍스처 기록의 이름을 적는다(에셋이나 실행 중 render target, 없으면 null). 런타임
    // 머티리얼이면 셰이더가 읽지 않는 칸도 null이다. 오류: 캐시가 요청하지 못한 칸의 오류, 렌더
    // lane에 직접 만든 텍스처면 Unsupported, 할당 실패.
    Result<void> ListTextures(const MaterialRenderInfo& info, bool isRuntime,
                              Array<AssetId>& textures) const noexcept;
    // 칸이 더 쓰지 않는 텍스처의 사용을 놓는다.
    void DropUnusedTextures(Record& record, Span<const AssetId> textures) noexcept;
    // 머티리얼 칸 텍스처의 의존 사용을 하나 더한다(없으면 텍스처 기록을 만든다).
    Result<void> AcquireDependency(AssetId texture) noexcept;
    // 의존 사용을 하나 뺀다(lease·의존이 모두 0이면 기록을 놓는다).
    void ReleaseDependency(AssetId texture) noexcept;
    // 기록의 UI id·의존·캐시 사용을 놓고 지운다.
    void ReleaseRecord(AssetId asset) noexcept;
    // 기록 자원만 놓는다(지우지 않는다 — Shutdown·ReleaseRecord 공용).
    void ReleaseResources(AssetId asset, Record& record) noexcept;
    // 캐시의 보이는 판이 마지막으로 판정한 판과 다른지다(Loading이면 언제나 참).
    bool NeedsTextureUpdate(const Record& record) const noexcept;
    bool NeedsMaterialUpdate(AssetId asset, const Record& record) const noexcept;
    // Ready 텍스처의 내용만 바뀌었으면 UI 렌더러에 알린다(render target에 다시 그렸을 때).
    void FollowTextureContent(Record& record) noexcept;
    // 기록을 캐시의 보이는 판에 맞춘다. 바뀌었으면 참이다. 아직 준비되지 않았으면 지금 보이는 것을
    // 그대로 두고 거짓이다.
    bool UpdateTexture(AssetId asset, Record& record) noexcept;
    bool UpdateMaterial(AssetId asset, Record& record) noexcept;
    // 칸 텍스처의 사용을 잡는다(이미 잡은 것은 건너뛴다). 실패하면 record를 Failed로 두고 거짓이다.
    bool HoldTextures(AssetId asset, Record& record, Span<const AssetId> textures) noexcept;
    // Failed로 바꾸고 UI id를 놓은 뒤 Warning을 남긴다(texture는 원인 텍스처 — 없으면 null).
    void Fail(AssetId asset, Record& record, ErrorCode error, const char* reason,
              AssetId texture = AssetId{}) noexcept;

    Allocator& allocator_;
    TypeRegistry& types_;
    const CookedManifest& manifest_;
    TextureRenderCache& textures_;
    MaterialRenderCache& materials_;
    LaneUiRenderer& renderer_;
    // 런타임 머티리얼의 캐시다(잇지 않았으면 null).
    RuntimeMaterialRenderCache* runtimeMaterials_ = nullptr;
    // 캐시 사용을 잡은 런타임 머티리얼 기록의 수다.
    uint32 runtimeRecords_ = 0;
    HashMap<AssetId, UniquePtr<Record>, AssetIdHash> records_;
    // 이번 Update에서 다시 판정할 머티리얼이다(표를 순회하는 동안에는 칸 텍스처를 잡을 수 없다).
    Array<AssetId> pendingMaterials_;
    uint64 revision_ = 1;
};

} // namespace rocks::ui
