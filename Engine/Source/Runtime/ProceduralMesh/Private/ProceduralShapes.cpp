// 도형 함수다(Docs/Design/DynamicMesh 3.2절).
#include <Base/NumericLimits.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <ProceduralMesh/ProceduralShapes.h>

namespace rocks {
namespace {

constexpr usize QuadVertexCount = 4;
constexpr usize QuadIndexCount = 6;
constexpr usize BoxFaceCount = 6;
// CreateGridSplit의 계단이 되풀이되는 칸 수다(UE FMath::Fmod(OffsetIndex, 5.f)).
constexpr usize SplitHeightSteps = 5;

struct BoxFace {
    // 상자 꼭짓점 번호다.
    uint8 corners[QuadVertexCount];
    Vec3 normal;
    Vec3 tangent;
};

void WriteQuad(Span<uint32> indices, uint32 a, uint32 b, uint32 c, uint32 d) noexcept {
    indices[0] = a;
    indices[1] = b;
    indices[2] = d;
    indices[3] = b;
    indices[4] = c;
    indices[5] = d;
}

void ClearGeometry(ProceduralMeshGeometry& geometry) noexcept {
    geometry.positions.Clear();
    geometry.indices.Clear();
    geometry.normals.Clear();
    geometry.uvs.Clear();
    geometry.uv1s.Clear();
    geometry.tangents.Clear();
}

Result<void> ResizeBox(ProceduralMeshGeometry& out) noexcept {
    constexpr usize VertexCount = BoxFaceCount * QuadVertexCount;
    if (auto resized = out.positions.TryResize(VertexCount); !resized) {
        return resized;
    }
    if (auto resized = out.normals.TryResize(VertexCount); !resized) {
        return resized;
    }
    if (auto resized = out.uvs.TryResize(VertexCount); !resized) {
        return resized;
    }
    if (auto resized = out.tangents.TryResize(VertexCount); !resized) {
        return resized;
    }
    return out.indices.TryResize(BoxFaceCount * QuadIndexCount);
}

Result<void> ResizeGrid(usize vertexCount, usize cellCount, bool secondUvs,
                        ProceduralMeshGeometry& out) noexcept {
    if (auto resized = out.positions.TryResize(vertexCount); !resized) {
        return resized;
    }
    if (auto resized = out.uvs.TryResize(vertexCount); !resized) {
        return resized;
    }
    if (secondUvs) {
        if (auto resized = out.uv1s.TryResize(vertexCount); !resized) {
            return resized;
        }
    }
    return out.indices.TryResize(cellCount * QuadIndexCount);
}

// 격자 크기 검사다. verticesPerCell이 0이면 정점을 나눠 쓴다.
bool IsGridSizeValid(int32 numX, int32 numY, uint64 verticesPerCell) noexcept {
    if (numX < 0 || numY < 0) {
        return false;
    }
    if (numX < 2 || numY < 2) {
        return true;
    }

    const auto x = static_cast<uint64>(numX);
    const auto y = static_cast<uint64>(numY);
    const uint64 shared = x * y;
    const uint64 cells = (x - 1) * (y - 1);
    const uint64 limit = NumericLimits<uint32>::Max();
    return shared <= limit && (verticesPerCell == 0 || cells <= limit / verticesPerCell);
}

// 정점 자리의 가장 먼 값이 유한한지 본다. 칸 수와 간격의 곱이 float를 넘을 수 있다.
bool IsGridSpacingValid(int32 numX, int32 numY, float spacing) noexcept {
    return math::IsFinite(spacing * static_cast<float>(math::Max(numX, numY))) &&
           math::IsFinite(spacing * static_cast<float>(SplitHeightSteps));
}

} // namespace

Result<void> AppendQuad(Array<uint32>& indices, uint32 a, uint32 b, uint32 c, uint32 d) noexcept {
    uint32 quad[QuadIndexCount];
    WriteQuad(Span<uint32>(quad), a, b, c, d);
    return indices.TryAppend(Span<const uint32>(quad));
}

Result<void> GenerateBoxMesh(const Vec3& halfExtent, ProceduralMeshGeometry& out) noexcept {
    ClearGeometry(out);
    if (!halfExtent.IsFinite() || halfExtent.x < 0.0f || halfExtent.y < 0.0f ||
        halfExtent.z < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto resized = ResizeBox(out); !resized) {
        ClearGeometry(out);
        return resized;
    }

    const float x = halfExtent.x;
    const float y = halfExtent.y;
    const float z = halfExtent.z;
    const Vec3 corners[] = {Vec3(-x, y, z),  Vec3(x, y, z),  Vec3(x, -y, z),  Vec3(-x, -y, z),
                            Vec3(-x, y, -z), Vec3(x, y, -z), Vec3(x, -y, -z), Vec3(-x, -y, -z)};
    // UE GenerateBoxMesh의 면 차례다: +Z, -X, +Y, +X, -Y, -Z.
    const BoxFace faces[BoxFaceCount] = {
        {{0, 1, 2, 3}, Vec3(0.0f, 0.0f, 1.0f), Vec3(0.0f, -1.0f, 0.0f)},
        {{4, 0, 3, 7}, Vec3(-1.0f, 0.0f, 0.0f), Vec3(0.0f, -1.0f, 0.0f)},
        {{5, 1, 0, 4}, Vec3(0.0f, 1.0f, 0.0f), Vec3(-1.0f, 0.0f, 0.0f)},
        {{6, 2, 1, 5}, Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f)},
        {{7, 3, 2, 6}, Vec3(0.0f, -1.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f)},
        {{7, 6, 5, 4}, Vec3(0.0f, 0.0f, -1.0f), Vec3(0.0f, 1.0f, 0.0f)},
    };
    const Vec2 uvs[QuadVertexCount] = {Vec2(0.0f, 0.0f), Vec2(0.0f, 1.0f), Vec2(1.0f, 1.0f),
                                       Vec2(1.0f, 0.0f)};

    for (usize face = 0; face < BoxFaceCount; ++face) {
        const usize first = face * QuadVertexCount;
        for (usize corner = 0; corner < QuadVertexCount; ++corner) {
            out.positions[first + corner] = corners[faces[face].corners[corner]];
            out.normals[first + corner] = faces[face].normal;
            out.uvs[first + corner] = uvs[corner];
            out.tangents[first + corner] = ProceduralMeshTangent(faces[face].tangent);
        }

        const auto base = static_cast<uint32>(first);
        WriteQuad(out.indices.View().Slice(face * QuadIndexCount, QuadIndexCount), base, base + 1,
                  base + 2, base + 3);
    }

    return Result<void>::Success();
}

Result<void> CreateGridTriangles(int32 numX, int32 numY, bool winding,
                                 Array<uint32>& out) noexcept {
    out.Clear();
    if (!IsGridSizeValid(numX, numY, 0)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
    if (numX < 2 || numY < 2) {
        return Result<void>::Success();
    }

    const auto cellsX = static_cast<uint32>(numX - 1);
    const auto cellsY = static_cast<uint32>(numY - 1);
    const auto stride = static_cast<uint32>(numY);
    if (auto resized = out.TryResize(static_cast<usize>(cellsX) * cellsY * QuadIndexCount);
        !resized) {
        return resized;
    }

    usize at = 0;
    for (uint32 x = 0; x < cellsX; ++x) {
        for (uint32 y = 0; y < cellsY; ++y) {
            const uint32 i0 = x * stride + y;
            const uint32 i1 = i0 + stride;
            const uint32 i2 = i1 + 1;
            const uint32 i3 = i0 + 1;
            const Span<uint32> cell = out.View().Slice(at, QuadIndexCount);
            if (winding) {
                WriteQuad(cell, i0, i1, i2, i3);
            } else {
                WriteQuad(cell, i0, i3, i2, i1);
            }

            at += QuadIndexCount;
        }
    }

    return Result<void>::Success();
}

Result<void> CreateGridWelded(int32 numX, int32 numY, float spacing,
                              ProceduralMeshGeometry& out) noexcept {
    ClearGeometry(out);
    if (!IsGridSizeValid(numX, numY, 0) || !IsGridSpacingValid(numX, numY, spacing)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
    if (numX < 2 || numY < 2) {
        return Result<void>::Success();
    }

    const auto countX = static_cast<uint32>(numX);
    const auto countY = static_cast<uint32>(numY);
    const uint32 cellsX = countX - 1;
    const uint32 cellsY = countY - 1;
    if (auto resized = ResizeGrid(static_cast<usize>(countX) * countY,
                                  static_cast<usize>(cellsX) * cellsY, false, out);
        !resized) {
        ClearGeometry(out);
        return resized;
    }

    const float extentX = static_cast<float>(cellsX) * spacing * 0.5f;
    const float extentY = static_cast<float>(cellsY) * spacing * 0.5f;
    for (uint32 y = 0; y < countY; ++y) {
        for (uint32 x = 0; x < countX; ++x) {
            const usize vertex = static_cast<usize>(y) * countX + x;
            out.positions[vertex] = Vec3(static_cast<float>(x) * spacing - extentX,
                                         static_cast<float>(y) * spacing - extentY, 0.0f);
            out.uvs[vertex] = Vec2(static_cast<float>(x) / static_cast<float>(cellsX),
                                   static_cast<float>(y) / static_cast<float>(cellsY));
        }
    }

    usize at = 0;
    for (uint32 y = 0; y < cellsY; ++y) {
        for (uint32 x = 0; x < cellsX; ++x) {
            const uint32 vertex = y * countX + x;
            const Span<uint32> cell = out.indices.View().Slice(at, QuadIndexCount);
            cell[0] = vertex;
            cell[1] = vertex + countX;
            cell[2] = vertex + 1;
            cell[3] = vertex + 1;
            cell[4] = vertex + countX;
            cell[5] = vertex + countX + 1;
            at += QuadIndexCount;
        }
    }

    return Result<void>::Success();
}

Result<void> CreateGridSplit(int32 numX, int32 numY, float spacing,
                             ProceduralMeshGeometry& out) noexcept {
    ClearGeometry(out);
    if (!IsGridSizeValid(numX, numY, QuadVertexCount) || !IsGridSpacingValid(numX, numY, spacing)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
    if (numX < 2 || numY < 2) {
        return Result<void>::Success();
    }

    const auto cellsX = static_cast<uint32>(numX - 1);
    const auto cellsY = static_cast<uint32>(numY - 1);
    const usize cellCount = static_cast<usize>(cellsX) * cellsY;
    if (auto resized = ResizeGrid(cellCount * QuadVertexCount, cellCount, true, out); !resized) {
        ClearGeometry(out);
        return resized;
    }

    // UE는 칸 수가 아니라 정점 수로 가운데를 잡는다.
    const float extentX = static_cast<float>(numX) * spacing * 0.5f;
    const float extentY = static_cast<float>(numY) * spacing * 0.5f;
    for (uint32 y = 0; y < cellsY; ++y) {
        for (uint32 x = 0; x < cellsX; ++x) {
            const usize cell = static_cast<usize>(y) * cellsX + x;
            const usize first = cell * QuadVertexCount;
            const Vec3 corner(static_cast<float>(x) * spacing - extentX,
                              static_cast<float>(y) * spacing - extentY,
                              static_cast<float>(cell % SplitHeightSteps) * spacing);
            out.positions[first] = corner;
            out.positions[first + 1] = corner + Vec3(spacing, 0.0f, 0.0f);
            out.positions[first + 2] = corner + Vec3(spacing, spacing, 0.0f);
            out.positions[first + 3] = corner + Vec3(0.0f, spacing, 0.0f);

            out.uvs[first] = Vec2(0.0f, 0.0f);
            out.uvs[first + 1] = Vec2(1.0f, 0.0f);
            out.uvs[first + 2] = Vec2(1.0f, 1.0f);
            out.uvs[first + 3] = Vec2(0.0f, 1.0f);

            const Vec2 center((static_cast<float>(x) + 0.5f) / static_cast<float>(numX),
                              (static_cast<float>(y) + 0.5f) / static_cast<float>(numY));
            for (usize vertex = first; vertex < first + QuadVertexCount; ++vertex) {
                out.uv1s[vertex] = center;
            }

            const auto base = static_cast<uint32>(first);
            const Span<uint32> triangles =
                out.indices.View().Slice(cell * QuadIndexCount, QuadIndexCount);
            triangles[0] = base + 3;
            triangles[1] = base + 1;
            triangles[2] = base;
            triangles[3] = base + 3;
            triangles[4] = base + 2;
            triangles[5] = base + 1;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
