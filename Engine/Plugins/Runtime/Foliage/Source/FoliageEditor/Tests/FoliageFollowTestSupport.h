#pragma once

// 바닥을 따라가는 편집기 시험의 공용 틀이다(Docs/Design/Foliage 12.9절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../FoliageTools/Tests/FoliageBaseTestSupport.h"
#include "../Private/Bases/FoliageBaseFollower.h"
#include "FoliageEditorTestSupport.h"

#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <World/Component.generated.h>

namespace rocks::test::foliage_follow {

using namespace rocks::test::foliage_base;
using namespace rocks::test::foliage_editor;

// 판 하나에 식생을 놓은 World와, 따라가는 편집기다.
struct FollowRig {
    FollowRig(StrokeBench& painted, ObjectHandle ground) noexcept
        : rig(painted), plate(ground),
          follower(painted.Current(), rig.History(), rig.selection, Hooks()) {
        REQUIRE(follower.Attach() && painted.surface.rig.Settle());
        keys = AllKeys(painted);
        before = painted.CopyAll();
        feet = FeetOf(painted.Current(), keys);
        REQUIRE(!keys.IsEmpty());
        // 경로는 모든 컴포넌트에서 같다.
        auto lease = Current().Objects().Types().Acquire(ObjectTypeIdOf<SceneComponent>());
        REQUIRE(lease && ParsePropertyPath(lease.Value(), StringView("relativeTransform"), path));
    }

    FoliageFollowHooks Hooks() noexcept {
        FoliageFollowHooks hooks;
        hooks.canWrite = Delegate<bool()>::CreateLambda([this]() noexcept { return canWrite; });
        hooks.openType = Delegate<Result<FoliageOpenType>(const AssetId&)>::CreateLambda(
            [this](const AssetId& type) noexcept {
                return types != nullptr ? types->Open(type)
                                        : Result<FoliageOpenType>::Failure(ErrorCode::NotFound);
            });
        hooks.followsTerrain =
            Delegate<bool()>::CreateLambda([this]() noexcept { return followsTerrain; });
        return hooks;
    }

    World& Current() noexcept {
        return rig.Current();
    }

    editor::TransactionHistory& History() noexcept {
        return rig.History();
    }

    static EditWrite WriteShift(void* user, ObjectHandle object, uint32) noexcept {
        auto& self = *static_cast<FollowRig*>(user);
        auto written = self.Current().With<SceneComponent>(
            object, [&self](SceneComponent& component) noexcept {
                Transform moved = component.RelativeTransform();
                moved.translation = moved.translation + self.shift;
                return component.SetRelativeTransform(moved);
            });
        return written ? EditWrite{EditWriteState::Written, true, ErrorCode::None}
                       : EditWrite{EditWriteState::NotWritten, false, written.Error()};
    }

    // 열린 Transaction에서 component를 by만큼 옮긴다.
    void Shift(ObjectHandle component, const Vec3d& by) noexcept {
        shift = by;
        const EditItem items[] = {{path.View(), EditChangeKind::Committed}};
        auto edited = EditObjects(Current().Objects(), Current().Access(),
                                  {Span<const ObjectHandle>(&component, 1),
                                   Span<const EditItem>(items), EditOrigin::User},
                                  &FollowRig::WriteShift, this);
        CHECK(edited && edited.Value().written == 1);
    }

    // 되돌리기 하나로 component를 by만큼 옮긴다.
    void ShiftOnce(ObjectHandle component, const Vec3d& by) noexcept {
        {
            editor::TransactionScope scope(History(), "Move");
            Shift(component, by);
        }

        CHECK(rig.bench.surface.rig.Tick());
    }

    // 기록 없이 옮긴다.
    void Drift(ObjectHandle component, const Vec3d& by) noexcept {
        CHECK(Current().With<SceneComponent>(component, [&](SceneComponent& value) noexcept {
            Transform moved = value.RelativeTransform();
            moved.translation = moved.translation + by;
            return value.SetRelativeTransform(moved);
        }));
        CHECK(rig.bench.surface.rig.Tick());
    }

    ObjectHandle OwnerOf(ObjectHandle component) noexcept {
        auto owner = Current().With<Component>(
            component, [](const Component& value) noexcept { return value.GetOwner(); });
        CHECK(owner);
        return owner ? owner.Value() : ObjectHandle{};
    }

    // 처음의 모든 식생이 by만큼 갔는지다. 칸을 넘은 것은 자리로 찾는다.
    bool HasMoved(const Vec3d& by) noexcept {
        const Array<FoliageInstanceKey> now = AllKeys(rig.bench);
        if (now.Size() != keys.Size()) {
            return false;
        }

        const Array<Vec3d> places = FeetOf(Current(), now);
        for (const Vec3d& foot : feet) {
            bool isFound = false;
            for (const Vec3d& place : places) {
                isFound = isFound || (place - foot - by).Length() < Tolerance;
            }

            if (!isFound) {
                return false;
            }
        }

        return true;
    }

    bool IsUntouched() noexcept {
        return IsSame(rig.bench.CopyAll(), before);
    }

    EditorRig rig;
    ObjectHandle plate;
    bool canWrite = true;
    bool followsTerrain = true;
    // 편집하는 타입이 있는 곳이다. 없으면 null이다.
    FoliageTypeOpener* types = nullptr;
    FoliageBaseFollower follower;
    PropertyPathBuffer path;
    Vec3d shift{};
    Array<FoliageInstanceKey> keys{FoliageAllocator()};
    Array<FoliageInstance> before{FoliageAllocator()};
    Array<Vec3d> feet{FoliageAllocator()};
};

} // namespace rocks::test::foliage_follow
#endif
