// 스크립트 brush의 결과를 component에 적기(Docs/Design/Terrain 18.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <ContentHashing/ContentHasher.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStageResult.h>

namespace rocks {

namespace {

// 높이를 해시할 때 한 번에 푸는 정점 수다.
constexpr usize BrushPlaneHashBlock = 256;

template <typename T>
bool IsSameBrushPlane(const Array<T>& left, const Array<T>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

TerrainMergeKind WithoutBrushKind(TerrainMergeKind kinds, TerrainMergeKind kind) noexcept {
    return static_cast<TerrainMergeKind>(static_cast<uint8>(kinds) & ~static_cast<uint8>(kind));
}

// layer의 행이다. 없으면 자리를 만든다. 넣은 행은 결과를 적기 전까지 비어 있다.
Result<TerrainBrushStageData*> FindOrAddBrushRow(Array<TerrainBrushStageData>& rows,
                                                 const Guid& layer) noexcept {
    using RowResult = Result<TerrainBrushStageData*>;
    usize position = 0;
    for (; position < rows.Size() && !GuidLess(layer, rows[position].layer); ++position) {
        if (rows[position].layer == layer) {
            return RowResult::Success(&rows[position]);
        }
    }

    TerrainBrushStageData row;
    row.layer = layer;
    if (auto added = rows.TryInsert(Move(row), position); !added) {
        return RowResult::Failure(added.Error());
    }

    return RowResult::Success(&rows[position]);
}

// 그 종류의 새 결과를 적은 뒤 낡음을 지운다. 낡아 있었으면 참이다.
bool FinishBrushRow(TerrainMergeKind kind, TerrainBrushStageData& row) noexcept {
    const bool wasStale = HasTerrainMergeKind(row.StaleKinds(), kind);
    row.staleInputs = WithoutBrushKind(row.staleInputs, kind);
    row.staleStates = WithoutBrushKind(row.staleStates, kind);
    return wasStale;
}

bool AreBrushResultsValid(const Array<TerrainBrushStagePaintResult>& results) noexcept {
    for (usize index = 0; index < results.Size(); ++index) {
        const TerrainBrushStagePaintResult& result = results[index];
        if (result.layerInfo.IsNull() || result.input.IsEmpty() ||
            result.input.Size() != result.output.Size()) {
            return false;
        }

        for (usize earlier = 0; earlier < index; ++earlier) {
            if (results[earlier].layerInfo == result.layerInfo) {
                return false;
            }
        }
    }

    return true;
}

// 병합이 쓰는 값이 같은지다. 입력이 같고 출력이 같아야 한다.
bool IsSameBrushWeights(const Array<TerrainBrushStageWeights>& left,
                        const Array<TerrainBrushStageWeights>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index].layerInfo != right[index].layerInfo ||
            left[index].input != right[index].input ||
            !IsSameBrushPlane(left[index].weights, right[index].weights)) {
            return false;
        }
    }

    return true;
}

} // namespace

ContentHash TerrainBrushPlaneHash(Span<const uint16> heights) noexcept {
    ContentHasher hasher;
    uint8 bytes[BrushPlaneHashBlock * sizeof(uint16)];
    for (usize start = 0; start < heights.Size(); start += BrushPlaneHashBlock) {
        const usize count = math::Min(BrushPlaneHashBlock, heights.Size() - start);
        for (usize index = 0; index < count; ++index) {
            const uint16 height = heights[start + index];
            bytes[index * 2] = static_cast<uint8>(height);
            bytes[index * 2 + 1] = static_cast<uint8>(height >> 8);
        }

        hasher.Update(Span<const uint8>(bytes, count * sizeof(uint16)));
    }

    return hasher.Finish();
}

ContentHash TerrainBrushPlaneHash(Span<const uint8> weights) noexcept {
    return ContentHasher::Hash(weights);
}

Result<bool> StoreTerrainBrushHeights(Array<TerrainBrushStageData>& rows, const Guid& layer,
                                      const ContentHash& state, Array<uint16>&& input,
                                      Array<uint16>&& output) noexcept {
    if (layer == Guid{} || state == ContentHash{} || input.IsEmpty() ||
        input.Size() != output.Size()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    auto found = FindOrAddBrushRow(rows, layer);
    if (!found) {
        return Result<bool>::Failure(found.Error());
    }

    TerrainBrushStageData& row = *found.Value();
    const ContentHash inputHash = TerrainBrushPlaneHash(input.View());
    // 입력과 같으면 평면을 두지 않는다.
    Array<uint16> kept =
        IsSameBrushPlane(input, output) ? Array<uint16>(TerrainAllocator()) : Move(output);
    const bool isChanged = row.heightState == ContentHash{} || row.heightInput != inputHash ||
                           !IsSameBrushPlane(row.heights, kept);
    row.heightState = state;
    row.heightInput = inputHash;
    // 입력을 쓰는 임시 값은 출력이 있을 때만 필요하다.
    row.inputHeights = kept.IsEmpty() ? Array<uint16>(TerrainAllocator()) : Move(input);
    row.heights = Move(kept);
    return Result<bool>::Success(FinishBrushRow(TerrainMergeKind::Heightmap, row) || isChanged);
}

Result<bool> StoreTerrainBrushWeights(Array<TerrainBrushStageData>& rows, const Guid& layer,
                                      const ContentHash& state,
                                      Array<TerrainBrushStagePaintResult>&& results) noexcept {
    if (layer == Guid{} || state == ContentHash{} || !AreBrushResultsValid(results)) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    Array<TerrainBrushStageWeights> weights(TerrainAllocator());
    if (auto reserved = weights.TryReserve(results.Size()); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (TerrainBrushStagePaintResult& result : results) {
        TerrainBrushStageWeights entry;
        entry.layerInfo = result.layerInfo;
        entry.input = TerrainBrushPlaneHash(Span<const uint8>(result.input.View()));
        if (!IsSameBrushPlane(result.input, result.output)) {
            entry.weights = Move(result.output);
            entry.inputWeights = Move(result.input);
        }

        (void)weights.TryPushBack(Move(entry)); // 자리를 확보했다
    }

    auto found = FindOrAddBrushRow(rows, layer);
    if (!found) {
        return Result<bool>::Failure(found.Error());
    }

    TerrainBrushStageData& row = *found.Value();
    const bool isChanged =
        row.weightState == ContentHash{} || !IsSameBrushWeights(row.weights, weights);
    row.weightState = state;
    row.weights = Move(weights);
    return Result<bool>::Success(FinishBrushRow(TerrainMergeKind::Weightmap, row) || isChanged);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
