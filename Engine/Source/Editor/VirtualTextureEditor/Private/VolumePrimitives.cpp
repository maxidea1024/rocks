// 가상 텍스처에 그리는 물체를 찾는 일(Docs/Design/VirtualTexture 9.1.1절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ComponentMeasure.h"
#include "VolumePrimitives.h"

#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <Object/NativeClass.h>
#include <Object/SoftObjectRef.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <World/Actor.generated.h>
#include <World/LevelStrip.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/World.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>

namespace rocks::editor {

namespace {

bool HoldsTexture(Span<const SoftObjectRef<Object>> textures, AssetId texture) noexcept {
    for (const SoftObjectRef<Object>& held : textures) {
        if (held.asset == texture) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<void> CollectActorPrimitives(World& world, const VolumeSources& sources, ObjectHandle actor,
                                    Array<ObjectHandle>& components,
                                    Array<ObjectHandle>& out) noexcept {
    bool takesAll = actor == sources.alignActor;
    // 지형 component의 목록은 proxy가 가진다.
    bool terrainDraws = false;
    auto isTerrain = IsWorldObjectOf(world, actor, ObjectTypeIdOf<TerrainProxy>());
    if (!isTerrain) {
        return Result<void>::Failure(isTerrain.Error());
    }

    if (isTerrain.Value()) {
        auto read = world.With<TerrainProxy>(actor, [&](TerrainProxy& proxy) noexcept {
            takesAll =
                takesAll || (sources.alignTerrain && *sources.alignTerrain == proxy.terrainGuid);
            terrainDraws = HoldsTexture(proxy.virtualTextures.View(), sources.texture);
            return Result<void>::Success();
        });
        if (!read) {
            return read;
        }
    }

    components.Clear();
    auto listed = world.With<Actor>(
        actor, [&](Actor& owner) noexcept { return components.TryAppend(owner.Components()); });
    if (!listed) {
        return listed;
    }

    for (const ObjectHandle component : components) {
        if (component.IsNull()) {
            continue;
        }

        auto isPrimitive = IsWorldObjectOf(world, component, ObjectTypeIdOf<PrimitiveComponent>());
        auto isTerrainPart = IsWorldObjectOf(world, component, ObjectTypeIdOf<TerrainComponent>());
        auto isEditorOnly = IsUnderEditorOnlyClass(world.Objects(), world.Access(), component);
        if (!isPrimitive || !isTerrainPart || !isEditorOnly) {
            return Result<void>::Failure(!isPrimitive     ? isPrimitive.Error()
                                         : !isTerrainPart ? isTerrainPart.Error()
                                                          : isEditorOnly.Error());
        }

        if (!isPrimitive.Value() || isEditorOnly.Value()) {
            continue;
        }

        auto isTaken =
            world.With<PrimitiveComponent>(component, [&](PrimitiveComponent& primitive) noexcept {
                const bool draws = isTerrainPart.Value()
                                       ? terrainDraws
                                       : HoldsTexture(primitive.VirtualTextures(), sources.texture);
                return Result<bool>::Success(primitive.IsRegistered() && (takesAll || draws));
            });
        if (!isTaken) {
            return Result<void>::Failure(isTaken.Error());
        }

        if (isTaken.Value()) {
            if (auto pushed = out.TryPushBack(component); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<bool> CanDrawToVirtualTexture(World& world, ObjectHandle primitive) noexcept {
    auto isTerrain = IsWorldObjectOf(world, primitive, ObjectTypeIdOf<TerrainComponent>());
    if (!isTerrain || isTerrain.Value()) {
        return isTerrain;
    }

    auto isMesh = IsWorldObjectOf(world, primitive, ObjectTypeIdOf<MeshComponent>());
    if (!isMesh || !isMesh.Value()) {
        return isMesh;
    }

    auto isSkinned = IsWorldObjectOf(world, primitive, ObjectTypeIdOf<SkinnedMeshComponent>());
    return isSkinned ? Result<bool>::Success(!isSkinned.Value()) : Move(isSkinned);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
