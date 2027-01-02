#include "NavElementCollection.h"

#include "NavDynamicState.h"

#include <Navigation/NavCollectWarnings.h>
#include <Navigation/NavGeometryExport.h>
#include <Navigation/NavInstancedSurface.h>
#include <World/World.h>

namespace rocks::navigation {

Result<void> CollectElementsInBox(World& world, const PhysicsSettings& physics,
                                  const NavAreaTable& areas, const NavDynamicState& state,
                                  const Box<double>& box, bool withGeometry,
                                  Array<ObjectHandle>& handles, NavCollectWarnings& warnings,
                                  NavGeometry& geometry) noexcept {
    handles.Clear();
    // 색인 질의는 handle 순이라 같은 tile의 입력 차례가 짓는 때와 무관하다.
    if (Result<void> found = state.index.Query(box, handles); !found) {
        return found;
    }

    for (const ObjectHandle handle : handles) {
        const NavIndexedElement* element = state.index.Find(handle);
        if (element == nullptr || (!withGeometry && element->kind == NavElementKind::Geometry)) {
            continue;
        }

        Result<void> added = Result<void>::Success();
        if (!element->instanced) {
            added = CollectNavElements(world, physics, areas, Span<const ObjectHandle>(&handle, 1),
                                       geometry, &warnings);
        } else if (!world.IsPendingDestroy(handle) && element->instanced->Touches(box)) {
            // 파괴를 기다리는 것은 CollectNavElements처럼 뺀다.
            added = geometry.AddInstancedSurface(element->instanced);
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::navigation
