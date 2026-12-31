#pragma once

#include "AnimationGraphPoseWatchList.h"

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class CheckBox;
class SearchBox;
class StackPanel;

} // namespace rocks::ui

namespace rocks::editor {

// 그래프 창의 Pose Watch 탭의 내용이다(Docs/Design/AnimationGraph 28.5절): 찾기 칸, Watch Selected
// Nodes 스위치, 지켜보는 노드의 목록. 탭을 닫아도 지켜보기는 그대로다. UI 스레드 전용이다.
//
// 사용 예(창):
//   auto panel = SharedPtr<AnimationGraphPoseWatchPanel>::TryMake(allocator, allocator);
//   (void)panel.Value()->Initialize({.watching = watching, .shaper = shaper, ...});
//   if (isTabShown) { panel.Value()->Update(); }   // watching->Update() 뒤
//   panel.Value()->Release();                      // watching->Stop() 전
class AnimationGraphPoseWatchPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(AnimationGraphPoseWatchPanel, ui::Element)

public:
    explicit AnimationGraphPoseWatchPanel(Allocator& allocator) noexcept;
    ~AnimationGraphPoseWatchPanel() noexcept override;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 할당과 화면 부품의 오류.
    Result<void> Initialize(AnimationGraphPoseWatchList::Args&& args) noexcept;
    // 목록을 비우고 조작을 끊는다. 요소는 탭이 더 쥘 수 있다.
    void Release() noexcept;

    // 바뀐 것이 있으면 목록을 맞춘다. 탭이 보일 때만 부른다.
    void Update() noexcept;
    bool NeedsUpdate() const noexcept;
    // 지금까지 켠 것을 새것으로 보지 않는다. 탭이 다시 보일 때 Update 앞에 부른다.
    void MarkSeen() noexcept;

    AnimationGraphPoseWatchList* List() const noexcept {
        return list_.Get();
    }

    ui::SearchBox* Search() const noexcept;
    ui::CheckBox* FollowSwitch() const noexcept;

    // 빈 곳을 눌러도 캔버스가 초점을 잃게 한다. 그래야 Delete 같은 키가 고른 노드에 닿지 않는다.
    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildSearch(const AnimationGraphPoseWatchList::Args& args) noexcept;
    Result<void> BuildFollowSwitch(const AnimationGraphPoseWatchList::Args& args) noexcept;
    Result<void> BuildColumn() noexcept;

    Allocator& allocator_;
    SharedPtr<AnimationGraphPoseWatching> watching_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<ui::CheckBox> follow_;
    SharedPtr<AnimationGraphPoseWatchList> list_;
    SharedPtr<ui::StackPanel> column_;
    // 마지막으로 보인 번호들이다. 0은 보인 적이 없다는 뜻이다.
    uint64 shownWatches_ = 0;
    uint64 shownNames_ = 0;
    uint64 shownStates_ = 0;
    bool isReleased_ = false;
};

} // namespace rocks::editor
