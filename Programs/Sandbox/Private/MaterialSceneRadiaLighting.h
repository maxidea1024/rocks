#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RendererSystemSettings.h>

#include "MaterialSceneRadiaCommon.h"

// 장면 RL(surface cache 조명과 그 표본 — Docs/Design/Renderer 37.5j절 6, 간접광은 37.5k절 6)이다.
// 바닥, 벽, 상자에 해 하나를 비추고, 카메라 광선이 거리장에서 맞은 자리를 surface cache에서 읽은
// 그림을 CPU 식과 견준다. 카드 캡처, 직접광(37.5h절), 두 거리장의 그림자(37.5i절), 객체 격자, 표본
// 함수, 여러 번 튕긴 간접광(37.5k절)을 끝까지 지난다. 바닥을 지형으로 바꾼 판이 장면 GT의 앞
// 절반이다(MaterialSceneRadiaTerrain.h).
namespace sandbox {

inline constexpr rocks::uint32 RadiaLightingSceneObjects = radia_test::RadiaSceneObjects;
inline constexpr rocks::render::RenderSceneId RadiaLightingSceneId{74, 1, 0};
inline constexpr rocks::IntVec2 RadiaLightingSceneSize{240, 180};

// 프레임 하나가 그리는 것이다.
struct RadiaLightingSceneStep {
    rocks::render::RadiaVisualization mode = rocks::render::RadiaVisualization::SurfaceCache;
    // 카메라 광선이 메시마다의 거리장을 끝까지 추적한다. 거짓이면 전역 거리장만이다.
    bool meshTraces = false;
    // 그림자 광선이 메시마다의 거리장을 추적한다.
    bool meshShadows = true;
    // 간접광을 더한다.
    bool radiosity = false;
    // 이 프레임의 그림을 견준다. 거짓이면 조명이 쌓이기를 기다리는 프레임이다.
    bool compares = true;
    // 화면이 읽은 자리를 되먹여 고해상도 페이지를 찍는다(37.5l절).
    bool feedback = false;
    // 바닥 위에 지형을 띄운다(지형 바닥에서만). 한번 띄우면 끝까지 있다.
    bool canopy = false;
};

// 거리장 mip이 모두 올라오고 카드를 찍을 때까지의 프레임, 직접광만 견주는 프레임, 간접광이 쌓일
// 때까지의 프레임, 간접광을 견주는 프레임, 되먹임이 돌 때까지의 프레임, 고해상도 페이지로 직접광을
// 견주는 프레임이 이어진다. 지형 바닥에서는 떠 있는 지형의 그림자를 견주는 프레임이 끝에 더 있다.
rocks::uint32 RadiaLightingSceneFrames(radia_test::RadiaRoomFloor floor) noexcept;
RadiaLightingSceneStep RadiaLightingSceneStepOf(rocks::uint32 frame) noexcept;

rocks::render::ViewDesc MakeRadiaLightingSceneView(const RadiaLightingSceneStep& step) noexcept;
rocks::render::RendererSystemSettings
RadiaLightingSceneSettings(const RadiaLightingSceneStep& step) noexcept;

using RadiaLightingSceneCheck = void (*)(bool, const char*) noexcept;

// image는 후처리 앞의 장면 색(RGBA16Float, 줄 사이 빈 곳 없음)이다.
void CheckRadiaLightingScene(const RadiaLightingSceneStep& step,
                             const rocks::Array<rocks::uint8>& image,
                             RadiaLightingSceneCheck check) noexcept;

} // namespace sandbox
