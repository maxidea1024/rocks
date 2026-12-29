#pragma once

#include "AnimationGraphCurveState.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class ActionButton;
class FilterBar;
class SearchBox;
class StackPanel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationGraphCurveList;
class AnimationGraphCurveSourceCombo;
class AnimationGraphPoseWatching;
class AnimationGraphPreview;
class EditorAssetSession;

// 그래프 창의 Curves 탭의 내용이다(Docs/Design/AnimationGraph 27.6절): 찾기 칸과 보일 것을 고르는
// 콤보(28.7절)와 Clear Overrides 단추, 거르는 줄, 커브 목록. 에셋을 바꾸지 않는다. UI 스레드
// 전용이다.
//
// 사용 예(창):
//   auto panel = SharedPtr<AnimationGraphCurvesPanel>::TryMake(allocator, allocator);
//   (void)panel.Value()->Initialize({.preview = preview, .watching = watching,
//                                    .assets = assets, .object = graph, .shaper = shaper, .platform
//                                    = platform});
//   panel.Value()->DropLostPose();                 // 프레임마다. 지켜보는 것을 맞춘 뒤
//   if (isTabShown) { panel.Value()->Update(); }   // preview->Update() 뒤
//   panel.Value()->Release();                      // preview->Release() 전
class AnimationGraphCurvesPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(AnimationGraphCurvesPanel, ui::Element)

public:
    // assets는 Release까지 산다.
    struct Args {
        SharedPtr<AnimationGraphPreview> preview{};
        SharedPtr<AnimationGraphPoseWatching> watching{};
        EditorAssetSession* assets = nullptr;
        ObjectHandle object{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
    };

    explicit AnimationGraphCurvesPanel(Allocator& allocator) noexcept;
    ~AnimationGraphCurvesPanel() noexcept override;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 할당과 화면 부품의 오류.
    Result<void> Initialize(Args&& args) noexcept;

    // 캐릭터의 커브를 읽어 목록을 맞춘다. 탭이 보일 때만 부른다.
    void Update() noexcept;
    bool NeedsUpdate() const noexcept;

    // 캐릭터의 결과를 보인다. 탭을 닫을 때 부른다.
    void ShowOutput() noexcept;
    // 보이던 노드가 지워졌으면 캐릭터의 결과로 돌아온다. 탭이 가려져 있어도 부른다.
    void DropLostPose() noexcept;

    // 미리 보기를 놓고 목록을 비운다. 요소는 탭이 더 쥘 수 있다.
    void Release() noexcept;

    const AnimationGraphCurveState& State() const noexcept {
        return state_;
    }

    AnimationGraphCurveList* List() const noexcept;
    ui::SearchBox* Search() const noexcept;
    ui::FilterBar* Filters() const noexcept;
    AnimationGraphCurveSourceCombo* Source() const noexcept;
    ui::ActionButton* ClearButton() const noexcept;

    // 빈 곳을 눌러도 캔버스가 초점을 잃게 한다. 그래야 Delete 같은 키가 고른 노드에 닿지 않는다.
    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildList(const Args& args) noexcept;
    Result<void> BuildSearch(const Args& args) noexcept;
    Result<void> BuildSource(const Args& args) noexcept;
    Result<void> BuildClearButton(const Args& args) noexcept;
    Result<void> BuildFilters(const Args& args) noexcept;
    Result<void> BuildColumn() noexcept;
    void ApplyFilters() noexcept;
    bool CanClear() const noexcept;

    Allocator& allocator_;
    // 목록보다 오래 산다.
    AnimationGraphCurveState state_;
    SharedPtr<AnimationGraphCurveList> list_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<AnimationGraphCurveSourceCombo> source_;
    SharedPtr<ui::ActionButton> clear_;
    SharedPtr<ui::FilterBar> filters_;
    SharedPtr<ui::StackPanel> column_;
};

} // namespace rocks::editor
