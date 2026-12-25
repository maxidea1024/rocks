// 텍스처 패치의 내부 데이터(Docs/Design/Terrain 15.9절 — UE
// LandscapeTextureBackedRenderTarget.cpp).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <ContentHashing/ContentHasher.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Terrain/Patches/TerrainPatchData.h>
#include <Terrain/Patches/TerrainPatchImage.h>

namespace rocks {

namespace {

constexpr StringView PatchDataDomain = "rocks.terrain.patch-data";
constexpr float PatchDataFullWeight = 255.0f;

template <typename T>
Span<const uint8> PatchDataBytes(const T* values, usize count) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(values), count * sizeof(T));
}

template <typename T>
Result<SharedPtr<const TerrainPatchImage>> PatchDataImage(IntVec2 size, Span<const T> values,
                                                          float scale) noexcept {
    using ImageResult = Result<SharedPtr<const TerrainPatchImage>>;
    auto made = SharedPtr<TerrainPatchImage>::TryMake(TerrainAllocator());
    if (!made) {
        return ImageResult::Failure(made.Error());
    }

    TerrainPatchImage& image = *made.Value();
    image.size = size;
    if (auto resized = image.values.TryResize(values.Size()); !resized) {
        return ImageResult::Failure(resized.Error());
    }

    for (usize index = 0; index < values.Size(); ++index) {
        image.values[index] = static_cast<float>(values[index]) / scale;
    }

    return ImageResult::Success(SharedPtr<const TerrainPatchImage>(Move(made.Value())));
}

} // namespace

TerrainPatchData::TerrainPatchData(Token, IntVec2 size, Array<uint16>&& heights,
                                   Array<uint8>&& weights, Array<uint8>&& alpha) noexcept
    : size_(size), heights_(Move(heights)), weights_(Move(weights)), alpha_(Move(alpha)) {
    ContentHasher hasher;
    const int32 shape[] = {size_.x, size_.y, heights_.IsEmpty() ? 0 : 1, alpha_.IsEmpty() ? 0 : 1};
    hasher.Update(PatchDataBytes(shape, sizeof(shape) / sizeof(shape[0])));
    hasher.Update(PatchDataBytes(heights_.Data(), heights_.Size()));
    hasher.Update(weights_.View());
    hasher.Update(alpha_.View());
    state_ = hasher.Finish();
    const Span<const uint8> parts[] = {PatchDataBytes(state_.bytes, ContentHash::Bytes)};
    id_ = DeriveGuid(PatchDataDomain, Span<const Span<const uint8>>(parts));
}

Result<SharedPtr<const TerrainPatchData>>
TerrainPatchData::MakeHeights(IntVec2 size, Array<uint16>&& heights,
                              Array<uint8>&& alpha) noexcept {
    return Make(size, Move(heights), Array<uint8>(TerrainAllocator()), Move(alpha));
}

Result<SharedPtr<const TerrainPatchData>>
TerrainPatchData::MakeWeights(IntVec2 size, Array<uint8>&& weights, Array<uint8>&& alpha) noexcept {
    return Make(size, Array<uint16>(TerrainAllocator()), Move(weights), Move(alpha));
}

Result<SharedPtr<const TerrainPatchData>> TerrainPatchData::Make(IntVec2 size,
                                                                 Array<uint16>&& heights,
                                                                 Array<uint8>&& weights,
                                                                 Array<uint8>&& alpha) noexcept {
    using DataResult = Result<SharedPtr<const TerrainPatchData>>;
    if (size.x < 1 || size.y < 1 || size.x > MaxSize || size.y > MaxSize) {
        return DataResult::Failure(ErrorCode::InvalidArgument);
    }

    const usize count = static_cast<usize>(size.x) * static_cast<usize>(size.y);
    if (heights.Size() + weights.Size() != count || (!alpha.IsEmpty() && alpha.Size() != count)) {
        return DataResult::Failure(ErrorCode::InvalidArgument);
    }

    auto made = SharedPtr<TerrainPatchData>::TryMake(TerrainAllocator(), Token{}, size,
                                                     Move(heights), Move(weights), Move(alpha));
    return made ? DataResult::Success(SharedPtr<const TerrainPatchData>(Move(made.Value())))
                : DataResult::Failure(made.Error());
}

Result<SharedPtr<const TerrainPatchImage>> TerrainPatchData::MakeImage() const noexcept {
    return HoldsHeights() ? PatchDataImage(size_, heights_.View(), 1.0f)
                          : PatchDataImage(size_, weights_.View(), PatchDataFullWeight);
}

Result<SharedPtr<const TerrainPatchImage>> TerrainPatchData::MakeAlphaImage() const noexcept {
    return HoldsAlpha() ? PatchDataImage(size_, alpha_.View(), PatchDataFullWeight)
                        : Result<SharedPtr<const TerrainPatchImage>>::Failure(ErrorCode::NotFound);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
