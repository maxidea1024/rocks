#include <Ignis/FindBakedObjectTexelMark.h>

#include <Core/Memory/SystemAllocator.h>
#include <RenderData/RenderLightmapTexelMark.h>
#include <StaticLightingWorld/ComponentLightBakeKey.h>

namespace rocks {

namespace find_baked_object_texel_mark_cpp {

using ignis::LightmapTexelMark;
using render::RenderLightmapTexelMark;

// 편집기가 상태를 그대로 렌더러에 넘긴다.
static_assert(static_cast<uint8>(LightmapTexelMark::Outside) ==
              static_cast<uint8>(RenderLightmapTexelMark::Outside));
static_assert(static_cast<uint8>(LightmapTexelMark::Empty) ==
              static_cast<uint8>(RenderLightmapTexelMark::Empty));
static_assert(static_cast<uint8>(LightmapTexelMark::Valid) ==
              static_cast<uint8>(RenderLightmapTexelMark::Valid));
static_assert(static_cast<uint8>(LightmapTexelMark::Invalid) ==
              static_cast<uint8>(RenderLightmapTexelMark::Invalid));
static_assert(static_cast<uint8>(LightmapTexelMark::Border) ==
              static_cast<uint8>(RenderLightmapTexelMark::Border));
static_assert(static_cast<uint8>(LightmapTexelMark::Unknown) ==
              static_cast<uint8>(RenderLightmapTexelMark::Unknown));
static_assert(ignis::LightmapTexelMarkCount == render::RenderLightmapTexelMarkCount);

} // namespace find_baked_object_texel_mark_cpp

ignis::LightmapTexelMark FindBakedObjectTexelMark(World& world,
                                                  const ignis::LightmapTexelMarkSet& marks,
                                                  ObjectHandle component) noexcept {
    if (marks.objects.IsEmpty()) {
        return ignis::LightmapTexelMark::Outside;
    }

    SystemAllocator allocator;
    auto key = MakeLightBakeKey(world, allocator, component);
    if (!key) {
        return ignis::LightmapTexelMark::Outside;
    }

    // (key, lod) 오름차순이라 처음 만나는 것이 가장 앞 LOD다.
    usize first = 0;
    usize last = marks.objects.Size();
    while (first < last) {
        const usize middle = first + (last - first) / 2;
        if (LightBakeKeyLess(marks.objects[middle].key, key.Value())) {
            first = middle + 1;
        } else {
            last = middle;
        }
    }

    const bool isFound = first < marks.objects.Size() && marks.objects[first].key == key.Value();
    return isFound ? marks.objects[first].Mark() : ignis::LightmapTexelMark::Outside;
}

} // namespace rocks
