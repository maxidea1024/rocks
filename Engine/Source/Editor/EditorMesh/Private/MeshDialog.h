#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <ToolElements/Dialogs/AppMessageType.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class Element;
class MessageDialog;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 물음의 답이다. 첫 단추(Yes·OK)를 눌렀으면 참이고, 아니요·취소·창 닫기는 거짓이다.
using MeshDialogReply = Delegate<void(bool accepted)>;

// 메시 편집기의 대화상자 하나를 여는 재료다. from이 붙은 창 위에 모달로 뜬다.
struct MeshDialogArgs {
    const ui::Element& from;
    SharedPtr<ui::TextShaper> shaper{};
    ui::Platform platform{};
    ui::AppMessageType type = ui::AppMessageType::YesNo;
    Text message{};
};

// 메시지를 묻는 대화상자를 연다(Docs/Design/MeshEditor 16.8절 6). reply는 닫힐 때 한 번 불리고,
// 알리기만 하면 비워 둔다. 부른 쪽은 받은 대화상자를 쥐고 있다가 편집기를 놓을 때 CloseMeshDialog로
// 닫는다. 오류: 글꼴이 없음 NotReady, 대화상자 만들기·열기의 오류(reply는 불리지 않는다).
//
// 사용 예:
//   auto dialog = OpenMeshDialog(allocator_, {.from = *docks, .shaper = shaper_,
//                                             .platform = platform_, .message = Move(message)},
//                                MeshDialogReply::CreateLambda([weak](bool accepted) noexcept { ...
//                                }));
//   if (dialog) { dialog_ = Move(dialog.Value()); }
Result<SharedPtr<ui::MessageDialog>> OpenMeshDialog(Allocator& allocator, MeshDialogArgs&& args,
                                                    MeshDialogReply&& reply) noexcept;

// 열려 있으면 닫고 참조를 놓는다. 열린 동안에는 창이 대화상자를 쥐므로 참조만 놓으면 닫히지 않는다.
void CloseMeshDialog(SharedPtr<ui::MessageDialog>& dialog) noexcept;

} // namespace rocks::editor
