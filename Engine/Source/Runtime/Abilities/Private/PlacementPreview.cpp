#include "PlacementPreview.h"

#include <Abilities/AbilitiesLog.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/MeshComponent.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks::detail {

namespace {

// 본뜨는 컴포넌트와 본뜬 것이다.
struct PreviewPart {
    ObjectHandle source{};
    ObjectHandle copy{};
};

// 만드는 동안 실패하면 없앤다. 놓을 물체는 늘 없앤다.
class TemporaryActor {
public:
    TemporaryActor(World& world, ObjectHandle actor) noexcept : world_(world), actor_(actor) {
    }

    ~TemporaryActor() {
        if (!actor_.IsNull()) {
            (void)world_.DestroyActor(actor_);
        }
    }

    TemporaryActor(const TemporaryActor&) = delete;
    TemporaryActor& operator=(const TemporaryActor&) = delete;

    void Keep() noexcept {
        actor_ = {};
    }

private:
    World& world_;
    ObjectHandle actor_;
};

template <class T>
bool IsA(World& world, ObjectHandle component) noexcept {
    return world.With<T>(component, [](const T&) noexcept {}).IsOk();
}

// source와 같은 종류의 빈 컴포넌트를 actor에 더한다. 메시가 아니면 자리만 있는 것이다.
Result<ObjectHandle> AddCopyOf(World& world, ObjectHandle actor, ObjectHandle source) noexcept {
    if (IsA<InstancedStaticMeshComponent>(world, source)) {
        return world.AddComponent<InstancedStaticMeshComponent>(actor);
    }

    if (IsA<StaticMeshComponent>(world, source)) {
        return world.AddComponent<StaticMeshComponent>(actor);
    }

    return IsA<SkinnedMeshComponent>(world, source)
               ? world.AddComponent<SkeletalMeshComponent>(actor)
               : world.AddComponent<SceneComponent>(actor);
}

// source와 part.copy가 모두 T이면 copy(from, to) → Result<void>를 부른다. T가 아니면 성공이다.
template <class T, class Copy>
Result<void> CopyAs(World& world, const PreviewPart& part, const Copy& copy) noexcept {
    if (!IsA<T>(world, part.source) || !IsA<T>(world, part.copy)) {
        return Result<void>::Success();
    }

    return world.With<T>(part.source, [&](const T& from) noexcept {
        return world.With<T>(part.copy, [&](T& to) noexcept { return copy(from, to); });
    });
}

Result<void> CopyInstances(const InstancedStaticMeshComponent& from,
                           InstancedStaticMeshComponent& to) noexcept {
    for (int32 index = 0; index < from.GetInstanceCount(); ++index) {
        const auto place = from.GetInstanceTransform(index);
        if (!place) {
            return Result<void>::Failure(place.Error());
        }

        if (const auto added = to.AddInstance(place.Value()); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> CopyLook(const MeshComponent& from, MeshComponent& to) noexcept {
    to.SetCastShadow(from.CastsShadow());
    to.SetGenerateOverlapEvents(false);
    to.SetCanEverAffectNavigation(false);
    for (usize slot = 0; slot < from.NumOverrideMaterials(); ++slot) {
        const int32 index = static_cast<int32>(slot);
        const SoftObjectRef<MaterialBase>* const material = from.OverrideMaterial(index);
        if (material == nullptr || material->IsNull()) {
            continue;
        }

        if (auto set = to.SetMaterial(index, *material); !set) {
            return set;
        }
    }

    return to.SetCollisionEnabled(CollisionEnabled::NoCollision);
}

Result<void> CopyPart(World& world, const PreviewPart& part) noexcept {
    // 메시보다 먼저 움직일 수 있게 한다.
    if (auto placed =
            CopyAs<SceneComponent>(world, part,
                                   [](const SceneComponent& from, SceneComponent& to) noexcept {
                                       to.SetMobility(ComponentMobility::Movable);
                                       to.SetVisibility(from.GetVisibleFlag());
                                       to.SetHiddenInGame(from.IsHiddenInGame());
                                       return to.SetRelativeTransform(from.RelativeTransform());
                                   });
        !placed) {
        return placed;
    }

    if (auto looked = CopyAs<MeshComponent>(world, part, &CopyLook); !looked) {
        return looked;
    }

    if (auto shaped = CopyAs<StaticMeshComponent>(
            world, part,
            [](const StaticMeshComponent& from, StaticMeshComponent& to) noexcept {
                return to.SetStaticMesh(from.GetStaticMesh());
            });
        !shaped) {
        return shaped;
    }

    if (auto added = CopyAs<InstancedStaticMeshComponent>(world, part, &CopyInstances); !added) {
        return added;
    }

    return CopyAs<SkinnedMeshComponent>(
        world, part, [](const SkinnedMeshComponent& from, SkinnedMeshComponent& to) noexcept {
            return to.SetSkinnedAsset(from.GetSkinnedAsset());
        });
}

// 부모가 같은 물체의 것이면 그것을 본뜬 것에 같은 socket으로, 아니면 root에 붙인다.
Result<void> AttachPart(World& world, const PreviewPart& part, Span<const PreviewPart> parts,
                        ObjectHandle root) noexcept {
    return world.With<SceneComponent>(part.source, [&](const SceneComponent& from) noexcept {
        ObjectHandle parent = root;
        for (const PreviewPart& other : parts) {
            if (other.source == from.Parent()) {
                parent = other.copy;
            }
        }

        const StringView socket = parent == root ? StringView() : from.AttachSocketName();
        return world.With<SceneComponent>(part.copy, [&](SceneComponent& to) noexcept {
            if (auto attached = to.AttachTo(parent, AttachmentRules{}, socket); !attached) {
                return attached;
            }

            return to.SetAbsolute(from.IsAbsoluteLocation(), from.IsAbsoluteRotation(),
                                  from.IsAbsoluteScale());
        });
    });
}

Result<void> CopyParts(World& world, ObjectHandle sample, ObjectHandle preview,
                       ObjectHandle root) noexcept {
    Array<PreviewPart> parts(world.Objects().ObjectAllocator());
    auto listed = world.With<Actor>(sample, [&](const Actor& actor) noexcept -> Result<void> {
        for (const ObjectHandle component : actor.Components()) {
            if (!IsA<SceneComponent>(world, component)) {
                continue;
            }

            if (auto added = parts.TryPushBack(PreviewPart{component, {}}); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    });
    if (!listed) {
        return listed;
    }

    for (PreviewPart& part : parts) {
        const auto added = AddCopyOf(world, preview, part.source);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        part.copy = added.Value();
        if (auto copied = CopyPart(world, part); !copied) {
            return copied;
        }
    }

    for (const PreviewPart& part : parts) {
        if (auto attached = AttachPart(world, part, parts.View(), root); !attached) {
            return attached;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<ObjectHandle> SpawnPlacementPreview(World& world, TypeId placed,
                                           ObjectHandle owner) noexcept {
    using Made = Result<ObjectHandle>;
    const auto sample = world.SpawnActorDeferred(placed);
    if (!sample) {
        return Made::Failure(sample.Error());
    }

    const TemporaryActor sampleGuard(world, sample.Value());
    SpawnParams params;
    params.owner = owner;
    const auto preview = world.SpawnActorDeferred<Actor>(params);
    if (!preview) {
        return Made::Failure(preview.Error());
    }

    TemporaryActor previewGuard(world, preview.Value());
    const auto root = world.AddComponent<SceneComponent>(preview.Value());
    if (!root) {
        return Made::Failure(root.Error());
    }

    if (auto rooted = world.With<Actor>(preview.Value(),
                                        [&](Actor& actor) noexcept -> Result<void> {
                                            if (auto off = actor.SetActorEnableCollision(false);
                                                !off) {
                                                return off;
                                            }

                                            return actor.SetRootComponent(root.Value());
                                        });
        !rooted) {
        return Made::Failure(rooted.Error());
    }

    if (auto copied = CopyParts(world, sample.Value(), preview.Value(), root.Value()); !copied) {
        return Made::Failure(copied.Error());
    }

    if (auto finished = world.FinishSpawning(preview.Value()); !finished) {
        return Made::Failure(finished.Error());
    }

    previewGuard.Keep();
    return Made::Success(preview.Value());
}

void PaintPlacementPreview(World& world, ObjectHandle preview,
                           const SoftObjectRef<Object>& material) noexcept {
    Allocator& allocator = world.Objects().ObjectAllocator();
    SoftObjectRef<MaterialBase> wanted(allocator);
    Array<ObjectHandle> components(allocator);
    auto prepared = wanted.TryAssign(material.asset, material.objectPath.View());
    if (prepared) {
        prepared = world.With<Actor>(preview, [&](const Actor& actor) noexcept {
            return components.TryAppend(actor.Components());
        });
    }

    for (const ObjectHandle component : components) {
        if (!prepared) {
            break;
        }

        if (!IsA<MeshComponent>(world, component)) {
            continue;
        }

        prepared = world.With<MeshComponent>(component, [&](MeshComponent& mesh) noexcept {
            const usize slots =
                math::Min(mesh.NumMaterials(), static_cast<usize>(ComponentMaterialSlotCount));
            for (usize slot = 0; slot < slots; ++slot) {
                const int32 index = static_cast<int32>(slot);
                const SoftObjectRef<MaterialBase>* const used = mesh.OverrideMaterial(index);
                if (used != nullptr && *used == wanted) {
                    continue;
                }

                if (auto set = mesh.SetMaterial(index, wanted); !set) {
                    return set;
                }
            }

            return Result<void>::Success();
        });
    }

    if (!prepared) {
        Log::Warning(LogAbilities, "A placement preview could not use material {Material}: {Error}",
                     material.asset, ErrorCodeName(prepared.Error()));
    }
}

} // namespace rocks::detail
