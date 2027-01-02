#include "PlantInteractionNode.h"

#include "PlantNodeMeshes.h"
#include "PlantNodeWorks.h"

#include <Core/Move.h>
#include <PlantGraph/Nodes/PlantInteractionSettings.generated.h>

namespace rocks::plant {

Result<void> PlantInteractionWork::Load(const PlantSettingsSource& source) noexcept {
    PlantInteractionSettings settings(source.allocator);
    if (auto loaded = LoadPlantSettings(source, settings); !loaded) {
        return loaded;
    }

    PlantNodeMeshes meshes(source);
    for (const PlantColliderSettings& collider : settings.colliders) {
        // 메시를 아직 고르지 않은 줄은 없는 것으로 본다.
        if (collider.mesh.IsNull()) {
            continue;
        }

        SharedPtr<const PlantSourceMesh> mesh;
        if (auto taken = meshes.Take(collider.mesh, mesh); !taken) {
            return taken;
        }

        if (auto added = meshes_.TryPushBack(Move(mesh)); !added) {
            return added;
        }

        PlantCollider made;
        made.placement = collider.placement.ToTransform3d();
        made.mode = collider.mode;
        made.smoothness = static_cast<uint32>(collider.smoothness);
        made.smoothnessStrength = collider.smoothnessStrength;
        if (auto added = colliders_.TryPushBack(made); !added) {
            return added;
        }
    }

    return meshes.Finish(outsideHash_);
}

Result<PlantValue> PlantInteractionWork::Run(PlantNodeCall& call) const noexcept {
    using Out = Result<PlantValue>;
    PlantSkeleton skeleton(call.allocator);
    if (auto copied = skeleton.CopyFrom(call.inputs[0].value.Skeleton()); !copied) {
        return Out::Failure(copied.Error());
    }

    Array<PlantCollider> colliders(call.allocator);
    if (auto copied = colliders.TryAppend(colliders_.View()); !copied) {
        return Out::Failure(copied.Error());
    }

    for (usize index = 0; index < colliders.Size(); ++index) {
        auto opened = meshes_[index]->Open();
        if (!opened) {
            return Out::Failure(opened.Error());
        }

        colliders[index].mesh = opened.Value();
    }

    if (auto done = InteractWithColliders(colliders.View(), skeleton, call.cancel); !done) {
        return Out::Failure(done.Error());
    }

    return PlantValue::FromSkeleton(call.allocator, Move(skeleton), call.fault);
}

} // namespace rocks::plant
