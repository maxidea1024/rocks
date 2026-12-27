// 텍스처 패치의 소스를 내부 데이터로 바꾸기(Docs/Design/Terrain 15.9절 — UE
// LandscapeTexturePatch.cpp TransitionSourceMode, GetHeightConvertToNativeParams).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainLog.h"
#include "TerrainPatchDataMaker.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Move.h>
#include <Terrain/Patches/TerrainPatchImageSource.h>
#include <Terrain/Patches/TerrainTexturePatch.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/EntityRef.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr uint8 PatchMakerFullWeight = 255;

Optional<Transform> PatchMakerFrame(const TerrainTexturePatch& patch) noexcept {
    if (!patch.HasWorld() || patch.TerrainRef().IsNull()) {
        return NullOpt;
    }

    World& world = patch.GetWorld();
    auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    auto reference = patch.TerrainRef().ToRef(TerrainAllocator());
    auto level = world.GetActorLevel(patch.GetOwner());
    if (subsystem == nullptr || !reference || !level) {
        return NullOpt;
    }

    const ObjectHandle owner = world.Resolve(reference.Value(), level.Value());
    for (usize index = 0; !owner.IsNull() && index < subsystem->InfoCount(); ++index) {
        const TerrainInfo& info = subsystem->InfoAt(index);
        if (info.Owner() == owner) {
            return subsystem->TerrainToWorld(info.TerrainGuid());
        }
    }

    return NullOpt;
}

int32 PatchMakerClampSize(int32 size) noexcept {
    return math::Clamp(size, 1, TerrainPatchData::MaxSize);
}

// 끝 texel의 가운데가 그대로 남도록 옮긴 자리다(0–1).
double PatchMakerCoordinate(int32 texel, int32 size, int32 sourceSize) noexcept {
    const double fraction =
        size > 1 ? static_cast<double>(texel) / static_cast<double>(size - 1) : 0.0;
    return (fraction * static_cast<double>(sourceSize - 1) + 0.5) / static_cast<double>(sourceSize);
}

// image를 size로 읽어 convert(값)을 담는다.
template <typename T, class Convert>
Result<Array<T>> PatchMakerConvert(const TerrainPatchImage& image, IntVec2 size,
                                   Convert&& convert) noexcept {
    Array<T> out(TerrainAllocator());
    if (auto resized = out.TryResize(static_cast<usize>(size.x) * static_cast<usize>(size.y));
        !resized) {
        return Result<Array<T>>::Failure(resized.Error());
    }

    if (image.size == size) {
        for (usize index = 0; index < out.Size(); ++index) {
            out[index] = convert(static_cast<double>(image.values[index]));
        }

        return Result<Array<T>>::Success(Move(out));
    }

    usize index = 0;
    for (int32 y = 0; y < size.y; ++y) {
        const double v = PatchMakerCoordinate(y, size.y, image.size.y);
        for (int32 x = 0; x < size.x; ++x) {
            out[index] =
                convert(image.Sample(Vec2d(PatchMakerCoordinate(x, size.x, image.size.x), v)));
            ++index;
        }
    }

    return Result<Array<T>>::Success(Move(out));
}

uint8 PatchMakerWeight(double value) noexcept {
    const double weight = math::Clamp(value, 0.0, 1.0);
    return static_cast<uint8>(math::Floor(weight * PatchMakerFullWeight + 0.5));
}

template <typename T>
Result<Array<T>> PatchMakerFill(IntVec2 size, T value) noexcept {
    Array<T> out(TerrainAllocator());
    if (auto resized = out.TryResize(static_cast<usize>(size.x) * static_cast<usize>(size.y));
        !resized) {
        return Result<Array<T>>::Failure(resized.Error());
    }

    for (T& texel : out) {
        texel = value;
    }

    return Result<Array<T>>::Success(Move(out));
}

} // namespace

TerrainPatchDataMaker::TerrainPatchDataMaker(const TerrainTexturePatch& patch) noexcept
    : patch_(patch), frame_(PatchMakerFrame(patch)) {
}

Result<SharedPtr<const TerrainPatchData>>
TerrainPatchDataMaker::Heights(const AssetId& texture,
                               const Optional<TerrainPatchTextureChannel>& alpha) const noexcept {
    using DataResult = Result<SharedPtr<const TerrainPatchData>>;
    if (texture.IsNull()) {
        const IntVec2 size = FlatSize();
        auto flat = PatchMakerFill<uint16>(size, TerrainHeightCodec::DefaultHeight);
        return flat ? TerrainPatchData::MakeHeights(size, Move(flat.Value()))
                    : DataResult::Failure(flat.Error());
    }

    const bool isNative = patch_.HeightEncoding() == TerrainPatchHeightEncoding::NativePackedHeight;
    auto image = ReadImage(texture, isNative ? TerrainPatchImageChannel::PackedHeight
                                             : ToTerrainPatchImageChannel(patch_.HeightChannel()));
    if (!image) {
        return DataResult::Failure(image.Error());
    }

    // 0이면 높이가 모두 사라지므로 1로 본다(UE UpdateHeightConvertToNativeParamsIfNeeded).
    const double range = patch_.WorldSpaceScale() == 0.0 ? 1.0 : patch_.WorldSpaceScale();
    const double terrainScale = frame_ && frame_->scale.z != 0.0 ? frame_->scale.z : 1.0;
    const double scale =
        isNative ? 1.0 : TerrainHeightCodec::InverseHeightScale * range / terrainScale;
    const double zero = isNative ? TerrainHeightCodec::MidValue : patch_.ZeroInEncoding();
    const IntVec2 size = FitSize(texture, *image.Value());
    usize clampedCount = 0;
    auto heights =
        PatchMakerConvert<uint16>(*image.Value(), size, [&](double value) noexcept -> uint16 {
            const double height =
                math::Floor(TerrainHeightCodec::MidValue + scale * (value - zero) + 0.5);
            const double kept = math::Clamp(height, 0.0, double{TerrainHeightCodec::MaxValue});
            clampedCount += height != kept ? 1u : 0u;
            return static_cast<uint16>(kept);
        });
    if (!heights) {
        return DataResult::Failure(heights.Error());
    }

    if (clampedCount != 0) {
        Log::Warning(
            terrain::LogTerrain,
            "Terrain texture patch data clamped {Count} heights of texture {Texture}: they "
            "are outside the range of the terrain (a larger terrain scale Z widens it)",
            clampedCount, texture);
    }

    auto alphaValues = ReadAlpha(texture, alpha, size);
    return alphaValues ? TerrainPatchData::MakeHeights(size, Move(heights.Value()),
                                                       Move(alphaValues.Value()))
                       : DataResult::Failure(alphaValues.Error());
}

Result<SharedPtr<const TerrainPatchData>>
TerrainPatchDataMaker::Weights(const AssetId& texture, TerrainPatchTextureChannel channel,
                               const Optional<TerrainPatchTextureChannel>& alpha) const noexcept {
    using DataResult = Result<SharedPtr<const TerrainPatchData>>;
    if (texture.IsNull()) {
        const IntVec2 size = FlatSize();
        auto flat = PatchMakerFill<uint8>(size, PatchMakerFullWeight);
        return flat ? TerrainPatchData::MakeWeights(size, Move(flat.Value()))
                    : DataResult::Failure(flat.Error());
    }

    auto image = ReadImage(texture, ToTerrainPatchImageChannel(channel));
    if (!image) {
        return DataResult::Failure(image.Error());
    }

    const IntVec2 size = FitSize(texture, *image.Value());
    auto weights = PatchMakerConvert<uint8>(*image.Value(), size, &PatchMakerWeight);
    if (!weights) {
        return DataResult::Failure(weights.Error());
    }

    auto alphaValues = ReadAlpha(texture, alpha, size);
    return alphaValues ? TerrainPatchData::MakeWeights(size, Move(weights.Value()),
                                                       Move(alphaValues.Value()))
                       : DataResult::Failure(alphaValues.Error());
}

Result<SharedPtr<const TerrainPatchImage>>
TerrainPatchDataMaker::ReadImage(const AssetId& texture,
                                 TerrainPatchImageChannel channel) const noexcept {
    using ImageResult = Result<SharedPtr<const TerrainPatchImage>>;
    auto* const subsystem =
        patch_.HasWorld() ? patch_.GetWorld().GetSubsystem<TerrainWorldSubsystem>() : nullptr;
    TerrainPatchImageSource* const images =
        subsystem != nullptr ? subsystem->PatchImages() : nullptr;
    if (images == nullptr) {
        return ImageResult::Failure(ErrorCode::NotReady);
    }

    auto found = images->Find(texture, channel);
    if (!found) {
        return found;
    }

    const TerrainPatchImage* const image = found.Value().Get();
    if (image == nullptr || image->size.x < 1 || image->size.y < 1) {
        return ImageResult::Failure(ErrorCode::InvalidArgument);
    }

    return found;
}

IntVec2 TerrainPatchDataMaker::FitSize(const AssetId& texture,
                                       const TerrainPatchImage& image) const noexcept {
    const IntVec2 size(PatchMakerClampSize(image.size.x), PatchMakerClampSize(image.size.y));
    if (size != image.size) {
        Log::Warning(terrain::LogTerrain,
                     "Terrain texture patch data is limited to {Width} x {Height} texels: texture "
                     "{Texture} was scaled down",
                     size.x, size.y, texture);
    }

    return size;
}

Result<Array<uint8>>
TerrainPatchDataMaker::ReadAlpha(const AssetId& texture,
                                 const Optional<TerrainPatchTextureChannel>& alpha,
                                 IntVec2 size) const noexcept {
    if (!alpha) {
        return Result<Array<uint8>>::Success(Array<uint8>(TerrainAllocator()));
    }

    auto image = ReadImage(texture, ToTerrainPatchImageChannel(*alpha));
    return image ? PatchMakerConvert<uint8>(*image.Value(), size, &PatchMakerWeight)
                 : Result<Array<uint8>>::Failure(image.Error());
}

IntVec2 TerrainPatchDataMaker::FlatSize() const noexcept {
    const IntVec2 size = patch_.InitialResolution(frame_ ? &*frame_ : nullptr);
    return IntVec2(PatchMakerClampSize(size.x), PatchMakerClampSize(size.y));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
