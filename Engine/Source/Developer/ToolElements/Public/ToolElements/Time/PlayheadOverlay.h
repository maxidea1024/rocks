#pragma once

#include <Core/Delegate.h>
#include <Core/Text/String.h>
#include <ToolElements/Time/TimeScaleChange.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;
class TimeScale;

// 현재 시간의 세로선이다(Docs/Design/UiToolkit 53.12.8절). 곡선·트랙 위에 겹쳐 놓는다(Overlay의
// 다음 자식). 입력을 받지 않고, 현재 시간이 바뀌면 이것만 다시 그린다.
//
// 너비는 아래 화면과 같아야 한다. 화면을 평가하지 않는 긁기 동안에는 노란색이다.
//
// 스레드: UI 스레드 전용이다.
//
// 사용 예:
//   auto line = SharedPtr<PlayheadOverlay>::TryMake(allocator, allocator);
//   (void)line.Value()->Initialize({.scale = scale});
//   (void)overlay->TryAddChild(line.Value());
class ROCKS_TOOLELEMENTS_API PlayheadOverlay final : public Element {
    ROCKS_UI_ELEMENT(PlayheadOverlay, Element)

public:
    struct Args {
        SharedPtr<TimeScale> scale;
        // 주면 위쪽에 손잡이와 현재 시간 글자를 함께 그린다(TimeRuler가 쓴다).
        SharedPtr<TextShaper> handleShaper{};
        // 손잡이 글자 크기다. 0이면 작은 글자 크기다.
        float fontSize = 0;
    };

    explicit PlayheadOverlay(Allocator& allocator) noexcept;
    ~PlayheadOverlay() noexcept override;

    // 한 번만 부른다(AlreadyExists). scale이 없거나 글꼴 크기가 음수·비유한이면 InvalidArgument다.
    Result<void> Initialize(const Args& args) noexcept;
    // 선의 가로 자리(로컬 픽셀)다. 보이는 범위 밖이면 너비 밖이다.
    float LineX() const noexcept;
    // 손잡이 옆의 글자다. 손잡이가 없으면 비어 있다.
    StringView TimeText() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

private:
    void ApplyTextContext(const UiHostServices& host) noexcept override;
    void OnScaleChanged(TimeScaleChange change) noexcept;
    Result<void> ShapeTime() noexcept;

    Allocator& allocator_;
    SharedPtr<TimeScale> scale_;
    DelegateHandle handle_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<TextLabel> label_;
    String scratch_;
    float fontSize_ = 0;
    bool textDirty_ = true;
};

} // namespace rocks::ui
