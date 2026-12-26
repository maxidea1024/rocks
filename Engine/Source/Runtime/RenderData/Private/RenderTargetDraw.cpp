#include <RenderData/RenderTargetDraw.h>

namespace rocks::render {

namespace {

// 다른 readback tag(지형 grass map "GR", 편집 picking 등)와 가르는 위 16 bit("TD")다.
constexpr uint64 RenderTargetDrawTagMagic = 0x5444;
constexpr uint32 RenderTargetDrawTagMagicShift = 48;
constexpr uint64 RenderTargetDrawErrorMask =
    (1ull << (RenderTargetDrawTagMagicShift - RenderTargetDrawNumberBits)) - 1;

} // namespace

uint64 EncodeRenderTargetDrawTag(const RenderTargetDrawTag& tag) noexcept {
    const uint64 error = static_cast<uint64>(tag.error);
    // 오류 번호가 자리를 넘으면 까닭을 모르는 실패로 싣는다. 성공으로 읽히면 안 된다.
    const uint64 carried = error <= RenderTargetDrawErrorMask
                               ? error
                               : static_cast<uint64>(ErrorCode::DependencyFailed);
    return (RenderTargetDrawTagMagic << RenderTargetDrawTagMagicShift) |
           (carried << RenderTargetDrawNumberBits) |
           (tag.number & (RenderTargetDrawNumberLimit - 1));
}

bool DecodeRenderTargetDrawTag(uint64 value, RenderTargetDrawTag& out) noexcept {
    if (value >> RenderTargetDrawTagMagicShift != RenderTargetDrawTagMagic) {
        return false;
    }

    out.number = value & (RenderTargetDrawNumberLimit - 1);
    out.error =
        static_cast<ErrorCode>((value >> RenderTargetDrawNumberBits) & RenderTargetDrawErrorMask);
    return true;
}

} // namespace rocks::render
