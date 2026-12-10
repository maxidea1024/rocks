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
#include <WorldIntegration/Textures/TextureRenderCache.h>

namespace rocks::ui {

// 쿠킹 텍스처·머티리얼 에셋을 UI 렌더러 id로 푸는 해석기다(Docs/Design/UiToolkit 41.16절 7항 —
// UE Slate RHI 자원 관리자의 GetMaterialResource·MakeDynamicUTextureResource 자리).
//
// - 종류는 매니페스트 항목 타입으로 정한다(파생 포함 — IsA). Texture2D는 텍스처,
//   MaterialBase(Material·MaterialInstance)는 머티리얼이다. 매니페스트에 없으면 Failed(NotFound),
//   그 밖 타입은 Failed(InvalidArgument)다.
// - 텍스처: TextureRenderCache가 올린 장치 텍스처를 LaneUiRenderer::RegisterExternalTexture로
//   잇는다(픽셀 복사 없음 — 형식·mip 그대로). 2D가 아니면 InvalidArgument, CPU 자리표시는
//   Unsupported로 Failed다.
// - 머티리얼: MaterialRenderCache 기술(인스턴스 사슬·parameter 단위 텍스처 표)을 쓰고, 표 칸의
//   텍스처는 같은 텍스처 기록(Image 키와 나눔)으로 잇는다. 모든 칸이 Ready일 때만 Ready이고,
//   하나라도 Failed면 Failed다(원인은 그 텍스처 오류). 캐시가 요청하지 못한 칸도 Failed다. 칸
//   텍스처도 2D만 받는다(UI 셰이더 — cube·배열·volume 칸은 InvalidArgument).
// - 실패는 키마다 Warning 한 번이고, 마지막 lease가 풀릴 때까지 다시 읽지 않는다.
//
// 사용 예(게임 lane — 호스트 프레임마다 이 순서):
//   assets.Pump();                                   // 에셋 Pump(엔진 EndFrame)
//   lane.Notices().TakeAll(notices);
//   textures.HandleNotices(notices.View());
//   textures.Update();
//   materials.Update();
//   const bool loading = brushes.Update();           // 참이면 아직 읽는 키가 있다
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

    // Loading 기록을 진행한다(캐시 Update 뒤 — 사용 예 순서). 상태가 바뀌었으면 Revision을 한 번
    // 올린다. 아직 읽는 기록이 남았으면 참이다(호스트가 대기를 줄인다). Shutdown 뒤 거짓이다.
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
        Vec2 size{};
        // 텍스처의 거리장 메타다(거리장이 아니면 spread 0).
        UiAssetDistanceField distanceField{};
        UiMaterialId material = NoUiMaterial;
        // 머티리얼 칸마다 텍스처 에셋(null이면 없음)과 UI id다. desc.textures가 textureIds를
        // 빌린다.
        Array<AssetId> textureAssets;
        Array<UiTextureId> textureIds;
        UiMaterialDesc desc;
    };

    Record* FindRecord(AssetId asset) const noexcept;
    // 새 기록을 만들어 캐시 사용을 잡는다(실패는 Failed 기록 — Warning).
    Result<Record*> CreateRecord(AssetId asset, UiAssetKind kind) noexcept;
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
