// 가상 텍스처 볼륨의 범위 맞추기(Docs/Design/VirtualTexture 9.1.1절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ComponentMeasure.h"
#include "EditedVirtualTexture.h"
#include "RelativeTransformEdit.h"
#include "VirtualTextureEditorAllocator.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Shapes.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <LevelAssetsEditor/AssetBoundsReader.h>
#include <Object/NativeClass.h>
#include <Object/ObjectAccessContext.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <VirtualTextureEditor/VirtualTextureTerrainFit.h>
#include <VirtualTextureEditor/VirtualTextureVolumeBounds.h>
#include <World/Actor.generated.h>
#include <World/EntityRef.h>
#include <World/LevelStrip.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/VirtualTextureVolumeComponent.generated.h>
#include <WorldIntegration/Components/VirtualTextureVolumeComponent.h>

namespace rocks::editor {

namespace {

using VolumeFitResult = Result<VirtualTextureVolumeFit>;

// 평평한 범위의 위아래에 더하는 길이(cm)다. 두께가 0이면 아무것도 그려지지 않는다.
constexpr double VolumeFlatPadding = 0.5;

// 볼륨에서 읽은 값이다.
struct VolumeRequest {
    VolumeRequest() noexcept : align(VirtualTextureEditorAllocator()) {
    }

    AssetId texture;
    EntityRef align;
    bool hasAlign = false;
    bool snapsToTerrain = false;
    double expand = 0.0;
    Quatd rotation;
    Vec3d location;
};

// 맞출 지형이다. 지형이 아니면 비어 있다.
struct VolumeTerrain {
    Guid guid;
    // 정점 공간 → 월드다.
    Transform frame;
    IntVec2 quadCount;
};

// 범위에 넣을 것을 모으는 기준이다.
struct VolumeSources {
    AssetId texture;
    ObjectHandle alignActor;
    Optional<Guid> alignTerrain;
};

Result<VolumeRequest> ReadVolumeRequest(World& world, ObjectHandle volume) noexcept {
    return world.With<VirtualTextureVolumeComponent>(
        volume, [](VirtualTextureVolumeComponent& component) noexcept -> Result<VolumeRequest> {
            auto align = component.BoundsAlignActor().ToRef(VirtualTextureEditorAllocator());
            if (!align) {
                return Result<VolumeRequest>::Failure(align.Error());
            }

            VolumeRequest request;
            request.texture = component.VirtualTexture().asset;
            request.align = Move(align.Value());
            request.hasAlign = !component.BoundsAlignActor().IsNull();
            request.snapsToTerrain = component.SnapsBoundsToTerrain();
            request.expand = math::Max(static_cast<double>(component.ExpandBounds()), 0.0);
            request.rotation = component.WorldQuaternion();
            request.location = component.WorldLocation();
            return Result<VolumeRequest>::Success(Move(request));
        });
}

// actor가 지형의 proxy면 그 지형을 찾는다. 등록된 component가 없는 지형은 맞출 칸이 없으므로 비어
// 있다.
Result<Optional<VolumeTerrain>> FindAlignTerrain(World& world, ObjectHandle actor) noexcept {
    using FoundResult = Result<Optional<VolumeTerrain>>;
    ObjectAccessScope scope(world.Access());
    auto isTerrain = IsWorldObjectOf(world, actor, ObjectTypeIdOf<TerrainProxy>());
    if (!isTerrain) {
        return FoundResult::Failure(isTerrain.Error());
    }

    auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (!isTerrain.Value() || subsystem == nullptr) {
        return FoundResult::Success(Optional<VolumeTerrain>());
    }

    auto guid = world.With<TerrainProxy>(actor, [](TerrainProxy& proxy) noexcept {
        return Result<Guid>::Success(proxy.terrainGuid);
    });
    if (!guid) {
        return FoundResult::Failure(guid.Error());
    }

    const TerrainInfo* info = subsystem->FindInfo(guid.Value());
    const Optional<Transform> frame = subsystem->TerrainToWorld(guid.Value());
    IntVec2 first;
    IntVec2 last;
    if (info == nullptr || !frame || !info->ComponentBounds(first, last)) {
        return FoundResult::Success(Optional<VolumeTerrain>());
    }

    VolumeTerrain terrain;
    terrain.guid = guid.Value();
    terrain.frame = *frame;
    terrain.quadCount = IntVec2((last.x - first.x + 1) * info->ComponentSizeQuads(),
                                (last.y - first.y + 1) * info->ComponentSizeQuads());
    return FoundResult::Success(Optional<VolumeTerrain>(terrain));
}

bool HoldsTexture(Span<const SoftObjectRef<Object>> textures, AssetId texture) noexcept {
    for (const SoftObjectRef<Object>& held : textures) {
        if (held.asset == texture) {
            return true;
        }
    }

    return false;
}

// actor의 물체 가운데 범위에 넣을 것을 out에 더한다.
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

Result<void> CollectPrimitives(World& world, const VolumeSources& sources,
                               Array<ObjectHandle>& out) noexcept {
    ObjectAccessScope scope(world.Access());
    Array<ObjectHandle> actors(VirtualTextureEditorAllocator());
    auto listed = Result<void>::Success();
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (listed) {
            listed = actors.TryPushBack(actor);
        }
    });

    Array<ObjectHandle> components(VirtualTextureEditorAllocator());
    for (usize index = 0; listed && index < actors.Size(); ++index) {
        listed = CollectActorPrimitives(world, sources, actors[index], components, out);
    }

    return listed;
}

VolumeFitResult VolumeProblem(VirtualTextureVolumeFit& fit,
                              VirtualTextureVolumeProblem problem) noexcept {
    fit.problem = problem;
    return VolumeFitResult::Success(fit);
}

} // namespace

VolumeFitResult VirtualTextureVolumeBounds::Find(World& world, EditorPackageSet& packages,
                                                 ObjectHandle volume) noexcept {
    auto read = ReadVolumeRequest(world, volume);
    if (!read) {
        return VolumeFitResult::Failure(read.Error());
    }

    const VolumeRequest& request = read.Value();
    VirtualTextureVolumeFit fit;
    if (request.texture.IsNull()) {
        return VolumeProblem(fit, VirtualTextureVolumeProblem::NoTexture);
    }

    Transform frame(request.rotation, request.location, Vec3d::One());
    VolumeSources sources;
    sources.texture = request.texture;
    Optional<VolumeTerrain> terrain;
    if (request.hasAlign) {
        auto level = world.GetActorLevel(world.GetOwningActor(volume));
        if (!level) {
            return VolumeFitResult::Failure(level.Error());
        }

        sources.alignActor = world.GetOwningActor(world.Resolve(request.align, level.Value()));
        if (sources.alignActor.IsNull()) {
            return VolumeProblem(fit, VirtualTextureVolumeProblem::AlignActorMissing);
        }

        auto found = FindAlignTerrain(world, sources.alignActor);
        if (!found) {
            return VolumeFitResult::Failure(found.Error());
        }

        terrain = found.Value();
        auto root = world.With<Actor>(sources.alignActor, [](Actor& actor) noexcept {
            return Result<ObjectHandle>::Success(actor.RootComponent());
        });
        if (!root) {
            return VolumeFitResult::Failure(root.Error());
        }

        if (terrain) {
            sources.alignTerrain = terrain->guid;
            frame.rotation = terrain->frame.rotation;
        } else if (!root.Value().IsNull()) {
            auto turned = world.With<SceneComponent>(root.Value(), [](SceneComponent& at) noexcept {
                return Result<Quatd>::Success(at.WorldQuaternion());
            });
            if (!turned) {
                return VolumeFitResult::Failure(turned.Error());
            }

            frame.rotation = turned.Value();
        }
    }

    Array<ObjectHandle> primitives(VirtualTextureEditorAllocator());
    if (auto collected = CollectPrimitives(world, sources, primitives); !collected) {
        return VolumeFitResult::Failure(collected.Error());
    }

    auto toFrame = frame.ToMatrix().TryInverse();
    if (!toFrame) {
        return VolumeFitResult::Failure(toFrame.Error());
    }

    // 처음에는 아직 읽지 않은 메시를 모으고, 크기를 읽은 뒤 다시 센다. 읽는 동안에는 World 객체를
    // 빌리지 않는다.
    AssetBoundsReader reader(VirtualTextureEditorAllocator());
    if (auto gathered = MeasureComponents(world, primitives.View(), toFrame.Value(), reader);
        !gathered) {
        return VolumeFitResult::Failure(gathered.Error());
    }

    if (auto opened = reader.Read(packages, packages.Hooks()); !opened) {
        return VolumeFitResult::Failure(opened.Error());
    }

    fit.unreadMeshes = reader.FindMissing().count;
    auto measured = MeasureComponents(world, primitives.View(), toFrame.Value(), reader);
    if (!measured) {
        return VolumeFitResult::Failure(measured.Error());
    }

    Box<double> box = measured.Value();
    if (box.IsEmpty()) {
        return VolumeProblem(fit, VirtualTextureVolumeProblem::NothingToCover);
    }

    if (box.Size().x <= FlatBoundsSize || box.Size().y <= FlatBoundsSize) {
        return VolumeProblem(fit, VirtualTextureVolumeProblem::ZeroSize);
    }

    if (box.Size().z <= FlatBoundsSize) {
        box = box.ExpandedBy(Vec3d(0.0, 0.0, VolumeFlatPadding));
    }

    box = box.ExpandedBy(Vec3d::Splat(request.expand));
    Vec3d corner = box.min;
    Vec3d size = box.Size();
    if (request.snapsToTerrain && terrain) {
        const Vec3d& quad = terrain->frame.scale;
        if (quad.x == 0.0 || quad.y == 0.0) {
            return VolumeProblem(fit, VirtualTextureVolumeProblem::ZeroSize);
        }

        auto values = ReadEditedVirtualTexture(packages, request.texture);
        if (!values) {
            return VolumeProblem(fit, VirtualTextureVolumeProblem::TextureUnread);
        }

        const Vec3d origin =
            frame.rotation.UnrotateVector(terrain->frame.translation - frame.translation);
        const VirtualTextureTerrainFit snapped =
            FitVirtualTextureToTerrain(box,
                                       {.origin = Vec2d(origin.x, origin.y),
                                        .quadSize = Vec2d(quad.x, quad.y),
                                        .quadCount = terrain->quadCount},
                                       values.Value());
        corner = Vec3d(snapped.corner.x, snapped.corner.y, corner.z);
        size = Vec3d(snapped.size.x, snapped.size.y, size.z);
        fit.coversBounds = snapped.coversBounds;
        fit.hasTexelPerVertex = snapped.hasTexelPerVertex;
    }

    fit.world = Transform(frame.rotation, frame.TransformPoint(corner), size);
    auto relative = world.With<SceneComponent>(volume, [&](SceneComponent& scene) noexcept {
        return scene.TryRelativeTransformForWorld(fit.world);
    });
    if (!relative) {
        return VolumeProblem(fit, VirtualTextureVolumeProblem::ParentPlacement);
    }

    fit.relative = relative.Value();
    return VolumeFitResult::Success(fit);
}

VolumeFitResult VirtualTextureVolumeBounds::Set(World& world, EditorPackageSet& packages,
                                                ObjectHandle volume) noexcept {
    auto found = Find(world, packages, volume);
    if (!found || found.Value().problem != VirtualTextureVolumeProblem::None) {
        return found;
    }

    if (auto written = EditRelativeTransform(world, volume, found.Value().relative); !written) {
        return VolumeFitResult::Failure(written.Error());
    }

    return found;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
