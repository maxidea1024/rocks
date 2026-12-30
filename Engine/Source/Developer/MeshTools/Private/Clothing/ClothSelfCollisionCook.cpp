#include <MeshTools/Clothing/ClothSelfCollisionCook.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>
#include <MeshTools/Clothing/ClothWeightMapPush.h>

namespace rocks {

namespace {

// UE GetSelfCollisionRadius — float 곱이다.
float SelfCollisionCullRadius(const ClothConfig& config) noexcept {
    return config.selfCollisionSphereRadius * config.selfCollisionSphereRadiusCullMultiplier;
}

} // namespace

bool ClothNeedsSelfCollisionVertices(const ClothConfig& config) noexcept {
    return config.useSelfCollisionSpheres && SelfCollisionCullRadius(config) > 0.0f;
}

Result<void> BuildClothSelfCollisionVertices(Span<const Vec3> positions,
                                             Span<const ClothTargetWeights> maps,
                                             const ClothConfig& config,
                                             Array<int32>& out) noexcept {
    out.Clear();
    if (!ClothNeedsSelfCollisionVertices(config)) {
        return Result<void>::Success();
    }

    const usize count = positions.Size();
    const ClothTargetWeights* maxDistances =
        FindClothWeightMap(maps, ClothWeightTarget::MaxDistance);
    if (maxDistances != nullptr && maxDistances->values.Size() != count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 후보 표시는 out의 할당기로 잡는다(크기 = 정점 수).
    Array<uint8> valid(out.GetAllocator());
    if (auto resized = valid.TryResize(count); !resized) {
        return resized;
    }

    for (usize index = 0; index < count; ++index) {
        valid[index] = maxDistances != nullptr &&
                               maxDistances->values[index] <= ClothSelfCollisionMaxDistanceThreshold
                           ? 0
                           : 1;
    }

    // UE: 4.f * R * R(float, 왼쪽부터).
    const float radius = SelfCollisionCullRadius(config);
    const float diameterSquared = 4.0f * radius * radius;
    for (usize first = 0; first < count; ++first) {
        if (valid[first] == 0) {
            continue;
        }

        if (auto pushed = out.TryPushBack(static_cast<int32>(first)); !pushed) {
            return pushed;
        }

        const Vec3& a = positions[first];
        for (usize second = first + 1; second < count; ++second) {
            if (valid[second] == 0) {
                continue;
            }

            // UE: FVector(double) 차의 SizeSquared를 float로 받는다.
            const Vec3& b = positions[second];
            const double dx = static_cast<double>(b.x) - static_cast<double>(a.x);
            const double dy = static_cast<double>(b.y) - static_cast<double>(a.y);
            const double dz = static_cast<double>(b.z) - static_cast<double>(a.z);
            const float distanceSquared = static_cast<float>(dx * dx + dy * dy + dz * dz);
            if (distanceSquared < diameterSquared) {
                valid[second] = 0;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
