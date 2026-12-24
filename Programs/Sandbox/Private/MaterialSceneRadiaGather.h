#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RendererSystemSettings.h>

#include "MaterialSceneRadiaCommon.h"

// 장면 RG(화면 probe의 확산 간접광과 거친 반사 — Docs/Design/Renderer 37.5m절 8·37.5o절 4)이다.
// 장면 RL의 방을 Radia GI로 그리고, 화소마다의 확산 간접광을 CPU 경로 추적과 견준다. 화면 추적,
// world probe, 하늘빛, 시간 누적, 장면 색에 더하는 합성까지 지난다. 두 렌더 경로를 그린다.
namespace sandbox {

inline constexpr rocks::render::RenderSceneId RadiaGatherSceneId{75, 1, 0};
inline constexpr rocks::IntVec2 RadiaGatherSceneSize{240, 180};

// 견주는 프레임의 종류다. 순서대로 그린다.
enum class RadiaGatherCheck : rocks::uint8 {
    // 화면 추적을 켠 여러 번 튕긴 빛이다. 장면 색의 합성도 본다.
    Bounce,
    // 화면 추적을 끈 같은 그림이다.
    NoScreenTraces,
    // world probe를 끈 같은 그림이다(37.5n절).
    NoWorldProbes,
    // 짧은 거리 AO를 켠 그림이다(37.5n절 7). 다른 그림은 AO를 끈다.
    Occlusion,
    // 카메라를 옮긴 바로 다음 프레임이다. 이력이 이어지고 새로 드러난 곳만 처음부터 센다.
    Moved,
    // 하늘빛을 더했다.
    Sky,
    // 해와 하늘을 끄고 이력이 다 바뀐 뒤다.
    Dark,
    // 견주지 않는 프레임이다(조명과 이력이 쌓이기를 기다린다).
    None
};

// 프레임 하나가 그리는 것이다.
struct RadiaGatherSceneStep {
    RadiaGatherCheck check = RadiaGatherCheck::None;
    bool screenTraces = true;
    bool moved = false;
    bool sky = false;
    bool sun = true;
    bool worldProbes = true;
    bool occlusion = false;
};

rocks::uint32 RadiaGatherSceneFrames() noexcept;
RadiaGatherSceneStep RadiaGatherSceneStepOf(rocks::uint32 frame) noexcept;

// 어느 방향에서나 같은 하늘의 밝기다.
rocks::Vec3 RadiaGatherSceneSky() noexcept;
rocks::render::ViewDesc MakeRadiaGatherSceneView(const RadiaGatherSceneStep& step,
                                                 rocks::render::RenderPath path) noexcept;
rocks::render::RendererSystemSettings
RadiaGatherSceneSettings(const RadiaGatherSceneStep& step) noexcept;

// 간접광 그림의 높이다. 앞면과 뒷면에, Deferred는 거친 반사, 짧은 거리 AO를 켜면 AO의 칸이 더 있다.
rocks::uint32 RadiaGatherSceneRows(const RadiaGatherSceneStep& step,
                                   rocks::render::RenderPath path) noexcept;

// 앞 프레임의 결과와 견주는 값이다.
struct RadiaGatherSceneState {
    explicit RadiaGatherSceneState(rocks::Allocator& allocator) noexcept : bounce(allocator) {
    }

    rocks::Array<rocks::uint8> bounce;
};

using RadiaGatherSceneCheckFn = void (*)(bool, const char*) noexcept;

// gather는 렌더러가 넘긴 간접광(RGBA16Float, RadiaGatherSceneRows 줄 — 위에서부터 앞면, 뒷면, 거친
// 반사(Deferred만), 짧은 거리 AO), color는 후처리 앞의 장면 색(RGBA16Float)이다. 모두 줄 사이에 빈
// 곳이 없다.
void CheckRadiaGatherScene(const RadiaGatherSceneStep& step, rocks::render::RenderPath path,
                           const rocks::Array<rocks::uint8>& gather,
                           const rocks::Array<rocks::uint8>& color, RadiaGatherSceneState& state,
                           RadiaGatherSceneCheckFn check) noexcept;

} // namespace sandbox
