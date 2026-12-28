#pragma once

#include "AnimationCompositionPlayState.h"

#include <Core/Optional.h>
#include <Localization/Text.h>
#include <ToolElements/Editing/EditListener.h>

namespace rocks::ui {

struct PointerEvent;
struct TrackHit;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationCompositionPreview;
class AnimationTimelineView;
class AssetEditorWindow;

// 타임라인에서 이벤트를 끄는 동안 Shift를 누르고 있으면 미리 보기의 시간을 이벤트로 옮긴다
// (Docs/Design/AnimationComposition 13.16.7절 — UE의 자동 스크럽). 놓으면 그 자리에 남고, 끌기를
// 취소하면 끌기 전의 시간과 재생으로 돌아간다. 끌기를 시작할 때 이미 누르고 있던 Shift는 선택에
// 더하기이므로 한 번 뗄 때까지 보지 않는다. 끄는 동안 창의 상태 줄에 쓰는 법을 보인다.
//
// 끌기의 시작과 끝을 알아야 하므로 타임라인과 줄 사이에 놓는다. 타임라인의 편집 묶음을 그대로
// 줄에 전한다. UI 스레드 전용이다.
//
// 사용 예(창):
//   AnimationCompositionDragFollower follower(rows);
//   (void)timeline.Initialize({.source = &rows, .listener = &follower, ...});
//   follower.Connect(timeline, preview, window);
//   ...
//   follower.Disconnect();   // preview나 window를 놓기 전에
class AnimationCompositionDragFollower final : public ui::EditListener {
public:
    // rows는 이 객체보다 오래 산다.
    explicit AnimationCompositionDragFollower(ui::EditListener& rows) noexcept : rows_(rows) {
    }

    AnimationCompositionDragFollower(const AnimationCompositionDragFollower&) = delete;
    AnimationCompositionDragFollower& operator=(const AnimationCompositionDragFollower&) = delete;

    // 이때부터 따라간다. window는 null이어도 된다. 모두 Disconnect까지 산다.
    void Connect(AnimationTimelineView& timeline, AnimationCompositionPreview& preview,
                 AssetEditorWindow* window) noexcept;
    // 편집 묶음은 계속 전한다. 끄는 중이었어도 미리 보기를 되돌리지 않는다. 두 번 불러도 된다.
    void Disconnect() noexcept;

    // ---- ui::EditListener ----
    void BeginEdit(const Text& label) noexcept override;
    void EndEdit(bool applied) noexcept override;

private:
    void OnDragged(const ui::PointerEvent& event, double time, const ui::TrackHit& hit) noexcept;
    void ShowHint(bool isShown) noexcept;

    ui::EditListener& rows_;
    AnimationTimelineView* timeline_ = nullptr;
    AnimationCompositionPreview* preview_ = nullptr;
    AssetEditorWindow* window_ = nullptr;
    // 처음 따라가기 바로 앞의 재생이다.
    Optional<AnimationCompositionPlayState::Moment> before_;
    // 이번 끌기에서 Shift를 뗀 적이 있는지다.
    bool canFollow_ = false;
    // 놓았는지다. 묶음이 적용되지 않았어도 취소가 아니다(제자리에 놓음).
    bool isDropped_ = false;
    bool isHintShown_ = false;
};

} // namespace rocks::editor
