// 내보낼 나무의 충돌을 쓴다(Docs/Design/Foliage 19.6절).
#include "PlantPhysicsWriter.h"

#include "PlantGraphExportLog.h"

#include <AssetRuntime/Package.generated.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Diagnostics/Log.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAssetValidation.h>

namespace rocks::plant {

namespace {

class CollisionHasher {
public:
    void Add(uint64 value) noexcept {
        AddBytes(&value, sizeof(value));
    }

    void Add(double value) noexcept {
        AddBytes(&value, sizeof(value));
    }

    void Add(StringView text) noexcept {
        Add(static_cast<uint64>(text.ByteCount()));
        AddBytes(text.Data(), text.ByteCount());
    }

    void Add(const SimpleCollision& collision) noexcept {
        // 캡슐이 아닌 형상은 만들지 않으므로 수만 달라도 고친 것이다.
        Add(static_cast<uint64>(collision.ElementCount()));
        Add(static_cast<uint64>(collision.capsules.Size()));
        for (const CollisionCapsule& capsule : collision.capsules) {
            Add(capsule.center.x);
            Add(capsule.center.y);
            Add(capsule.center.z);
            Add(capsule.rotation.pitch);
            Add(capsule.rotation.yaw);
            Add(capsule.rotation.roll);
            Add(static_cast<double>(capsule.radius));
            Add(static_cast<double>(capsule.length));
            Add(static_cast<uint64>(capsule.collisionEnabled));
        }
    }

    ContentHash Finish() noexcept {
        return hasher_.Finish();
    }

private:
    void AddBytes(const void* data, usize size) noexcept {
        hasher_.Update(Span<const uint8>(static_cast<const uint8*>(data), size));
    }

    ContentHasher hasher_;
};

Result<void> AddBodies(const PlantExportDraft& draft, ObjectRegistry& registry,
                       const ObjectAccessContext& access, ObjectHandle physics,
                       PhysicsAsset& asset) noexcept {
    Allocator& allocator = registry.ObjectAllocator();
    Array<bool> hasBody(allocator);
    if (auto sized = hasBody.TryResize(draft.bones.Size()); !sized) {
        return sized;
    }

    for (const PlantExportCapsule& capsule : draft.capsules) {
        hasBody[capsule.bone] = true;
    }

    for (uint32 bone = 0; bone < draft.bones.Size(); ++bone) {
        if (!hasBody[bone]) {
            continue;
        }

        auto name = registry.Names()->TryIntern(draft.bones[bone].name.View());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        auto added = registry.AddElement(access, physics, asset.bodies);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        PhysicsAssetBody& body = asset.bodies[added.Value()];
        body.boneName = name.Value();
        body.physicsType = BodyPhysicsType::Kinematic;
        if (auto filled = AddPlantCapsules(draft, bone, body.geometry); !filled) {
            return filled;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> AddPlantCapsules(const PlantExportDraft& draft, uint32 bone,
                              SimpleCollision& collision) noexcept {
    for (const PlantExportCapsule& capsule : draft.capsules) {
        if (capsule.bone != bone) {
            continue;
        }

        auto rotation = Rotator<double>::TryFromQuaternion(Quatd(capsule.rotation));
        if (!rotation) {
            return Result<void>::Failure(rotation.Error());
        }

        CollisionCapsule shape;
        shape.center = Vec3d(capsule.center);
        shape.rotation = rotation.Value();
        shape.radius = capsule.radius;
        shape.length = capsule.length;
        if (auto added = collision.capsules.TryPushBack(shape); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> WritePlantPhysics(const PlantExportDraft& draft, StringView path,
                               ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle physics) noexcept {
    auto outermost = registry.GetOutermost(access, physics);
    if (!outermost) {
        return Result<void>::Failure(outermost.Error());
    }

    auto borrowedPackage = registry.Resolve<Package>(access, outermost.Value());
    if (!borrowedPackage) {
        return Result<void>::Failure(borrowedPackage.Error());
    }

    auto package = borrowedPackage.Value().Get();
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    auto borrowed = registry.ResolveForWrite<PhysicsAsset>(access, physics);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    PhysicsAsset& asset = *value.Value();
    if (auto cleared = registry.ClearElements(access, physics, asset.bodies); !cleared) {
        return cleared;
    }

    // 몸의 번호를 적는 것이라 몸을 바꾸면 엉뚱한 것을 가리킨다.
    asset.constraints.Clear();
    asset.collisionDisabledPairs.Clear();
    asset.cookedFormat = CookedShapeFormat{};
    if (auto added = AddBodies(draft, registry, access, physics, asset); !added) {
        return added;
    }

    PhysicsAssetDiagnostic failure;
    auto valid =
        ValidatePhysicsAsset(asset, *package.Value(), registry.ObjectAllocator(), &failure);
    if (!valid) {
        Log::Error(LogPlantExport, "{Path}: the physics asset is not valid: {Issue} at {Index}",
                   path, PhysicsAssetIssueName(failure.issue), failure.index);
    }

    return valid;
}

ContentHash HashPlantCollision(const SimpleCollision& collision) noexcept {
    if (collision.ElementCount() == 0) {
        return {};
    }

    CollisionHasher hasher;
    hasher.Add(collision);
    return hasher.Finish();
}

Result<ContentHash> HashPlantCollision(const PhysicsAsset& physics, NamePool& names) noexcept {
    using Out = Result<ContentHash>;
    if (physics.bodies.IsEmpty()) {
        return Out::Success({});
    }

    CollisionHasher hasher;
    hasher.Add(static_cast<uint64>(physics.constraints.Size()));
    hasher.Add(static_cast<uint64>(physics.collisionDisabledPairs.Size()));
    for (usize index = 0; index < physics.bodies.Size(); ++index) {
        const PhysicsAssetBody& body = physics.bodies[index];
        auto name = names.Acquire(body.boneName);
        if (!name) {
            return Out::Failure(name.Error());
        }

        hasher.Add(name.Value().View());
        hasher.Add(static_cast<uint64>(body.physicsType));
        hasher.Add(static_cast<uint64>(body.collisionResponse));
        hasher.Add(body.geometry);
    }

    return Out::Success(hasher.Finish());
}

} // namespace rocks::plant
