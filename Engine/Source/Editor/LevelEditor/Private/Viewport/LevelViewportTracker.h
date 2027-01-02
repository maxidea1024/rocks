#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorViewport/EditorViewportCamera.h>

namespace rocks::ui {
struct KeyChord;
} // namespace rocks::ui

namespace rocks::editor {

class LevelViewportKeys;
class LevelViewportPanel;

// 살아 있는 레벨 viewport 패널과 지금 viewport를 아는 곳이다(Docs/Design/RocksStrata 37.12절 5 —
// UE GCurrentLevelEditingViewportClient). 지금 viewport는 마지막으로 누름을 받은 패널이고,
// 그런 패널이 없으면 먼저 열린 패널이다. 배치 메뉴(37.12절 8)가 그 카메라로 놓을 자리를 정한다.
//
// 사용 예(패널):
//   (void)tracker.Add(*this);          // 만들 때
//   tracker.SetCurrent(*this);         // 누름
//   tracker.Remove(*this);             // 부서질 때
//   // 배치:
//   const Optional<EditorViewportCamera> camera = tracker.CurrentCamera();
//
// 수명: LevelEditor 모듈이 하나를 쥔다(패널 확장 토큰보다 먼저 선언 — 패널이 모두 부서진 뒤
// 부서진다). 패널은 부서질 때 스스로 뺀다. 셸 UI 스레드 전용이다.
class LevelViewportTracker final {
public:
    explicit LevelViewportTracker(Allocator& allocator) noexcept;
    // 남은 패널이 있으면 Error로 수를 남긴다(패널이 빼지 않은 계약 위반).
    ~LevelViewportTracker() noexcept;

    LevelViewportTracker(const LevelViewportTracker&) = delete;
    LevelViewportTracker& operator=(const LevelViewportTracker&) = delete;

    // 패널을 더한다. 이미 있으면 AlreadyExists, 할당 실패는 OutOfMemory다.
    Result<void> Add(LevelViewportPanel& panel) noexcept;
    // 다른 모듈의 패널이 보낸 키(셸 keys)를 ProcessForwardedKey로 받는다(37.17절 STD276). 마지막
    // 패널이 빠질 때 스스로 뗀다 — keys는 그때까지 산다. 패널을 더한 뒤 부른다(패널이 없으면
    // 아무 일도 없다).
    void ReceiveKeys(LevelViewportKeys& keys) noexcept;
    // 패널을 뺀다(없으면 아무 일도 없다). 지금 viewport였으면 지운다.
    void Remove(LevelViewportPanel& panel) noexcept;
    // 지금 viewport로 정한다(더하지 않은 패널이면 아무 일도 없다).
    void SetCurrent(LevelViewportPanel& panel) noexcept;

    // 지금 viewport다(없으면 먼저 열린 패널, 패널이 없으면 null).
    LevelViewportPanel* Current() const noexcept;
    // 지금 viewport의 카메라다(패널이 없으면 빈 Optional — 배치는 원점에 놓는다).
    Optional<EditorViewportCamera> CurrentCamera() const noexcept;
    // 지금 viewport의 이동 격자(cm)다. 맞추지 않으면 0이다(메뉴로 놓는 자리 — 42.11절 10).
    double CurrentLocationGrid() const noexcept;
    // 어느 viewport든 gizmo를 끄는 중인지다. 그동안은 다른 편집을 막는다(51장 51.5절).
    bool IsDraggingGizmo() const noexcept;
    // 소켓 스냅이 켜져 있는지다. 편집기를 켜 둔 동안만 남고 모든 레벨 viewport가 함께 쓴다(UE
    // bEnableSocketSnapping — 42.11절 9).
    bool IsSocketSnapping() const noexcept {
        return socketSnapping_;
    }

    // 바꾸면 모든 레벨 viewport를 다시 그린다.
    void SetSocketSnapping(bool on) noexcept;
    // 다른 패널(Outliner)이 받지 않은 키를 지금 viewport에 보낸다(37.17절 STD276 —
    // `LevelViewportPanel::ProcessForwardedKey`). 패널이 없거나 받지 않았으면 거짓이다.
    bool ProcessForwardedKey(const ui::KeyChord& chord, bool repeat) const noexcept;

    usize Size() const noexcept {
        return panels_.Size();
    }

private:
    // 지금 viewport가 before에서 바뀌었으면 두 패널에 알린다.
    void NotifyCurrentChanged(LevelViewportPanel* before) noexcept;

    Array<LevelViewportPanel*> panels_;
    LevelViewportPanel* current_ = nullptr;
    bool socketSnapping_ = false;
    // 키를 받고 있는 셸 길이다(없으면 null).
    LevelViewportKeys* keys_ = nullptr;
};

} // namespace rocks::editor
