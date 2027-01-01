#include <Renderer/VirtualShadowInvalidation.h>

#include <Core/Math/MathUtility.h>
#include <Renderer/VirtualShadowCasters.h>
#include <Renderer/VirtualShadowCoarsePages.h>
#include <Task/ParallelFor.h>

namespace rocks::render {

namespace virtual_shadow_invalidation {

// 상자 하나를 맵 수십 개와 견준다.
constexpr usize MinBatchChanges = 256;

// 광원의 맵 가운데 동적 층만 버려도 뜻이 있는 것이다.
uint32 DynamicMapsOf(Span<const VirtualShadowMap> maps) noexcept {
    uint32 wanted = 0;
    for (usize index = 0; index < maps.Size(); ++index) {
        // 받는 곳 mask로 거르는 맵의 동적 층은 프레임마다 새로 그린다.
        wanted |= CullsByVirtualShadowMask(maps[index]) ? 0u : 1u << index;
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

bool AnyFillsHole(Span<const VirtualShadowChange> changes) noexcept {
    for (const VirtualShadowChange& change : changes) {
        if (change.fillsHole) {
            return true;
        }
    }

    return false;
}

// 광원 하나의 맵 전체를 버리는 것을 더한다.
Result<void> AppendWholeMaps(Span<const VirtualShadowMap> maps,
                             const VirtualShadowInvalidationLight& light, bool touchesStatic,
                             Array<VirtualShadowInvalidation>& out) noexcept {
    VirtualShadowInvalidation whole;
    whole.firstMap = light.firstMap;
    whole.maps = touchesStatic ? AllMapsOf(light.mapCount)
                               : DynamicMapsOf(maps.Slice(light.firstMap, light.mapCount));
    whole.touchesStatic = touchesStatic;
    whole.wholeMaps = true;
    return whole.maps != 0 ? out.TryPushBack(whole) : Result<void>::Success();
}

// 목록이 넘쳤다. 모든 광원의 맵 전체를 버린다. 변화를 미루는 광원은 빠진 물체가 있을 때만 버리고,
// 아니면 미룬다.
Result<void> AppendAllLights(Span<const VirtualShadowMap> maps,
                             Span<const VirtualShadowInvalidationLight> lights, bool fillsHoles,
                             Array<VirtualShadowInvalidation>& out,
                             Array<uint32>& deferred) noexcept {
    for (usize number = 0; number < lights.Size(); ++number) {
        const bool waits = lights[number].frozen && !fillsHoles;
        if (auto pushed = waits ? deferred.TryPushBack(static_cast<uint32>(number))
                                : AppendWholeMaps(maps, lights[number], true, out);
            !pushed) {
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
                                              Array<VirtualShadowInvalidation>& out,
                                              Array<uint32>& deferred) noexcept {
    using namespace virtual_shadow_invalidation;
    const usize first = out.Size();
    for (const VirtualShadowInvalidationLight& light : lights) {
        if (light.redraws) {
            if (auto added = AppendWholeMaps(maps, light, true, out); !added) {
                return added;
            }
        }
    }

    if (changes.IsEmpty()) {
        return Result<void>::Success();
    }

    const usize firstDeferred = deferred.Size();
    Allocator& allocator = out.GetAllocator();
    // 정적 층에 닿는 것은 out에 바로 넣고, 동적 층만 닿는 것은 따로 모아 뒤에 넣는다.
    Array<VirtualShadowInvalidation> moving(allocator);
    Array<uint32> touched(allocator);
    if (auto sized = touched.TryResize(changes.Size()); !sized) {
        return sized;
    }

    bool movingOverflows = false;
    for (usize number = 0; number < lights.Size(); ++number) {
        const VirtualShadowInvalidationLight& light = lights[number];
        if (light.redraws) {
            continue;
        }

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

        bool waits = false;
        for (usize index = 0; index < changes.Size(); ++index) {
            const VirtualShadowChange& change = changes[index];
            if (touched[index] == 0) {
                continue;
            }

            if (light.frozen && !change.fillsHole) {
                waits = true;
                continue;
            }

            // 미루는 광원의 상자는 두 층을 함께 버리므로 넘쳐도 빼지 않는다.
            const bool fixes = change.touchesStatic || light.frozen;
            if (!fixes && movingOverflows) {
                continue;
            }

            Array<VirtualShadowInvalidation>& target = fixes ? out : moving;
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

                if (auto trimmed = deferred.TryResize(firstDeferred); !trimmed) {
                    return trimmed;
                }

                return AppendAllLights(maps, lights, AnyFillsHole(changes), out, deferred);
            }

            movingOverflows = fixed + moving.Size() > VirtualShadowMaxInvalidations;
        }

        if (waits) {
            if (auto pushed = deferred.TryPushBack(static_cast<uint32>(number)); !pushed) {
                return pushed;
            }
        }
    }

    if (!movingOverflows) {
        return out.TryAppend(moving.View());
    }

    for (const VirtualShadowInvalidationLight& light : lights) {
        if (light.frozen || light.redraws) {
            continue;
        }

        if (auto added = AppendWholeMaps(maps, light, false, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
