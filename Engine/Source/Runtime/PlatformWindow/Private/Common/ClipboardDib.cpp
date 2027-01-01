#include "ClipboardDib.h"

#include <Base/NumericLimits.h>
#include <Core/Move.h>

namespace rocks::platform {

namespace {

constexpr usize FileHeaderBytes = 14;
constexpr usize FileSizeAt = 2;
constexpr usize FilePixelsAt = 10;
// BITMAPINFOHEADER의 크기와 필드의 자리다.
constexpr uint32 InfoHeaderBytes = 40;
constexpr usize InfoBitCountAt = 14;
constexpr usize InfoCompressionAt = 16;
constexpr usize InfoColorsUsedAt = 32;
constexpr uint32 Bitfields = 3;
constexpr uint32 AlphaBitfields = 6;
constexpr uint32 MaxPaletteBits = 8;
constexpr uint64 PaletteEntryBytes = 4;

uint32 GetUint32(Span<const uint8> from, usize at) noexcept {
    uint32 value = 0;
    for (usize index = 0; index < sizeof(value); ++index) {
        value |= uint32{from[at + index]} << (index * 8);
    }

    return value;
}

void PutUint32(uint8* to, uint32 value) noexcept {
    for (usize index = 0; index < sizeof(value); ++index) {
        to[index] = static_cast<uint8>(value >> (index * 8));
    }
}

// 가장 짧은 머리만 채널 마스크를 머리 뒤에 따로 둔다.
uint32 MaskBytes(uint32 headerBytes, uint32 compression) noexcept {
    if (headerBytes != InfoHeaderBytes) {
        return 0;
    }

    return compression == Bitfields ? 12 : compression == AlphaBitfields ? 16 : 0;
}

} // namespace

Result<void> MakeBmpFromDib(Span<const uint8> dib, Array<uint8>& file) noexcept {
    const uint32 headerBytes = dib.Size() < InfoHeaderBytes ? 0 : GetUint32(dib, 0);
    if (headerBytes < InfoHeaderBytes) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const uint32 bits = dib[InfoBitCountAt] | uint32{dib[InfoBitCountAt + 1]} << 8;
    const uint32 used = GetUint32(dib, InfoColorsUsedAt);
    const uint64 colors = used != 0 ? used : bits <= MaxPaletteBits ? uint64{1} << bits : 0;
    const uint64 pixels = uint64{headerBytes} +
                          MaskBytes(headerBytes, GetUint32(dib, InfoCompressionAt)) +
                          colors * PaletteEntryBytes;
    if (pixels > dib.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const uint64 size = uint64{dib.Size()} + FileHeaderBytes;
    if (size > NumericLimits<uint32>::Max()) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    uint8 header[FileHeaderBytes] = {'B', 'M'};
    PutUint32(header + FileSizeAt, static_cast<uint32>(size));
    PutUint32(header + FilePixelsAt, static_cast<uint32>(pixels + FileHeaderBytes));
    file.Clear();
    auto written = file.TryAppend(Span<const uint8>(header, FileHeaderBytes));
    return written ? file.TryAppend(dib) : Move(written);
}

} // namespace rocks::platform
