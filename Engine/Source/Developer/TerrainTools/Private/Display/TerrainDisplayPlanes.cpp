// 선택 영역과 기여를 표시 텍스처의 값으로 바꾼다(Docs/Design/Terrain 7.8.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainDisplayPlanes.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainSelection.h>
#include <TerrainTools/Display/TerrainContributionTarget.h>

namespace rocks::terrain {

namespace {

constexpr float DisplayByteMax = 255.0f;
// 높이 차이의 최댓값(32768) + 1개다.
constexpr usize DisplayHeightSteps = static_cast<usize>(TerrainHeightCodec::DefaultHeight) + 1;
// UE의 정규화 분모다(LandscapeEditLayers.cpp:7537).
constexpr double DisplayHeightRange = 32767.5;

} // namespace

Result<void> TerrainDisplayPlanes::ReadRegion(const TerrainSelection& selection,
                                              IntVec2 sectionBase, int32 quads,
                                              Span<uint8> out) noexcept {
    if (auto resized = region_.TryResize(out.Size()); !resized) {
        return resized;
    }

    const IntVec2 last(sectionBase.x + quads, sectionBase.y + quads);
    if (auto read = selection.ReadRegion(sectionBase, last, region_.View()); !read) {
        return read;
    }

    for (usize index = 0; index < out.Size(); ++index) {
        out[index] = static_cast<uint8>(region_[index] * DisplayByteMax + 0.5f);
    }

    return Result<void>::Success();
}

Result<bool> TerrainDisplayPlanes::ReadContribution(const TerrainComponentEditData& data,
                                                    const TerrainContributionTarget& target,
                                                    Span<uint8> out) noexcept {
    const TerrainEditLayerData* layer = data.FindLayer(target.editLayer);
    if (layer == nullptr) {
        return Result<bool>::Success(false);
    }

    bool any = false;
    if (!target.layerInfo.IsNull()) {
        const TerrainEditLayerWeights* weights = layer->FindWeights(target.layerInfo);
        if (weights == nullptr || weights->weights.Size() != out.Size()) {
            return Result<bool>::Success(false);
        }

        for (usize index = 0; index < out.Size(); ++index) {
            out[index] = weights->weights[index];
            any = any || out[index] != 0;
        }

        return Result<bool>::Success(any);
    }

    if (layer->heights.Size() != out.Size()) {
        return Result<bool>::Success(false);
    }

    if (auto made = MakeHeightTable(); !made) {
        return Result<bool>::Failure(made.Error());
    }

    for (usize index = 0; index < out.Size(); ++index) {
        const int32 offset =
            static_cast<int32>(layer->heights[index]) - TerrainHeightCodec::DefaultHeight;
        out[index] = heightTable_[static_cast<usize>(offset < 0 ? -offset : offset)];
        any = any || out[index] != 0;
    }

    return Result<bool>::Success(any);
}

Result<void> TerrainDisplayPlanes::MakeHeightTable() noexcept {
    if (!heightTable_.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto resized = heightTable_.TryResize(DisplayHeightSteps); !resized) {
        return resized;
    }

    for (usize step = 0; step < DisplayHeightSteps; ++step) {
        // 작은 차이도 보이게 네제곱근을 쓴다. UE처럼 버린다.
        const double ratio = math::Min(static_cast<double>(step) / DisplayHeightRange, 1.0);
        heightTable_[step] =
            static_cast<uint8>(math::Sqrt(math::Sqrt(ratio)) * static_cast<double>(DisplayByteMax));
    }

    return Result<void>::Success();
}

} // namespace rocks::terrain

#endif // ROCKS_WITH_EDITOR_DATA
