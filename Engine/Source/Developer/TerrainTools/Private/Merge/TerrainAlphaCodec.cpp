// alpha 섞기 layer의 16 bit alpha 부호(Docs/Design/Terrain 2.3절 — UE LandscapeCommon.ush:43–93).
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <TerrainTools/Merge/TerrainAlphaCodec.h>

namespace rocks {

namespace {

constexpr float AlphaCodecFullScale = 65535.0f;
// 상위 14 bit alpha의 최대값이다(2¹⁴ − 1).
constexpr float AlphaCodecMaxAlpha = 16383.0f;
constexpr uint32 AlphaCodecAlphaMask = 0xFFFCu;
constexpr uint32 AlphaCodecAlphaShift = 2;

} // namespace

uint16 TerrainAlphaCodec::Pack(float alpha, uint8 flags) noexcept {
    ROCKS_ASSERT(!math::IsNaN(alpha));
    // Release에서 NaN을 정수로 바꾸는 미정의 동작을 막는다(alpha 0으로 본다).
    const float defined = math::IsNaN(alpha) ? 0.0f : alpha;
    // UE: PackedAlpha = (uint)clamp(InAlpha * 65535.0f, 0.0f, 65535.0f) — 정수 변환은 자름이다.
    const float scaled = math::Clamp(defined * AlphaCodecFullScale, 0.0f, AlphaCodecFullScale);
    const uint32 packedAlpha = static_cast<uint32>(scaled);
    return static_cast<uint16>((packedAlpha & AlphaCodecAlphaMask) | (flags & FlagMask));
}

float TerrainAlphaCodec::UnpackAlpha(uint16 packed) noexcept {
    return static_cast<float>(static_cast<uint32>(packed) >> AlphaCodecAlphaShift) /
           AlphaCodecMaxAlpha;
}

} // namespace rocks
