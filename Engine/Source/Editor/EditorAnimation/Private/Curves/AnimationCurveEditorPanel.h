#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <ToolElements/Editing/EditListener.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class CurveView;
class Element;
class TextShaper;
class TimeRuler;
class TimeScale;
class VerticalStack;

} // namespace rocks::ui

namespace rocks {

class AnimationCurveDraft;

} // namespace rocks

namespace rocks::editor {

class AnimationCurveEditing;
class AnimationCurveEditorCurve;
class AnimationCurveEditorList;

// 패널을 지을 재료다. editing은 Release까지 산다.
struct AnimationCurveEditorPanelArgs {
    SharedPtr<ui::TextShaper> shaper{};
    // 숫자 칸의 클립보드다.
    ui::Platform platform{};
    AnimationCurveEditing* editing = nullptr;
    // 타임라인과 함께 보는 시간 축과, 그 축의 눈금 줄이다(AnimationTimelineView::SharedScale,
    // MakeRuler).
    SharedPtr<ui::TimeScale> scale{};
    SharedPtr<ui::TimeRuler> ruler{};
};

// Curve Editor 탭의 내용이다(Docs/Design/AnimationComposition 13.16.9절 — UE
// SAnimSequenceCurveEditor). 위에 도구 막대, 왼쪽에 연 커브의 목록, 오른쪽에 고른 커브를 겹친
// 화면이 있다. 커브가 어느 에셋의 것인지는 모른다.
//
// 화면은 커브의 사본을 고친다. 끄는 동안 바뀐 커브를 한꺼번에 editing에 보이고, 놓으면 한 단계로
// 쓴다. 취소했거나 쓰지 못했으면 에셋의 값으로 돌아온다.
//
// 사용 예(창):
//   auto panel = SharedPtr<AnimationCurveEditorPanel>::TryMake(allocator, allocator);
//   (void)panel.Value()->Build({.shaper = shaper, .platform = platform, .editing = &curves,
//                               .scale = timeline->SharedScale(), .ruler = ruler});
//   ...panel.Value()->Element()를 탭에...
//   panel.Value()->Show(number);   // Edit Curve
//   panel.Value()->Update();       // 프레임마다
//   panel.Value()->Release();      // editing을 놓기 전
//
// 수명: 요소는 탭이 더 쥘 수 있다. Release 뒤에는 커브가 없는 빈 화면이다. UI 스레드 전용이다.
class AnimationCurveEditorPanel final : public EnableSharedFromThis<AnimationCurveEditorPanel>,
                                        public ui::EditListener {
public:
    explicit AnimationCurveEditorPanel(Allocator& allocator) noexcept;
    ~AnimationCurveEditorPanel() noexcept;

    AnimationCurveEditorPanel(const AnimationCurveEditorPanel&) = delete;
    AnimationCurveEditorPanel& operator=(const AnimationCurveEditorPanel&) = delete;

    // 한 번만 부른다(AlreadyExists). 오류: 재료가 모자람 InvalidArgument, 부품과 할당의 오류.
    Result<void> Build(AnimationCurveEditorPanelArgs&& args) noexcept;
    // 끌던 것을 취소하고 커브를 모두 놓는다. 두 번째는 아무 일도 하지 않는다.
    void Release() noexcept;

    // 커브를 목록에 더해 앞서 고른 것과 함께 보이고, 값 축을 보이는 커브에 맞춘다. number는
    // AnimationCurveEditing::CurveNumber다. 없는 커브와 메타데이터면 아무 일도 하지 않는다.
    void Show(uint32 number) noexcept;
    // 에셋이 바뀌었으면 사본과 목록을 맞춘다. 끄는 동안에는 놓은 뒤에 맞춘다.
    void Update() noexcept;

    // Build 전에는 null이다.
    SharedPtr<ui::Element> Element() const noexcept;

    // ---- ui::EditListener ----

    void BeginEdit(const Text& label) noexcept override;
    void EndEdit(bool applied) noexcept override;

    // ---- 시험 ----

    ui::CurveView* View() const noexcept {
        return view_.Get();
    }

    AnimationCurveEditorList* List() const noexcept {
        return list_.Get();
    }

    // 목록에 있는 커브의 수다.
    usize CurveCount() const noexcept {
        return curves_.Size();
    }

    // 목록에 없는 커브면 null이다.
    AnimationCurveEditorCurve* FindCurve(uint32 number) const noexcept;
    bool IsHintShown() const noexcept;

private:
    Result<SharedPtr<ui::Element>> MakeTools() noexcept;
    Result<SharedPtr<ui::Element>> MakeCurveArea() noexcept;
    Result<SharedPtr<ui::Element>> MakeHint() noexcept;

    Result<AnimationCurveEditorCurve*> AddCurve(uint32 number) noexcept;
    // 화면에 넣거나 뺀다. 끄는 중에 빼면 화면이 그 끌기를 취소한다.
    void SetShown(AnimationCurveEditorCurve& curve, bool isShown) noexcept;
    void Remove(uint32 number) noexcept;
    // 목록에서 고른 것만 보인다.
    void ShowSelected() noexcept;
    void StopSelected() noexcept;
    Result<void> RefreshList() noexcept;
    void ShowHint() noexcept;

    // 앞에 맞춘 뒤로 바뀐 것이 있으면 맞춘다.
    Result<void> Sync() noexcept;
    // 사본을 draft에 맞춘다. 없어졌거나 메타데이터가 된 커브는 놓는다. 목록이 달라졌으면 참이다.
    Result<bool> SyncCurves(const AnimationCurveDraft& draft) noexcept;
    LinearColor Background() const noexcept;

    // 이 묶음에서 바뀐 커브를 모두 editing에 보인다.
    Result<void> Preview() noexcept;

    Allocator& allocator_;
    AnimationCurveEditorPanelArgs args_{};
    SharedPtr<ui::VerticalStack> root_;
    SharedPtr<ui::CurveView> view_;
    SharedPtr<AnimationCurveEditorList> list_;
    SharedPtr<ui::Element> hint_;
    // 목록의 차례다. 화면이 소스를 빌리므로 빼기 전에 SetShown으로 뗀다.
    Array<UniquePtr<AnimationCurveEditorCurve>> curves_;

    // 실행 취소 목록에 보일 이름이다. 묶음을 닫을 때까지 editing이 빌린다.
    String title_;
    bool isEditing_ = false;
    // 다른 화면이 묶음을 열고 있거나 에셋을 읽지 못해 이 끌기를 쓰지 않는다.
    bool isBlocked_ = false;
    // 마지막 Preview가 실패했다.
    bool hasFailed_ = false;
    bool isReleased_ = false;

    // 마지막으로 맞춘 때의 것이다. 비어 있으면 다음에 다시 맞춘다.
    Optional<uint64> synced_{};
    bool canEdit_ = false;
    LinearColor background_{};
};

} // namespace rocks::editor
