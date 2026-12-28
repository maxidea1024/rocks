// Polyte 메시의 다각형 쓰기(Docs/Design/Terrain 16.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainPolyteWriter.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/Layers/TerrainHoleWeight.h>

namespace rocks {

namespace {

constexpr double PolyteCutPlaces = 4096.0;

// 모서리 번호마다의 자리다(TerrainPolyteCellShape의 차례).
constexpr int32 PolyteCornerOffsets[TerrainPolyteCellShape::CornerCount][2] = {
    {0, 0}, {0, 1}, {1, 1}, {1, 0}};

// 변 번호마다의 앞 끝(x나 y가 작은 쪽)이다. 짝수 변은 y 방향, 홀수 변은 x 방향이다.
constexpr int32 PolyteSideOffsets[TerrainPolyteCellShape::CornerCount][2] = {
    {0, 0}, {0, 1}, {1, 0}, {0, 0}};

// 격자점과 같은 자리 맞춤이다(TerrainPolyteGrid.cpp).
float SnapPolyteCut(float quads) noexcept {
    return static_cast<float>(math::Floor(quads * PolyteCutPlaces + 0.5) / PolyteCutPlaces);
}

Vec3 PolyteDirection(const Vec3& value, const Vec3& fallback) noexcept {
    auto direction = value.TryNormalize();
    return direction ? direction.Value() : fallback;
}

Result<void> FillPolyteMissing(Array<uint32>& out, usize count) noexcept {
    if (auto resized = out.TryResize(count); !resized) {
        return resized;
    }

    for (uint32& index : out) {
        index = MeshNoIndex;
    }

    return Result<void>::Success();
}

} // namespace

Result<void> TerrainPolyteWriter::Begin() noexcept {
    const struct {
        MeshElement element;
        StringView name;
        MeshValueType type;
        uint8 channels;
        uint32* out;
    } attributes[] = {
        {MeshElement::Corner, MeshAttributeName::Normal, MeshValueType::Vec3, 1, &normal_},
        {MeshElement::Corner, MeshAttributeName::Tangent, MeshValueType::Vec3, 1, &tangent_},
        {MeshElement::Corner, MeshAttributeName::BinormalSign, MeshValueType::Float, 1,
         &binormalSign_},
        {MeshElement::Corner, MeshAttributeName::TexCoord, MeshValueType::Vec2,
         static_cast<uint8>(TerrainPolyteMesh::UvChannelCount), &texCoord_},
        {MeshElement::PolygonGroup, MeshAttributeName::MaterialSlotName, MeshValueType::Name, 1,
         &slotName_}};
    for (const auto& attribute : attributes) {
        auto added = mesh_.AddAttribute(attribute.element, attribute.name, attribute.type,
                                        attribute.channels);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        *attribute.out = added.Value();
    }

    return Result<void>::Success();
}

Result<void> TerrainPolyteWriter::AddComponent(const TerrainPolyteGrid& grid, StringView slotName,
                                               IntVec2 offset, IntVec2 sectionBase) noexcept {
    auto group = mesh_.AddPolygonGroup();
    if (!group) {
        return Result<void>::Failure(group.Error());
    }

    if (auto named = mesh_.SetNameValue(slotName_, 0, group.Value(), slotName); !named) {
        return named;
    }

    grid_ = &grid;
    offset_ = offset;
    sectionBase_ = sectionBase;
    edges_.Clear();
    const usize points = grid.LinesX().Size() * grid.LinesY().Size();
    const usize kinds = grid.HasHoles() ? 3 : 1;
    if (auto filled = FillPolyteMissing(vertices_, points * kinds); !filled) {
        return filled;
    }

    if (auto filled = FillPolyteMissing(corners_, points * kinds); !filled) {
        return filled;
    }

    for (int32 y = 0; y < static_cast<int32>(grid.LinesY().Size()); ++y) {
        if (!grid.LinesY()[y].startsCell) {
            continue;
        }

        for (int32 x = 0; x < static_cast<int32>(grid.LinesX().Size()); ++x) {
            if (!grid.LinesX()[x].startsCell) {
                continue;
            }

            if (auto added = AddCell(x, y, group.Value()); !added) {
                return added;
            }
        }
    }

    return AddEdges();
}

TerrainPolyteWriter::PointKey TerrainPolyteWriter::KeyOf(const TerrainPolyteCellShape& shape,
                                                         int32 point, int32 x, int32 y) noexcept {
    const int32 index = shape.Index(point);
    if (!shape.IsCut(point)) {
        return {PointKind::Grid, x + PolyteCornerOffsets[index][0],
                y + PolyteCornerOffsets[index][1]};
    }

    return {index % 2 == 0 ? PointKind::CutY : PointKind::CutX, x + PolyteSideOffsets[index][0],
            y + PolyteSideOffsets[index][1]};
}

TerrainPolyteWriter::PointValue TerrainPolyteWriter::GridPoint(int32 x, int32 y) const noexcept {
    const TerrainPolyteLine& lineX = grid_->LinesX()[x];
    const TerrainPolyteLine& lineY = grid_->LinesY()[y];
    PointValue value;
    value.position = Vec3(lineX.quads, lineY.quads, grid_->Height(x, y));
    value.normal = PolyteDirection(grid_->Normal(x, y), Vec3(0.0f, 0.0f, 1.0f));
    value.weightmap = Vec2(lineX.weightmap, lineY.weightmap);
    return value;
}

TerrainPolyteWriter::PointValue TerrainPolyteWriter::ValueOf(const PointKey& key) const noexcept {
    const PointValue first = GridPoint(key.x, key.y);
    if (key.kind == PointKind::Grid) {
        return first;
    }

    // 늘 변의 앞 끝에서 센다. 변을 함께 쓰는 두 quad와 맞닿은 두 묶음이 같은 자리를 얻는다.
    const int32 nextX = key.kind == PointKind::CutX ? key.x + 1 : key.x;
    const int32 nextY = key.kind == PointKind::CutY ? key.y + 1 : key.y;
    const PointValue second = GridPoint(nextX, nextY);
    const float firstWeight = grid_->HoleWeight(key.x, key.y);
    const float secondWeight = grid_->HoleWeight(nextX, nextY);
    const float alpha = (static_cast<float>(TerrainHoleWeightThreshold) - firstWeight) /
                        (secondWeight - firstWeight);
    PointValue value;
    value.position = Lerp(first.position, second.position, alpha);
    value.position.x = SnapPolyteCut(value.position.x);
    value.position.y = SnapPolyteCut(value.position.y);
    value.normal = PolyteDirection(Lerp(first.normal, second.normal, alpha), first.normal);
    value.weightmap = Vec2(math::Lerp(first.weightmap.x, second.weightmap.x, alpha),
                           math::Lerp(first.weightmap.y, second.weightmap.y, alpha));
    return value;
}

Result<uint32> TerrainPolyteWriter::CornerOf(const PointKey& key) noexcept {
    const Span<const TerrainPolyteLine> linesX = grid_->LinesX();
    const Span<const TerrainPolyteLine> linesY = grid_->LinesY();
    const usize plane = linesX.Size() * linesY.Size() * static_cast<usize>(key.kind);
    uint32& corner = corners_[plane + static_cast<usize>(key.y) * linesX.Size() + key.x];
    if (corner != MeshNoIndex) {
        return Result<uint32>::Success(corner);
    }

    // 정점은 자리로 찾는다. 자리 번호는 줄 수보다 작으므로 같은 폭의 표에 든다.
    const PointValue value = ValueOf(key);
    uint32& vertex = vertices_[plane + static_cast<usize>(linesY[key.y].place) * linesX.Size() +
                               linesX[key.x].place];
    if (vertex == MeshNoIndex) {
        auto added = mesh_.AddVertex(value.position + Vec3(static_cast<float>(offset_.x),
                                                           static_cast<float>(offset_.y), 0.0f));
        if (!added) {
            return added;
        }

        vertex = added.Value();
    }

    auto added = mesh_.AddCorner(vertex);
    if (!added) {
        return added;
    }

    corner = added.Value();
    // heightmap 경로와 같은 tangent 기저다(TerrainVertexFetch.rsh TerrainTangentBasis).
    const Vec3 tangent =
        PolyteDirection(Vec3(value.normal.z, 0.0f, -value.normal.x), Vec3(1.0f, 0.0f, 0.0f));
    mesh_.SetVec3(normal_, 0, corner, value.normal);
    mesh_.SetVec3(tangent_, 0, corner, tangent);
    mesh_.SetFloat(binormalSign_, 0, corner, 1.0f);
    const float layerX = static_cast<float>(sectionBase_.x) + value.position.x;
    const float layerY = static_cast<float>(sectionBase_.y) + value.position.y;
    const float height = value.position.z;
    mesh_.SetVec2(texCoord_, TerrainPolyteMesh::LayerUvChannel, corner, Vec2(layerX, layerY));
    mesh_.SetVec2(texCoord_, TerrainPolyteMesh::LayerXzUvChannel, corner, Vec2(layerX, height));
    mesh_.SetVec2(texCoord_, TerrainPolyteMesh::LayerYzUvChannel, corner, Vec2(layerY, height));
    mesh_.SetVec2(texCoord_, TerrainPolyteMesh::WeightmapUvChannel, corner, value.weightmap);
    return Result<uint32>::Success(corner);
}

Result<void> TerrainPolyteWriter::AddCell(int32 x, int32 y, uint32 group) noexcept {
    TerrainPolyteCellShape shape = TerrainPolyteCellShape::Full();
    if (grid_->HasHoles()) {
        uint8 weights[TerrainPolyteCellShape::CornerCount] = {};
        for (int32 corner = 0; corner < TerrainPolyteCellShape::CornerCount; ++corner) {
            weights[corner] = grid_->HoleWeight(x + PolyteCornerOffsets[corner][0],
                                                y + PolyteCornerOffsets[corner][1]);
        }

        shape = TerrainPolyteCellShape::Cut(weights);
    }

    const int32 count = shape.PointCount();
    if (count == 0) {
        return Result<void>::Success();
    }

    uint32 corners[TerrainPolyteCellShape::MaxPointCount] = {};
    for (int32 point = 0; point < count; ++point) {
        auto corner = CornerOf(KeyOf(shape, point, x, y));
        if (!corner) {
            return Result<void>::Failure(corner.Error());
        }

        corners[point] = corner.Value();
    }

    const Span<const uint32> cornerVertices = mesh_.CornerVertices();
    for (int32 point = 0; point < count; ++point) {
        const uint32 first = cornerVertices[corners[point]];
        const uint32 second = cornerVertices[corners[(point + 1) % count]];
        const uint64 edge =
            (static_cast<uint64>(math::Min(first, second)) << 32) | math::Max(first, second);
        if (auto added = edges_.TryPushBack(edge); !added) {
            return added;
        }
    }

    auto polygon = mesh_.AddPolygon(Span<const uint32>(corners, static_cast<usize>(count)), group);
    if (!polygon) {
        return Result<void>::Failure(polygon.Error());
    }

    for (int32 point = 1; point + 1 < count; ++point) {
        auto triangle =
            mesh_.AddTriangle(corners[0], corners[point], corners[point + 1], polygon.Value());
        if (!triangle) {
            return Result<void>::Failure(triangle.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainPolyteWriter::AddEdges() noexcept {
    algo::Sort(edges_.View());
    for (usize index = 0; index < edges_.Size(); ++index) {
        if (index > 0 && edges_[index] == edges_[index - 1]) {
            continue;
        }

        auto added = mesh_.AddEdge(static_cast<uint32>(edges_[index] >> 32),
                                   static_cast<uint32>(edges_[index]));
        if (!added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
