#pragma once

#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportKey.h>
#include <EditorViewport/EditorViewportSnapping.h>

namespace rocks::ui {

class CommandList;

} // namespace rocks::ui

namespace rocks::editor {

// 이 시간(나노초) 안에 떼면 스냅을 아주 켜거나 끈다(UE ViewportSnapToggleInteraction 0.2초).
inline constexpr uint64 EditorViewportSnapTapNanoseconds = 200'000'000;

// 누르고 있는 동안만 스냅을 켜는 키다(Docs/Design/RocksStrata 42.11절 4 — UE Toggle Current TRS
// Snap과 Surface Snapping). 꺼진 스냅은 누르는 순간 켜지고, 짧게 누르면 켠 채로 남고 길게 누르면 뗄
// 때 꺼진다. 켜진 스냅은 짧게 누를 때만 꺼진다. 정점 스냅의 키(V)는 누르는 동안만 켜고, 정점 스냅
// 명령이 있는 viewport에서만 받는다.
//
// 사용 예(viewport의 키 입력):
//   if (snapKeys.OnKey(key, *commands, mode, platform::MonotonicNanoseconds())) { return true; }
//   ...초점을 잃었을 때...
//   snapKeys.Cancel();
//
// 수명: snapping은 이 객체보다 오래 산다. 스레드: UI 스레드 전용이다.
class ROCKS_EDITORVIEWPORT_API EditorViewportSnapKeys final {
public:
    explicit EditorViewportSnapKeys(EditorViewportSnapping& snapping) noexcept
        : snapping_(snapping) {
    }

    // 키 하나를 받는다. 스냅 키면 참이다. 단축키는 commands의 지금 바인딩에서 찾는다. mode가 X의
    // 대상(이동·회전·크기 격자)을 정하고, 누른 뒤 모드가 바뀌어도 처음 것을 되돌린다. now는 지금
    // 시각(단조 시계, 나노초)이다.
    bool OnKey(const EditorViewportKey& key, const ui::CommandList& commands,
               EditorViewportGizmoMode mode, uint64 now) noexcept;

    // 누르고 있던 키를 잊고 잠깐 켠 스냅을 되돌린다.
    void Cancel() noexcept;

private:
    enum class Slot : uint8 {
        Grid,
        Surface,
        Vertex
    };
    static constexpr usize SlotCount = 3;

    struct Held {
        bool isHeld = false;
        // 누르기 전에 꺼져 있었는가다.
        bool turnedOn = false;
        input::Key key{};
        EditorViewportSnapKind kind = EditorViewportSnapKind::Location;
        uint64 since = 0;
    };

    EditorViewportSnapping& snapping_;
    Held held_[SlotCount];
};

} // namespace rocks::editor
