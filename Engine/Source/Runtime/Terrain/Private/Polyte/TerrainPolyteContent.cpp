// Polyte 묶음의 내용 해시(Docs/Design/Terrain 16.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <ContentHashing/ContentHasher.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Polyte/TerrainPolyteContent.h>
#include <Terrain/Polyte/TerrainPolyteGroups.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainSizing.h>

namespace rocks {

namespace {

// 해시에 한 번에 넣는 높이 수다.
constexpr usize PolyteHashBlock = 256;

void HashPolyteValue(ContentHasher& hasher, uint64 value) noexcept {
    uint8 bytes[sizeof(uint64)];
    for (usize index = 0; index < sizeof(bytes); ++index) {
        bytes[index] = static_cast<uint8>(value >> (index * 8));
    }

    hasher.Update(Span<const uint8>(bytes, sizeof(bytes)));
}

void HashPolyteFloat(ContentHasher& hasher, float value) noexcept {
    // −0과 0은 같은 값이다.
    HashPolyteValue(hasher, value == 0.0f ? 0 : platform::BitCast<uint32>(value));
}

void HashPolyteHeights(ContentHasher& hasher, Span<const uint16> heights) noexcept {
    uint8 bytes[PolyteHashBlock * sizeof(uint16)];
    for (usize start = 0; start < heights.Size(); start += PolyteHashBlock) {
        const usize count = math::Min(PolyteHashBlock, heights.Size() - start);
        for (usize index = 0; index < count; ++index) {
            const uint16 height = heights[start + index];
            bytes[index * 2] = static_cast<uint8>(height);
            bytes[index * 2 + 1] = static_cast<uint8>(height >> 8);
        }

        hasher.Update(Span<const uint8>(bytes, count * sizeof(uint16)));
    }
}

// 구멍 layer의 weight다. 칠하지 않았으면 null이다.
const TerrainMergedWeights* FindPolyteHoles(const TerrainComponentEditData& data) noexcept {
    for (const TerrainMergedWeights& weights : data.merged.weights) {
        if (weights.layerInfo == EngineTerrainHoleLayerId) {
            return &weights;
        }
    }

    return nullptr;
}

bool IsPolyteSourceValid(const TerrainPolyteSource& source, int32 componentSizeQuads) noexcept {
    if (source.data == nullptr || source.data->componentSizeQuads != componentSizeQuads) {
        return false;
    }

    const TerrainComponentEditData& data = *source.data;
    const usize vertices = data.VertexCount();
    const TerrainMergedWeights* holes = FindPolyteHoles(data);
    return data.merged.heights.Size() == vertices && data.merged.normalX.Size() == vertices &&
           data.merged.normalY.Size() == vertices &&
           (holes == nullptr || holes->weights.Size() == vertices);
}

bool IsPolyteCellBefore(IntVec2 left, IntVec2 right) noexcept {
    return left.y != right.y ? left.y < right.y : left.x < right.x;
}

} // namespace

Span<const uint8> TerrainPolyteSource::HoleWeights() const noexcept {
    const TerrainMergedWeights* holes = FindPolyteHoles(*data);
    if (holes == nullptr) {
        return {};
    }

    for (const uint8 weight : holes->weights) {
        if (weight != 0) {
            return holes->weights.View();
        }
    }

    return {};
}

Result<void> ValidateTerrainPolyteSources(const TerrainPolyteSettings& settings,
                                          Span<const TerrainPolyteSource> sources) noexcept {
    if (auto valid = TerrainPolyteSettings::Validate(settings); !valid) {
        return valid;
    }

    if (sources.Size() == 0 || sources[0].data == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const int32 componentSizeQuads = sources[0].data->componentSizeQuads;
    const int32 subsectionSizeQuads = componentSizeQuads / settings.numSubsections;
    if (!TerrainSizing::IsValidSubsectionSizeQuads(subsectionSizeQuads) ||
        subsectionSizeQuads * settings.numSubsections != componentSizeQuads ||
        settings.lodIndex > TerrainPolyteSettings::MaxLodIndex(subsectionSizeQuads)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const int32 side = TerrainPolyteGroups::Side(componentSizeQuads);
    const IntVec2 group = TerrainPolyteGroups::GroupCell(sources[0].cell, side);
    for (usize index = 0; index < sources.Size(); ++index) {
        if (!IsPolyteSourceValid(sources[index], componentSizeQuads) ||
            !TerrainPolyteGroups::IsPlaceable(sources[index].cell, componentSizeQuads) ||
            !(TerrainPolyteGroups::GroupCell(sources[index].cell, side) == group) ||
            (index > 0 && !IsPolyteCellBefore(sources[index - 1].cell, sources[index].cell))) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

Result<ContentHash> TerrainPolyteContentHash(const TerrainPolyteSettings& settings,
                                             Span<const TerrainPolyteSource> sources) noexcept {
    using HashResult = Result<ContentHash>;
    if (auto valid = ValidateTerrainPolyteSources(settings, sources); !valid) {
        return HashResult::Failure(valid.Error());
    }

    const int32 componentSizeQuads = sources[0].data->componentSizeQuads;
    const int32 subsectionSizeQuads = componentSizeQuads / settings.numSubsections;
    ContentHasher hasher;
    HashPolyteValue(hasher, TerrainPolyteContentVersion);
    HashPolyteValue(hasher, static_cast<uint64>(settings.lodIndex));
    HashPolyteValue(hasher, static_cast<uint64>(settings.positionPrecision));
    HashPolyteFloat(hasher, settings.maxEdgeLengthFactor);
    HashPolyteValue(hasher, settings.hasSkirt ? 1 : 0);
    HashPolyteFloat(hasher, settings.skirtDepth);
    HashPolyteValue(hasher, static_cast<uint64>(componentSizeQuads));
    HashPolyteValue(hasher, static_cast<uint64>(subsectionSizeQuads));
    HashPolyteValue(hasher, static_cast<uint64>(settings.numSubsections));
    HashPolyteValue(hasher, sources.Size());
    for (const TerrainPolyteSource& source : sources) {
        const TerrainMergedData& merged = source.data->merged;
        HashPolyteValue(hasher, static_cast<uint64>(source.cell.x));
        HashPolyteValue(hasher, static_cast<uint64>(source.cell.y));
        HashPolyteHeights(hasher, merged.heights.View());
        hasher.Update(merged.normalX.View());
        hasher.Update(merged.normalY.View());
        const Span<const uint8> holes = source.HoleWeights();
        HashPolyteValue(hasher, holes.IsEmpty() ? 0 : 1);
        if (!holes.IsEmpty()) {
            hasher.Update(holes);
        }
    }

    return HashResult::Success(hasher.Finish());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
