#pragma once

#include <Base/Types.h>

namespace rocks::editor {

class EditorModeManager;

// 편집 모드 등록 하나의 손잡이다(Docs/Design/RocksStrata/51-EditorModes.ko.md 51.4절). 기능 모듈이
// Startup에서 받아 쥐고 Shutdown에서 놓는다(Reset 또는 소멸). 놓으면 그 모드가 켜져 있을 때
// Selection으로 돌아간 뒤 모드 객체를 부수고 목록에서 뺀다. 옮길 수 있고 복사할 수 없다.
//
// 수명: 관리자보다 먼저 놓는다. 모드의 함수와 관찰자 알림 안에서는 놓지 않는다(Fatal). 셸 UI
// 스레드에서만 쓴다.
class ROCKS_EDITORVIEWPORT_API EditorModeToken {
public:
    EditorModeToken() noexcept = default;
    EditorModeToken(EditorModeToken&& other) noexcept;
    EditorModeToken& operator=(EditorModeToken&& other) noexcept;
    EditorModeToken(const EditorModeToken&) = delete;
    EditorModeToken& operator=(const EditorModeToken&) = delete;
    ~EditorModeToken() noexcept;

    bool IsActive() const noexcept {
        return modes_ != nullptr;
    }

    // 등록을 놓는다(여러 번 불러도 된다).
    void Reset() noexcept;

private:
    friend class EditorModeManager;

    EditorModeToken(EditorModeManager& modes, uint64 handle) noexcept
        : modes_(&modes), handle_(handle) {
    }

    EditorModeManager* modes_ = nullptr;
    uint64 handle_ = 0;
};

} // namespace rocks::editor
