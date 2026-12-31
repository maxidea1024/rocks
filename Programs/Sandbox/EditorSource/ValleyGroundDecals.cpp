#include "ValleyGroundDecals.h"

#include "ValleyFiles.h"

#include <Core/Memory/SystemAllocator.h>
#include <Object/SoftObjectRef.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Environment/DecalComponent.generated.h>
#include <World/Environment/DecalComponent.h>
#include <World/World.h>

namespace sandbox {

using namespace rocks;

namespace {

// 화면에서 이보다 작아지면 옅어진다(엔진의 기본값은 0.01). 비행하는 카메라가 스치는 데칼은 몇
// 천이고 멀리서는 보이지 않는다.
constexpr float SmallestOnScreen = 0.02f;

} // namespace

Result<void> SpawnValleyDecals(World& world, AssetId material,
                               Span<const ValleyDecal> decals) noexcept {
    SystemAllocator allocator;
    SoftObjectRef<Object> reference(allocator);
    reference.asset = material;
    for (const ValleyDecal& decal : decals) {
        auto actor = world.SpawnActorDeferred<Actor>(SpawnParams::At(Transform::Identity()));
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        auto component = world.AddComponent<DecalComponent>(actor.Value());
        if (!component) {
            return Result<void>::Failure(component.Error());
        }

        auto set = world.With<DecalComponent>(
            component.Value(), [&](DecalComponent& value) noexcept -> Result<void> {
                value.SetMobility(ComponentMobility::Static);
                if (auto sized = value.SetDecalSize(decal.size); !sized) {
                    return sized;
                }

                if (auto tinted = value.SetDecalColor(decal.tint); !tinted) {
                    return tinted;
                }

                if (auto fades = value.SetFadeScreenSize(SmallestOnScreen); !fades) {
                    return fades;
                }

                if (auto placed = value.SetRelativeTransform(decal.place); !placed) {
                    return placed;
                }

                return value.SetMaterial(reference);
            });
        if (!set) {
            return set;
        }

        if (auto finished = world.FinishSpawning(actor.Value()); !finished) {
            return finished;
        }
    }

    return Result<void>::Success();
}

} // namespace sandbox
