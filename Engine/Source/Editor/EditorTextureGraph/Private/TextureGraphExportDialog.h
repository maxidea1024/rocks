#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <TextureGraphTools/TextureGraphOutput.h>

namespace rocks::ui {

class CheckBox;
class CustomDialog;
class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 내보낼 출력을 고르는 창이다(Docs/Design/TextureGraph.ko.md 7.4절). 출력마다 이름, 크기, 쓰임을
// 보이고 켜고 끈다. 하나도 켜지 않으면 Export 단추가 꺼진다.
//
// 사용 예:
//   auto dialog = SharedPtr<TextureGraphExportDialog>::TryMake(allocator, allocator, shaper);
//   (void)dialog.Value()->Open(*canvas, outputs.View(), skipped.View(),
//       TextureGraphExportDialog::Chosen::CreateLambda([](Span<const Guid> skipped) noexcept {
//           ... // skipped의 출력만 빼고 내보낸다
//       }));
//
// 수명: 열린 창이 이 객체를 쥔다. Close 뒤에는 chosen을 부르지 않는다. UI 스레드 전용이다.
class TextureGraphExportDialog final : public EnableSharedFromThis<TextureGraphExportDialog> {
public:
    // Export를 누르면 한 번 부른다. 끈 출력의 노드들이고 부르는 동안만 유효하다.
    using Chosen = Delegate<void(Span<const Guid> skipped)>;

    TextureGraphExportDialog(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;

    TextureGraphExportDialog(const TextureGraphExportDialog&) = delete;
    TextureGraphExportDialog& operator=(const TextureGraphExportDialog&) = delete;

    // from이 붙은 창 위에 연다. skipped의 출력은 꺼 둔다. 오류: outputs가 비면 InvalidArgument,
    // CustomDialog의 오류(창에 붙지 않으면 NotReady), 할당과 글자 셰이핑의 오류.
    Result<void> Open(const ui::Element& from, Span<const texturegraph::TextureGraphOutput> outputs,
                      Span<const Guid> skipped, Chosen&& chosen) noexcept;
    // 고르지 않은 것으로 하고 닫는다. 닫혀 있으면 할 일이 없다.
    void Close() noexcept;

    ui::CustomDialog* Dialog() const noexcept {
        return dialog_.Get();
    }

    // at번째 출력의 칸이다. 범위 밖이면 null이다(시험).
    ui::CheckBox* RowAt(usize at) const noexcept;

private:
    struct Row {
        Guid node{};
        SharedPtr<ui::CheckBox> check;
    };

    Result<SharedPtr<ui::Element>> MakeContent(Span<const texturegraph::TextureGraphOutput> outputs,
                                               Span<const Guid> skipped) noexcept;
    Result<SharedPtr<ui::CheckBox>> MakeRow(const texturegraph::TextureGraphOutput& output,
                                            bool checked) noexcept;
    void UpdateButton() noexcept;
    void Closed(int32 pressed) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::CustomDialog> dialog_;
    Array<Row> rows_;
    Chosen chosen_;
};

} // namespace rocks::editor
