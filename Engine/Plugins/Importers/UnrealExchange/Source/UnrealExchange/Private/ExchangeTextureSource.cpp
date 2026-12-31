#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/NumericLimits.h>

#include <ImageCodec/ImageDecode.h>
#include <Platform/Memory.h>
#include <Texture/TextureSource.h>
#include <UnrealExchange/ExchangeTextureSource.h>

// 교환 텍스처 원본 변환이다(Docs/Design/UnrealExchange 4.6절 2번, 4.2절 형식 대응).

namespace rocks {

namespace exchange_texture_source {

// UE 원본 형식 하나를 Rocks 형식으로 옮기는 방법이다.
enum class Conversion : uint8 {
    Copy,
    // BGRA8 → RGBA8(texel마다 B·R 교환).
    SwapBlueRed,
    // BGRE8 → RGBA32F(UE FColor::FromRGBE).
    DecodeRgbe
};

// 4.2절 표 한 행과 그 blob 배치(4.5절 2번)다.
struct FormatEntry {
    StringView name;
    ExchangeBlobLayout layout;
    uint32 components;
    TextureSourceFormat format;
    Conversion conversion;
};

constexpr FormatEntry Formats[] = {
    {"G8", ExchangeBlobLayout::U8, 1, TextureSourceFormat::G8, Conversion::Copy},
    {"BGRA8", ExchangeBlobLayout::U8, 4, TextureSourceFormat::RGBA8, Conversion::SwapBlueRed},
    {"BGRE8", ExchangeBlobLayout::U8, 4, TextureSourceFormat::RGBA32F, Conversion::DecodeRgbe},
    {"RGBA16", ExchangeBlobLayout::U16, 4, TextureSourceFormat::RGBA16, Conversion::Copy},
    {"RGBA16F", ExchangeBlobLayout::F16, 4, TextureSourceFormat::RGBA16F, Conversion::Copy},
    {"G16", ExchangeBlobLayout::U16, 1, TextureSourceFormat::G16, Conversion::Copy},
    {"RGBA32F", ExchangeBlobLayout::F32, 4, TextureSourceFormat::RGBA32F, Conversion::Copy},
    {"R16F", ExchangeBlobLayout::F16, 1, TextureSourceFormat::R16F, Conversion::Copy},
    {"R32F", ExchangeBlobLayout::F32, 1, TextureSourceFormat::R32F, Conversion::Copy},
};

// layers[].gammaSpace 이름(ExchangeGammaSpace 순)이다.
constexpr StringView GammaNames[] = {"Linear", "Pow22", "sRGB"};

// 지원하는 층·블록 수(4.1절 — 둘 이상은 UnsupportedSourceLayout)와 큐브 면 수다.
constexpr uint64 SupportedLayers = 1;
constexpr uint64 SupportedBlocks = 1;
constexpr uint32 CubeFaces = 6;
// uint64 비트 수다(이만큼 밀면 0 — 원본 mip 사슬 길이의 상한, 4번 판정 뒤 mip 수는 이 안이다).
constexpr uint64 UInt64Bits = 64;
constexpr usize MaxSourceMips = UInt64Bits;

// RGBE 해제 상수다(UE FColor::FromRGBE — 2^(e − (128 + 8)), 성분 + 0.5).
constexpr int32 RgbeExponentBias = 136;
constexpr float RgbeComponentBias = 0.5f;
// texel 하나의 byte 수다(BGRA8·BGRE8 u8×4, RGBA32F f32×4).
constexpr usize Rgba8TexelBytes = 4;
constexpr usize Rgba32FTexelBytes = 16;
// double 지수 bias와 가수 비트 수다(2의 거듭제곱을 비트로 만든다).
constexpr int64 DoubleExponentBias = 1023;
constexpr uint32 DoubleMantissaBits = 52;

Result<void> Reject(ExchangeTextureFailure& failure, AssetDiagnosticCode code,
                    ErrorCode error) noexcept {
    failure.code = code;
    failure.error = error;
    return Result<void>::Failure(error);
}

Result<void> Corrupt(ExchangeTextureFailure& failure) noexcept {
    return Reject(failure, AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData);
}

bool ReadUnsigned(JsonValue object, StringView key, uint64& out) noexcept {
    const JsonValue value = object.Find(key);
    if (!value.IsValid() || !value.IsNumber()) {
        return false;
    }

    auto number = value.TryGetUInt64();
    if (!number) {
        return false;
    }

    out = number.Value();
    return true;
}

bool ReadString(JsonValue object, StringView key, StringView& out) noexcept {
    const JsonValue value = object.Find(key);
    if (!value.IsValid() || !value.IsString()) {
        return false;
    }

    out = value.GetString();
    return true;
}

const FormatEntry* FindFormat(StringView name) noexcept {
    for (const FormatEntry& entry : Formats) {
        if (entry.name == name) {
            return &entry;
        }
    }

    return nullptr;
}

// 클래스의 slice 수 규칙이다(4.6절 2번 5).
bool SlicesMatchClass(ExchangeClass type, uint64 slices) noexcept {
    switch (type) {
    case ExchangeClass::Texture2D:
        return slices == 1;
    case ExchangeClass::TextureCube:
        return slices == CubeFaces;
    case ExchangeClass::TextureCubeArray:
        return slices >= CubeFaces && slices % CubeFaces == 0;
    case ExchangeClass::Texture2DArray:
    case ExchangeClass::VolumeTexture:
        return slices >= 1;
    default:
        return false;
    }
}

// mip index의 한 축 크기다(max(1, extent >> index) — UE FTextureSource 원본 mip 규칙).
uint64 MipExtent(uint64 extent, uint64 index) noexcept {
    const uint64 shifted = index < UInt64Bits ? extent >> index : 0;
    return shifted > 0 ? shifted : 1;
}

// 긴 축이 1이 될 때까지의 전체 mip 사슬 길이다(볼륨이면 깊이도 축에 넣는다).
uint64 FullChainLength(uint64 sizeX, uint64 sizeY, uint64 depth) noexcept {
    uint64 longest = sizeX > sizeY ? sizeX : sizeY;
    longest = longest > depth ? longest : depth;
    uint64 length = 1;
    while (longest > 1) {
        longest >>= 1;
        ++length;
    }

    return length;
}

// 층 0 mip의 blob 참조를 asset.blobs 번호로 찾는다(배치·성분·count가 형식과 맞아야 한다).
bool FindPixelBlob(const ExchangeAsset& asset, JsonValue reference, const FormatEntry& format,
                   uint64 texels, usize& index) noexcept {
    StringView hex;
    StringView layout;
    uint64 components = 0;
    uint64 count = 0;
    if (!reference.IsObject() || !ReadString(reference, "blob", hex) ||
        !ReadString(reference, "layout", layout) ||
        !ReadUnsigned(reference, "components", components) ||
        !ReadUnsigned(reference, "count", count)) {
        return false;
    }

    if (layout != StringView(ExchangeBlobLayoutName(format.layout)) ||
        components != format.components || count != texels) {
        return false;
    }

    for (index = 0; index < asset.blobs.Size(); ++index) {
        const ExchangeBlobRef& blob = asset.blobs[index];
        char text[ContentHash::HexBytes + 1];
        blob.digest.ToHex(text);
        if (StringView(text, ContentHash::HexBytes) == hex && blob.layout == format.layout &&
            blob.components == format.components && blob.count == texels) {
            return true;
        }
    }

    return false;
}

// 2^exponent를 float로 만든다(UE ldexpf(1, e) — 지수 0은 따로 처리하므로 e는 [−135, 119]이고 float
// 정상·비정상 범위 안에서 정확하다).
float PowerOfTwo(int32 exponent) noexcept {
    const uint64 bits = static_cast<uint64>(exponent + DoubleExponentBias) << DoubleMantissaBits;
    return static_cast<float>(platform::BitCast<double>(bits));
}

void DecodeRgbe(Span<const uint8> source, uint8* out) noexcept {
    const usize texels = source.Size() / Rgba8TexelBytes;
    for (usize texel = 0; texel < texels; ++texel) {
        const uint8* in = source.Data() + texel * Rgba8TexelBytes;
        // UE 저장 순서 B·G·R·E다.
        const uint8 exponent = in[3];
        float rgba[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        if (exponent != 0) {
            const float scale = PowerOfTwo(static_cast<int32>(exponent) - RgbeExponentBias);
            rgba[0] = (static_cast<float>(in[2]) + RgbeComponentBias) * scale;
            rgba[1] = (static_cast<float>(in[1]) + RgbeComponentBias) * scale;
            rgba[2] = (static_cast<float>(in[0]) + RgbeComponentBias) * scale;
        }

        platform::MemoryCopy(out + texel * Rgba32FTexelBytes, rgba, sizeof(rgba));
    }
}

void SwapBlueRed(Span<const uint8> source, uint8* out) noexcept {
    const usize texels = source.Size() / Rgba8TexelBytes;
    for (usize texel = 0; texel < texels; ++texel) {
        const uint8* in = source.Data() + texel * Rgba8TexelBytes;
        uint8* to = out + texel * Rgba8TexelBytes;
        to[0] = in[2];
        to[1] = in[1];
        to[2] = in[0];
        to[3] = in[3];
    }
}

// source는 4.5절 1번 원본 값, type은 slice 규칙을 정하는 텍스처 클래스다.
Result<void> ConvertInto(const ExchangeAsset& asset, JsonValue source, ExchangeClass type,
                         Span<const Span<const uint8>> blobBytes, ExchangeTextureSource& out,
                         ExchangeTextureFailure& failure) noexcept {
    // 텍스처 클래스가 아니면 호출 계약 위반이다.
    if (!IsExchangeTextureClass(type)) {
        return Reject(failure, AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument);
    }

    uint64 layers = 0;
    uint64 blocks = 0;
    const JsonValue longLat = source.IsObject() ? source.Find("longLat") : JsonValue();
    if (!source.IsObject() || !ReadUnsigned(source, "numLayers", layers) ||
        !ReadUnsigned(source, "numBlocks", blocks) || !longLat.IsValid() || !longLat.IsBool()) {
        return Corrupt(failure);
    }

    // 2. 다층·UDIM·위도경도 큐브(4.1절).
    if (layers != SupportedLayers || blocks != SupportedBlocks || longLat.GetBool()) {
        return Reject(failure, AssetDiagnosticCode::UnsupportedSourceLayout,
                      ErrorCode::Unsupported);
    }

    // 3. 층 0 형식과 감마.
    StringView formatName;
    const JsonValue layerList = source.Find("layers");
    if (!ReadString(source, "format", formatName) || !layerList.IsArray() ||
        layerList.Size() != layers) {
        return Corrupt(failure);
    }

    const JsonValue layer = layerList.At(0);
    StringView layerFormat;
    StringView gammaName;
    const FormatEntry* format = FindFormat(formatName);
    if (format == nullptr || !layer.IsObject() || !ReadString(layer, "format", layerFormat) ||
        layerFormat != formatName || !ReadString(layer, "gammaSpace", gammaName)) {
        return Corrupt(failure);
    }

    bool gammaKnown = false;
    for (usize index = 0; index < sizeof(GammaNames) / sizeof(GammaNames[0]); ++index) {
        if (GammaNames[index] == gammaName) {
            out.gamma = static_cast<ExchangeGammaSpace>(index);
            gammaKnown = true;
        }
    }

    if (!gammaKnown) {
        return Corrupt(failure);
    }

    // 4. 블록 0과 mip 사슬(mip m의 크기는 max(1, n >> m), 볼륨은 깊이도 준다).
    const JsonValue blockList = source.Find("blocks");
    if (!blockList.IsArray() || blockList.Size() != blocks) {
        return Corrupt(failure);
    }

    const JsonValue block = blockList.At(0);
    uint64 blockX = 0;
    uint64 blockY = 0;
    uint64 sizeX = 0;
    uint64 sizeY = 0;
    uint64 slices = 0;
    uint64 mipCount = 0;
    if (!block.IsObject() || !ReadUnsigned(block, "blockX", blockX) ||
        !ReadUnsigned(block, "blockY", blockY) || !ReadUnsigned(block, "sizeX", sizeX) ||
        !ReadUnsigned(block, "sizeY", sizeY) || !ReadUnsigned(block, "numSlices", slices) ||
        !ReadUnsigned(block, "numMips", mipCount) || blockX != 0 || blockY != 0 || sizeX == 0 ||
        sizeY == 0 || slices == 0 || mipCount == 0) {
        return Corrupt(failure);
    }

    const bool volume = type == ExchangeClass::VolumeTexture;
    const JsonValue mips = block.Find("mips");
    if (!mips.IsArray() || mips.Size() != mipCount ||
        mipCount > FullChainLength(sizeX, sizeY, volume ? slices : 1)) {
        return Corrupt(failure);
    }

    for (uint64 index = 0; index < mipCount; ++index) {
        const JsonValue mip = mips.At(static_cast<usize>(index));
        uint64 mipX = 0;
        uint64 mipY = 0;
        uint64 mipSlices = 0;
        if (!mip.IsObject() || !ReadUnsigned(mip, "sizeX", mipX) ||
            !ReadUnsigned(mip, "sizeY", mipY) || !ReadUnsigned(mip, "numSlices", mipSlices) ||
            mipX != MipExtent(sizeX, index) || mipY != MipExtent(sizeY, index) ||
            mipSlices != (volume ? MipExtent(slices, index) : slices)) {
            return Corrupt(failure);
        }
    }

    // 5. 클래스 slice 규칙과 크기 상한(파일 임포트와 같다 — mip 0으로 보고 사슬 전체 byte 수가
    // 넘치면 거부한다).
    if (!SlicesMatchClass(type, slices)) {
        return Reject(failure, AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData);
    }

    const uint32 texelBytes = TextureSourceTexelBytes(format->format);
    if (sizeX > image::ImageDecodeLimits::DefaultMaxDimension ||
        sizeY > image::ImageDecodeLimits::DefaultMaxDimension ||
        slices > image::ImageDecodeLimits::DefaultMaxSlices ||
        sizeX * sizeY * slices > image::ImageDecodeLimits::DefaultMaxPixelBytes / texelBytes) {
        return Reject(failure, AssetDiagnosticCode::InvalidSource, ErrorCode::CapacityExceeded);
    }

    const uint64 totalBytes =
        TextureSourceBytes(format->format, static_cast<uint32>(sizeX), static_cast<uint32>(sizeY),
                           static_cast<uint32>(slices), static_cast<uint32>(mipCount), volume);
    if (totalBytes == 0 || totalBytes > static_cast<uint64>(NumericLimits<usize>::Max())) {
        return Reject(failure, AssetDiagnosticCode::InvalidSource, ErrorCode::CapacityExceeded);
    }

    // 6. mip마다 층 0의 blob(배치·byte 수).
    usize blobIndices[MaxSourceMips] = {};
    for (uint64 index = 0; index < mipCount; ++index) {
        const uint64 texels = MipExtent(sizeX, index) * MipExtent(sizeY, index) *
                              (volume ? MipExtent(slices, index) : slices);
        const JsonValue pixels = mips.At(static_cast<usize>(index)).Find("pixels");
        usize blob = 0;
        if (!pixels.IsArray() || pixels.Size() != layers ||
            !FindPixelBlob(asset, pixels.At(0), *format, texels, blob)) {
            return Corrupt(failure);
        }

        // blobBytes는 asset.blobs와 같은 순서·수여야 한다(호출 계약).
        if (blob >= blobBytes.Size()) {
            return Reject(failure, AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument);
        }

        const uint64 expected =
            texels * format->components * ExchangeBlobElementBytes(format->layout);
        if (static_cast<uint64>(blobBytes[blob].Size()) != expected) {
            return Corrupt(failure);
        }

        blobIndices[index] = blob;
    }

    // 7. 형식 대응(mip 0부터 차례로 잇는다 — TextureSource bulk 배치).
    if (auto resized = out.pixels.TryResize(static_cast<usize>(totalBytes)); !resized) {
        return resized;
    }

    usize offset = 0;
    for (uint64 index = 0; index < mipCount; ++index) {
        const Span<const uint8> bytes = blobBytes[blobIndices[index]];
        uint8* target = out.pixels.Data() + offset;
        switch (format->conversion) {
        case Conversion::Copy:
            platform::MemoryCopy(target, bytes.Data(), bytes.Size());
            break;
        case Conversion::SwapBlueRed:
            SwapBlueRed(bytes, target);
            break;
        case Conversion::DecodeRgbe:
            DecodeRgbe(bytes, target);
            break;
        }

        const uint64 texels = MipExtent(sizeX, index) * MipExtent(sizeY, index) *
                              (volume ? MipExtent(slices, index) : slices);
        offset += static_cast<usize>(texels * texelBytes);
    }

    out.format = format->format;
    out.sizeX = static_cast<uint32>(sizeX);
    out.sizeY = static_cast<uint32>(sizeY);
    out.numSlices = static_cast<uint32>(slices);
    out.numMips = static_cast<uint32>(mipCount);
    return Result<void>::Success();
}

} // namespace exchange_texture_source

Result<void> ConvertExchangeTextureSourceValue(const ExchangeAsset& asset, JsonValue source,
                                               ExchangeClass type,
                                               Span<const Span<const uint8>> blobBytes,
                                               ExchangeTextureSource& out,
                                               ExchangeTextureFailure& failure) noexcept {
    using namespace exchange_texture_source;
    out.format = TextureSourceFormat::Invalid;
    out.sizeX = 0;
    out.sizeY = 0;
    out.numSlices = 0;
    out.numMips = 0;
    out.gamma = ExchangeGammaSpace::Linear;
    out.pixels.Clear();
    failure = ExchangeTextureFailure();
    auto converted = ConvertInto(asset, source, type, blobBytes, out, failure);
    if (!converted) {
        out.format = TextureSourceFormat::Invalid;
        out.sizeX = 0;
        out.sizeY = 0;
        out.numSlices = 0;
        out.numMips = 0;
        out.gamma = ExchangeGammaSpace::Linear;
        out.pixels.Clear();
    }

    return converted;
}

Result<void> ConvertExchangeTextureSource(const ExchangeAsset& asset,
                                          Span<const Span<const uint8>> blobBytes,
                                          ExchangeTextureSource& out,
                                          ExchangeTextureFailure& failure) noexcept {
    const JsonValue source = asset.data.IsObject() ? asset.data.Find("source") : JsonValue();
    return ConvertExchangeTextureSourceValue(asset, source, asset.exchangeClass, blobBytes, out,
                                             failure);
}

} // namespace rocks
