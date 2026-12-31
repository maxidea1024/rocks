#pragma once

#include <Core/Math/Vector3.h>
#include <EditorViewport/EditorViewportCamera.h>

namespace rocks::editor {

class LevelViewportTracker;

// 복제한 사본을 옮기는 양(cm)이다. 격자 스냅의 기본 크기와 같다(UE GetDuplicateOffset).
inline constexpr double LevelDuplicateStep = 10.0;

// type의 화면에서 보이는 두 축으로 LevelDuplicateStep만큼 옮기는 양이다(Docs/Design/RocksStrata/
// 61-DuplicateCommand.ko.md STD437). 반대쪽에서 보는 직교도 같은 두 축이다.
Vec3d LevelDuplicateOffset(EditorViewportType type) noexcept;

// 지금 viewport로 정한 양이다. viewport가 없거나 tracker가 null이면 세 축 모두다.
//
// 사용 예:
//   const Vec3d offset = LevelDuplicateOffset(tracker);
Vec3d LevelDuplicateOffset(const LevelViewportTracker* tracker) noexcept;

} // namespace rocks::editor
