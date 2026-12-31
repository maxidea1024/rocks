#include "NavElementCollection.h"

#include "NavDynamicState.h"

#include <Core/Algorithms.h>
#include <Navigation/NavCollectWarnings.h>
#include <Navigation/NavGeometryExport.h>
#include <Navigation/NavInstancedSurface.h>
#include <World/World.h>

namespace rocks::navigation {

namespace {

// box가 없거나 닿으면 표면을 더한다.
Result<void> AppendInstanced(const SharedPtr<const NavInstancedSurface>& surface,
                             const Box<double>* box, NavGeometry& geometry) noexcept {
    return box == nullptr || surface->Touches(*box) ? geometry.AddInstancedSurface(surface)
                                                    : Result<void>::Success();
}

// handles(정렬 안 됨)를 handle 순으로 한 번씩 모은다. box가 있으면 닿지 않는 인스턴스 표면을 뺀다.
Result<void> CollectHandles(World& world, const PhysicsSettings& physics, const NavAreaTable& areas,
                            const NavDynamicState& state, const Box<double>* box,
                            Array<ObjectHandle>& handles, NavCollectWarnings& warnings,
                            NavGeometry& geometry) noexcept {
    // 따라가는 색인과 고정 색인 handle을 늘 handle 순으로 합친다(같은 tile 입력 순서가 짓는 때와
    // 무관하다 — 5.5절 NV5d).
    algo::Sort(handles.View(), &ObjectHandleLess);
    for (usize i = 0; i < handles.Size(); ++i) {
        const ObjectHandle handle = handles[i];
        if (i > 0 && handles[i - 1] == handle) {
            continue;
        }

        Result<void> added = Result<void>::Success();
        if (const NavIndexedElement* element = state.index.Find(handle); element != nullptr) {
            if (!element->instanced) {
                added =
                    CollectNavElements(world, physics, areas, Span<const ObjectHandle>(&handle, 1),
                                       geometry, &warnings);
            } else if (!world.IsPendingDestroy(handle)) {
                // 파괴를 기다리는 것은 CollectNavElements처럼 뺀다.
                added = AppendInstanced(element->instanced, box, geometry);
            }
        } else if (const NavFrozenRange* frozen = state.frozenRanges.Find(handle);
                   frozen != nullptr) {
            added = AppendFrozenSurface(state.frozenGeometry, *frozen, box, geometry);
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> AppendFrozenSurface(const NavGeometry& source, const NavFrozenRange& range,
                                 const Box<double>* box, NavGeometry& geometry) noexcept {
    const Array<Vec3d>& vertices = source.vertices;
    const Array<uint32>& indices = source.indices;
    for (usize i = range.firstIndex; i + 2 < range.indexEnd; i += 3) {
        if (Result<void> added =
                geometry.AddTriangle(vertices[indices[i]], vertices[indices[i + 1]],
                                     vertices[indices[i + 2]], source.FillsUnderneath(i / 3));
            !added) {
            return added;
        }
    }

    for (usize i = range.firstHeightfield; i < range.heightfieldEnd; ++i) {
        if (!geometry.heightfields.TryPushBack(source.heightfields[i])) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (usize i = range.firstInstanced; i < range.instancedEnd; ++i) {
        if (Result<void> added = AppendInstanced(source.instancedSurfaces[i], box, geometry);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ListFollowedElements(const NavDynamicState& state,
                                  Array<ObjectHandle>& handles) noexcept {
    bool listed = true;
    auto add = [&](ObjectHandle handle, const NavIndexedElement&) noexcept {
        listed = listed && handles.TryPushBack(handle).IsOk();
    };
    state.index.ForEach(add);
    state.frozenIndex.ForEach(add);
    return listed ? Result<void>::Success() : Result<void>::Failure(ErrorCode::OutOfMemory);
}

Result<void> CollectElementsInBox(World& world, const PhysicsSettings& physics,
                                  const NavAreaTable& areas, const NavDynamicState& state,
                                  const Box<double>& box, Array<ObjectHandle>& handles,
                                  NavCollectWarnings& warnings, NavGeometry& geometry) noexcept {
    handles.Clear();
    if (Result<void> found = state.index.Query(box, handles); !found) {
        return found;
    }

    if (state.frozenIndex.IsActive()) {
        if (Result<void> found = state.frozenIndex.Query(box, handles); !found) {
            return found;
        }
    }

    return CollectHandles(world, physics, areas, state, &box, handles, warnings, geometry);
}

Result<void> CollectListedElements(World& world, const PhysicsSettings& physics,
                                   const NavAreaTable& areas, const NavDynamicState& state,
                                   Array<ObjectHandle>& handles, NavCollectWarnings& warnings,
                                   NavGeometry& geometry) noexcept {
    return CollectHandles(world, physics, areas, state, nullptr, handles, warnings, geometry);
}

} // namespace rocks::navigation
