#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <RenderData/RenderReflectionCaptureDesc.h>
#include <RenderData/ViewDesc.h>

// 장면 RC(실행 중 반사 capture 갱신 — Docs/Design/Renderer 53.9절 FU9)다. 원점 카메라가 +X의 금속성
// 벽을 보고, 벽은 뒤쪽 바닥에 놓인 발광판을 반사 capture 하나로 비춘다. 발광판도 뒷벽도 화면에는
// 안 보이므로 벽의 색이 곧 capture의 내용이다. 광원은 없다.
//
// fade와 섞기는 합성에 선형으로 들어간다. 그래서 중간 프레임의 색을 양 끝 프레임의 색에서 계산해
// 화소마다 대조한다. sky light 배율도 같은 방법으로 본다.
namespace sandbox {

inline constexpr rocks::IntVec2 CaptureRefreshSceneSize(128, 128);

enum class CaptureRefreshFrame : rocks::uint8 {
    // 첫 적재: 옛 자리의 발광판을 찍는다.
    Loaded,
    Idle,
    // 발광판을 옮기고 부드러운 다시 찍기를 요청한다. 새 내용의 비율은 0이다.
    BlendStarted,
    Blended,
    Refreshed,
    Removed,
    // capture를 다시 넣는다. fade는 0이다.
    FadeStarted,
    HalfFaded,
    Shown,
    // 유한한 먼 평면이 발광판을 자른다.
    FarPlane,
    // 먼 평면 없이 발광판을 그 거리에서 끝나게 줄인다.
    CutEmitter,
    // sky light를 넣는다(첫 프레임은 대조하지 않는다).
    SkyWarm,
    SkyScale0,
    SkyScale1,
    SkyScale2,
    // 배율은 SkyScale0과 같고, sky light의 문턱 거리를 줄여 모든 화소를 하늘로 뺀다(30.6.8절
    // RS7e3).
    SkyExcluded,
    // capture를 지운다. SkyExcluded의 기준이다.
    SkyNoCapture,
    Count
};

inline constexpr rocks::uint32 CaptureRefreshFrameCount =
    static_cast<rocks::uint32>(CaptureRefreshFrame::Count);

enum class CaptureRefreshObject : rocks::uint8 {
    // 화면에 보이는 벽(M_LitConstant)이다.
    Wall,
    // 바닥의 발광판(M_UnlitConstant)이다.
    Emitter,
    // 카메라 뒤의 벽(M_LitConstant — sky light만 비춘다)이다. SkyWarm에서 넣는다 — 자체 발광이 있어
    // 앞 프레임에 있으면 먼 평면 비교의 두 capture가 달라진다.
    Back,
    Count
};

inline constexpr rocks::uint32 CaptureRefreshObjectCount =
    static_cast<rocks::uint32>(CaptureRefreshObject::Count);

// 시험이 렌더러에 주는 fade·섞기 시간(초)이다.
inline constexpr float CaptureRefreshSeconds = 1.0f;

// 이 프레임의 view다(realDeltaTime이 fade와 섞기를 진행한다).
rocks::render::ViewDesc MakeCaptureRefreshView(rocks::render::RenderPath path,
                                               CaptureRefreshFrame frame) noexcept;
rocks::Mat4d CaptureRefreshTransform(CaptureRefreshObject object,
                                     CaptureRefreshFrame frame) noexcept;
rocks::render::RenderReflectionCaptureDesc
CaptureRefreshCapture(CaptureRefreshFrame frame) noexcept;

// SkyExcluded부터 sky light가 쓰는 문턱 거리(cm)다. 장면의 모든 물체보다 가깝다.
inline constexpr double CaptureRefreshSkyThreshold = 1.0;

using CaptureRefreshCheck = void (*)(bool, const char*) noexcept;

// images는 프레임마다 장면 색(RGBA16F, CaptureRefreshSceneSize)이고 brightness는 프레임마다
// capture의 평균 밝기다(capture가 없으면 음수).
void CheckCaptureRefreshScene(const rocks::Array<rocks::Array<rocks::uint8>>& images,
                              const float (&brightness)[CaptureRefreshFrameCount],
                              CaptureRefreshCheck check) noexcept;

} // namespace sandbox
