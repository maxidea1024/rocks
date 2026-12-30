#include "ClothEnvironmentGeometryRead.h"
#include "SimpleCollisionElements.h"

#include <AssetRuntime/Package.generated.h>
#include <Cloth/ClothCollisionSource.h>
#include <Collision/BodySettings.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>
#include <Object/ValueCopy.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <PhysicsAssets/PhysicsAsset/PhysicalAnimationProfile.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAssetBodyPair.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAssetConstraint.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAssetValidation.h>
#include <World/WorldLog.h>
#include <WorldIntegration/Physics/PhysicsAssetShared.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::PhysicsAssetShared)

// physics asset 로드 사본이다(Docs/Design/PhysicsModule 9.3절).
namespace rocks {

namespace {

constexpr LogCategory LogPhysicsAssetLoad{"WorldIntegration.PhysicsAssetLoad"};

// body 하나를 옮긴다(형상 변환·값 깊은 복사·재질 해석).
Result<void> ReadBody(ObjectRegistry& registry, const ObjectAccessContext& access,
                      const PhysicsAsset& physics, const PhysicsAssetBody& body, usize index,
                      const Package& package, AssetId asset, PhysicsAssetBodyShared& out) noexcept {
    Allocator& allocator = out.elements.GetAllocator();
    out.boneName = body.boneName;
    out.physicsType = body.physicsType;
    out.collisionResponse = body.collisionResponse;
    out.considerForBounds = body.considerForBounds;
    out.skipScaleFromAnimation = body.skipScaleFromAnimation;
    // 쿠킹 hull이다(9.9.3절 PH9e4 — 검증이 convex마다 ref 하나임을 이미 확인했다). 개발 구성은
    // 점도 함께 두고(형식 불일치 대체), Release는 쿠킹 hull만이다.
    Array<SharedPtr<CookedShape>> cooked(allocator);
    if (physics.HasCookedCollision()) {
        if (auto read =
                ReadCookedConvexShapes(physics.cookedFormat, body.cookedConvexes.View(), &package,
                                       allocator, LogPhysicsAssetLoad, "Physics asset", cooked);
            !read) {
            return read;
        }
    }

    if (auto read =
            ReadSimpleCollisionElements(body.geometry, cooked.View(), &package, LogPhysicsAssetLoad,
                                        "Physics asset", out.elements, out.deferredConvexes);
        !read) {
        return read;
    }

    // 천 환경 몫이다(Docs/Design/ClothSimulation 13.4.9절 — CXD45).
    if (auto read = ReadClothEnvironmentGeometry(body.geometry, &package, LogPhysicsAssetLoad,
                                                 "Physics asset", out.clothEnvironment);
        !read) {
        return read;
    }

    if (auto copied = detail::TryCopyValue(out.settings, body.settings, allocator); !copied) {
        return copied;
    }

    if (auto copied = detail::TryCopyValue(out.physicalAnimationProfiles,
                                           body.physicalAnimationProfiles, allocator);
        !copied) {
        return copied;
    }

    // body 물리 재질이다(hard 참조라 에셋과 함께 상주). 쓸 수 없으면(범위 밖 값) 그 body만 기본
    // 재질이다(Warning — 정적 메시 물리 재질과 같다).
    const ObjectHandle material = body.physicalMaterial.Handle();
    if (!material.IsNull()) {
        if (auto read = ReadPhysicalBodyMaterial(registry, access, material, out.material); !read) {
            Log::Warning(LogPhysicsAssetLoad,
                         "Physics asset {Asset} body {Index} physical material is not used: "
                         "{Error} ({Code})",
                         asset, static_cast<uint64>(index), ErrorCodeName(read.Error()),
                         DiagPhysMaterialUnresolved);
        }
    }

    return Result<void>::Success();
}

} // namespace

int32 PhysicsAssetShared::FindBodyIndex(Name bone) const noexcept {
    const int32* found = bodyIndices.Find(bone);
    return found != nullptr ? *found : -1;
}

int32 PhysicsAssetShared::FindConstraintIndex(Name joint) const noexcept {
    const int32* found = constraintIndices.Find(joint);
    return found != nullptr ? *found : -1;
}

bool PhysicsAssetShared::IsCollisionEnabled(int32 first, int32 second) const noexcept {
    if (first == second) {
        return false;
    }

    const int32 low = first < second ? first : second;
    const int32 high = first < second ? second : first;
    usize begin = 0;
    usize end = collisionDisabledPairs.Size();
    while (begin < end) {
        const usize middle = begin + (end - begin) / 2;
        const PhysicsAssetBodyPair& pair = collisionDisabledPairs[middle];
        if (pair.first == low && pair.second == high) {
            return false;
        }

        const bool before = pair.first < low || (pair.first == low && pair.second < high);
        if (before) {
            begin = middle + 1;
        } else {
            end = middle;
        }
    }

    return true;
}

Result<void> ReadPhysicsAssetShared(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle object, PhysicsAssetShared& out) noexcept {
    // 번호 표가 0부터 매기므로 빈 사본에만 쓴다(계약 위반을 조용히 넘기지 않는다).
    if (!out.bodies.IsEmpty() || !out.constraints.IsEmpty() ||
        !out.collisionDisabledPairs.IsEmpty() || !out.bodyIndices.IsEmpty() ||
        !out.constraintIndices.IsEmpty() || !out.asset.IsNull() ||
        !out.clothCollisionSource.boneNames.IsEmpty() ||
        !out.clothCollisionSource.shapes.spheres.IsEmpty() ||
        !out.clothCollisionSource.shapes.connections.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto borrowed = registry.Resolve<PhysicsAsset>(access, object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const PhysicsAsset& asset = *value.Value();
    // convex 점 bulk를 읽고 검증할 outermost Package다(패키지는 에셋과 함께 상주).
    auto outermost = registry.GetOutermost(access, object);
    if (!outermost) {
        return Result<void>::Failure(outermost.Error());
    }

    auto package = registry.Resolve<Package>(access, outermost.Value());
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    auto packageValue = package.Value().Get();
    if (!packageValue) {
        return Result<void>::Failure(packageValue.Error());
    }

    const Package& source = *packageValue.Value();
    Allocator& allocator = out.bodies.GetAllocator();
    PhysicsAssetDiagnostic failure;
    if (auto valid = ValidatePhysicsAsset(asset, source, allocator, &failure); !valid) {
        Log::Warning(LogPhysicsAssetLoad,
                     "Physics asset {Asset} is not used: {Error} ({Issue}, index {Index}, related "
                     "{Related})",
                     asset.Id(), ErrorCodeName(valid.Error()), PhysicsAssetIssueName(failure.issue),
                     failure.index, failure.related);
        return valid;
    }

    out.asset = asset.Id();
    out.notForDedicatedServer = asset.notForDedicatedServer;
    if (auto reserved = out.bodies.TryReserve(asset.bodies.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < asset.bodies.Size(); ++index) {
        PhysicsAssetBodyShared body(allocator);
        if (auto read = ReadBody(registry, access, asset, asset.bodies[index], index, source,
                                 out.asset, body);
            !read) {
            return read;
        }

        if (auto inserted = out.bodyIndices.Insert(body.boneName, static_cast<int32>(index));
            !inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)out.bodies.TryPushBack(Move(body));
    }

    if (auto copied = detail::TryCopyValue(out.constraints, asset.constraints, allocator);
        !copied) {
        return copied;
    }

    for (usize index = 0; index < out.constraints.Size(); ++index) {
        if (auto inserted = out.constraintIndices.Insert(out.constraints[index].jointName,
                                                         static_cast<int32>(index));
            !inserted) {
            return Result<void>::Failure(inserted.Error());
        }
    }

    if (auto copied = detail::TryCopyValue(out.collisionDisabledPairs, asset.collisionDisabledPairs,
                                           allocator);
        !copied) {
        return copied;
    }

    // 천 충돌 원천 몸(ClothSimulation 13.4.4절 1 — 게임 스레드는 에셋 객체를 읽지 않으므로 여기서
    // 꺼낸다).
    return ExtractClothCollisionSourceBodies(asset, out.clothCollisionSource);
}

Result<SharedPtr<const PhysicsAssetShared>>
AcquirePhysicsAssetShared(ComponentAssetLoader& loader, ObjectRegistry& registry,
                          const ObjectAccessContext& access, ObjectHandle object,
                          Allocator& allocator) noexcept {
    using AcquireResult = Result<SharedPtr<const PhysicsAssetShared>>;
    if (SharedPtr<const PhysicsAssetShared> found =
            loader.FindObjectShared<PhysicsAssetShared>(object)) {
        return AcquireResult::Success(Move(found));
    }

    auto made = SharedPtr<PhysicsAssetShared>::TryMake(allocator, allocator);
    if (!made) {
        return AcquireResult::Failure(made.Error());
    }

    if (auto read = ReadPhysicsAssetShared(registry, access, object, *made.Value()); !read) {
        return AcquireResult::Failure(read.Error());
    }

    if (auto added = loader.AddObjectShared(object, made.Value()); !added) {
        Log::Warning(LogPhysicsAssetLoad, "Physics asset {Asset} load copy is not shared: {Error}",
                     made.Value()->asset, ErrorCodeName(added.Error()));
    }

    return AcquireResult::Success(SharedPtr<const PhysicsAssetShared>(Move(made.Value())));
}

} // namespace rocks
