#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <ToolElements/Dialogs/AppReturnType.h>
#include <UiCore/Element.h>

namespace rocks::ui {
class CheckBox;
class CustomDialog;
class TextShaper;
} // namespace rocks::ui

namespace rocks::editor {

// 적용하기 전에 여는 물음의 종류다(Docs/Design/MaterialEditor 12.4절).
enum class MaterialApplyQuestionKind : uint8 {
    // 닫기 전에 적용할지 묻는다(Yes·No·Cancel).
    ApplyBeforeClose,
    // 오류가 있는 채 적용할지 묻는다(Continue·Cancel). 다시 묻지 않기를 켜고 Continue면 YesAll이다.
    ApplyWithErrors,
    // 적용할 수 없다고 알린다(Ok).
    Refused
};

// 적용하기 전의 물음 창이다. 한 번에 하나를 연다. 답은 Yes(적용·계속), YesAll(계속하고 다시 묻지
// 않음), No, Cancel 가운데 하나다. 창을 그냥 닫으면 Cancel이다.
//
// 사용 예:
//   MaterialApplyQuestion question(allocator);
//   auto opened = question.Open(*anchor, shaper, MaterialApplyQuestionKind::ApplyBeforeClose,
//                               Move(message), Answer::CreateLambda([](auto answer) noexcept {}));
//
// 스레드: UI 스레드 전용이다.
class MaterialApplyQuestion final {
public:
    using Answer = Delegate<void(ui::AppReturnType)>;

    explicit MaterialApplyQuestion(Allocator& allocator) noexcept;
    ~MaterialApplyQuestion() noexcept;

    MaterialApplyQuestion(const MaterialApplyQuestion&) = delete;
    MaterialApplyQuestion& operator=(const MaterialApplyQuestion&) = delete;

    // from이 붙은 창 위에 연다. 오류: 이미 열려 있으면 Busy, 대화상자의 오류. 실패하면 answer를
    // 부르지 않는다.
    Result<void> Open(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                      MaterialApplyQuestionKind kind, Text&& message, Answer&& answer) noexcept;
    bool IsOpen() const noexcept;
    // 답을 부르지 않고 닫는다.
    void Cancel() noexcept;

private:
    Result<SharedPtr<ui::CheckBox>>
    MakeDoNotAskAgain(const SharedPtr<ui::TextShaper>& shaper) noexcept;
    void Close(int32 pressed) noexcept;

    Allocator& allocator_;
    MaterialApplyQuestionKind kind_ = MaterialApplyQuestionKind::Refused;
    SharedPtr<ui::CustomDialog> dialog_;
    SharedPtr<ui::CheckBox> doNotAskAgain_;
    Answer answer_;
};

} // namespace rocks::editor
