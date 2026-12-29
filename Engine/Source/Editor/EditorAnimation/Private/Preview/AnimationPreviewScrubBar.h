#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class HorizontalStack;
class Slider;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationPreviewControl;
class AnimationPreviewTimeline;

// 재생 막대의 눈금 막대와 자리의 글이다(Docs/Design/AnimationBlend 10.7.2, 10.11.3절). 누르면
// 재생을 멈추고 그 자리의 자세를 보인다. 끌면 따라간다. 키보드 초점은 받지 않는다. 받으면 막대를
// 누른 뒤의 화살표와 Space가 재생 명령으로 가지 않는다.
//
// 사용 예(창의 재생 막대):
//   auto scrub = UniquePtr<AnimationPreviewScrubBar>::TryMake(allocator, allocator);
//   (void)scrub.Value()->Build(shaper, control);
//   (void)row->TryAddSlot(scrub.Value()->Element(), ui::Fill(1.0f));
//   scrub.Value()->Update();    // 프레임마다
//   scrub.Value()->Release();   // 미리 보기를 놓기 전
//
// 수명: 요소는 이 객체보다 오래 살 수 있다. Release 뒤에는 눌러도 아무 일도 하지 않는다. UI 스레드
// 전용이다.
class AnimationPreviewScrubBar final {
public:
    explicit AnimationPreviewScrubBar(Allocator& allocator) noexcept;
    ~AnimationPreviewScrubBar() noexcept;

    AnimationPreviewScrubBar(const AnimationPreviewScrubBar&) = delete;
    AnimationPreviewScrubBar& operator=(const AnimationPreviewScrubBar&) = delete;

    // 오류: shaper가 null이거나 조작에 시간줄이 없음 InvalidArgument, 두 번 AlreadyExists, 요소
    // 만들기의 오류.
    Result<void> Build(const SharedPtr<ui::TextShaper>& shaper,
                       const WeakPtr<AnimationPreviewControl>& control) noexcept;

    // 막대와 글을 지금 자리로 맞춘다.
    void Update() noexcept;

    // 조작을 놓는다. 여러 번 불러도 된다.
    void Release() noexcept;

    SharedPtr<ui::Element> Element() const noexcept;

    // 눈금 막대다(시험).
    ui::Slider* Bar() const noexcept {
        return bar_.Get();
    }

private:
    Result<void> BuildBar() noexcept;
    Result<void> BuildText() noexcept;
    void ShowText(const AnimationPreviewTimeline& timeline) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    WeakPtr<AnimationPreviewControl> control_;
    SharedPtr<ui::HorizontalStack> row_;
    SharedPtr<ui::Slider> bar_;
    SharedPtr<ui::TextLabel> text_;
    // 지금 보이는 글이다.
    Text shownText_;
    Text shownToolTip_;
};

} // namespace rocks::editor
