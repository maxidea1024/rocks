// 인스턴스 메시의 바뀜을 따라간다(Docs/Design/Navigation 13.3절). 표면 만들기는 인스턴스 수에
// 비례하므로 통지에서는 대기에 넣기만 하고, Tick이 컴포넌트마다 한 번 만든다.
#include <Navigation/NavigationWorldSubsystem.h>

#include "NavDynamicState.h"
#include "NavElementValues.h"
#include "NavLevelDataAccess.h"
#include "NavNoticeOrigin.h"
#include "NavPendingInstances.h"
#include "NavigationLog.h"

#include <Base/Compiler.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Navigation/NavInstancedSurface.h>
#include <Navigation/NavigationAllocator.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/World.h>

namespace rocks {

namespace {

using NavKind = navigation::NavElementKind;

// 두 transform이 같은 자리에 놓는지다(성분의 정확 비교).
bool SamePlace(const Transform& a, const Transform& b) noexcept {
    return a.translation == b.translation && a.rotation == b.rotation && a.scale == b.scale;
}

} // namespace

void NavigationWorldSubsystem::OnNavigationInstancesChanged(
    PrimitiveComponent& primitive, Span<const Transform> transforms) noexcept {
    if (!primitive.HasNavigationInstances()) {
        OnNavigationElementChanged(primitive, NavElementChange::DataChanged);
        return;
    }

    if (!FollowsElementChange(primitive, NavElementChange::DataChanged)) {
        return;
    }

    navigation::NavNoticeOrigin origin = ChangeOrigin(primitive);
#if ROCKS_WITH_EDITOR_DATA
    origin.quiet = editor_ && NoteEditorChange(primitive, NavElementChange::DataChanged);
#endif
    QueueOwnerRelevant(primitive, origin);
    QueueInstances(primitive, origin, transforms);
}

usize NavigationWorldSubsystem::PendingInstancedCount() const noexcept {
    return dynamic_ ? dynamic_->instancePending.Count() : 0;
}

bool NavigationWorldSubsystem::FreezesOnNotice(
    const navigation::NavNoticeOrigin& origin) const noexcept {
    if (origin.adoptedLevel.IsNull()) {
        return false;
    }

    // 고정 뒤 편입한 데이터 레벨의 형상만 더한다(5.5절 NV5d). 데이터 없는 레벨의 형상은 어느
    // tile에도 없다. 셀로 나눈 맵의 저장 셀은 자기 tile이 없어도 더한다. 다른 셀에 든 tile이 그
    // 형상을 담고 있다(8.7.2절 규칙 6).
    return navigation::IsCellLevel(*world_, origin.adoptedLevel)
               ? origin.streaming && AnyAgentStreamsCells()
               : LevelHasData(origin.adoptedLevel);
}

Result<void>
NavigationWorldSubsystem::FreezeAdoptedElement(const PrimitiveComponent& primitive,
                                               const navigation::NavNoticeOrigin& origin) noexcept {
    if (Result<void> frozen = FreezeElement(primitive, origin.adoptedLevel); !frozen) {
        return frozen;
    }

    const navigation::NavIndexedElement* placed = dynamic_->frozenIndex.Find(primitive.Handle());
    if (placed != nullptr && navigation::IsCellLevel(*world_, origin.adoptedLevel)) {
        PushFrozenElement(*placed, origin, navigation::NavDirtyFrozen::Added);
    }

    return Result<void>::Success();
}

void NavigationWorldSubsystem::PushAwaitingFreeze(
    const PrimitiveComponent& primitive, const navigation::NavNoticeOrigin& origin) noexcept {
    // 형상을 모으지 않았으므로 컴포넌트 bounds를 쓴다.
    if (navigation::IsCellLevel(*world_, origin.adoptedLevel)) {
        PushFrozenDirty(navigation::ElementBox(primitive), origin,
                        navigation::NavDirtyFrozen::Added);
    }
}

void NavigationWorldSubsystem::NoteIgnoredGeometry(
    const PrimitiveComponent& primitive, const navigation::NavNoticeOrigin& origin) noexcept {
    const bool cell =
        !origin.adoptedLevel.IsNull() && navigation::IsCellLevel(*world_, origin.adoptedLevel);
    if (cell || dynamic_->geometryPending || ignoredChangeLogged_) {
        return;
    }

    ignoredChangeLogged_ = true;
    Log::Info(navigation::LogNavigation,
              "Navigation geometry #{Slot} changed after the navmesh build, but "
              "Navigation.runtimeGeneration is DynamicModifiersOnly; the navmesh keeps "
              "its built geometry (set it to Dynamic to follow geometry changes)",
              primitive.Handle().slot);
}

void NavigationWorldSubsystem::PushFrozenElement(const navigation::NavIndexedElement& element,
                                                 const navigation::NavNoticeOrigin& origin,
                                                 navigation::NavDirtyFrozen frozen) noexcept {
    navigation::ForEachArea(element, [&](const Box<double>& bounds) noexcept {
        PushFrozenDirty(bounds, origin, frozen);
    });
}

void NavigationWorldSubsystem::QueueInstances(PrimitiveComponent& primitive,
                                              const navigation::NavNoticeOrigin& origin,
                                              Span<const Transform> transforms) noexcept {
    navigation::NavDynamicState& state = *dynamic_;
    const ObjectHandle handle = primitive.Handle();
    const bool adopts = state.frozenIndex.IsActive() && FreezesOnNotice(origin);
    const bool freezes = adopts && !state.geometryPending;
    if (adopts && !freezes) {
        PushAwaitingFreeze(primitive, origin);
    }

    navigation::NavPendingInstances* pending = state.instancePending.Find(handle);
    if (pending == nullptr) {
        navigation::NavPendingInstances added;
        added.origin = origin;
        if (!state.instancePending.Insert(handle, added)) {
            // 레벨 데이터가 붙은 World는 다시 지어도 형상을 다시 읽지 않는다. World 전체를 다시
            // 고정한다.
            if (freezes) {
                state.geometryPending = true;
                PushAwaitingFreeze(primitive, origin);
            } else if (!adopts) {
                RequestFullRebuild("instanced mesh queue", ErrorCode::OutOfMemory);
            }

            return;
        }

        pending = state.instancePending.Find(handle);
    } else {
        pending->origin = navigation::MergeNoticeOrigins(pending->origin, origin);
    }

    if (freezes) {
        pending->freezes = true;
        pending->frozenOrigin = origin;
    }

    if (pending->whole) {
        return;
    }

    // 색인이 표면을 쥐고 있어야 바뀐 자리를 상자로 바꿀 수 있다.
    const navigation::NavIndexedElement* element = state.index.Find(handle);
    if (transforms.IsEmpty() || element == nullptr || !element->instanced ||
        transforms.Size() > NavMaxInstanceCells - pending->areas) {
        pending->whole = true;
        return;
    }

    pending->areas += transforms.Size();
    for (const Transform& transform : transforms) {
        const Box<double> box = element->instanced->InstanceBox(transform);
        // 상자가 없는 인스턴스는 표면에도 들지 않는다.
        if (box.IsValid()) {
            PushInstanceArea(box, origin);
        }
    }
}

bool NavigationWorldSubsystem::ProcessPendingInstances(bool frozenOnly) noexcept {
    navigation::NavDynamicState& state = *dynamic_;
    if (state.instancePending.IsEmpty()) {
        return true;
    }

    Array<ObjectHandle> handles(NavigationAllocator());
    if (!handles.TryReserve(state.instancePending.Count())) {
        if (!AnyAgentCaptured()) {
            RequestFullRebuild("instanced mesh queue", ErrorCode::OutOfMemory);
        }

        return false;
    }

    for (auto [handle, pending] : state.instancePending) {
        if (!frozenOnly || pending.freezes) {
            (void)handles.TryPushBack(handle);
        }
    }

    algo::Sort(handles.View(), &ObjectHandleLess);
    bool finished = true;
    for (const ObjectHandle handle : handles) {
        const navigation::NavPendingInstances item = *state.instancePending.Find(handle);
        Result<void> updated = Result<void>::Success();
        (void)world_->With<PrimitiveComponent>(handle, [&](PrimitiveComponent& primitive) noexcept {
            if (primitive.IsRegistered() && !world_->IsPendingDestroy(handle)) {
                updated = UpdateInstances(primitive, item);
            }
        });
        if (updated) {
            (void)state.instancePending.Erase(handle);
            continue;
        }

        finished = false;
        // 형상으로 지은 World는 전체 다시 짓기가 대기도 비운다. 레벨 데이터가 붙은 World는 다시
        // 지을 수 없으므로 대기에 남겨 다음에 다시 한다.
        if (!AnyAgentCaptured()) {
            RequestFullRebuild("instanced mesh collection", updated.Error());
            break;
        }

        if (!item.warned) {
            state.instancePending.Find(handle)->warned = true;
            Log::Warning(navigation::LogNavigation,
                         "Navigation geometry of instanced mesh #{Slot} could not be updated "
                         "({Error}); navmesh tiles are rebuilt on a later tick",
                         handle.slot, ErrorCodeName(updated.Error()));
        }
    }

    return finished;
}

Result<void>
NavigationWorldSubsystem::UpdateInstances(PrimitiveComponent& primitive,
                                          const navigation::NavPendingInstances& item) noexcept {
    navigation::NavDynamicState& state = *dynamic_;
    const ObjectHandle handle = primitive.Handle();
    NavKind kind = navigation::ClassifyElement(primitive);
    if (state.frozenIndex.IsActive() && kind == NavKind::Geometry) {
        kind = NavKind::None;
        if (!item.freezes) {
            NoteIgnoredGeometry(primitive, item.origin);
        } else if (!state.geometryPending) {
            Result<void> frozen = FreezeAdoptedElement(primitive, item.frozenOrigin);
            if (!frozen && frozen.Error() == ErrorCode::OutOfMemory) {
                return frozen;
            }

            // 다시 해도 같은 오류면 기다리지 않는다.
            if (!frozen) {
                WarnNotFrozen(handle, frozen.Error());
            }
        } else {
            PushAwaitingFreeze(primitive, item.frozenOrigin);
        }
    }

    SharedPtr<const NavInstancedSurface> before;
    if (const navigation::NavIndexedElement* found = state.index.Find(handle)) {
        before = found->instanced;
    }

    navigation::NavIndexedElement element;
    if (kind != NavKind::None) {
        ++instancedCollectCount_;
        Result<navigation::NavIndexedElement> collected =
            navigation::CollectElement(*world_, areas_, primitive, kind, collectWarnings_);
        if (!collected) {
            return Result<void>::Failure(collected.Error());
        }

        element = collected.Value();
    }

    primitive.SetNavigationTrackTag(navigation::TrackTagOf(runtimeGeneration_, kind));
    if (!element.instanced) {
        // 놓을 형상이 없으면(메시를 아직 읽지 못함 등) 색인에 두지 않는다.
        (void)state.index.Remove(handle);
    } else if (Result<void> placed = navigation::PlaceElement(state.index, handle, element);
               !placed) {
        return placed;
    }

    if (item.whole) {
        PushSurfaceChange(before.Get(), element.instanced.Get(), handle, item.origin);
    }

    return Result<void>::Success();
}

void NavigationWorldSubsystem::PushSurfaceChange(
    const NavInstancedSurface* before, const NavInstancedSurface* after, ObjectHandle handle,
    const navigation::NavNoticeOrigin& origin) noexcept {
    if (origin.quiet) {
        return;
    }

    Array<navigation::NavDirtyArea>& areas = dynamic_->dirtyAreas;
    const usize first = areas.Size();
    bool compared = before != nullptr && after != nullptr && before->SameShape(*after);
    if (compared) {
        const usize beforeCount = before->transforms.Size();
        const usize afterCount = after->transforms.Size();
        const usize count = beforeCount > afterCount ? beforeCount : afterCount;
        for (usize at = 0; at < count && compared; ++at) {
            const bool was = at < beforeCount;
            const bool is = at < afterCount;
            if (was && is && SamePlace(before->transforms[at], after->transforms[at])) {
                continue;
            }

            if (was) {
                PushInstanceArea(before->boxes[at], origin);
            }

            if (is) {
                PushInstanceArea(after->boxes[at], origin);
            }

            compared = areas.Size() - first <= NavMaxInstanceCells;
        }
    }

    if (!compared) {
        // 앞서 쌓은 것은 모든 칸 상자에 든다.
        (void)areas.TryResize(first);
        const NavInstancedSurface* const surfaces[] = {before, after};
        for (const NavInstancedSurface* surface : surfaces) {
            for (usize at = 0; surface != nullptr && at < surface->cells.Size(); ++at) {
                PushInstanceArea(surface->cells[at].bounds, origin);
            }
        }
    }

    if (areas.Size() != first) {
        WarnLargeArea(after != nullptr ? after->bounds : before->bounds,
                      navigation::NavDirtyGeometry, handle);
    }
}

void NavigationWorldSubsystem::PushInstanceArea(
    const Box<double>& bounds, const navigation::NavNoticeOrigin& origin) noexcept {
    if (origin.quiet) {
        return;
    }

    if (!dynamic_->dirtyAreas.TryPushBack(navigation::NavDirtyArea{
            bounds, navigation::NavDirtyGeometry, origin, navigation::NavDirtyFrozen::None})) {
        RequestFullRebuild("dirty area", ErrorCode::OutOfMemory);
    }
}

void NavigationWorldSubsystem::WarnNotFrozen(ObjectHandle handle, ErrorCode error) const noexcept {
    Log::Warning(navigation::LogNavigation,
                 "Navigation geometry #{Slot} of an adopted level could not be "
                 "frozen ({Error}); rebuilt navmesh tiles leave it out",
                 handle.slot, ErrorCodeName(error));
}

} // namespace rocks
