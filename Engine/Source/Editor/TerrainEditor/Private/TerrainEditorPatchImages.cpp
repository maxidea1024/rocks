// 텍스처 패치가 읽는 텍스처를 에셋에서 풀기(Docs/Design/Terrain 15.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "RenderTargets/TerrainPatchTargets.h"
#include "TerrainEditorTextureOpen.h"
#include "Tools/TerrainTextureStrips.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Error.h>
#include <Core/Math/Color.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <TerrainEditor/TerrainEditorPatchImages.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <Texture/RenderTargetTexture.h>
#include <TextureTools/TextureLinearDecode.h>

namespace rocks {

namespace {

// 풀기를 바꾸면 올린다. 저장된 지형의 패치가 다시 병합된다.
constexpr uint32 PatchImageDecodeVersion = 1;
constexpr usize PatchImagePackedTexelBytes = 4;
constexpr float PatchImagePackedHigh = 256.0f;

bool PatchImageIsGrey(TextureSourceFormat format) noexcept {
    switch (format) {
    case TextureSourceFormat::G8:
    case TextureSourceFormat::G16:
    case TextureSourceFormat::R16F:
    case TextureSourceFormat::R32F:
    case TextureSourceFormat::GA8:
    case TextureSourceFormat::GA16:
        return true;
    default:
        return false;
    }
}

bool PatchImageHasAlpha(TextureSourceFormat format) noexcept {
    return !PatchImageIsGrey(format) || format == TextureSourceFormat::GA8 ||
           format == TextureSourceFormat::GA16;
}

float PatchImageValue(const LinearColor& texel, TextureSourceFormat format,
                      TerrainPatchImageChannel channel) noexcept {
    float value = 0.0f;
    if (channel == TerrainPatchImageChannel::Alpha) {
        value = PatchImageHasAlpha(format) ? texel.a : 1.0f;
    } else if (PatchImageIsGrey(format)) {
        value = texel.r;
    } else if (channel == TerrainPatchImageChannel::Green) {
        value = texel.g;
    } else if (channel == TerrainPatchImageChannel::Blue) {
        value = texel.b;
    } else {
        value = channel == TerrainPatchImageChannel::Luminance ? texel.Luminance() : texel.r;
    }

    return math::IsFinite(value) ? value : 0.0f;
}

// 감마를 풀지 않은 R과 G를 높이의 위와 아래 byte로 읽는다.
Result<void> PatchImageReadPacked(const TextureSource& source, Span<const uint8> bulk,
                                  Array<float>& out) noexcept {
    if (source.format != TextureSourceFormat::RGBA8) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const usize count = usize{source.sizeX} * source.sizeY;
    if (bulk.Size() < count * PatchImagePackedTexelBytes) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    for (usize texel = 0; texel < count; ++texel) {
        const uint8* const bytes = bulk.Data() + texel * PatchImagePackedTexelBytes;
        // 자리를 잡았으므로 실패하지 않는다.
        (void)out.TryPushBack(static_cast<float>(bytes[0]) * PatchImagePackedHigh +
                              static_cast<float>(bytes[1]));
    }

    return Result<void>::Success();
}

template <class T>
void PatchImageHashNumber(ContentHasher& hasher, T value) noexcept {
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(&value), sizeof(value)));
}

TerrainPatchImageSource::Description PatchImageDescribe(const Texture2D& texture) noexcept {
    const TextureSource& source = texture.source;
    ContentHasher hasher;
    PatchImageHashNumber(hasher, PatchImageDecodeVersion);
    hasher.Update(Span<const uint8>(source.bulk.hash.bytes));
    PatchImageHashNumber(hasher, source.bulk.rawBytes);
    PatchImageHashNumber(hasher, static_cast<uint32>(source.format));
    PatchImageHashNumber(hasher, source.sizeX);
    PatchImageHashNumber(hasher, source.sizeY);
    PatchImageHashNumber(hasher, static_cast<uint32>(TextureSourceGammaOf(texture)));
    return {.state = hasher.Finish(),
            .size = IntVec2(static_cast<int32>(source.sizeX), static_cast<int32>(source.sizeY))};
}

bool PatchImageIsRenderTarget(editor::EditorWorldServices& services,
                              const AssetId& texture) noexcept {
    auto opened = TerrainEditorOpenAsset(services, texture);
    if (!opened) {
        return false;
    }

    EditorPackageSet& set = *opened.Value().set;
    return set.Registry()
        .Resolve<RenderTargetTexture2D>(set.Access(), opened.Value().representative)
        .IsOk();
}

} // namespace

Result<TerrainPatchImageSource::Description>
TerrainEditorPatchImages::Describe(const AssetId& texture) noexcept {
    using Described = Result<Description>;
    auto described = VisitTerrainEditorTexture<Described>(
        services_, texture, [](const Texture2D& value, const Package&) noexcept -> Described {
            return Described::Success(PatchImageDescribe(value));
        });
    // Texture2D가 아니다.
    if (!described && described.Error() == ErrorCode::InvalidArgument &&
        PatchImageIsRenderTarget(services_, texture)) {
        return targets_ != nullptr ? targets_->Describe(texture)
                                   : Described::Failure(ErrorCode::Unsupported);
    }

    return described;
}

void TerrainEditorPatchImages::SetTargets(TerrainPatchTargets* targets) noexcept {
    targets_ = targets;
    TargetsChanged();
}

void TerrainEditorPatchImages::PackagesChanged() noexcept {
    ++serial_;
    if (targets_ != nullptr) {
        targets_->RetryFailed();
    }
}

void TerrainEditorPatchImages::BeginReview() noexcept {
    if (targets_ != nullptr) {
        targets_->BeginReview();
    }
}

void TerrainEditorPatchImages::EndReview() noexcept {
    if (targets_ != nullptr) {
        targets_->EndReview();
    }
}

void TerrainEditorPatchImages::Clear() noexcept {
    entries_.Clear();
    failures_.Clear();
    reported_.Clear();
    if (targets_ != nullptr) {
        targets_->Clear();
    }
}

void TerrainEditorPatchImages::ForgetOldFailures() noexcept {
    if (failureSerial_ != serial_) {
        failures_.Clear();
        reported_.Clear();
        failureSerial_ = serial_;
    }
}

bool TerrainEditorPatchImages::ShouldReport(const AssetId& texture) noexcept {
    // render target을 읽는 중이면 곧 온다.
    if (targets_ != nullptr && targets_->IsPending(texture)) {
        return false;
    }

    ForgetOldFailures();
    if (reported_.Contains(texture)) {
        return false;
    }

    // 기억하지 못하면 다음에 한 번 더 알린다.
    (void)reported_.TryPushBack(texture);
    return true;
}

Result<SharedPtr<const TerrainPatchImage>>
TerrainEditorPatchImages::Find(const AssetId& texture, TerrainPatchImageChannel channel) noexcept {
    using Found = Result<SharedPtr<const TerrainPatchImage>>;
    auto described = Describe(texture);
    if (!described) {
        return Found::Failure(described.Error());
    }

    ForgetOldFailures();
    for (const Failure& failure : failures_) {
        if (failure.texture == texture && failure.channel == channel) {
            return Found::Failure(failure.error);
        }
    }

    ++uses_;
    usize index = 0;
    while (index < entries_.Size() &&
           (entries_[index].texture != texture || entries_[index].channel != channel)) {
        ++index;
    }

    if (index < entries_.Size() && entries_[index].state == described.Value().state) {
        entries_[index].lastUse = uses_;
        return Found::Success(entries_[index].image);
    }

    auto image = Decode(texture, channel);
    if (!image) {
        // 메모리가 모자란 것은 텍스처의 탓이 아니므로 다음에 다시 푼다.
        if (image.Error() != ErrorCode::OutOfMemory) {
            (void)failures_.TryPushBack(Failure{texture, channel, image.Error()});
        }

        return image;
    }

    Entry entry;
    entry.texture = texture;
    entry.channel = channel;
    entry.state = described.Value().state;
    entry.image = image.Value();
    entry.lastUse = uses_;
    if (index < entries_.Size()) {
        entries_[index] = Move(entry);
    } else if (auto added = entries_.TryPushBack(Move(entry)); !added) {
        return Found::Failure(added.Error());
    }

    Trim();
    return image;
}

Result<SharedPtr<const TerrainPatchImage>>
TerrainEditorPatchImages::Decode(const AssetId& texture,
                                 TerrainPatchImageChannel channel) noexcept {
    using Found = Result<SharedPtr<const TerrainPatchImage>>;
    const auto decode =
        [channel](const Texture2D& value,
                  Span<const uint8> bulk) noexcept -> Result<SharedPtr<const TerrainPatchImage>> {
        const TextureSource& source = value.source;
        TerrainPatchImage image;
        image.size = IntVec2(static_cast<int32>(source.sizeX), static_cast<int32>(source.sizeY));
        if (auto reserved = image.values.TryReserve(usize{source.sizeX} * source.sizeY);
            !reserved) {
            return Found::Failure(reserved.Error());
        }

        const auto keep = [&](Span<const LinearColor> texels) noexcept {
            for (const LinearColor& texel : texels) {
                // 자리를 잡았으므로 실패하지 않는다.
                (void)image.values.TryPushBack(PatchImageValue(texel, source.format, channel));
            }
        };
        auto read =
            channel == TerrainPatchImageChannel::PackedHeight
                ? PatchImageReadPacked(source, bulk, image.values)
                : DecodeTerrainTextureStrips(source, TextureSourceGammaOf(value), bulk, keep);
        if (!read) {
            return Found::Failure(read.Error());
        }

        auto made = SharedPtr<TerrainPatchImage>::TryMake(TerrainAllocator(), Move(image));
        return made ? Found::Success(SharedPtr<const TerrainPatchImage>(Move(made.Value())))
                    : Found::Failure(made.Error());
    };
    auto image = ReadTerrainEditorTexture<Found>(services_, texture, decode);
    if (!image && image.Error() == ErrorCode::InvalidArgument && targets_ != nullptr &&
        PatchImageIsRenderTarget(services_, texture)) {
        return targets_->Decode(texture, channel);
    }

    return image;
}

void TerrainEditorPatchImages::Trim() noexcept {
    usize bytes = 0;
    for (const Entry& entry : entries_) {
        bytes += entry.image->values.Size() * sizeof(float);
    }

    while (bytes > cacheBytes_ && entries_.Size() > 1) {
        usize oldest = 0;
        for (usize index = 1; index < entries_.Size(); ++index) {
            oldest = entries_[index].lastUse < entries_[oldest].lastUse ? index : oldest;
        }

        if (entries_[oldest].lastUse == uses_) {
            return;
        }

        bytes -= entries_[oldest].image->values.Size() * sizeof(float);
        (void)entries_.TryRemoveAtSwap(oldest);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
