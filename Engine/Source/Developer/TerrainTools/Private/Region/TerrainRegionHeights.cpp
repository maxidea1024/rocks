// 복사본과 높이, weight 파일의 그림 사이의 변환(Docs/Design/Terrain 8.9.8절 "상자의 파일",
// 8.10.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainSampleImage.h>
#include <TerrainTools/Region/TerrainRegionClip.h>
#include <TerrainTools/Region/TerrainRegionHeights.h>
#include <TerrainTools/Region/TerrainRegionLayerImage.h>

namespace rocks {

namespace {

constexpr float RegionHeightsMax = 65535.0f;
constexpr float RegionHeightsHalf = 0.5f;

// NaN도 거짓이다.
bool RegionHeightsHasSize(const Vec3d& size) noexcept {
    return math::IsFinite(size.x) && math::IsFinite(size.y) && math::IsFinite(size.z) &&
           size.x > 0.0 && size.y > 0.0 && size.z > 0.0;
}

// layers가 모두 size 크기이고 서로 다른 layer info인지다.
bool RegionHeightsAreLayersValid(Span<const TerrainRegionLayerImage> layers,
                                 const TerrainFileSize& size) noexcept {
    for (usize index = 0; index < layers.Size(); ++index) {
        const TerrainRegionLayerImage& layer = layers[index];
        if (layer.layerInfo.IsNull() || layer.image == nullptr || !layer.image->IsValid() ||
            !(layer.image->size == size)) {
            return false;
        }

        for (usize before = 0; before < index; ++before) {
            if (layers[before].layerInfo == layer.layerInfo) {
                return false;
            }
        }
    }

    return true;
}

// 모두 0이면 out은 비어 있다(TerrainRegionClipLayer의 규칙).
Result<void> RegionHeightsCopyWeights(const Array<uint8>& values, Array<uint8>& out) noexcept {
    for (const uint8 value : values) {
        if (value != 0) {
            return out.TryAppend(values);
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<SharedPtr<const TerrainRegionClip>>
MakeTerrainRegionClip(const TerrainHeightImage& image, const Vec3d& size,
                      Span<const TerrainRegionLayerImage> layers) noexcept {
    using Made = Result<SharedPtr<const TerrainRegionClip>>;
    if (layers.Size() > TerrainRegionClip::MaxLayers) {
        return Made::Failure(ErrorCode::CapacityExceeded);
    }

    if (!image.IsValid() || !RegionHeightsHasSize(size) ||
        !RegionHeightsAreLayersValid(layers, image.size)) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    // 한 변의 상한은 파일의 것과 같다.
    static_assert(TerrainFileSize::MaxSide <= TerrainRegionClip::MaxSide);
    if (image.values.Size() > static_cast<usize>(TerrainRegionClip::MaxSamples)) {
        return Made::Failure(ErrorCode::CapacityExceeded);
    }

    auto made = SharedPtr<TerrainRegionClip>::TryMake(TerrainAllocator());
    if (!made) {
        return Made::Failure(made.Error());
    }

    TerrainRegionClip& clip = *made.Value();
    const auto id = TryNewGuid();
    if (!id) {
        return Made::Failure(id.Error());
    }

    if (auto sized = clip.heights.TryResize(image.values.Size()); !sized) {
        return Made::Failure(sized.Error());
    }

    clip.id = id.Value();
    clip.samples = IntVec2(image.size.width, image.size.height);
    clip.size = size;
    for (usize index = 0; index < image.values.Size(); ++index) {
        clip.heights[index] = static_cast<float>(image.values[index]) / RegionHeightsMax;
    }

    for (const TerrainRegionLayerImage& layer : layers) {
        TerrainRegionClipLayer added;
        added.layerInfo = layer.layerInfo;
        auto copied = RegionHeightsCopyWeights(layer.image->values, added.weights);
        if (copied) {
            copied = clip.layers.TryPushBack(Move(added));
        }

        if (!copied) {
            return Made::Failure(copied.Error());
        }
    }

    return Made::Success(Move(made.Value()));
}

Result<void> ReadTerrainRegionHeights(const TerrainRegionClip& clip,
                                      TerrainHeightImage& out) noexcept {
    out = {};
    if (!clip.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto sized = out.values.TryResize(clip.SampleCount()); !sized) {
        return sized;
    }

    out.size = TerrainFileSize{.width = clip.samples.x, .height = clip.samples.y};
    for (usize index = 0; index < clip.SampleCount(); ++index) {
        // UE는 버림이라 파일을 읽고 다시 쓰면 값이 1씩 줄 수 있다.
        const float height = clip.heights[index] * RegionHeightsMax + RegionHeightsHalf;
        out.values[index] = clip.RatioAt(index) > 0.0f ? static_cast<uint16>(height) : uint16{0};
    }

    return Result<void>::Success();
}

Result<void> ReadTerrainRegionWeights(const TerrainRegionClip& clip, const AssetId& layerInfo,
                                      TerrainWeightImage& out) noexcept {
    out = {};
    if (!clip.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TerrainRegionClipLayer* found = nullptr;
    for (const TerrainRegionClipLayer& layer : clip.layers) {
        found = layer.layerInfo == layerInfo ? &layer : found;
    }

    if (found == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto sized = out.values.TryResize(clip.SampleCount()); !sized) {
        return sized;
    }

    out.size = TerrainFileSize{.width = clip.samples.x, .height = clip.samples.y};
    for (usize index = 0; index < clip.SampleCount(); ++index) {
        const bool isCopied = !found->weights.IsEmpty() && clip.RatioAt(index) > 0.0f;
        out.values[index] = isCopied ? found->weights[index] : uint8{0};
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
