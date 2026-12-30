#include <MeshTools/Clothing/ClothMaskRemap.h>

#include "ClothBarycentric.h"
#include "ClothTriangleGrid.h"

#include <Cloth/ClothMath.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>

namespace rocks {

namespace {

bool ClothRemapFinite(Span<const Vec3> values) noexcept {
    for (const Vec3& value : values) {
        if (!math::IsFinite(value.x) || !math::IsFinite(value.y) || !math::IsFinite(value.z)) {
            return false;
        }
    }

    return true;
}

bool ClothRemapSourceValid(const ClothSimMesh& source) noexcept {
    if (source.indices.IsEmpty() || source.indices.Size() % 3 != 0 ||
        source.normals.Size() != source.positions.Size()) {
        return false;
    }

    for (const uint32 index : source.indices) {
        if (index >= source.positions.Size()) {
            return false;
        }
    }

    return ClothRemapFinite(source.positions.View()) && ClothRemapFinite(source.normals.View());
}

// UE SMALL_NUMBER 안에서 1인지다(그 정점 값을 그대로 쓴다). UE는 double 좌표로 본다.
bool ClothRemapIsWhole(float weight) noexcept {
    return cloth_math::IsNearlyZero(1.0 - static_cast<double>(weight),
                                    static_cast<double>(cloth_math::SmallNumber));
}

} // namespace

Result<void> FindClothMaskAnchors(const ClothSimMesh& target, const ClothSimMesh& source,
                                  Array<ClothMaskAnchor>& out) noexcept {
    out.Clear();
    if (!ClothRemapSourceValid(source) || !ClothRemapFinite(target.positions.View())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ClothTriangleGrid grid(out.GetAllocator());
    if (auto built = grid.Build(source.positions.View(), source.indices.View()); !built) {
        return built;
    }

    if (auto reserved = out.TryReserve(target.positions.Size()); !reserved) {
        return reserved;
    }

    for (const Vec3& position : target.positions) {
        const usize first = grid.ClosestTriangle(cloth_math::ToDouble(position));
        ClothMaskAnchor anchor;
        for (usize corner = 0; corner < 3; ++corner) {
            anchor.vertices[corner] = source.indices[first + corner];
        }

        const uint32 a = anchor.vertices[0];
        const uint32 b = anchor.vertices[1];
        const uint32 c = anchor.vertices[2];
        const Vec4 bary = ClothBaryAndDistWithNormals(
            source.positions[a], source.positions[b], source.positions[c], source.normals[a],
            source.normals[b], source.normals[c], position);
        anchor.weights = Vec3(bary.x, bary.y, bary.z);
        // 용량을 앞에서 잡았다.
        (void)out.TryPushBack(anchor);
    }

    return Result<void>::Success();
}

Result<void> RemapClothMaskValues(Span<const ClothMaskAnchor> anchors, Span<const float> source,
                                  Array<float>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(anchors.Size()); !reserved) {
        return reserved;
    }

    for (const ClothMaskAnchor& anchor : anchors) {
        if (anchor.vertices[0] >= source.Size() || anchor.vertices[1] >= source.Size() ||
            anchor.vertices[2] >= source.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const float a = source[anchor.vertices[0]];
        const float b = source[anchor.vertices[1]];
        const float c = source[anchor.vertices[2]];
        float value = 0.0f;
        if (ClothRemapIsWhole(anchor.weights.x)) {
            value = a;
        } else if (ClothRemapIsWhole(anchor.weights.y)) {
            value = b;
        } else if (ClothRemapIsWhole(anchor.weights.z)) {
            value = c;
        } else {
            value = anchor.weights.x * a + anchor.weights.y * b + anchor.weights.z * c;
        }

        if (!math::IsFinite(value)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        (void)out.TryPushBack(value);
    }

    return Result<void>::Success();
}

} // namespace rocks
