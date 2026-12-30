// 지형 충돌 데이터의 heightfield(Docs/Design/Terrain 4.6절 2 — UE
// LandscapeCollision.cpp:380–450).
#include <Terrain/Components/TerrainCollisionShapes.h>

#include <Core/Error.h>
#include <Core/Move.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainHeightCodec.h>

namespace rocks {

namespace {

// 한 변 sizeQuads 칸인 heightfield다. heights는 (sizeQuads + 1)²개, cells는 sizeQuads²개다.
Result<SharedPtr<HeightfieldData>> MakeCollisionHeightfield(int32 sizeQuads, double spacing,
                                                            Span<const uint16> heights,
                                                            Span<const uint8> cells) noexcept {
    using MakeResult = Result<SharedPtr<HeightfieldData>>;
    Allocator& allocator = TerrainAllocator();
    auto made = SharedPtr<HeightfieldData>::TryMake(allocator, allocator);
    if (!made) {
        return MakeResult::Failure(made.Error());
    }

    HeightfieldData& shape = *made.Value();
    shape.sampleCount = static_cast<uint32>(sizeQuads) + 1;
    // 높이 한 단위의 로컬 높이다(UE LANDSCAPE_ZSCALE — 2.1절).
    shape.sampleScale =
        Vec3d(spacing, spacing, static_cast<double>(TerrainHeightCodec::HeightScale));
    if (auto added = shape.heights.TryAppend(heights); !added) {
        return MakeResult::Failure(added.Error());
    }

    if (auto added = shape.cellMaterials.TryAppend(cells); !added) {
        return MakeResult::Failure(added.Error());
    }

    return MakeResult::Success(Move(made.Value()));
}

// 복잡 형상이다.
Result<SharedPtr<HeightfieldData>>
MakeComplexHeightfield(const TerrainCollisionData& data) noexcept {
    return MakeCollisionHeightfield(data.collisionSizeQuads,
                                    static_cast<double>(data.collisionScale), data.heights.View(),
                                    data.cellMaterials.View().Slice(0, data.ComplexCellCount()));
}

// 단순 형상이다(simpleCollisionSizeQuads > 0이어야 한다).
Result<SharedPtr<HeightfieldData>>
MakeSimpleHeightfield(const TerrainCollisionData& data) noexcept {
    const double spacing = static_cast<double>(data.collisionScale) *
                           static_cast<double>(data.collisionSizeQuads) /
                           static_cast<double>(data.simpleCollisionSizeQuads);
    return MakeCollisionHeightfield(
        data.simpleCollisionSizeQuads, spacing, data.simpleHeights.View(),
        data.cellMaterials.View().Slice(data.ComplexCellCount(), data.SimpleCellCount()));
}

} // namespace

Result<TerrainCollisionShapes>
TerrainCollisionShapes::Make(const TerrainCollisionData& data) noexcept {
    using ShapesResult = Result<TerrainCollisionShapes>;
    TerrainCollisionShapes shapes;
    auto complex = MakeComplexHeightfield(data);
    if (!complex) {
        return ShapesResult::Failure(complex.Error());
    }

    shapes.complex = Move(complex.Value());
    if (data.simpleCollisionSizeQuads > 0) {
        auto simple = MakeSimpleHeightfield(data);
        if (!simple) {
            return ShapesResult::Failure(simple.Error());
        }

        shapes.simple = Move(simple.Value());
    }

    return ShapesResult::Success(Move(shapes));
}

Result<SharedPtr<HeightfieldData>>
TerrainCollisionShapes::MakeForSimpleQuery(const TerrainCollisionData& data) noexcept {
    return data.simpleCollisionSizeQuads > 0 ? MakeSimpleHeightfield(data)
                                             : MakeComplexHeightfield(data);
}

} // namespace rocks
