#pragma once

#include <AssetRuntime/PerPlatformBool.h>
#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <Object/SoftObjectRef.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderVirtualTextureRequests.h>
#include <RenderData/RuntimeVirtualTextureValues.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>
#include <World/SceneComponent.h>
#include <World/SoftEntityId.h>
#include <WorldIntegration/Components/VirtualTexturePreloadHandle.h>

namespace rocks {

class RenderSceneSubsystem;
class ShapeLineList;
struct ComponentAssetReady;

namespace render {
struct RenderVirtualTextureVolumeDesc;
} // namespace render

// 런타임 가상 텍스처를 세계의 어디에 펼치는지 정한다(Docs/Design/VirtualTexture 5.2절, UE
// URuntimeVirtualTextureComponent). 로컬 [0, 1]³ 상자를 변환으로 늘린 것이 덮을 범위다. 로컬 X가 U,
// Y가 V, Z가 그릴 깊이다. 원점이 상자의 구석이다.
//
// 같은 에셋을 가리키는 볼륨이 여럿이면 가장 늦게 등록한 것을 쓴다. 게임, 에디터, Tryout World에서만
// 장면에 넣는다. 보이기 설정(visible)은 보지 않는다.
//
// 사용 예(원점에서 200 m × 200 m를 덮고 높이 100 m를 담는다):
//   auto volume = world.AddComponent<VirtualTextureVolumeComponent>(actor);
//   world.With<VirtualTextureVolumeComponent>(volume.Value(), [&](auto& component) noexcept {
//       // 기본은 Stationary라 게임이 시작한 뒤에는 움직이지 못한다.
//       component.SetMobility(ComponentMobility::Movable);
//       (void)component.SetRelativeScale(Vec3d(20000.0, 20000.0, 10000.0));
//       return component.SetVirtualTexture(terrainColor);
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Virtual Texture Volume", Category = "Rendering")
class ROCKS_WORLDINTEGRATION_API VirtualTextureVolumeComponent : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    // scalabilityGroup의 상한이다.
    static constexpr uint32 MaxScalabilityGroup = 2;

    explicit VirtualTextureVolumeComponent(Allocator& allocator) noexcept;

    const SoftObjectRef<RuntimeVirtualTexture>& VirtualTexture() const noexcept {
        return virtualTexture_;
    }

    // 담을 가상 텍스처를 바꾼다. 새로 등록한 것으로 친다. null이면 장면에서 뺀다. 오류: 잘못된
    // 참조, 복사 할당 실패.
    Result<void> SetVirtualTexture(const SoftObjectRef<RuntimeVirtualTexture>& texture) noexcept;

    bool HidesPrimitives() const noexcept {
        return hidePrimitives_;
    }

    // 켜면 이 가상 텍스처에 그리는 물체 가운데 그것을 읽는 면이 대신하는 것을 주 화면에서 뺀다.
    void SetHidePrimitives(bool hide) noexcept {
        ChangeField(&VirtualTextureVolumeComponent::AssignHidePrimitives, hide);
    }

    // 게임과 Tryout에서도 만드는지다(쿠킹한 레벨은 대상 플랫폼의 값이다).
    bool IsEnabledInGame() const noexcept {
        return enableInGame_.defaultValue;
    }

    const PerPlatformBool& EnableInGame() const noexcept {
        return enableInGame_;
    }

    // 오류: 복사 할당 실패.
    Result<void> SetEnableInGame(const PerPlatformBool& enable) noexcept {
        return AssignEnableInGame(enable);
    }

    // 세계 상자 world에 닿는 곳을 다시 그린다. 렌더러가 스스로 알지 못하는 변화(동적 머티리얼의
    // 파라미터 등) 뒤에 부른다. 다시 그릴 때까지 옛 그림이 보인다. 동적 머티리얼에 준 텍스처가 아직
    // 올라오지 않았으면 우선 앞 텍스처로 그리고, 올라왔을 때 렌더러가 스스로 다시 그린다(또 부르지
    // 않아도 된다). 비었거나 유한하지 않은 상자, 아직 장면에 없는 볼륨이면 무동작이다(장면에 들어갈
    // 때 처음부터 그린다).
    void Invalidate(const Box<double>& world,
                    render::VirtualTextureInvalidatePriority priority =
                        render::VirtualTextureInvalidatePriority::Normal) noexcept;

    // 모두 다시 그린다(UE는 크기가 0인 bounds로 부른다).
    void InvalidateAll(render::VirtualTextureInvalidatePriority priority =
                           render::VirtualTextureInvalidatePriority::Normal) noexcept;

    // 세계 상자 world를 덮는 level의 페이지를 미리 만든다. level 0이 가장 자세하다. 순간 이동이나
    // 컷신 앞에서 부르고, 돌려준 것으로 끝났는지 본다. 볼륨 밖의 상자는 바로 끝난다. 오류: 볼륨이
    // 아직 장면에 없으면(에셋을 읽는 중 등) NotReady, 비었거나 유한하지 않은 상자면
    // InvalidArgument, 할당 실패.
    Result<SharedPtr<render::VirtualTexturePreload>> RequestPreload(const Box<double>& world,
                                                                    uint32 level) noexcept;

    // 스크립트가 부르는 것들이다(Docs/Design/VirtualTexture 9.1.3절). 위의 함수는 스크립트가 받지
    // 못하는 형을 쓴다. low와 high는 세계 상자의 두 구석이다. isUrgent면 보통인
    // 것보다 먼저 다시 그린다. 오류: 유한하지 않거나 low가 high보다 큰 축이 있으면
    // InvalidArgument. 아직 장면에 없는 볼륨이면 무동작이다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "InvalidateBounds")
    Result<void> ScriptInvalidateBounds(Vec3d low, Vec3d high, bool isUrgent) noexcept;
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "InvalidateAll")
    void ScriptInvalidateAll(bool isUrgent) noexcept;

    // RequestPreload와 같다. 돌려준 번호로 끝났는지 묻는다. 오류는 RequestPreload의 것이고, level이
    // 음수여도 InvalidArgument다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "PreloadBounds")
    Result<VirtualTexturePreloadHandle> ScriptPreloadBounds(Vec3d low, Vec3d high,
                                                            int32 level) noexcept;
    // 더 기다릴 것이 없는지다. 만들지 못했거나 그만둔 것, 모르는 번호, 볼륨이 장면에서 빠진 것도
    // 끝난 것이다.
    ROCKS_FUNCTION(Pure, ScriptCallable)
    bool IsPreloadFinished(VirtualTexturePreloadHandle preload) const noexcept;
    // 아직 만들지 않은 페이지는 만들지 않는다. 끝났거나 모르는 번호면 무동작이다.
    ROCKS_FUNCTION(ScriptCallable) void CancelPreload(VirtualTexturePreloadHandle preload) noexcept;

    bool IsScalabilityEnabled() const noexcept {
        return enableScalability_;
    }

    void SetScalabilityEnabled(bool enabled) noexcept {
        ChangeField(&VirtualTextureVolumeComponent::AssignEnableScalability, enabled);
    }

    uint32 ScalabilityGroup() const noexcept {
        return scalabilityGroup_;
    }

    // 타일 수를 줄이는 CVar의 번호다. 오류: MaxScalabilityGroup보다 크면 InvalidArgument.
    Result<void> SetScalabilityGroup(uint32 group) noexcept;

    bool IsEnabledForPolyteOnly() const noexcept {
        return enableForPolyteOnly_;
    }

    void SetEnableForPolyteOnly(bool polyteOnly) noexcept {
        ChangeField(&VirtualTextureVolumeComponent::AssignEnableForPolyteOnly, polyteOnly);
    }

    // 로드한 에셋의 값을 넣는다. ComponentAssetLoader의 통지가 부르고, 도구와 시험은 직접 불러도
    // 된다. 지금 가리키는 에셋의 것이 아니면 무동작이다. 오류: 만들 수 없는 값이면
    // InvalidArgument(전의 값을 그대로 쓴다).
    Result<void> ApplyLoadedTexture(AssetId asset,
                                    const RuntimeVirtualTextureValues& values) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 편집기의 Set Bounds가 읽는 값 셋이다(Docs/Design/VirtualTexture 9.1.1절). 실행 중에는 쓰지
    // 않는다. 범위를 맞출 Actor(볼륨의 레벨 기준), texel을 지형의 정점에 맞추는지, 모든 방향으로
    // 넓힐 길이(cm)다.
    const SoftEntityId& BoundsAlignActor() const noexcept {
        return boundsAlignActor_;
    }

    bool SnapsBoundsToTerrain() const noexcept {
        return snapBoundsToTerrain_;
    }

    float ExpandBounds() const noexcept {
        return expandBounds_;
    }

    // 볼륨을 만드는 편집 도구가 쓴다. 실행 취소에 남기지 않는다. actor는
    // World::MakeEntityRef(allocator, actor, 볼륨의 레벨)로 만든다. 오류: 경로 할당 실패
    // OutOfMemory.
    Result<void> SetBoundsAlignActor(const EntityRef& actor) noexcept {
        return boundsAlignActor_.Assign(actor);
    }

    void SetSnapsBoundsToTerrain(bool snaps) noexcept {
        snapBoundsToTerrain_ = snaps;
    }

    // 오류: 음수이거나 유한하지 않은 distance InvalidArgument.
    Result<void> SetExpandBounds(float distance) noexcept;

    // 고르면 덮는 범위를 상자 선으로 보인다. 화면에 그리는 것도 아이콘도 없으므로 늘 참이다.
    bool HasEditorSelectionLines() const noexcept override {
        return true;
    }

    void AppendEditorSelectionLines(ShapeLineList& lines) const noexcept override;
#endif

    // 같은 에셋의 볼륨끼리 겨루는 순서다. 쓸 수 있는 것 가운데 가장 큰 것을 쓴다. 에셋이 없거나 이
    // World에서 만들지 않는 볼륨이면 0이다. 렌더 연결이 없어도 정해진다.
    uint64 SceneOrder() const noexcept {
        return order_;
    }

    // SceneOrder와 LoadedValues의 에셋이다. 에셋을 바꾸면 다음에 렌더 상태를 다시 만들 때까지 앞의
    // 것이다.
    AssetId SceneTexture() const noexcept {
        return loadedAsset_;
    }

    // 읽은 가상 텍스처의 값이다. 아직 읽지 않았거나 읽지 못했으면 비어 있다. 에디터에서는 저장하지
    // 않은 편집도 따라간다.
    const Optional<RuntimeVirtualTextureValues>& LoadedValues() const noexcept {
        return values_;
    }

    // 렌더 장면의 볼륨이다. 넣지 않았으면 null이다.
    render::RenderVirtualTextureVolumeId VolumeId() const noexcept {
        return volume_;
    }

protected:
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;
    void OnTransformUpdated() noexcept override;
    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;
    bool TryLocalBounds(ComponentBounds& local) const noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    // 스크립트가 부른 미리 부르기다.
    struct HeldPreload {
        uint64 id = 0;
        SharedPtr<render::VirtualTexturePreload> preload;
    };

    static void OnTextureReady(const ComponentAssetReady& ready) noexcept;

    RenderSceneSubsystem* RenderScene() const noexcept;
    // 이 World에서 장면에 넣을 볼륨인지다.
    bool IsWanted() const noexcept;
    render::RenderVirtualTextureVolumeDesc VolumeDesc() const noexcept;
    void RequestTexture() noexcept;
    // 로드한 것과 등록 순서를 잊는다.
    void ForgetTexture() noexcept;
    Result<void> AddToScene() noexcept;
    // 값이 바뀌었다. 새 값을 보낸다. 변환이 유한하지 않아 넣지 못했던 볼륨이면 이제 넣는다.
    void SendVolume() noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "virtualTexture", ScriptWritable, Edit, Category = "Virtual Texture",
                   Help = "The runtime virtual texture that covers this volume.")
    SoftObjectRef<RuntimeVirtualTexture> virtualTexture_;
    ROCKS_SETTER(AssignVirtualTexture, virtualTexture_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "SendVolume", Name = "hidePrimitives", Edit,
                   Category = "Virtual Texture",
                   Help =
                       "Leave out of the main passes the primitives that are only needed in this "
                       "virtual texture.")
    bool hidePrimitives_ = false;
    ROCKS_SETTER(AssignHidePrimitives, hidePrimitives_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "enableInGame",
                   Edit, Category = "Virtual Texture",
                   Help = "Create the virtual texture in the game. The editor viewport always "
                          "creates it.")
    PerPlatformBool enableInGame_;
    ROCKS_SETTER(AssignEnableInGame, enableInGame_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "SendVolume", Name = "enableScalability", Edit,
                   Category = "Virtual Texture", InlineToggle)
    bool enableScalability_ = false;
    ROCKS_SETTER(AssignEnableScalability, enableScalability_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "SendVolume", Name = "scalabilityGroup", Edit,
                   Category = "Virtual Texture", Max = 2, EnableIf = "enableScalability",
                   Help =
                       "Which render.virtual_texture.tile_count_bias console variable lowers the "
                       "tile count of this volume.")
    uint32 scalabilityGroup_ = 0;
    ROCKS_SETTER(AssignScalabilityGroup, scalabilityGroup_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "SendVolume", Name = "enableForPolyteOnly", Edit,
                   Category = "Virtual Texture", Advanced,
                   Help = "Create the virtual texture only while Polyte is in use.")
    bool enableForPolyteOnly_ = false;
    ROCKS_SETTER(AssignEnableForPolyteOnly, enableForPolyteOnly_)
#if ROCKS_WITH_EDITOR_DATA
    // UE BoundsAlignActor, bSnapBoundsToLandscape, ExpandBounds다. Set Bounds를 누를 때만 읽으므로
    // 바꾸어도 할 일이 없다.
    ROCKS_PROPERTY(EditorOnly, Edit, Name = "boundsAlignActor", Category = "Transform From Bounds",
                   Help = "Set Bounds takes the rotation of this actor and covers all of its "
                          "primitives.")
    SoftEntityId boundsAlignActor_;
    ROCKS_SETTER(AssignBoundsAlignActor, boundsAlignActor_)
    ROCKS_PROPERTY(EditorOnly, Edit, Advanced, Name = "snapBoundsToTerrain",
                   Category = "Transform From Bounds",
                   Help = "Set Bounds places the texels on the vertices of the terrain when the "
                          "bounds align actor is a terrain. Use it for virtual textures that "
                          "store height.")
    bool snapBoundsToTerrain_ = false;
    ROCKS_SETTER(AssignSnapBoundsToTerrain, snapBoundsToTerrain_)
    ROCKS_PROPERTY(EditorOnly, Edit, Advanced, Name = "expandBounds",
                   Category = "Transform From Bounds", Min = 0, Units = "Centimeters",
                   Help = "Distance that Set Bounds adds on every side.")
    float expandBounds_ = 0.0f;
    ROCKS_SETTER(AssignExpandBounds, expandBounds_)
#endif

    // 요청한(또는 요청할) 에셋이다. 등록 순서와 values_가 이 에셋의 것이다.
    ROCKS_NATIVE() AssetId loadedAsset_;
    ROCKS_NATIVE() bool requested_ = false;
    ROCKS_NATIVE() Optional<RuntimeVirtualTextureValues> values_;
    // World 안의 등록 순서다. 장면에 넣을 볼륨이 아니면 0이다.
    ROCKS_NATIVE() uint64 order_ = 0;
    ROCKS_NATIVE() render::RenderVirtualTextureVolumeId volume_;
    // 끝난 것은 다음에 부를 때 놓는다.
    ROCKS_NATIVE() Array<HeldPreload> preloads_;
    ROCKS_NATIVE() uint64 lastPreload_ = 0;
};

} // namespace rocks
