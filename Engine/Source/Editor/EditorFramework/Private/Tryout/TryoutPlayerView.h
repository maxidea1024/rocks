#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Gameplay/PlayerSceneView.h>

namespace rocks {

struct PlayerCamera;

} // namespace rocks

namespace rocks::editor {

// camera가 size 픽셀의 게임 화면에 투영하는 시점이다. 게임 장면의 view(TryoutGameScreen)와 같은
// 규칙이라 보이는 곳과 입력이 맞히는 곳이 같다. cursorOverWorld는 부르는 쪽이 정한다. 오류: 크기가
// 0이거나 화각이 범위 밖이면 InvalidArgument.
Result<PlayerSceneView> MakeTryoutPlayerView(const PlayerCamera& camera, IntVec2 size) noexcept;

} // namespace rocks::editor
