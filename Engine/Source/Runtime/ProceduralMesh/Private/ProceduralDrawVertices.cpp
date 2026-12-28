#include "ProceduralDrawVertices.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>

namespace rocks::detail {
namespace {

// 그릴 수 없는 UV면 0으로 바꾸고 참이다.
bool RepairUv(Vec2& uv) noexcept {
    if (math::IsFinite(uv.x) && math::IsFinite(uv.y)) {
        return false;
    }

    uv = Vec2{};
    return true;
}

// 그릴 수 없는 법선과 접선을 바꾸고, 바꾸었으면 참이다.
bool RepairBasis(SceneMeshVertex& vertex) noexcept {
    bool repaired = false;
    if (!vertex.normal.TryNormalize()) {
        vertex.normal = Vec3(0.0f, 0.0f, 1.0f);
        repaired = true;
    }

    if (!vertex.tangent.TryNormalize()) {
        Vec3 bitangent;
        math::FindBestAxisVectors(vertex.normal.TryNormalize().Value(), vertex.tangent, bitangent);
        repaired = true;
    }

    return repaired;
}

} // namespace

ProceduralDrawVertices::ProceduralDrawVertices(Allocator& allocator) noexcept
    : vertices_(allocator),
      extraUvs_{Array<Vec2>(allocator), Array<Vec2>(allocator), Array<Vec2>(allocator)} {
}

Result<void> ProceduralDrawVertices::Reserve(usize count) noexcept {
    if (auto reserved = vertices_.TryReserve(count); !reserved) {
        return reserved;
    }

    for (Array<Vec2>& uvs : extraUvs_) {
        if (auto reserved = uvs.TryReserve(count); !reserved) {
            return reserved;
        }
    }

    return Result<void>::Success();
}

void ProceduralDrawVertices::Append(const ProceduralMeshSection& section) noexcept {
    for (const ProceduralMeshVertex& source : section.vertices) {
        SceneMeshVertex vertex;
        vertex.position = source.position;
        vertex.normal = source.normal;
        vertex.tangent = source.tangent.direction;
        vertex.bitangentSign = source.tangent.flipBitangent ? -1.0f : 1.0f;
        vertex.uv = source.uv0;
        vertex.color = source.color;
        Vec2 extra[SceneMeshDesc::MaxExtraUvs] = {source.uv1, source.uv2, source.uv3};

        bool repaired = RepairBasis(vertex);
        repaired = RepairUv(vertex.uv) || repaired;
        for (usize channel = 0; channel < SceneMeshDesc::MaxExtraUvs; ++channel) {
            repaired = RepairUv(extra[channel]) || repaired;
            // Reserve가 자리를 잡았으므로 실패하지 않는다.
            (void)extraUvs_[channel].TryPushBack(extra[channel]);
        }

        (void)vertices_.TryPushBack(vertex);
        repaired_ += repaired ? 1 : 0;
    }
}

} // namespace rocks::detail
