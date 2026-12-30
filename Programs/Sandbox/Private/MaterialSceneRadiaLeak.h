#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RendererSystemSettings.h>

// 장면 RK(얇은 벽으로 막은 방 — Docs/Design/RayScene 6.3절)이다. 두께 2 cm인 벽 여섯으로 빈틈없이
// 막은 방의 밖에 해와 하늘이 있고 카메라는 안에 있다. 안의 확산 간접광은 벽의 자체발광이 튕긴
// 것뿐이라 식으로 안다. 그보다 밝은 만큼이 샌 빛이다. 카드의 그림자, radiosity, world probe, 화면
// probe를 모두 광선으로 추적한 그림이 거리장으로 추적한 그림보다 많이 새지 않고, 정한 한도 안에
// 드는지 본다. world probe는 벽 바로 바깥에 놓인 probe가 섞여 이 두께의 벽을 막지 못하므로(UE와
// 같다) 끈 그림을 따로 본다. 광선 추적이 되는 장치만 그린다.
namespace sandbox {

inline constexpr rocks::render::RenderSceneId RadiaLeakSceneId{78, 1, 0};
inline constexpr rocks::IntVec2 RadiaLeakSceneSize{160, 120};
inline constexpr rocks::uint32 RadiaLeakSceneWalls = 6;

// 프레임 하나가 그리는 것이다. 거리장, 광선, world probe를 끈 광선의 차례로 그린다.
struct RadiaLeakSceneStep {
    bool rayTracing = false;
    bool worldProbes = true;
    // 이 프레임의 그림을 견준다. 거짓이면 빛이 쌓이기를 기다린다.
    bool compares = false;
};

rocks::uint32 RadiaLeakSceneFrames() noexcept;
RadiaLeakSceneStep RadiaLeakSceneStepOf(rocks::uint32 frame) noexcept;

// 한 변 100 cm인 cube를 벽으로 바꾼다.
rocks::Mat4d RadiaLeakSceneTransform(rocks::uint32 wall) noexcept;
rocks::render::ViewDesc MakeRadiaLeakSceneView() noexcept;
rocks::render::RendererSystemSettings
RadiaLeakSceneSettings(const RadiaLeakSceneStep& step) noexcept;

// 간접광 그림(RGBA16Float)의 높이다.
rocks::uint32 RadiaLeakSceneRows() noexcept;

// 앞 단계가 채운 샌 빛이다.
struct RadiaLeakSceneState {
    double fieldLeak = 0.0;
    double rayLeak = 0.0;
};

using RadiaLeakSceneCheckFn = void (*)(bool, const char*) noexcept;

// gather는 렌더러가 넘긴 간접광(RendererGpu::LatestRadiaGather, 줄 사이 빈 곳 없음)이다.
void CheckRadiaLeakScene(const RadiaLeakSceneStep& step, const rocks::Array<rocks::uint8>& gather,
                         RadiaLeakSceneState& state, RadiaLeakSceneCheckFn check) noexcept;

} // namespace sandbox
