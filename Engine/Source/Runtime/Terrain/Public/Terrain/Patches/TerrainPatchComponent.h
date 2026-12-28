#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Patches/TerrainPatchPriorityInitialization.h>
#include <World/SceneComponent.h>
#include <World/SoftEntityId.h>

namespace rocks {

class EditCompanions;
class TerrainCircleHeightPatch;
class TerrainTexturePatch;
struct EditChange;

// 붙은 Actor의 자리에서 지형을 바꾸는 컴포넌트의 기반이다(Docs/Design/Terrain 15.4절 — UE
// ULandscapePatchComponent). 지형의 패치 layer(TerrainPatchLayer)에 붙고, 병합할 때 그 layer의 다른
// 패치와 함께 순서대로 섞인다. 컴포넌트를 옮기거나 값을 바꾸면 에디터가 닿는 곳만 다시 병합하고,
// 지우면 원래 땅으로 돌아온다. 게임은 병합한 결과만 쓰므로 EditorOnly다.
//
// 에디터에서 컴포넌트를 더하면 지형과 layer가 저절로 정해진다. 코드에서 만들면 직접 붙인다.
//
// 사용 예:
//   world.With<TerrainCircleHeightPatch>(patch, [&](TerrainCircleHeightPatch& circle) noexcept {
//       (void)circle.SetTerrain(terrainRef);      // World::MakeEntityRef로 만든 참조
//       (void)circle.SetEditLayer(patchLayerGuid);
//       (void)circle.SetPriority(TerrainPatchComponent::DefaultPriority + 1.0);
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract, EditorOnly, DisplayName = "Terrain Patch")
class ROCKS_TERRAIN_API TerrainPatchComponent : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    // 새 패치의 우선순위다(UE PATCH_PRIORITY_BASE).
    static constexpr double DefaultPriority = 1000.0;

    explicit TerrainPatchComponent(Allocator& allocator) noexcept;

    bool IsPatchEnabled() const noexcept {
        return patchEnabled_;
    }

    // 같은 layer 안의 순서다. 높을수록 뒤에 섞여 위에 놓인다.
    double Priority() const noexcept {
        return priority_;
    }

    TerrainPatchPriorityInitialization PriorityInitialization() const noexcept {
        return priorityInitialization_;
    }

    // 붙은 지형의 주인 Actor다(비었으면 붙지 않았다).
    const SoftEntityId& TerrainRef() const noexcept {
        return terrain_;
    }

    // 붙은 패치 layer의 GUID다(0이면 붙지 않았다).
    const Guid& EditLayer() const noexcept {
        return editLayer_;
    }

    // 놓을 때의 붙이기를 했는지다(15.7절). 복사본도 참이다.
    bool IsPlaced() const noexcept {
        return isPlaced_;
    }

    // 값 바꾸기다. 같은 값이면 아무 일도 하지 않는다. 오류: 필드 통지의 오류, SetPriority는
    // 유한하지 않은 값이면 InvalidArgument, SetTerrain은 할당 실패(값 그대로).
    Result<void> SetPatchEnabled(bool enabled) noexcept;
    Result<void> SetPriority(double priority) noexcept;
    Result<void> SetPriorityInitialization(TerrainPatchPriorityInitialization value) noexcept;
    Result<void> SetTerrain(const EntityRef& terrain) noexcept;
    Result<void> SetEditLayer(const Guid& layer) noexcept;
    Result<void> MarkPlaced() noexcept;

    // 레벨 안에서 이 패치를 가리키는 키다: 소유 Actor의 저장된 Entity ID와 컴포넌트 이름에서
    // 만든다. 저장하고 다시 열거나 레벨을 레벨 인스턴스로 넣어도 같다. 우선순위가 같은 패치의
    // 순서와 적용 기록에 쓴다. World 밖이면 InvalidArgument, 이름을 읽지 못하면 그 오류다.
    Result<Guid> PatchKey() const noexcept;

    // 원 패치면 자기 자신이다. 병합이 종류를 가른다.
    virtual const TerrainCircleHeightPatch* AsCircle() const noexcept {
        return nullptr;
    }

    // 텍스처 패치면 자기 자신이다.
    virtual const TerrainTexturePatch* AsTexture() const noexcept {
        return nullptr;
    }

#if ROCKS_WITH_EDITOR_DATA
    // 지형도 함께 복제했으면 editLayer를 사본의 layer로 바꾼다(Docs/Design/Terrain 19.5절). 아니면
    // 원래 지형에 그대로 붙는다.
    Result<void> OnDuplicated(ActorDuplicateContext& context) noexcept override;
#endif

protected:
    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;
    void OnTransformUpdated() noexcept override;

    // 필드 setter의 Apply다. 편집, undo, 설정 함수의 쓰기가 모두 지난다. 다시 볼 것이 있다고
    // 알리기만 한다.
    void OnPatchValueAssigned() noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 편집 hook 짝이다(<Object/EditChange.h>). 사람이 terrain을 바꾸면 editLayer가 같은 편집에서
    // 따라간다(15.11절): 비우면 비우고, 지금 layer가 새 지형의 것이 아니면 그 지형의 첫 패치
    // layer로 바꾼다. 패치 layer가 없으면 비우고 에디터가 만들어 붙인다. 두 hook을 재정의하는
    // 파생 형은 이것도 부른다.
    Result<void> CollectEditCompanions(EditCompanions& out) const noexcept;
    void AfterEdit(const EditChange& change) noexcept;
#endif

private:
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "patchEnabled", Edit,
                   Category = "Settings", DisplayName = "Enabled",
                   Help = "When false, the patch does not affect the terrain. Useful for "
                          "temporarily disabling the patch.")
    bool patchEnabled_ = true;
    ROCKS_SETTER(AssignPatchEnabled, patchEnabled_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "priority", Edit,
                   Category = "Settings",
                   Help = "Determines the order relative to the other patches of the edit layer. "
                          "Patches with a higher priority are applied later.")
    double priority_ = DefaultPriority;
    ROCKS_SETTER(AssignPriority, priority_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned",
                   Name = "priorityInitialization", Edit, Advanced, Category = "Settings",
                   Help = "How to initialize the priority when the patch is placed or copied.")
    TerrainPatchPriorityInitialization priorityInitialization_ =
        TerrainPatchPriorityInitialization::AcquireHighest;
    ROCKS_SETTER(AssignPriorityInitialization, priorityInitialization_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "terrain", Edit,
                   AllowedTypes = "rocks::Terrain", Category = "Settings",
                   Help = "The terrain the patch changes.")
    SoftEntityId terrain_;
    ROCKS_SETTER(AssignTerrain, terrain_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "editLayer", Edit,
                   Category = "Settings", DisplayName = "Edit Layer",
                   Help = "The patch edit layer of the terrain the patch belongs to.")
    Guid editLayer_;
    ROCKS_SETTER(AssignEditLayer, editLayer_)

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPatchValueAssigned", Name = "isPlaced")
    bool isPlaced_ = false;
    ROCKS_SETTER(AssignIsPlaced, isPlaced_)
};

} // namespace rocks
