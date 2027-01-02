#include "PlantBarkSource.h"

#include "PlantAssetAccess.h"

#include <AssetRuntime/FilePackageBulkStore.h>
#include <Base/Compiler.h>
#include <DeterministicMath/DeterministicMath.h>
#include <Texture/Texture.generated.h>
#include <TextureTools/TextureLinearDecode.h>

namespace rocks::plant {

namespace {

// 원본의 byte로 decode를 부른다. 큰 그림이므로 푼 byte를 패키지에 남기지 않는다.
template <class Decode>
Result<void> DecodeBark([[maybe_unused]] Allocator& allocator,
                        [[maybe_unused]] EditorPackageSet& packages,
                        [[maybe_unused]] const SoftObjectRef<Texture2D>& texture,
                        [[maybe_unused]] const Decode& decode) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    auto object = OpenPlantAsset(packages, texture);
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    FilePackageBulkStore* const store = packages.Find(texture.asset)->store;
    return ReadPlantAsset<Texture2D>(
        packages.Registry(), packages.Access(), object.Value(),
        [&](const Texture2D& value) noexcept -> Result<void> {
            if (store == nullptr || value.source.format == TextureSourceFormat::Invalid) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            Array<uint8> scratch(allocator);
            auto bytes = store->ReadTransientBulk(value.source.bulk, scratch);
            return bytes ? decode(value, bytes.Value()) : Result<void>::Failure(bytes.Error());
        });
#else
    return Result<void>::Failure(ErrorCode::Unsupported);
#endif
}

float OpenGamma(float encoded, TextureSourceGamma gamma) noexcept {
    return static_cast<float>(gamma == TextureSourceGamma::Srgb
                                  ? deterministic::SrgbToLinear(encoded)
                                  : deterministic::Gamma22ToLinear(encoded));
}

} // namespace

Result<PlantBarkSource>
ReadPlantBarkSource([[maybe_unused]] EditorPackageSet& packages,
                    [[maybe_unused]] const SoftObjectRef<Texture2D>& texture) noexcept {
    using Out = Result<PlantBarkSource>;
#if ROCKS_WITH_EDITOR_DATA
    auto object = OpenPlantAsset(packages, texture);
    if (!object) {
        return Out::Failure(object.Error());
    }

    PlantBarkSource source;
    auto read = ReadPlantAsset<Texture2D>(packages.Registry(), packages.Access(), object.Value(),
                                          [&](const Texture2D& value) noexcept {
                                              source.size = {.width = value.source.sizeX,
                                                             .height = value.source.sizeY};
                                              source.format = value.source.format;
                                              source.gamma = TextureSourceGammaOf(value);
                                              source.flipsGreen = value.flipGreenChannel != 0;
                                              source.compression = value.compressionSettings;
                                              source.pixels = value.source.bulk.hash;
                                              return Result<void>::Success();
                                          });
    if (!read) {
        return Out::Failure(read.Error());
    }

    return source.format != TextureSourceFormat::Invalid && source.size.width > 0 &&
                   source.size.height > 0
               ? Out::Success(source)
               : Out::Failure(ErrorCode::NotFound);
#else
    return Out::Failure(ErrorCode::Unsupported);
#endif
}

Result<void> ReadPlantBarkColors(EditorPackageSet& packages,
                                 const SoftObjectRef<Texture2D>& texture,
                                 Array<LinearColor>& out) noexcept {
    return DecodeBark(
        out.GetAllocator(), packages, texture,
        [&out]([[maybe_unused]] const Texture2D& value,
               [[maybe_unused]] Span<const uint8> bytes) noexcept -> Result<void> {
#if ROCKS_WITH_EDITOR_DATA
            if (auto decoded = DecodeTextureSourceLinear(out.GetAllocator(), value.source,
                                                         TextureSourceGammaOf(value), bytes, out);
                !decoded) {
                return decoded;
            }

            if (value.flipGreenChannel != 0) {
                for (LinearColor& texel : out) {
                    texel.g = 1.0f - texel.g;
                }
            }
#endif
            return Result<void>::Success();
        });
}

Result<void> ReadPlantBarkValues(EditorPackageSet& packages,
                                 const SoftObjectRef<Texture2D>& texture, bool isRaw,
                                 Array<float>& out) noexcept {
    return DecodeBark(
        out.GetAllocator(), packages, texture,
        [&out, isRaw]([[maybe_unused]] const Texture2D& value,
                      [[maybe_unused]] Span<const uint8> bytes) noexcept -> Result<void> {
#if ROCKS_WITH_EDITOR_DATA
            if (auto decoded = DecodeTextureSourceChannel(value.source, bytes, out); !decoded) {
                return decoded;
            }

            const TextureSourceGamma gamma = TextureSourceGammaOf(value);
            if (!isRaw && gamma != TextureSourceGamma::Linear) {
                // 감마는 8비트 원본에만 있다.
                float opened[256];
                for (uint32 level = 0; level < 256; ++level) {
                    opened[level] = OpenGamma(static_cast<float>(level) / 255.0f, gamma);
                }

                for (float& texel : out) {
                    texel = opened[static_cast<uint8>(texel * 255.0f + 0.5f)];
                }
            }
#else
            (void)isRaw;
#endif
            return Result<void>::Success();
        });
}

} // namespace rocks::plant
