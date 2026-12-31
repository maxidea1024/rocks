#include "NavElementCollection.h"

#include "NavDynamicState.h"

#include <Core/Algorithms.h>
#include <Navigation/NavCollectWarnings.h>
#include <Navigation/NavGeometryExport.h>

namespace rocks::navigation {

Result<void> AppendFrozenSurface(const NavGeometry& source, const NavFrozenRange& range,
                                 NavGeometry& geometry) noexcept {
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

    if (!state.frozenIndex.IsActive()) {
        return CollectNavElements(world, physics, areas, handles.View(), geometry, &warnings);
    }

    if (Result<void> found = state.frozenIndex.Query(box, handles); !found) {
        return found;
    }

    return CollectListedElements(world, physics, areas, state, handles, warnings, geometry);
}

Result<void> CollectListedElements(World& world, const PhysicsSettings& physics,
                                   const NavAreaTable& areas, const NavDynamicState& state,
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
        if (state.index.Find(handle) != nullptr) {
            added = CollectNavElements(world, physics, areas, Span<const ObjectHandle>(&handle, 1),
                                       geometry, &warnings);
        } else if (const NavFrozenRange* frozen = state.frozenRanges.Find(handle);
                   frozen != nullptr) {
            added = AppendFrozenSurface(state.frozenGeometry, *frozen, geometry);
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::navigation
