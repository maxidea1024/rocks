#pragma once

#include <Base/Types.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>

namespace rocks {

enum class ErrorCode : uint32;

} // namespace rocks

namespace rocks::editor {

class EditorMode;
class EditorModeManager;
enum class EditorViewportGizmoMode : uint8;

// 편집 모드 관리자의 관찰자다(Docs/Design/RocksStrata/51-EditorModes.ko.md 51.4절). 콤보와 Modes
// 패널이 쓴다. 필요한 것만 덮어쓴다. 알림 안에서 관찰자를 떼어도 된다. 모드를 바꾸거나 등록하지는
// 않는다(Busy).
//
// 수명: EditorModeManager::RemoveListener까지 산다.
class EditorModeListener {
public:
    // 모드 목록이 바뀌었다(등록·놓기). 놓인 모드는 목록에 없지만 객체는 이 알림이 끝날 때까지 산다.
    // 그 모드가 만든 화면을 가지고 있으면 여기서 바로 뗀다(모듈 코드가 내려간다).
    virtual void OnModesChanged(EditorModeManager& modes) noexcept {
        (void)modes;
    }

    // 활성 모드를 곧 끝낸다(Exit 전). 이 모드가 받은 누름과 hover, 하던 gizmo 끌기를 여기서
    // 끝낸다. Selection을 떠날 때 mode는 null이다. 다음 모드의 Enter는 이 알림 뒤에 부른다.
    virtual void OnActiveModeLeaving(EditorModeManager& modes, EditorMode* mode) noexcept {
        (void)modes;
        (void)mode;
    }

    // 활성 모드가 바뀌었다. previous는 앞 모드의 id다(이 알림 동안만 유효하다).
    virtual void OnActiveModeChanged(EditorModeManager& modes, StringView previous) noexcept {
        (void)modes;
        (void)previous;
    }

    // viewport를 다시 그리고 Tick 여부와 편집 가능 여부를 다시 본다(EditorModeManager::
    // RequestUpdate).
    virtual void OnUpdateRequested(EditorModeManager& modes) noexcept {
        (void)modes;
    }

    // 활성 모드가 모든 viewport의 gizmo 모드를 잠깐 바꾸거나(값) 처음으로 되돌린다(빈 값 —
    // EditorModeManager::TakeGizmoMode, ReturnGizmoMode).
    virtual void OnGizmoModeTaken(EditorModeManager& modes,
                                  const Optional<EditorViewportGizmoMode>& mode) noexcept {
        (void)modes;
        (void)mode;
    }

    // id 모드를 켜지 못했다(만들기나 Enter의 실패). Error 로그는 관리자가 남겼다.
    virtual void OnModeActivationFailed(EditorModeManager& modes, StringView id,
                                        ErrorCode error) noexcept {
        (void)modes;
        (void)id;
        (void)error;
    }

protected:
    ~EditorModeListener() = default;
};

} // namespace rocks::editor
