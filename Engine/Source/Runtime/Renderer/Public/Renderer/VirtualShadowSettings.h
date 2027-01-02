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

// 광원 종류 하나의 그림자 광선이다(6.2절). 광선을 광원의 면 위 여러 점으로 쏘아 반그림자를 만든다.
struct VirtualShadowRayCounts {
    // 화소마다의 광선 수다. 많을수록 반그림자의 알갱이가 준다. 설정에서 0이면 광선을 쏘지 않고
    // 화소마다 그림자 맵을 한 번 읽는다(그림자의 가장자리가 번지지 않는다).
    uint32 rays = 8;
    // 광선마다의 표본 수다(1 이상). 많을수록 먼 물체의 그림자가 정확히 번진다.
    uint32 samples = 4;

    bool operator==(const VirtualShadowRayCounts&) const noexcept = default;
};

inline constexpr uint32 VirtualShadowMinPages = 512;
inline constexpr uint32 VirtualShadowMaxPages = 16384;
inline constexpr uint32 VirtualShadowMaxPageAge = 100000;
inline constexpr int32 VirtualShadowMaxClipmapLevel = 30;
inline constexpr float VirtualShadowMaxResolutionBias = 4.0f;
inline constexpr float VirtualShadowMaxNormalBias = 100.0f;
// 광선과 표본의 수의 한도다.
inline constexpr uint32 VirtualShadowMaxRays = 64;
inline constexpr uint32 VirtualShadowMaxRaySamples = 64;
inline constexpr float VirtualShadowMaxScreenRayLength = 0.1f;
inline constexpr uint32 VirtualShadowMaxSmallLightUpdates = 1024;
inline constexpr int32 VirtualShadowMaxWorldOffsetLodBias = 16;

// 가상 그림자의 설정이다(Docs/Design/VirtualShadows 7.3절 — CVar render.virtual_shadows.*).
// 기본값은 품질 묶음 quality.shadow의 기본 등급이다.
struct VirtualShadowSettings {
    bool enabled = false;
    // 바뀌지 않은 페이지를 다음 프레임에 다시 쓴다. 끄면 프레임마다 모두 새로 그린다. 그림자가
    // 이상할 때 캐시 탓인지 가르는 데 쓴다.
    bool cache = true;
    // 막는 Polyte 물체에 온전히 가려진 것을 그림자에 그리지 않는다. 그림은 같다. 풀 2048페이지에
    // 43 MiB를 더 쓴다. 다시 켜면 남아 있는 페이지는 새로 그릴 때부터 거른다.
    bool occlusion = true;
    // 필요한 Polyte page가 덜 올라와 성기게 그린 페이지를, page가 올라오면 다시 그린다. 끄면 다른
    // 까닭으로 다시 그릴 때까지 성긴 채로 쓴다. 켜면 카메라가 움직이는 동안 많은 페이지를 거듭
    // 그린다.
    bool invalidateOnLodDelta = false;
    // 풀의 페이지 수다. 페이지 하나가 두 층에 128 KiB를 쓴다.
    uint32 maxPages = 4096;
    // 화소가 읽지 않는 페이지를 풀에 남기는 프레임 수다(1 이상). 길면 다시 본 곳을 새로 그리지
    // 않지만, 그동안 바뀐 물체를 다시 그리는 일이 는다.
    uint32 maxPageAge = 1000;
    // 화면에서 아주 작아 마지막 mip만 읽는 지역 광원은 물체가 움직여도 바로 다시 그리지 않고 차례를
    // 기다린다. 프레임마다 다시 그릴 광원의 수다. 0이면 광원이 가까워질 때까지 다시 그리지 않는다.
    uint32 maxSmallLightUpdates = 1;
    // 방향광의 clipmap 단계 범위다. 단계 L은 카메라 둘레 2^(L+1) cm를 맡는다.
    int32 firstClipmapLevel = 6;
    int32 lastClipmapLevel = 22;
    // 거리로 WPO를 끄는 물체(worldPositionOffsetDisableDistance)를 방향광의 그림자에서 그 거리보다
    // 몇 단계 더 멀리까지 움직이게 하는가다. 1이 줄 때마다 움직이는 범위의 반지름이 절반이 된다.
    // 그 밖의 그림자는 캐시에 남아 다시 그리지 않는다. 작으면 빠르지만, 흔들리는 나무의 그림자가
    // 가까이서 멈춰 보일 수 있다. 해가 낮을수록 그렇다.
    int32 worldOffsetLodBias = 3;
    VirtualShadowResolutionBias directionalBias{-1.5f, -1.5f};
    VirtualShadowResolutionBias localBias{0.0f, 1.0f};
    // 읽는 점을 면의 법선 쪽으로 미는 정도다. 1이면 그 거리에서 보이는 화면 반폭의 1/1000이다. 크면
    // 닿은 곳의 그림자가 뜨고, 작으면 면이 자기 그림자로 얼룩진다.
    float normalBias = 0.5f;
    // Deferred 화면의 표면이 쓰는 그림자 광선이다. 바꿔도 그려 둔 페이지는 그대로 쓴다.
    VirtualShadowRayCounts directionalRays;
    VirtualShadowRayCounts localRays;
    // 광선이 떠나기 전에 화면의 깊이를 따라 건너뛰는 거리를 화면의 세로 반폭으로 나눈 것이다.
    // 화면의 표면과 그림자 맵의 표면이 어긋난 만큼을 건너뛴다. 0이면 건너뛰지 않는다.
    float screenRayLength = 0.015f;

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
