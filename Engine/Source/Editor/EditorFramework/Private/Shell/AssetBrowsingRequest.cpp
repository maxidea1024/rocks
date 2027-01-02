#include "AssetBrowsingRequest.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>

namespace rocks::editor {

void AssetBrowsingRequest::Cancel() noexcept {
    isWaiting = false;
    // 함수가 쥔 객체가 사라지며 토큰을 다시 놓을 수 있다. 여기서는 이미 비어 있다.
    const AssetCreator droppedCreate = Move(create);
    const AssetPickerCallback droppedChosen = Move(onChosen);
    const ClassPickerDialog::PickedCallback droppedClass = Move(onClassPicked);
    const Delegate<void()> droppedCancelled = Move(onCancelled);
}

Result<AssetId> AssetBrowsingRequest::AnswerCreate(const AssetCreateArgs& args) noexcept {
    // 약하게 잡은 대상이 먼저 사라졌어도 끝난 요청이다.
    if (!isWaiting || !create.IsBound()) {
        Cancel();
        Log::Warning(LogEditorFramework,
                     "The new asset '{Path}' is not created because the feature that asked for its "
                     "name has ended",
                     args.path);
        return Result<AssetId>::Failure(ErrorCode::Cancelled);
    }

    isWaiting = false;
    const AssetCreator answer = Move(create);
    return answer.Execute(args);
}

void AssetBrowsingRequest::AnswerPick(Span<const AssetId> ids) noexcept {
    if (!isWaiting) {
        if (!ids.IsEmpty()) {
            Log::Warning(LogEditorFramework,
                         "The picked asset is not used because the feature that asked for it has "
                         "ended");
        }

        return;
    }

    isWaiting = false;
    // 부르지 않는 쪽도 함께 사라진다.
    const AssetPickerCallback chosen = Move(onChosen);
    const Delegate<void()> cancelled = Move(onCancelled);
    if (ids.IsEmpty()) {
        cancelled.ExecuteIfBound();
    } else {
        chosen.ExecuteIfBound(ids);
    }
}

void AssetBrowsingRequest::AnswerClass(TypeId type) noexcept {
    if (!isWaiting) {
        Log::Warning(LogEditorFramework,
                     "The picked class is not used because the feature that asked for it has "
                     "ended");
        return;
    }

    isWaiting = false;
    const ClassPickerDialog::PickedCallback picked = Move(onClassPicked);
    picked.ExecuteIfBound(type);
}

} // namespace rocks::editor
