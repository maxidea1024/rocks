// 지형 패치의 필드 쓰기(Docs/Design/Terrain 15.7절, 15.8절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainPatchChange.h"

#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Object/EditObjects.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Terrain/Patches/TerrainCircleHeightPatch.generated.h>
#include <Terrain/Patches/TerrainPatchComponent.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <World/EntityRef.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks {

namespace {

// 한 번에 쓰는 필드의 최대 수다(TerrainPatchChange의 값마다 하나).
constexpr usize PatchChangeMaxFields = 7;

// 달라진 필드의 편집 항목이다.
class PatchChangeItems {
public:
    PatchChangeItems() = default;
    PatchChangeItems(const PatchChangeItems&) = delete;
    PatchChangeItems& operator=(const PatchChangeItems&) = delete;

    // T의 필드를 도구 이름 name으로 찾아 더한다. 생성 스키마에 없으면 거짓이다.
    template <class T>
    bool Add(StringView name) noexcept {
        for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
            const Span<const char> known = EffectiveToolName(field);
            if (StringView(known.Data(), known.Size()) == name) {
                steps_[count_] = PathStep{field.id};
                items_[count_] = EditItem{PropertyPath{Span<const PathStep>(&steps_[count_], 1)},
                                          EditChangeKind::Committed};
                ++count_;
                return true;
            }
        }

        return false;
    }

    Span<const EditItem> View() const noexcept {
        return Span<const EditItem>(items_, count_);
    }

private:
    PathStep steps_[PatchChangeMaxFields];
    EditItem items_[PatchChangeMaxFields];
    usize count_ = 0;
};

// 쓰기 콜백이 받는 것이다.
struct PatchChangeWrite {
    World& world;
    const TerrainPatchChange& change;
    const EntityRef* terrain = nullptr;
};

bool PatchIsSame(const Transform& left, const Transform& right) noexcept {
    return left.translation == right.translation && left.rotation == right.rotation &&
           left.scale == right.scale;
}

// 이미 그 값인 필드의 setter는 아무것도 하지 않는다.
Result<void> PatchApply(TerrainPatchComponent& patch, const PatchChangeWrite& write) noexcept {
    const TerrainPatchChange& change = write.change;
    Result<void> applied = Result<void>::Success();
    if (write.terrain != nullptr) {
        applied = patch.SetTerrain(*write.terrain);
    }

    if (applied && change.editLayer) {
        applied = patch.SetEditLayer(*change.editLayer);
    }

    if (applied && change.priority) {
        applied = patch.SetPriority(*change.priority);
    }

    if (applied && change.relativeTransform) {
        applied = patch.SetRelativeTransform(*change.relativeTransform);
    }

    if (applied && change.marksPlaced) {
        applied = patch.MarkPlaced();
    }

    return applied;
}

Result<void> PatchApplyCircle(TerrainCircleHeightPatch& circle,
                              const TerrainPatchChange& change) noexcept {
    if (change.radius) {
        if (auto applied = circle.SetRadius(*change.radius); !applied) {
            return applied;
        }
    }

    return change.falloff ? circle.SetFalloff(*change.falloff) : Result<void>::Success();
}

EditWrite PatchWriteOne(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    (void)objectIndex;
    const auto& write = *static_cast<const PatchChangeWrite*>(user);
    auto written = write.world.With<TerrainPatchComponent>(
        object, [&](TerrainPatchComponent& patch) noexcept { return PatchApply(patch, write); });
    if (written && (write.change.radius || write.change.falloff)) {
        written = write.world.With<TerrainCircleHeightPatch>(
            object, [&](TerrainCircleHeightPatch& circle) noexcept {
                return PatchApplyCircle(circle, write.change);
            });
    }

    // 앞 필드를 쓴 뒤의 실패일 수 있다.
    return written ? EditWrite{EditWriteState::Written, true, ErrorCode::None}
                   : EditWrite{EditWriteState::Partial, true, written.Error()};
}

// 지금 값과 다른 필드를 items에 더한다. 스키마에 없는 이름은 InvalidArgument다.
Result<void> PatchListChanges(const TerrainPatchComponent& patch, const TerrainPatchChange& change,
                              const EntityRef* terrain, PatchChangeItems& items) noexcept {
    bool isKnown = true;
    if (terrain != nullptr && (patch.TerrainRef().entity != terrain->entity ||
                               patch.TerrainRef().subPath.View() != terrain->subPath.View())) {
        isKnown = items.Add<TerrainPatchComponent>("terrain") && isKnown;
    }

    if (change.editLayer && patch.EditLayer() != *change.editLayer) {
        isKnown = items.Add<TerrainPatchComponent>("editLayer") && isKnown;
    }

    if (change.priority && patch.Priority() != *change.priority) {
        isKnown = items.Add<TerrainPatchComponent>("priority") && isKnown;
    }

    if (change.marksPlaced && !patch.IsPlaced()) {
        isKnown = items.Add<TerrainPatchComponent>("isPlaced") && isKnown;
    }

    if (change.relativeTransform &&
        !PatchIsSame(patch.RelativeTransform(), *change.relativeTransform)) {
        isKnown = items.Add<SceneComponent>("relativeTransform") && isKnown;
    }

    const TerrainCircleHeightPatch* const circle = patch.AsCircle();
    if (circle == nullptr) {
        return isKnown && !change.radius && !change.falloff
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (change.radius && circle->Radius() != *change.radius) {
        isKnown = items.Add<TerrainCircleHeightPatch>("radius") && isKnown;
    }

    if (change.falloff && circle->Falloff() != *change.falloff) {
        isKnown = items.Add<TerrainCircleHeightPatch>("falloff") && isKnown;
    }

    return isKnown ? Result<void>::Success() : Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace

Result<void> WriteTerrainPatch(World& world, ObjectHandle patch,
                               const TerrainPatchChange& change) noexcept {
    EntityRef terrain(TerrainAllocator());
    const bool hasTerrain = !change.terrain.IsNull();
    if (hasTerrain) {
        auto level = world.GetActorLevel(world.GetOwningActor(patch));
        if (!level) {
            return Result<void>::Failure(level.Error());
        }

        // 같은 레벨이면 그 레벨 안의 값이라 레벨을 인스턴스로 넣어도 그 인스턴스의 지형을 가리킨다.
        auto made = world.MakeEntityRef(TerrainAllocator(), change.terrain, level.Value());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        terrain = Move(made.Value());
    }

    PatchChangeItems items;
    auto listed =
        world.With<TerrainPatchComponent>(patch, [&](TerrainPatchComponent& component) noexcept {
            return PatchListChanges(component, change, hasTerrain ? &terrain : nullptr, items);
        });
    if (!listed || items.View().IsEmpty()) {
        return listed;
    }

    PatchChangeWrite write{world, change, hasTerrain ? &terrain : nullptr};
    const EditRequest request{Span<const ObjectHandle>(&patch, 1), items.View(), EditOrigin::Tool};
    auto edited = EditObjects(world.Objects(), world.Access(), request, &PatchWriteOne, &write);
    if (!edited) {
        return Result<void>::Failure(edited.Error());
    }

    if (edited.Value().written == 1) {
        return Result<void>::Success();
    }

    const ErrorCode error = edited.Value().firstError;
    return Result<void>::Failure(error == ErrorCode::None ? ErrorCode::InvalidArgument : error);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
