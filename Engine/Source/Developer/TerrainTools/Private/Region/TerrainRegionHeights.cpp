// 복사본과 높이 파일의 그림 사이의 변환(Docs/Design/Terrain 8.9.8절 "상자의 파일").
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainHeightImage.h>
#include <TerrainTools/Region/TerrainRegionClip.h>
#include <TerrainTools/Region/TerrainRegionHeights.h>

namespace rocks {

namespace {

constexpr float RegionHeightsMax = 65535.0f;
constexpr float RegionHeightsHalf = 0.5f;

// NaN도 거짓이다.
bool RegionHeightsHasSize(const Vec3d& size) noexcept {
    return math::IsFinite(size.x) && math::IsFinite(size.y) && math::IsFinite(size.z) &&
           size.x > 0.0 && size.y > 0.0 && size.z > 0.0;
}

} // namespace

Result<SharedPtr<const TerrainRegionClip>> MakeTerrainRegionClip(const TerrainHeightImage& image,
                                                                 const Vec3d& size) noexcept {
    using Made = Result<SharedPtr<const TerrainRegionClip>>;
    if (!image.IsValid() || !RegionHeightsHasSize(size)) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    // 한 변의 상한은 파일의 것과 같다.
    static_assert(TerrainFileSize::MaxSide <= TerrainRegionClip::MaxSide);
    if (image.heights.Size() > static_cast<usize>(TerrainRegionClip::MaxSamples)) {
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

    if (auto sized = clip.heights.TryResize(image.heights.Size()); !sized) {
        return Made::Failure(sized.Error());
    }

    clip.id = id.Value();
    clip.samples = IntVec2(image.size.width, image.size.height);
    clip.size = size;
    for (usize index = 0; index < image.heights.Size(); ++index) {
        clip.heights[index] = static_cast<float>(image.heights[index]) / RegionHeightsMax;
    }

    return Made::Success(Move(made.Value()));
}

Result<void> ReadTerrainRegionHeights(const TerrainRegionClip& clip,
                                      TerrainHeightImage& out) noexcept {
    out = {};
    if (!clip.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto sized = out.heights.TryResize(clip.SampleCount()); !sized) {
        return sized;
    }

    out.size = TerrainFileSize{.width = clip.samples.x, .height = clip.samples.y};
    for (usize index = 0; index < clip.SampleCount(); ++index) {
        // UE는 버림이라 파일을 읽고 다시 쓰면 값이 1씩 줄 수 있다.
        const float height = clip.heights[index] * RegionHeightsMax + RegionHeightsHalf;
        out.heights[index] = clip.RatioAt(index) > 0.0f ? static_cast<uint16>(height) : uint16{0};
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
