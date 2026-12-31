#include <Renderer/VirtualShadowInvalidation.h>

#include <Core/Math/MathUtility.h>
#include <Renderer/VirtualShadowCasters.h>
#include <Renderer/VirtualShadowCoarsePages.h>
#include <Shared/VirtualShadowPageLayout.h>
#include <Task/ParallelFor.h>

namespace rocks::render {

namespace virtual_shadow_invalidation {

// 상자 하나를 맵 수십 개와 견준다.
constexpr usize MinBatchChanges = 256;

// 광원의 맵 가운데 동적 층만 버려도 뜻이 있는 것이다.
uint32 DynamicMapsOf(Span<const VirtualShadowMap> maps) noexcept {
    uint32 wanted = 0;
    for (usize index = 0; index < maps.Size(); ++index) {
        const bool cached = maps[index].mask == virtual_shadow_layout::VirtualShadowNone ||
                            HasVirtualShadowCoarsePages(maps[index]);
        wanted |= cached ? 1u << index : 0u;
    }

    return wanted;
}

uint32 AllMapsOf(uint32 mapCount) noexcept {
    return static_cast<uint32>((uint64{1} << mapCount) - 1);
}

bool Applies(const VirtualShadowChange& change,
             const VirtualShadowInvalidationLight& light) noexcept {
    return light.viewSlot == NoVirtualShadowViewSlot ? change.localLights
                                                     : (change.views >> light.viewSlot & 1u) != 0;
}

// 광원마다 맵 전체를 버리는 것 하나를 더한다.
Result<void> AppendWholeMaps(Span<const VirtualShadowMap> maps,
                             Span<const VirtualShadowInvalidationLight> lights, bool touchesStatic,
                             Array<VirtualShadowInvalidation>& out) noexcept {
    for (const VirtualShadowInvalidationLight& light : lights) {
        VirtualShadowInvalidation whole;
        whole.firstMap = light.firstMap;
        whole.maps = touchesStatic ? AllMapsOf(light.mapCount)
                                   : DynamicMapsOf(maps.Slice(light.firstMap, light.mapCount));
        whole.touchesStatic = touchesStatic;
        whole.wholeMaps = true;
        if (whole.maps == 0) {
            continue;
        }

        if (auto pushed = out.TryPushBack(whole); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace virtual_shadow_invalidation

Result<void> AppendVirtualShadowInvalidations(Span<const VirtualShadowMap> maps,
                                              Span<const VirtualShadowInvalidationLight> lights,
                                              Span<const VirtualShadowChange> changes,
                                              WorkerScheduler& scheduler,
                                              Array<VirtualShadowInvalidation>& out) noexcept {
    using namespace virtual_shadow_invalidation;
    if (changes.IsEmpty()) {
        return Result<void>::Success();
    }

    const usize first = out.Size();
    Allocator& allocator = out.GetAllocator();
    // 정적 층에 닿는 것은 out에 바로 넣고, 동적 층만 닿는 것은 따로 모아 뒤에 넣는다.
    Array<VirtualShadowInvalidation> moving(allocator);
    Array<uint32> touched(allocator);
    if (auto sized = touched.TryResize(changes.Size()); !sized) {
        return sized;
    }

    bool movingOverflows = false;
    for (const VirtualShadowInvalidationLight& light : lights) {
        const Span<const VirtualShadowMap> lightMaps = maps.Slice(light.firstMap, light.mapCount);
        const uint32 dynamicMaps = DynamicMapsOf(lightMaps);
        const auto visit = [&](usize begin, usize end) noexcept {
            for (usize index = begin; index < end; ++index) {
                const VirtualShadowChange& change = changes[index];
                touched[index] = 0;
                if (!Applies(change, light)) {
                    continue;
                }

                const uint32 found =
                    change.unbounded
                        ? AllMapsOf(light.mapCount)
                        : VirtualShadowMapsTouching(lightMaps, change.center,
                                                    Vec3d(static_cast<double>(change.extent.x),
                                                          static_cast<double>(change.extent.y),
                                                          static_cast<double>(change.extent.z))
                                                        .Length());
                touched[index] = change.touchesStatic ? found : found & dynamicMaps;
            }
        };
        ParallelForOptions options;
        options.minBatchSize = MinBatchChanges;
        if (auto done = ParallelFor(scheduler, allocator, changes.Size(), visit, options); !done) {
            return done;
        }

        for (usize index = 0; index < changes.Size(); ++index) {
            const VirtualShadowChange& change = changes[index];
            if (touched[index] == 0 || (!change.touchesStatic && movingOverflows)) {
                continue;
            }

            Array<VirtualShadowInvalidation>& target = change.touchesStatic ? out : moving;
            if (auto pushed = target.TryPushBack(VirtualShadowInvalidation{
                    change.center, change.extent, light.firstMap, touched[index],
                    change.touchesStatic, change.unbounded});
                !pushed) {
                return pushed;
            }

            const usize fixed = out.Size() - first;
            if (fixed > VirtualShadowMaxInvalidations) {
                if (auto trimmed = out.TryResize(first); !trimmed) {
                    return trimmed;
                }

                return AppendWholeMaps(maps, lights, true, out);
            }

            movingOverflows = fixed + moving.Size() > VirtualShadowMaxInvalidations;
        }
    }

    return movingOverflows ? AppendWholeMaps(maps, lights, false, out)
                           : out.TryAppend(moving.View());
}

} // namespace rocks::render
