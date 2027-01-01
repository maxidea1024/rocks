#include <RenderData/RenderSurfaceMaterialTrace.h>

namespace rocks::render {

namespace {

// 다른 readback tag(지형 grass map 등)와 가르는 위 16 bit("SM")다.
constexpr uint64 SurfaceMaterialTraceTagMagic = 0x534D;
constexpr uint32 SurfaceMaterialTraceTagMagicShift = 48;
constexpr uint32 SurfaceMaterialTraceErrorShift = 32;
constexpr uint64 SurfaceMaterialTraceErrorMask = 0xFFFFu;
constexpr usize SurfaceMaterialTracePixelBytes = 4;
constexpr uint8 SurfaceMaterialTraceHitAlpha = 255;
// MaterialSchema MaxPhysicalMaterialOutputs와 같다. 이 모듈은 MaterialSchema를 쓰지 않는다(시험이
// 두 값을 견준다).
constexpr uint8 SurfaceMaterialTraceMaxOutput = 16;

} // namespace

uint64 EncodeSurfaceMaterialTraceTag(const SurfaceMaterialTraceTag& tag) noexcept {
    return (SurfaceMaterialTraceTagMagic << SurfaceMaterialTraceTagMagicShift) |
           ((static_cast<uint64>(tag.error) & SurfaceMaterialTraceErrorMask)
            << SurfaceMaterialTraceErrorShift) |
           tag.request;
}

bool DecodeSurfaceMaterialTraceTag(uint64 value, SurfaceMaterialTraceTag& out) noexcept {
    if (value >> SurfaceMaterialTraceTagMagicShift != SurfaceMaterialTraceTagMagic) {
        return false;
    }

    out.request = static_cast<uint32>(value);
    out.error = static_cast<ErrorCode>((value >> SurfaceMaterialTraceErrorShift) &
                                       SurfaceMaterialTraceErrorMask);
    return true;
}

Result<SurfaceMaterialTraceAnswer> DecodeSurfaceMaterialTrace(Span<const uint8> pixel) noexcept {
    if (pixel.Size() != SurfaceMaterialTracePixelBytes) {
        return Result<SurfaceMaterialTraceAnswer>::Failure(ErrorCode::CorruptData);
    }

    const uint8 alpha = pixel[3];
    if (alpha == 0) {
        // 지운 값 그대로다.
        const bool isCleared = pixel[0] == 0 && pixel[1] == 0 && pixel[2] == 0;
        return isCleared ? Result<SurfaceMaterialTraceAnswer>::Success(SurfaceMaterialTraceAnswer{})
                         : Result<SurfaceMaterialTraceAnswer>::Failure(ErrorCode::CorruptData);
    }

    if (alpha != SurfaceMaterialTraceHitAlpha || pixel[2] > SurfaceMaterialTraceMaxOutput) {
        return Result<SurfaceMaterialTraceAnswer>::Failure(ErrorCode::CorruptData);
    }

    return Result<SurfaceMaterialTraceAnswer>::Success(SurfaceMaterialTraceAnswer{
        true, pixel[0] | (static_cast<uint32>(pixel[1]) << 8), pixel[2]});
}

} // namespace rocks::render
