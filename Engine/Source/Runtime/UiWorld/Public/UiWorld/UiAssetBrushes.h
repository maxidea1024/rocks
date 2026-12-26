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
#include <WorldIntegration/Materials/MaterialRenderCache.h>
#include <World/Textures/RenderTargetRef.h>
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

// 쿠킹 텍스처·머티리얼 에셋을 UI 렌더러 id로 푸는 해석기다(Docs/Design/UiToolkit 41.16절 7항 —
// UE Slate RHI 자원 관리자의 GetMaterialResource·MakeDynamicUTextureResource 자리).
//
// - 종류는 매니페스트 항목 타입으로 정한다(파생 포함 — IsA). Texture2D와 RenderTargetTexture2D는
//   텍스처, MaterialBase(Material·MaterialInstance)는 머티리얼이다. 매니페스트에 없는 키는
//   UiAssetKeyOf로 만든 실행 중 render target이면 텍스처, 아니면 Failed(NotFound)다. 그 밖 타입은
//   Failed(InvalidArgument)다.
// - 텍스처: TextureRenderCache가 올린 장치 텍스처를 LaneUiRenderer::RegisterExternalTexture로
//   잇는다(픽셀 복사 없음 — 형식·mip 그대로). 2D가 아니거나 정수 형식이면 InvalidArgument, CPU
//   자리표시는 Unsupported로 Failed다.
// - Ready인 텍스처도 따라간다(Docs/Design/RenderTargetTexture 6.1절). render target의
//   크기를 바꾸거나 에셋을 다시 저장하면 같은 UI id에 새 장치 텍스처를 끼운다. id를 담은 요소와
//   머티리얼은 그대로 두면 된다. 크기가 바뀌었으면 Revision을 올리고, 내용만 바뀌었으면 그 텍스처를
//   그리는 창만 다시 그린다. 그릴 수 없는 모양이 되면 Failed로 바꾼다(그 텍스처를 칸으로 쓰는
//   머티리얼도 같다).
// - 머티리얼: MaterialRenderCache 기술(인스턴스 사슬·parameter 단위 텍스처 표)을 쓰고, 표 칸의
//   텍스처는 같은 텍스처 기록(Image 키와 나눔)으로 잇는다. 모든 칸이 Ready일 때만 Ready이고,
//   하나라도 Failed면 Failed다(원인은 그 텍스처 오류). 캐시가 요청하지 못한 칸도 Failed다. 칸
//   텍스처도 2D만 받는다(UI 셰이더 — cube·배열·volume 칸은 InvalidArgument).
// - 머티리얼을 다시 저장하면 새 판으로 다시 만든다(UI id가 바뀐다 — Revision을 올린다). 이미 만든
//   동적 머티리얼은 옛 판으로 남는다.
// - 실패는 한 번 Warning을 남기고 해석기가 다시 읽지 않는다. 캐시가 새 텍스처나 새 판을 내면(다시
//   저장, render target의 모양 바꾸기) 다시 판정한다. 요청조차 못한 키는 마지막 lease가 풀릴
//   때까지 실패로 남는다.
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

    // Loading 기록을 진행하고 Ready 텍스처의 바뀐 handle과 내용을 따라간다(캐시 Update 뒤 — 사용 예
    // 순서). 상태나 크기가 바뀌었으면 Revision을 한 번 올린다. 아직 읽는 기록이 남았으면
    // 참이다(호스트가 대기를 줄인다). Shutdown 뒤 거짓이다.
    bool Update() noexcept;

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
            : textureAssets(allocator), textureIds(allocator) {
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
        // 머티리얼이 칸 텍스처 기록 사용을 잡았는지다.
        bool texturesHeld = false;
        UiTextureId texture = NoUiTexture;
        // UI 렌더러가 아는 handle과 내용 번호다. 캐시의 값과 다르면 바꿔 끼운다.
        render::RenderHandle handle{};
        uint64 contentRevision = 0;
        Vec2 size{};
        // 텍스처의 거리장 메타다(거리장이 아니면 spread 0).
        UiAssetDistanceField distanceField{};
        UiMaterialId material = NoUiMaterial;
        // 머티리얼을 만든 캐시의 판이다(MaterialRenderInfo::version — desc가 그 판을 빌린다).
        uint64 version = 0;
        // 머티리얼을 실패하게 한 칸 텍스처다(다른 까닭이면 null).
        AssetId failedTexture;
        // 머티리얼 칸마다 텍스처 에셋(null이면 없음)과 UI id다. desc.textures가 textureIds를
        // 빌린다.
        Array<AssetId> textureAssets;
        Array<UiTextureId> textureIds;
        UiMaterialDesc desc;
    };

    Record* FindRecord(AssetId asset) const noexcept;
    // 새 기록을 만들어 캐시 사용을 잡는다(실패는 Failed 기록 — Warning).
    Result<Record*> CreateRecord(AssetId asset, UiAssetKind kind,
                                 const RenderTargetRef& source) noexcept;
    // 머티리얼 칸 텍스처의 의존 사용을 하나 더한다(없으면 텍스처 기록을 만든다).
    Result<void> AcquireDependency(AssetId texture) noexcept;
    // 의존 사용을 하나 뺀다(lease·의존이 모두 0이면 기록을 놓는다).
    void ReleaseDependency(AssetId texture) noexcept;
    // 기록의 UI id·의존·캐시 사용을 놓고 지운다.
    void ReleaseRecord(AssetId asset) noexcept;
    // 기록 자원만 놓는다(지우지 않는다 — Shutdown·ReleaseRecord 공용).
    void ReleaseResources(AssetId asset, Record& record) noexcept;
    // 텍스처·머티리얼 Loading 기록을 진행한다. 바뀌었으면 참이다.
    bool UpdateTexture(AssetId asset, Record& record) noexcept;
    // 정해진 텍스처가 캐시의 새 handle, 크기, 내용을 따라간다. 실패한 것은 새 handle이 오면 다시
    // 판정한다. 상태나 크기가 바뀌었으면 참이다.
    bool FollowTexture(AssetId asset, Record& record) noexcept;
    // 머티리얼이 칸 텍스처의 실패와 회복, 다시 저장한 판을 따라간다. 상태가 바뀌었으면
    // 참이다. replaced에는 놓을 옛 칸 텍스처를 붙인다.
    bool FollowMaterial(AssetId asset, Record& record, Array<AssetId>& replaced) noexcept;
    // UI 머티리얼을 놓고 Loading으로 되돌린다.
    void RestartMaterial(Record& record) noexcept;
    // Update의 세 단계다. 상태나 크기가 바뀌었으면 참이다. holds는 칸 텍스처를 잡을 머티리얼이다.
    bool UpdateTextures() noexcept;
    bool UpdateMaterials(Array<AssetId>& holds, Array<AssetId>& replaced) noexcept;
    bool HoldTextures(Span<const AssetId> holds) noexcept;
    // info를 UI 셰이더가 읽을 수 있는지 본다. 없으면 Failed로 바꾸고 거짓이다.
    bool CheckDrawable(AssetId asset, Record& record, const TextureRenderInfo& info) noexcept;
    // record의 handle, 크기, 거리장, 내용 번호를 info로 채운다.
    static void CopyTextureInfo(const TextureRenderInfo& info, Record& record) noexcept;
    bool UpdateMaterial(AssetId asset, Record& record, bool& holdTextures) noexcept;
    // Failed로 바꾸고 Warning을 남긴다(texture는 원인 텍스처 — 없으면 null).
    void Fail(AssetId asset, Record& record, ErrorCode error, const char* reason,
              AssetId texture = AssetId{}) noexcept;

    Allocator& allocator_;
    TypeRegistry& types_;
    const CookedManifest& manifest_;
    TextureRenderCache& textures_;
    MaterialRenderCache& materials_;
    LaneUiRenderer& renderer_;
    HashMap<AssetId, UniquePtr<Record>, AssetIdHash> records_;
    uint64 revision_ = 1;
};

} // namespace rocks::ui
