#include "NavLayeredExport.h"

#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Navigation/NavGeometry.h>
#include <Navigation/NavGeometryExport.h>
#include <Navigation/NavLinkSourceComponent.generated.h>
#include <Navigation/NavLinkSourceComponent.h>
#include <Navigation/NavMeshBuilder.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>

#include "NavBoundsTiles.h"
#include "NavElementValues.h"
#include "NavMeshState.h"

namespace rocks::navigation {

namespace {

// component가 navmesh에 닿던 영역을 out에 더한다.
Result<void> AddExcludedComponent(const NavElementIndex& index, const NavLinkTable& links,
                                  ObjectHandle component, NavExcludedElements& out) noexcept {
    const NavIndexedElement* element = index.Find(component);
    // 경계 상자는 형상을 내지 않고, 데이터의 경계는 층과 무관하다(8.8절).
    if (element != nullptr && element->kind == NavElementKind::Bounds) {
        return Result<void>::Success();
    }

    const NavLinkEntry* link = FindLinkEntryIn(links.entries.View(), component);
    const bool linked = link != nullptr && (!link->links.IsEmpty() || link->hasObstacle);
    if (element == nullptr && !linked) {
        return Result<void>::Success();
    }

    if (!out.components.Add(component)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (element != nullptr) {
        Result<void> added = Result<void>::Success();
        ForEachArea(*element, [&](const Box<double>& bounds) noexcept {
            if (added) {
                added = out.areas.TryPushBack(
                    NavExcludedElements::Area{bounds, element->usesAgentHeight});
            }
        });
        if (!added) {
            return added;
        }
    }

    // 투영하지 못한 link의 상자는 비어 있고, 그런 link는 어떤 tile에도 없다.
    return linked && link->bounds.IsValid()
               ? out.areas.TryPushBack(NavExcludedElements::Area{link->bounds, false})
               : Result<void>::Success();
}

// entry에 떨어짐 trace를 하는 link가 있는지다.
bool ProjectsDown(const NavLinkEntry& entry) noexcept {
    for (const NavLink& link : entry.source) {
        if (link.leftProjectHeight > 0.0 || link.maxFallDownLength > 0.0) {
            return true;
        }
    }

    return false;
}

// tiles의 입력에 드는 요소를 handle 순으로 겹치지 않게 모은다. excluded는 뺀다.
Result<void> ListTileElements(const NavTileInputs& inputs, const NavMesh& navMesh,
                              Span<const NavTileCoord> tiles, const NavExcludedElements& excluded,
                              Array<ObjectHandle>& out) noexcept {
    for (const NavTileCoord tile : tiles) {
        Result<Box<double>> range = NavMeshBuilder::TileInputBounds(navMesh, tile);
        if (!range) {
            return Result<void>::Failure(range.Error());
        }

        if (auto found = inputs.index.Query(range.Value(), out); !found) {
            return found;
        }
    }

    algo::Sort(out.View(), &ObjectHandleLess);
    usize kept = 0;
    for (usize i = 0; i < out.Size(); ++i) {
        const ObjectHandle handle = out[i];
        if ((kept > 0 && out[kept - 1] == handle) || excluded.components.Contains(handle)) {
            continue;
        }

        out[kept] = handle;
        ++kept;
    }

    return out.TryResize(kept);
}

} // namespace

Result<void> FindExcludedElements(World& world, const NavElementIndex& index,
                                  const NavLinkTable& links, Span<const ObjectHandle> actors,
                                  NavExcludedElements& out) noexcept {
    Array<ObjectHandle> components(NavigationAllocator());
    for (const ObjectHandle actor : actors) {
        auto count = world.GetComponents(actor, Span<ObjectHandle>());
        if (!count) {
            continue;
        }

        if (!components.TryResize(count.Value())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        (void)world.GetComponents(actor, components.View());
        for (const ObjectHandle component : components) {
            if (auto added = AddExcludedComponent(index, links, component, out); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ProjectKeptLinks(World& world, const NavAreaTable& areas, double boundsHeight,
                              const NavLinkTable& links, Span<const ObjectHandle> actors,
                              NavExcludedElements& out) noexcept {
    // 빈 handle을 넘기면 주인 Actor가 없는 body까지 무시한다.
    Array<ObjectHandle> ignored(NavigationAllocator());
    for (const ObjectHandle actor : actors) {
        if (!actor.IsNull() && !ignored.TryPushBack(actor)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 번호와 물리 장면 Warning 표지를 표에 남기지 않는다.
    NavLinkTable scratch;
    scratch.nextOwner = links.nextOwner;
    scratch.sceneWarned = links.sceneWarned;
    for (const NavLinkEntry& entry : links.entries) {
        if (out.components.Contains(entry.component) || !ProjectsDown(entry)) {
            continue;
        }

        NavLinkEntry moved;
        bool live = false;
        Result<void> projected = Result<void>::Success();
        if (!world.IsPendingDestroy(entry.component)) {
            (void)world.With<NavLinkSourceComponent>(
                entry.component, [&](NavLinkSourceComponent& link) noexcept {
                    live = link.IsRegistered() && link.CanEverAffectNavigation();
                    if (live) {
                        projected = ProjectLinkComponent(world, areas, boundsHeight, link,
                                                         ignored.View(), &entry, scratch, moved);
                    }
                });
        }

        if (!projected) {
            return projected;
        }

        if (!live || SameProjectedLinks(entry, moved)) {
            continue;
        }

        for (const Box<double>& bounds : {entry.bounds, moved.bounds}) {
            if (!bounds.IsValid()) {
                continue;
            }

            if (auto added = out.areas.TryPushBack(NavExcludedElements::Area{bounds, false});
                !added) {
                return added;
            }
        }

        if (auto pushed = out.movedLinks.TryPushBack(Move(moved)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ListExcludedTiles(const NavMesh& navMesh, Span<const Box<double>> boxes,
                               const NavExcludedElements& excluded,
                               Array<NavTileCoord>& out) noexcept {
    out.Clear();
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    for (const NavExcludedElements::Area& area : excluded.areas) {
        if (auto listed =
                NavMeshBuilder::AppendDirtyTiles(navMesh, area.bounds, out, area.usesAgentHeight);
            !listed) {
            return listed;
        }
    }

    // 다른 레벨의 경계에만 드는 tile은 이 데이터에 없다.
    const double tileWidth = static_cast<double>(state->plan.tileWidth);
    algo::Sort(out.View(), &TileCoordBefore);
    usize kept = 0;
    for (usize i = 0; i < out.Size(); ++i) {
        const NavTileCoord coord = out[i];
        const bool repeated = kept > 0 && !TileCoordBefore(out[kept - 1], coord);
        if (repeated || !InBoundsTiles(boxes, state->origin, tileWidth, coord)) {
            continue;
        }

        out[kept] = coord;
        ++kept;
    }

    return out.TryResize(kept);
}

Result<NavMesh> BuildTilesWithout(const NavTileInputs& inputs, const NavMesh& navMesh,
                                  Span<const NavTileCoord> tiles,
                                  const NavExcludedElements& excluded) noexcept {
    Array<ObjectHandle> elements(NavigationAllocator());
    if (auto listed = ListTileElements(inputs, navMesh, tiles, excluded, elements); !listed) {
        return Result<NavMesh>::Failure(listed.Error());
    }

    NavGeometry geometry;
    if (auto collected = CollectNavElements(inputs.world, inputs.physics, inputs.areas,
                                            elements.View(), geometry, &inputs.warnings);
        !collected) {
        return Result<NavMesh>::Failure(collected.Error());
    }

    // link는 빌더가 tile마다 다시 고른다.
    const NavLinkOverrides overrides{excluded.components, excluded.movedLinks.View()};
    if (auto linked = AppendTableLinks(inputs.links, nullptr, &overrides, geometry); !linked) {
        return Result<NavMesh>::Failure(linked.Error());
    }

    return NavMeshBuilder::BuildSubset(navMesh, tiles, geometry, inputs.world.GcScheduler());
}

} // namespace rocks::navigation
