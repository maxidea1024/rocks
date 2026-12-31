#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 광원 종류마다의 해상도 치우침이다. 1이면 한 단계 성기고 −1이면 한 단계 또렷하다. 움직이는 광원의
// 값을 따로 둔다.
struct VirtualShadowResolutionBias {
    float still = 0.0f;
    float moving = 0.0f;

    bool operator==(const VirtualShadowResolutionBias&) const noexcept = default;
};

inline constexpr uint32 VirtualShadowMinPages = 512;
inline constexpr uint32 VirtualShadowMaxPages = 16384;
inline constexpr uint32 VirtualShadowMaxPageAge = 100000;
inline constexpr int32 VirtualShadowMaxClipmapLevel = 30;
inline constexpr float VirtualShadowMaxResolutionBias = 4.0f;
inline constexpr float VirtualShadowMaxNormalBias = 100.0f;

// 가상 그림자의 설정이다(Docs/Design/VirtualShadows 7.3절 — CVar render.virtual_shadows.*).
struct VirtualShadowSettings {
    bool enabled = false;
    // 바뀌지 않은 페이지를 다음 프레임에 다시 쓴다. 끄면 프레임마다 모두 새로 그린다. 그림자가
    // 이상할 때 캐시 탓인지 가르는 데 쓴다.
    bool cache = true;
    // 풀의 페이지 수다. 페이지 하나가 두 층에 128 KiB를 쓴다.
    uint32 maxPages = 2048;
    // 화소가 읽지 않는 페이지를 풀에 남기는 프레임 수다(1 이상). 길면 다시 본 곳을 새로 그리지
    // 않지만, 그동안 바뀐 물체를 다시 그리는 일이 는다.
    uint32 maxPageAge = 1000;
    // 방향광의 clipmap 단계 범위다. 단계 L은 카메라 둘레 2^(L+1) cm를 맡는다.
    int32 firstClipmapLevel = 6;
    int32 lastClipmapLevel = 22;
    VirtualShadowResolutionBias directionalBias;
    VirtualShadowResolutionBias localBias{0.0f, 1.0f};
    // 읽는 점을 면의 법선 쪽으로 미는 정도다. 1이면 그 거리에서 보이는 화면 반폭의 1/1000이다. 크면
    // 닿은 곳의 그림자가 뜨고, 작으면 면이 자기 그림자로 얼룩진다.
    float normalBias = 0.5f;

    bool operator==(const VirtualShadowSettings&) const noexcept = default;
};

// 범위를 벗어난 값을 가장 가까운 허용 값으로 맞춘다. 마지막 단계가 첫 단계보다 작으면 첫 단계와
// 같게 하고, 숫자가 아닌 치우침은 0으로 한다.
//
// 사용 예:
//   VirtualShadowSettings settings;
//   settings.maxPages = 100;
//   settings = ClampVirtualShadowSettings(settings);   // maxPages는 512다
ROCKS_RENDERER_API VirtualShadowSettings
ClampVirtualShadowSettings(const VirtualShadowSettings& settings) noexcept;

} // namespace rocks::render
