#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <ToolElements/Dialogs/AppReturnType.h>

namespace rocks::ui {

class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

enum class AnimationGraphQuestionKind : uint8 {
    // 닫기 전에 적용할지 묻는다(Yes, No, Cancel).
    ApplyBeforeClose,
    // 오류가 있어 적용할 수 없는 변경을 버릴지 묻는다(Yes, No).
    DiscardErrors,
    // 다른 곳이 쓰는 것을 고칠지 묻는다(Yes, No). Members 탭이 쓴다.
    Confirm,
    // 하지 못한 까닭을 알린다(OK).
    Failed
};

// 그래프 창의 물음 하나를 띄우는 대화상자다(Docs/Design/AnimationGraph 24.5절). 한 번에 하나만
// 연다. 창을 그냥 닫으면 Cancel이다. UI 스레드 전용이다.
//
// 사용 예:
//   auto opened = question.Open(*docks, shaper, AnimationGraphQuestionKind::ApplyBeforeClose,
//                               Move(message),
//                               Answer::CreateLambda([](ui::AppReturnType answer) noexcept {}));
//   question.Cancel();   // 창을 놓을 때. 답을 부르지 않는다
class AnimationGraphQuestion final {
public:
    using Answer = Delegate<void(ui::AppReturnType)>;

    explicit AnimationGraphQuestion(Allocator& allocator) noexcept;
    ~AnimationGraphQuestion() noexcept;

    AnimationGraphQuestion(const AnimationGraphQuestion&) = delete;
    AnimationGraphQuestion& operator=(const AnimationGraphQuestion&) = delete;

    // from이 붙은 창 위에 연다. 오류: 이미 열려 있으면 Busy, 빈 shaper InvalidArgument, 대화상자의
    // 오류. 실패하면 answer를 부르지 않는다. answer 안에서 다음 물음을 열 수 있다.
    Result<void> Open(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                      AnimationGraphQuestionKind kind, Text&& message, Answer&& answer) noexcept;
    bool IsOpen() const noexcept;
    // 답을 부르지 않고 닫는다.
    void Cancel() noexcept;

private:
    // 열린 물음이다. 대화상자는 이것을 약하게 잡는다. 이 객체보다 늦게 닫혀도 답이 가지 않는다.
    struct Pending;

    Allocator& allocator_;
    SharedPtr<Pending> pending_;
};

} // namespace rocks::editor
