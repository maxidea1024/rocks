#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <EditorFramework/Rendering/SceneViewCamera.h>
#include <EditorViewport/EditorViewportCamera.h>

namespace rocks::editor {

// 에이전트가 바라는 시점이다. 비운 것은 사용자의 시점을 따른다.
struct AgentViewWish {
    // 화면에 꼭 맞게 담을 상자다. at보다 앞선다.
    Optional<Box<double>> focus{};
    Optional<Vec3d> at{};
    Optional<Rotator<double>> rotation{};
    // 그림의 긴 변(픽셀)이다.
    int32 side = 0;
};

// 그릴 카메라와 그림의 크기다.
struct AgentViewShot {
    EditorViewportCamera camera{};
    IntVec2 size{};
};

// wish를 카메라로 옮긴다. 가로세로 비는 사용자의 화면과 같고, 모르면 16:9다. 사용자의 화면이
// 직교이면 자리나 방향을 말하지 않았을 때만 직교다. 오류: 유한하지 않은 값 InvalidArgument.
//
// 사용 예:
//   auto shot = MakeAgentViewShot({.focus = box, .side = 768}, painter.UserCamera());
//   (void)painter.Start(world, shot.Value().camera, shot.Value().size);
Result<AgentViewShot> MakeAgentViewShot(const AgentViewWish& wish,
                                        const Optional<SceneViewCamera>& user) noexcept;

// 시점을 한 줄로 쓴다(줄 끝 없음).
//   WriteAgentView(camera, {768, 432}, out);   // 768x432 from @0,1024,512 rot [-15,-90,0] fov 90
void WriteAgentView(const SceneViewCamera& camera, IntVec2 size, StringBuilderBase& out) noexcept;
void WriteAgentView(const AgentViewShot& shot, StringBuilderBase& out) noexcept;

} // namespace rocks::editor
