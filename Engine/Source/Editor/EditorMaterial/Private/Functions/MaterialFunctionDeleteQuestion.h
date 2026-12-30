#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <ToolElements/Dialogs/AppReturnType.h>

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::nodegraph {

class GraphReadView;

} // namespace rocks::nodegraph

namespace rocks::ui {
class MessageDialog;
class TextShaper;
} // namespace rocks::ui

namespace rocks::editor {

class GraphCanvas;

// 지울 노드에 있는 함수 입력과 출력의 이름을 "In, Result" 모양으로 out에 둔다(먼저 비운다). 접은
// 노드를 지우면 그 안의 것도 함께 지워지므로 안도 본다. asksOutputs가 거짓이면 입력만 본다.
// 오류: 할당 실패, 속성 Record 오류.
Result<void> ListDoomedFunctionPins(const nodegraph::GraphReadView& view,
                                    const material::MaterialNodeCatalog& catalog,
                                    Span<const Guid> doomed, bool asksOutputs, Allocator& allocator,
                                    StringBuilder<>& out) noexcept;

// 함수의 입력이나 출력을 지우기 전에 묻는다(Docs/Design/MaterialEditor 15.6절 "창" 6항 — UE
// FMaterialEditor::CheckExpressionRemovalWarnings). 부르는 쪽의 연결이 끊기기 때문이다. 무엇을
// 지우는지 읽지 못하면 Error를 남기고 지우지 않는다.
//
// 사용 예:
//   MaterialFunctionDeleteQuestion question(allocator);
//   (void)question.Start({.canvas = canvas, .catalog = &catalog, .asksOutputs = true,
//                         .shaper = shaper});
//   question.Stop();   // 캔버스가 모델을 놓기 전
//
// 스레드: UI 스레드 전용이다.
class MaterialFunctionDeleteQuestion final {
public:
    // 묻는 창 대신 답을 정한다(시험·self-test). 지울 입출력의 이름을 받아 지울지 준다.
    using AnswerHook = Delegate<bool(StringView names)>;

    // catalog는 Stop까지 산다. 레이어와 혼합의 출력은 지울 수 없으므로 asksOutputs가 거짓이다.
    struct Args {
        SharedPtr<GraphCanvas> canvas;
        const material::MaterialNodeCatalog* catalog = nullptr;
        bool asksOutputs = true;
        SharedPtr<ui::TextShaper> shaper{};
    };

    explicit MaterialFunctionDeleteQuestion(Allocator& allocator) noexcept;
    ~MaterialFunctionDeleteQuestion() noexcept;

    MaterialFunctionDeleteQuestion(const MaterialFunctionDeleteQuestion&) = delete;
    MaterialFunctionDeleteQuestion& operator=(const MaterialFunctionDeleteQuestion&) = delete;

    // 캔버스의 지우기에 잇는다. 오류: 빠진 재료 InvalidArgument, 이미 시작함 AlreadyExists.
    Result<void> Start(Args&& args) noexcept;
    // 물음을 닫고(지우지 않는다) 캔버스에서 손을 뗀다. 여러 번 불러도 된다.
    void Stop() noexcept;

    // 묻는 창이 떠 있는가다.
    bool IsAsking() const noexcept {
        return static_cast<bool>(dialog_);
    }

    // 떠 있는 물음이다(없으면 null — self-test가 단추를 누른다). 답하거나 Stop하면 사라진다.
    ui::MessageDialog* Dialog() const noexcept {
        return dialog_.Get();
    }

    void SetAnswerHook(AnswerHook&& hook) noexcept;

private:
    // 물었으면 참이다(캔버스는 지우지 않는다).
    bool Ask(Span<const Guid> doomed, Delegate<void()>&& proceed) noexcept;
    Result<void> OpenDialog(GraphCanvas& canvas, StringView names) noexcept;
    void Answer(ui::AppReturnType answer) noexcept;

    Allocator& allocator_;
    WeakPtr<GraphCanvas> canvas_;
    const material::MaterialNodeCatalog* catalog_ = nullptr;
    bool asksOutputs_ = true;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::MessageDialog> dialog_;
    // 지우라는 답이면 부른다.
    Delegate<void()> proceed_;
    AnswerHook hook_;
};

} // namespace rocks::editor
