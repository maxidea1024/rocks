#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <ToolElements/Dialogs/AppMessageCategory.h>
#include <ToolElements/Dialogs/AppMessageType.h>
#include <ToolElements/Dialogs/AppReturnType.h>

namespace rocks::ui {

class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 편집기 창 위에 대화상자 하나를 띄우는 물음이다. 한 번에 하나만 연다. 창을 그냥 닫으면 Cancel
// 단추가 없는 종류여도 Cancel이다. UI 스레드 전용이다.
//
// 사용 예:
//   auto opened = question.Open(*element, shaper,
//                               {.title = Text(TitleText), .message = Move(message)},
//                               Answer::CreateLambda([](ui::AppReturnType answer) noexcept {}));
//   question.Cancel();   // 창을 놓을 때. 답을 부르지 않는다
class ROCKS_EDITORFRAMEWORK_API EditorQuestion final {
public:
    using Answer = Delegate<void(ui::AppReturnType)>;

    struct Args {
        ui::AppMessageCategory category = ui::AppMessageCategory::Warning;
        ui::AppMessageType type = ui::AppMessageType::YesNo;
        Text title{};
        Text message{};
    };

    explicit EditorQuestion(Allocator& allocator) noexcept;
    ~EditorQuestion() noexcept;

    EditorQuestion(const EditorQuestion&) = delete;
    EditorQuestion& operator=(const EditorQuestion&) = delete;

    // from이 붙은 창 위에 연다. 오류: 이미 열려 있으면 Busy, 빈 shaper InvalidArgument, 대화상자의
    // 오류. 실패하면 answer를 부르지 않는다. answer 안에서 다음 물음을 열 수 있다.
    Result<void> Open(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper, Args&& args,
                      Answer&& answer) noexcept;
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
