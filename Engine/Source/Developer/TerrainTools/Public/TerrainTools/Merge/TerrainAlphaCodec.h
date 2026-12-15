#pragma once

#include <Base/Types.h>

namespace rocks {

// alpha 섞기 layer의 16 bit alpha 값 부호다(Docs/Design/Terrain 2.3절·5.1절 3 — UE PackHeightAlpha·
// UnpackHeightAlpha·PackWeightAlpha·UnpackWeightAlpha, LandscapeCommon.ush:43–93, 그리고
// LegacyAlphaBlend의 ExtractAlpha, LandscapeEditLayersHeightmaps.usf:60–65). 상위 14 bit가 alpha,
// 하위 2 bit가 섞기 표지다. 높이 alpha와 weight alpha가 같은 부호를 쓴다.
//
// 표지 값: 0 = 더하기(Additive), 1 = 작은 쪽(Min — LegacyAlphaBlend에서는 "내림"), 2 = 큰 쪽(Max —
// LegacyAlphaBlend에서는 "올림"), 3 = 섞기(AlphaBlend — LegacyAlphaBlend에서는 올림·내림 둘 다).
//
// 사용 예:
//   const uint16 packed = TerrainAlphaCodec::Pack(0.5f, TerrainAlphaCodec::FlagMax);
//   const float alpha = TerrainAlphaCodec::UnpackAlpha(packed);   // 약 0.5
//   const uint8 flags = TerrainAlphaCodec::UnpackFlags(packed);   // 2
struct ROCKS_TERRAINTOOLS_API TerrainAlphaCodec {
    static constexpr uint8 FlagAdditive = 0;
    static constexpr uint8 FlagMin = 1u << 0;
    static constexpr uint8 FlagMax = 1u << 1;
    static constexpr uint8 FlagAlphaBlend = FlagMin | FlagMax;
    static constexpr uint16 FlagMask = 0x3;
    // alpha 1·더하기 = Pack(1, FlagAdditive)다. weight alpha 평면이 없을 때와 같은 값이다(UE
    // PackWeightAlpha(1, NONE)).
    static constexpr uint16 PackedOpaqueAdditive = 0xFFFC;

    // alpha(0–1)와 표지를 16 bit로 만든다(UE PackHeightAlpha: (uint)clamp(alpha × 65535, 0,
    // 65535)를 정수로 자른 뒤 하위 2 bit를 표지로 바꾼다). NaN은 계약 위반이며 Debug 빌드에서
    // assert로 멈추고 Release에서는 alpha 0으로 포장한다.
    static uint16 Pack(float alpha, uint8 flags) noexcept;

    // 상위 14 bit alpha를 0–1로 푼다(UE UnpackHeightAlpha: (값 >> 2) / (2¹⁴ − 1)).
    // LegacyAlphaBlend의 ExtractAlpha((값 & 0xFFFC) / 65532)와 같은 float 값이다.
    static float UnpackAlpha(uint16 packed) noexcept;

    // 하위 2 bit 표지를 푼다.
    static constexpr uint8 UnpackFlags(uint16 packed) noexcept {
        return static_cast<uint8>(packed & FlagMask);
    }
};

} // namespace rocks
