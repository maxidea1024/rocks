#pragma once

#include "../GalleryParts.h"
#include "LogBuffer.h"

#include <Base/NumericLimits.h>
#include <Config/ConfigContext.h>

namespace rocks::ui {

class EditableTextBox;
class TextShaper;
class UiTimer;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::ui::gallery {

// Output Log 견본 탭이다(Docs/Design/UiToolkit 16.7절 — UE SOutputLog 모양: 읽기 전용 출력 + 아래
// 명령 입력. 엔진 부품은 OL1). 출력은 LogBuffer를 OutputLogRefreshSeconds마다 다시 읽고(바뀐 판만),
// 끝에 있었으면 끝을 따라간다. 입력: help, clear, log <내용>, 그 밖은 ConfigContext가 있으면 엔진
// 콘솔 명령으로 보낸다.
//
// 사용 예:
//   auto view = SharedPtr<OutputLogView>::TryMake(allocator, allocator, buffer, config);
//   (void)view.Value()->Initialize(shaper);
class OutputLogView final : public Element {
    ROCKS_UI_ELEMENT(OutputLogView, Element)

public:
    // buffer는 비면 안 된다(Initialize가 InvalidArgument). config는 없어도 된다(콘솔 명령 없음).
    OutputLogView(Allocator& allocator, SharedPtr<LogBuffer> buffer,
                  config::ConfigContext* config) noexcept;
    // 출력·입력 상자를 만든다. buffer가 없으면 InvalidArgument, 할당·글자 설정 실패는 그 오류다.
    Result<void> Initialize(const SharedPtr<TextShaper>& shaper) noexcept;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    // 버퍼가 바뀌었으면 출력을 다시 읽는다(타이머가 부른다 — 시험은 직접).
    void Refresh() noexcept;
    // 입력 한 줄을 실행한다(입력 상자 Enter와 같다).
    void Execute(StringView command) noexcept;
    EditableTextBox* Input() const noexcept;
    EditableTextBox* Output() const noexcept;

protected:
    void OnUiHostServicesChanged() noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<LogBuffer> buffer_;
    config::ConsoleInputPort console_;
    bool consoleAvailable_ = false;
    SharedPtr<VerticalStack> stack_;
    SharedPtr<EditableTextBox> output_;
    SharedPtr<EditableTextBox> input_;
    SharedPtr<UiTimer> timer_;
    uint64 revision_ = NumericLimits<uint64>::Max();
    bool followTail_ = true;
};

} // namespace rocks::ui::gallery
