#pragma once

#include "AnimationPreviewKind.h"
#include "AnimationPreviewSpeed.h"

#include <Base/Guid.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

class CommandList;
class CommandSet;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationPreviewControl;

// 미리 보기의 재생 명령이다(Docs/Design/AnimationGraph 23.6절, AnimationBlend 10.11.2절). 번호가
// 명령 id가 되어 사용자의 단축키 파일에 남으므로 순서를 바꾸지 않고 끝(Count 앞)에 더한다.
enum class AnimationPreviewCommand : uint8 {
    // 기본 Space다. 자리가 있는 재생이면 마지막 방향으로 간다.
    PlayPause,
    // Timeline이면 기본 오른쪽 화살표다.
    StepForward,
    // Live에만 있다.
    Restart,
    // 여기부터 AnimationPreviewSpeedChoice의 차례다.
    FirstSpeed,
    LastSpeed = FirstSpeed + static_cast<uint8>(AnimationPreviewSpeedChoice::Custom),
    RootMotionIgnore,
    RootMotionLoop,
    PostProcess,
    // 여기부터 RootMotionLoopAndReset까지 Timeline에만 있다. 그 방향으로 가는 중이면 멈춘다.
    PlayForward,
    PlayReverse,
    // 기본 왼쪽 화살표다.
    StepBackward,
    // 기본 Home이다.
    ToStart,
    // 기본 End다.
    ToEnd,
    Loop,
    RootMotionLoopAndReset,
    // 재생하는 동안 난 이벤트의 이름을 보인다.
    Events,
    Count
};

// 역재생의 그림이다. 재생 줄과 명령이 함께 쓴다.
inline constexpr ui::VectorImageKey AnimationPreviewPlayReverseIcon =
    ui::VectorImageKey::FromPath("AnimationPreview/PlayReverse");

// domain 영역에서 재생 명령이 쓰는 첫 번호다. 편집기는 앞의 번호를 자기 명령에 쓴다.
inline constexpr uint64 AnimationPreviewFirstCommand = 100;

constexpr Guid AnimationPreviewCommandId(uint64 domain, AnimationPreviewCommand command) noexcept {
    return {domain, AnimationPreviewFirstCommand + static_cast<uint64>(command)};
}

constexpr AnimationPreviewCommand
AnimationPreviewSpeedCommand(AnimationPreviewSpeedChoice choice) noexcept {
    return static_cast<AnimationPreviewCommand>(
        static_cast<uint8>(AnimationPreviewCommand::FirstSpeed) + static_cast<uint8>(choice));
}

// kind의 창에 command가 있는지다. 없는 명령은 정의하지도 잇지도 않는다.
bool HasAnimationPreviewCommand(AnimationPreviewKind kind,
                                AnimationPreviewCommand command) noexcept;

// 편집기의 명령 셋에 kind의 재생 명령을 정의한다. domain은 그 편집기의 명령 id 영역이고 category는
// 단축키 표의 묶음이다. 창의 단축키는 명령 목록 하나만 듣고 목록은 셋 하나만 보므로, 재생 명령도
// 편집기의 셋에 있어야 한다.
//
// 사용 예(편집기의 명령 정의와 목록):
//   constexpr AnimationPreviewKind Kind = AnimationPreviewKind::Timeline;
//   (void)DefineAnimationPreviewCommands(set, MyEditorCommandDomain, Kind, Text(CategoryText),
//                                        allocator);
//   (void)MapAnimationPreviewCommands(list, MyEditorCommandDomain, Kind, control);
//
// 오류: 명령 정의의 오류.
Result<void> DefineAnimationPreviewCommands(ui::CommandSet& set, uint64 domain,
                                            AnimationPreviewKind kind, const Text& category,
                                            Allocator& allocator) noexcept;

// 목록에 동작을 넣는다. control이 사라지면 명령이 꺼진다. 오류: 셋에 없는 명령 NotFound, 할당
// 실패.
Result<void> MapAnimationPreviewCommands(ui::CommandList& list, uint64 domain,
                                         AnimationPreviewKind kind,
                                         const WeakPtr<AnimationPreviewControl>& control) noexcept;

} // namespace rocks::editor
