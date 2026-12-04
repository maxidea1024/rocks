#include <UiWindowHost/Capture/PpmImage.h>

#include <Core/Text/StringBuilder.h>

namespace rocks::ui {

namespace {

// RGBA 한 화소의 byte 수와 PPM이 쓰는 RGB byte 수다.
constexpr usize RgbaBytes = 4;
constexpr usize RgbBytes = 3;
// PPM 머리("P6\n<폭> <높이>\n255\n")가 들어갈 크기다(10진 32bit 둘 + 고정 글자).
constexpr usize PpmHeaderBytes = 40;

} // namespace

Result<void> EncodePpm(Span<const uint8> rgba, uint32 width, uint32 height,
                       Array<uint8>& out) noexcept {
    const usize pixels = static_cast<usize>(width) * height;
    if (pixels == 0 || rgba.Size() != pixels * RgbaBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    char headerBytes[PpmHeaderBytes];
    FixedStringBuilder header{Span<char>(headerBytes)};
    if (auto formatted = header.TryAppendFormat("P6\n{} {}\n255\n", width, height); !formatted) {
        return formatted;
    }

    const StringView prefix = header.View();
    if (auto sized = out.TryResize(prefix.ByteCount() + pixels * RgbBytes); !sized) {
        return sized;
    }

    usize written = 0;
    for (char byte : prefix) {
        out[written++] = static_cast<uint8>(byte);
    }

    for (usize i = 0; i < rgba.Size(); i += RgbaBytes) {
        out[written++] = rgba[i];
        out[written++] = rgba[i + 1];
        out[written++] = rgba[i + 2];
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
