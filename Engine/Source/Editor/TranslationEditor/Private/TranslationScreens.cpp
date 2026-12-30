#include "TranslationScreens.h"

#include <ContentHashing/Blake3Hasher.h>
#include <Core/AtomicFileWrite.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Memory.h>
#include <RasterCodec/RasterEncode.h>

namespace rocks::editor {

namespace {

constexpr StringView ScreensFolder = "/Saved/Localization/Screens";
constexpr StringView ScreenExtension = ".png";
constexpr usize ScreenNameKeyChars = 80;
constexpr usize ScreenNameHashChars = 16;
constexpr usize ScreenNameBytes = 128;
constexpr uint32 ScreenMaxDimension = 8192;
constexpr uint64 ScreenMaxFileBytes = uint64{64} << 20;
constexpr uint64 ScreenMaxPixelBytes = uint64{256} << 20;

constexpr uint32 ScreenPixelBytes = 4;
constexpr uint32 ScreenLabelMargin = 32;
// 레이블과 테두리 사이, 테두리 두께다.
constexpr uint32 ScreenOutlineGap = 2;
constexpr uint32 ScreenOutlineWidth = 2;
constexpr uint8 ScreenOutlineColor[ScreenPixelBytes] = {255, 106, 0, 255};
constexpr uint8 ScreenOpaque = 255;

// 한 축의 구간 [begin, end)다.
struct ScreenRange {
    uint32 begin = 0;
    uint32 end = 0;

    uint32 Size() const noexcept {
        return end - begin;
    }
};

// 레이블이 차지한 픽셀이다. 창 밖이면 빈 구간이다.
ScreenRange LabelRange(float low, float high, uint32 limit) noexcept {
    const float top = static_cast<float>(limit);
    return {static_cast<uint32>(math::Floor(math::Clamp(low, 0.0f, top))),
            static_cast<uint32>(math::Ceil(math::Clamp(high, 0.0f, top)))};
}

// 레이블이 가운데 오는 창 안의 구간이다.
ScreenRange CropRange(const ScreenRange& label, uint32 wanted, uint32 limit) noexcept {
    const uint32 size =
        math::Min(limit, math::Max(wanted, label.Size() + ScreenLabelMargin + ScreenLabelMargin));
    const uint32 center = label.begin + label.Size() / 2;
    const uint32 begin = center > size / 2 ? center - size / 2 : 0;
    const uint32 last = limit - size;
    return {math::Min(begin, last), math::Min(begin, last) + size};
}

// 구간을 amount만큼 늘리고 bounds 안으로 줄여 그 시작부터의 자리로 바꾼다.
ScreenRange ExpandedInside(const ScreenRange& range, uint32 amount,
                           const ScreenRange& bounds) noexcept {
    const uint32 begin = range.begin > amount ? range.begin - amount : 0;
    return {math::Max(begin, bounds.begin) - bounds.begin,
            math::Min(range.end + amount, bounds.end) - bounds.begin};
}

bool IsScreenNameChar(char value) noexcept {
    return (value >= '0' && value <= '9') || (value >= 'A' && value <= 'Z') ||
           (value >= 'a' && value <= 'z');
}

// key의 파일 이름이다. 글자를 바꾸거나 잘라도, 대소문자를 가리지 않는 파일 시스템에서도 해시가
// 키를 가른다.
Result<void> AppendScreenName(StringView key, StringBuilderBase& out) noexcept {
    for (usize at = 0; at < key.ByteCount() && at < ScreenNameKeyChars; ++at) {
        const char value = key.Data()[at];
        out.Append(IsScreenNameChar(value) ? StringView(&key.Data()[at], 1) : StringView("_"));
    }

    char hex[ContentHash::HexBytes + 1];
    Blake3Hasher::Hash(
        Span<const uint8>(reinterpret_cast<const uint8*>(key.Data()), key.ByteCount()))
        .ToHex(hex);
    out.Append("-").Append(StringView(hex, ScreenNameHashChars)).Append(ScreenExtension);
    return out.Status();
}

} // namespace

Result<void> MakeTranslationScreen(const TextPick& pick, raster::RasterImage& out) noexcept {
    const uint64 bytes = uint64{pick.width} * pick.height * ScreenPixelBytes;
    if (bytes == 0 || pick.pixels.Size() != bytes || !pick.area.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ScreenRange labelX = LabelRange(pick.area.min.x, pick.area.max.x, pick.width);
    const ScreenRange labelY = LabelRange(pick.area.min.y, pick.area.max.y, pick.height);
    if (labelX.Size() == 0 || labelY.Size() == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ScreenRange cropX = CropRange(labelX, TranslationScreenWidth, pick.width);
    const ScreenRange cropY = CropRange(labelY, TranslationScreenHeight, pick.height);
    const usize rowBytes = usize{cropX.Size()} * ScreenPixelBytes;
    if (auto sized = out.pixels.TryResize(rowBytes * cropY.Size()); !sized) {
        return sized;
    }

    out.format = raster::PixelFormat::RGBA8;
    out.width = cropX.Size();
    out.height = cropY.Size();
    const ScreenRange innerX = ExpandedInside(labelX, ScreenOutlineGap, cropX);
    const ScreenRange innerY = ExpandedInside(labelY, ScreenOutlineGap, cropY);
    const ScreenRange outerX = ExpandedInside(labelX, ScreenOutlineGap + ScreenOutlineWidth, cropX);
    const ScreenRange outerY = ExpandedInside(labelY, ScreenOutlineGap + ScreenOutlineWidth, cropY);
    for (uint32 y = 0; y < out.height; ++y) {
        const usize source = (usize{cropY.begin + y} * pick.width + cropX.begin) * ScreenPixelBytes;
        uint8* const row = out.pixels.Data() + rowBytes * y;
        platform::MemoryCopy(row, pick.pixels.Data() + source, rowBytes);
        const bool inOuterRow = y >= outerY.begin && y < outerY.end;
        const bool inInnerRow = y >= innerY.begin && y < innerY.end;
        for (uint32 x = 0; x < out.width; ++x) {
            uint8* const pixel = row + usize{x} * ScreenPixelBytes;
            const bool inInner = inInnerRow && x >= innerX.begin && x < innerX.end;
            if (inOuterRow && !inInner && x >= outerX.begin && x < outerX.end) {
                platform::MemoryCopy(pixel, ScreenOutlineColor, ScreenPixelBytes);
            }

            // 창의 알파는 화면에서 뜻이 없다.
            pixel[ScreenPixelBytes - 1] = ScreenOpaque;
        }
    }

    return Result<void>::Success();
}

TranslationScreens::TranslationScreens(Allocator& allocator, platform::FileSystem& files) noexcept
    : allocator_(allocator), files_(files), directory_(allocator) {
}

Result<void> TranslationScreens::SetRoot(StringView root) noexcept {
    String directory(allocator_);
    Result<void> set = directory.TryAssign(root);
    if (set) {
        set = directory.TryAppend(ScreensFolder);
    }

    if (set) {
        directory_ = Move(directory);
    }

    return set;
}

Result<void> TranslationScreens::Save(StringView key,
                                      const raster::RasterImage& image) const noexcept {
    StringBuilder<ScreenNameBytes> name(allocator_);
    Array<uint8> png(allocator_);
    Result<void> ready = AppendScreenName(key, name);
    if (ready) {
        ready = raster::EncodePng(image, allocator_, png);
    }

    if (!ready) {
        return ready;
    }

    const auto written =
        WriteFileAtomically(files_, allocator_, directory_.View(), name.View(), png.View());
    return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
}

Result<bool> TranslationScreens::Load(StringView key, raster::RasterImage& out) const noexcept {
    String path(allocator_);
    if (auto named = PathOf(key, path); !named) {
        return Result<bool>::Failure(named.Error());
    }

    Array<uint8> bytes(allocator_);
    bool existed = false;
    const auto read = ReadWholeFile(files_, path.View(), ScreenMaxFileBytes, bytes, existed);
    if (!read) {
        return Result<bool>::Failure(read.Error());
    }

    if (!existed) {
        return Result<bool>::Success(false);
    }

    raster::DecodeResult decoded(allocator_);
    const raster::DecodeLimits limits{.maxDimension = ScreenMaxDimension,
                                      .maxPixelBytes = ScreenMaxPixelBytes};
    if (auto parsed = raster::DecodePng(allocator_, bytes.View(), limits, decoded); !parsed) {
        return Result<bool>::Failure(parsed.Error());
    }

    if (decoded.image.format != raster::PixelFormat::RGBA8) {
        return Result<bool>::Failure(ErrorCode::Unsupported);
    }

    out = Move(decoded.image);
    return Result<bool>::Success(true);
}

Result<void> TranslationScreens::PathOf(StringView key, String& out) const noexcept {
    StringBuilder<ScreenNameBytes> name(allocator_);
    Result<void> named = AppendScreenName(key, name);
    if (named) {
        named = out.TryAssign(directory_.View());
    }

    if (named) {
        named = out.TryAppend("/");
    }

    return named ? out.TryAppend(name.View()) : Move(named);
}

} // namespace rocks::editor
