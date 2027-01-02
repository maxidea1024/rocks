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

void NavigationWorldSubsystem::NoteIgnoredGeometry(
    const PrimitiveComponent& primitive, const navigation::NavNoticeOrigin& origin) noexcept {
    // 레벨 데이터의 표면은 저장할 때의 형상이다. 메시가 늦게 읽혀도 바뀐 것이 아니다(14.5절).
    if (ignoredChangeLogged_ || !origin.adoptedLevel.IsNull() ||
        LevelHasData(LevelOfComponent(primitive)) || AnyAgentStreamsCells()) {
        return;
    }

    ignoredChangeLogged_ = true;
    Log::Info(navigation::LogNavigation,
              "Navigation geometry #{Slot} changed after the navmesh build, but "
              "Navigation.runtimeGeneration is DynamicModifiersOnly; the navmesh keeps "
              "its built geometry (set it to Dynamic to follow geometry changes)",
              primitive.Handle().slot);
}

void NavigationWorldSubsystem::QueueInstances(PrimitiveComponent& primitive,
                                              const navigation::NavNoticeOrigin& origin,
                                              Span<const Transform> transforms) noexcept {
    navigation::NavDynamicState& state = *dynamic_;
    const ObjectHandle handle = primitive.Handle();
    navigation::NavPendingInstances* pending = state.instancePending.Find(handle);
    if (pending == nullptr && BuildsFromSurfaces() && state.index.Find(handle) == nullptr) {
        // 저장한 표면에서 지으므로 형상을 모으지 않는다(14.6절). 아직 관여하지 않는 것은 뺄 것도
        // 없다.
        const NavKind kind = navigation::ClassifyElement(primitive);
        if (kind == NavKind::Geometry) {
            NoteIgnoredGeometry(primitive, origin);
        }

        if (kind == NavKind::Geometry || kind == NavKind::None) {
            return;
        }
    }

    if (pending == nullptr) {
        navigation::NavPendingInstances added;
        added.origin = origin;
        if (!state.instancePending.Insert(handle, added)) {
            RequestFullRebuild("instanced mesh queue", ErrorCode::OutOfMemory);
            return;
        }

        pending = state.instancePending.Find(handle);
    } else {
        pending->origin = navigation::MergeNoticeOrigins(pending->origin, origin);
    }

    if (pending->whole) {
        return;
    }

    // 색인이 표면을 쥐고 있어야 바뀐 자리를 상자로 바꿀 수 있다.
    const navigation::NavIndexedElement* element = state.index.Find(handle);
    // 형상 바뀜을 따르지 않는 방식은 자리를 쌓지 않고 표면만 다시 만든다.
    if (transforms.IsEmpty() || element == nullptr || !element->instanced ||
        !navigation::AcceptsKind(runtimeGeneration_, NavKind::Geometry) ||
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

bool NavigationWorldSubsystem::ProcessPendingInstances() noexcept {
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
        (void)handles.TryPushBack(handle);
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
    if (BuildsFromSurfaces() && kind == NavKind::Geometry) {
        kind = NavKind::None;
        NoteIgnoredGeometry(primitive, item.origin);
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

    primitive.SetNavigationTrackTag(navigation::TrackTagOf(runtimeGeneration_, kind, activeTiles_));
    if (!element.instanced) {
        // 놓을 형상이 없으면(메시를 아직 읽지 못함 등) 색인에 두지 않는다.
        (void)state.index.Remove(handle);
    } else if (Result<void> placed = navigation::PlaceElement(state.index, handle, element);
               !placed) {
        return placed;
    }

    // 활성 tile 모드의 DynamicModifiersOnly는 없던 형상이 처음 들어올 때만 tile을 다시 짓는다.
    const bool rebuilds =
        navigation::AcceptsKind(runtimeGeneration_, NavKind::Geometry) || (activeTiles_ && !before);
    if (item.whole && rebuilds) {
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

    if (!dynamic_->dirtyAreas.TryPushBack(
            navigation::NavDirtyArea{bounds, navigation::NavDirtyGeometry, origin})) {
        RequestFullRebuild("dirty area", ErrorCode::OutOfMemory);
    }
}

} // namespace rocks
