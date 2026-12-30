#pragma once

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringView.h>
#include <StaticLighting/Lightmap/LightmapAtlas.h>
#include <StaticLightingCook/LightingDataTags.h>
#include <TargetProfiles/TargetProfile.h>

// atlas 텍스처 칸과 역할 규칙이다(Docs/Design/Ignis 14.6.9절 IG1c2 — 태그 hook과 쿠킹 처리기가 같은
// 테이블을 쓴다).
namespace rocks::static_lighting_cook {

// StaticLightingCook 모듈의 로그 범주다(영어 문구).
inline constexpr LogCategory LogStaticLightingCook{"StaticLightingCook"};

// 라이트맵 텍스처 역할이다.
enum class LightingTextureRole : uint8 {
    None,
    Hq,
    Lq,
    Shadow,
};

// LightmapAtlas의 텍스처 칸 수다(hqCoefficients·lqCoefficients·skyOcclusion·staticShadow).
inline constexpr uint32 LightmapAtlasSlotCount = 4;

// 칸 번호의 역할이다(0 hqCoefficients, 1 lqCoefficients, 2 skyOcclusion, 3 staticShadow).
constexpr LightingTextureRole AtlasSlotRole(uint32 slot) noexcept {
    switch (slot) {
    case 0:
    case 2:
        return LightingTextureRole::Hq;
    case 1:
        return LightingTextureRole::Lq;
    case 3:
        return LightingTextureRole::Shadow;
    default:
        return LightingTextureRole::None;
    }
}

// 칸 번호의 참조 멤버다(번호는 LightmapAtlasSlotCount 미만).
inline ObjectRef<Texture2D>& AtlasSlot(LightmapAtlas& atlas, uint32 slot) noexcept {
    switch (slot) {
    case 0:
        return atlas.hqCoefficients;
    case 1:
        return atlas.lqCoefficients;
    case 2:
        return atlas.skyOcclusion;
    default:
        return atlas.staticShadow;
    }
}

inline const ObjectRef<Texture2D>& AtlasSlot(const LightmapAtlas& atlas, uint32 slot) noexcept {
    return AtlasSlot(const_cast<LightmapAtlas&>(atlas), slot);
}

// 역할의 태그 키다(None이면 빈 키).
constexpr StringView RoleTagKey(LightingTextureRole role) noexcept {
    switch (role) {
    case LightingTextureRole::Hq:
        return LightBakeHqTextureTagKey;
    case LightingTextureRole::Lq:
        return LightBakeLqTextureTagKey;
    case LightingTextureRole::Shadow:
        return LightBakeShadowTextureTagKey;
    default:
        return StringView();
    }
}

// 태그 키의 역할이다(역할 키가 아니면 None).
inline LightingTextureRole RoleOfTagKey(StringView key) noexcept {
    if (key == LightBakeHqTextureTagKey) {
        return LightingTextureRole::Hq;
    }

    if (key == LightBakeLqTextureTagKey) {
        return LightingTextureRole::Lq;
    }

    if (key == LightBakeShadowTextureTagKey) {
        return LightingTextureRole::Shadow;
    }

    return LightingTextureRole::None;
}

// 프로파일이 역할을 쿠킹하는지다(그림자는 늘 — UE LightMap.cpp:3072–3101).
constexpr bool RoleCooked(LightingTextureRole role, const TargetProfile& profile) noexcept {
    switch (role) {
    case LightingTextureRole::Hq:
        return profile.highQualityLightmaps;
    case LightingTextureRole::Lq:
        return profile.lowQualityLightmaps;
    default:
        return true;
    }
}

} // namespace rocks::static_lighting_cook
