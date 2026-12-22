#pragma once

namespace rocks::editor {

class EditorMode;
class EditorModeManager;

// 활성 모드의 함수를 부르는 동안의 범위다(Docs/Design/RocksStrata/51-EditorModes.ko.md 51.4절).
// 범위 안에서 온 Activate는 가장 바깥 범위가 끝날 때 한다. 그래서 모드가 자기 함수 안에서 모드를
// 바꿔도 부르던 쪽이 끝난 모드를 다시 부르지 않는다. 모드의 입력·Tick 함수는 늘 이 범위로 부른다.
//
// 사용 예:
//   EditorModeCall call(modes);
//   if (EditorMode* mode = call.Mode(); mode != nullptr && mode->OnLeftDown(view, pointer)) {
//       ...
//   }
class ROCKS_EDITORVIEWPORT_API EditorModeCall {
public:
    explicit EditorModeCall(EditorModeManager& modes) noexcept;
    ~EditorModeCall() noexcept;

    EditorModeCall(const EditorModeCall&) = delete;
    EditorModeCall& operator=(const EditorModeCall&) = delete;

    // 활성 모드다(Selection이면 null).
    EditorMode* Mode() const noexcept {
        return mode_;
    }

private:
    EditorModeManager& modes_;
    EditorMode* mode_ = nullptr;
};

} // namespace rocks::editor
