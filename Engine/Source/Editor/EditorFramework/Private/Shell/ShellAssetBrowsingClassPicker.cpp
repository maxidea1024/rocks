#include "AssetBrowsingRequest.h"

#include <EditorFramework/ClassPicker/ClassPickerDialog.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>

#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <PlatformWindow/Clipboard.h>
#include <UiFramework/Application/Platform.h>

// 셸 에셋 브라우저 연결의 클래스 고르기 몫이다(Docs/Design/RocksStrata 33.12절 16).
namespace rocks::editor {

Result<AssetBrowsingToken>
ShellAssetBrowsing::OpenClassPicker(const ui::Element& owner, ClassPickerDialog::Args&& args,
                                    ClassPickerDialog::PickedCallback&& onPicked) noexcept {
    using Opened = Result<AssetBrowsingToken>;
    // 실패하면 받은 함수도 돌아가기 전에 사라진다.
    ClassPickerDialog::PickedCallback picked = Move(onPicked);
    if (!picked.IsBound()) {
        return Opened::Failure(ErrorCode::InvalidArgument);
    }

    if (pickerArgs_.types == nullptr || !pickerArgs_.shaper) {
        return Opened::Failure(ErrorCode::NotFound);
    }

    auto request = SharedPtr<AssetBrowsingRequest>::TryMake(allocator_);
    if (!request) {
        return Opened::Failure(request.Error());
    }

    request.Value()->onClassPicked = Move(picked);
    auto dialog = SharedPtr<ClassPickerDialog>::TryMake(
        allocator_, allocator_, pickerArgs_.shaper,
        ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                     .writeClipboardText = &platform::WriteClipboardText});
    if (!dialog) {
        return Opened::Failure(dialog.Error());
    }

    const SharedPtr<AssetBrowsingRequest> asked = request.Value();
    auto shown =
        dialog.Value()->Open(owner, *pickerArgs_.types, Move(args),
                             ClassPickerDialog::PickedCallback::CreateLambda(
                                 [asked](TypeId type) noexcept { asked->AnswerClass(type); }));
    if (!shown) {
        asked->Cancel();
        return Opened::Failure(shown.Error());
    }

    return Opened::Success(AssetBrowsingToken(asked));
}

} // namespace rocks::editor
