// 고른 지형 Actor의 크기와 수(Docs/Design/Terrain 9.8.5절).
#include "TerrainProxyInformation.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>

namespace rocks {

namespace {

// Actor 하나의 component 수와 칸의 범위다(양 끝 포함).
struct ProxyExtent {
    int32 count = 0;
    IntVec2 low;
    IntVec2 high;

    void Add(IntVec2 key) noexcept {
        low = count == 0 ? key : IntVec2(math::Min(low.x, key.x), math::Min(low.y, key.y));
        high = count == 0 ? key : IntVec2(math::Max(high.x, key.x), math::Max(high.y, key.y));
        ++count;
    }

    IntVec2 Vertices(int32 componentQuads) const noexcept {
        return count == 0 ? IntVec2{}
                          : IntVec2((high.x - low.x + 1) * componentQuads + 1,
                                    (high.y - low.y + 1) * componentQuads + 1);
    }
};

} // namespace

Optional<TerrainProxyInformation>
ReadTerrainProxyInformation(const TerrainInfo& info, Span<const ObjectHandle> proxies) noexcept {
    Array<ObjectHandle> components(TerrainAllocator());
    Array<ProxyExtent> extents(TerrainAllocator());
    HashMap<ObjectHandle, usize> indices(TerrainAllocator());
    if (!info.ComponentsInRowMajorOrder(components)) {
        return {};
    }

    // 주인만 골랐을 때만 주인을 센다.
    for (const ObjectHandle proxy : proxies) {
        if (proxy != info.Owner() &&
            (!indices.Insert(proxy, extents.Size()) || !extents.TryPushBack(ProxyExtent{}))) {
            return {};
        }
    }

    if (extents.IsEmpty() &&
        (!indices.Insert(info.Owner(), 0) || !extents.TryPushBack(ProxyExtent{}))) {
        return {};
    }

    ProxyExtent overall;
    for (const ObjectHandle component : components) {
        const Optional<IntVec2> key = info.ComponentKey(component);
        if (!key) {
            continue;
        }

        overall.Add(*key);
        if (const usize* index = indices.Find(info.ComponentProxy(*key))) {
            extents[*index].Add(*key);
        }
    }

    const int32 quads = info.ComponentSizeQuads();
    TerrainProxyInformation shown;
    shown.componentVertices = quads + 1;
    shown.numSubsections = info.NumSubsections();
    shown.regionCount = static_cast<int32>(info.RegionCount());
    shown.totalComponentCount = overall.count;
    shown.overallResolution = overall.Vertices(quads);
    shown.componentCount = extents[0].count;
    shown.resolution = extents[0].Vertices(quads);
    for (const ProxyExtent& extent : extents) {
        if (shown.componentCount && extent.count != *shown.componentCount) {
            shown.componentCount.Reset();
        }

        if (shown.resolution && extent.Vertices(quads) != *shown.resolution) {
            shown.resolution.Reset();
        }
    }

    return shown;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
