#pragma once

#include <Core/Containers/Array.h>
#include <Navigation/NavigationAllocator.h>
#include <Object/ObjectHandle.h>
#include <World/Navigation/NavLinkId.h>

#include <DetourNavMesh.h>

namespace rocks::navigation {

// custom link 표 원소다(Docs/Design/Navigation 6.11절 ND46 — UE CustomNavLinksMap).
struct NavCustomLinkEntry {
    NavLinkId id;
    ObjectHandle link;
};

// subsystem custom link 표다(id 오름차순).
struct NavCustomLinkTable {
    NavCustomLinkTable() noexcept : entries(NavigationAllocator()) {
    }

    Array<NavCustomLinkEntry> entries;
};

// id의 entries 자리(같거나 큰 첫 원소)다.
inline usize CustomLinkSlot(const NavCustomLinkTable& table, NavLinkId id) noexcept {
    usize low = 0;
    usize high = table.entries.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (table.entries[middle].id < id) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low;
}

// id의 원소다(없으면 null).
inline const NavCustomLinkEntry* FindCustomLinkEntry(const NavCustomLinkTable& table,
                                                     NavLinkId id) noexcept {
    const usize slot = CustomLinkSlot(table, id);
    return slot < table.entries.Size() && table.entries[slot].id == id ? &table.entries[slot]
                                                                       : nullptr;
}

// smart link 다각형 하나에 칠할 값이다.
struct NavLinkPaint {
    uint8 area = 0;
    uint16 flags = 0;
};

// tile의 smart link(userId != 0) off-mesh 다각형을 resolve(NavLinkId) → NavLinkPaint 값으로
// 칠한다(6.11절 ND47·ND48 — UE updateOffMeshConnectionByUserId). only가 0이 아니면 그 id만
// 칠한다. 값이 바뀐 다각형 수를 돌려준다.
template <class Resolve>
uint32 PaintTileCustomLinks(dtNavMesh& mesh, const dtMeshTile& tile, NavLinkId only,
                            Resolve&& resolve) noexcept {
    if (tile.header == nullptr) {
        return 0;
    }

    uint32 changed = 0;
    const dtPolyRef base = mesh.getPolyRefBase(&tile);
    for (int i = 0; i < tile.header->offMeshConCount; ++i) {
        const dtOffMeshConnection& con = tile.offMeshCons[i];
        if (con.userId == 0 || (only.IsValid() && con.userId != only.value) ||
            static_cast<int>(con.poly) >= tile.header->polyCount) {
            continue;
        }

        const NavLinkPaint paint = resolve(NavLinkId{con.userId});
        const dtPoly& poly = tile.polys[con.poly];
        if (poly.getArea() == paint.area && poly.flags == paint.flags) {
            continue;
        }

        const dtPolyRef ref = base | static_cast<dtPolyRef>(con.poly);
        (void)mesh.setPolyArea(ref, paint.area);
        (void)mesh.setPolyFlags(ref, paint.flags);
        ++changed;
    }

    return changed;
}

} // namespace rocks::navigation
