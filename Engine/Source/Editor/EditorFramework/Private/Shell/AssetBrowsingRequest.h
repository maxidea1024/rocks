#pragma once

#include <EditorFramework/ClassPicker/ClassPickerDialog.h>
#include <EditorFramework/Shell/AssetInlineCreateArgs.h>
#include <EditorFramework/Shell/AssetPickerDialogArgs.h>

#include <Core/Delegate.h>

namespace rocks::editor {

// 답을 기다리는 요청 하나가 받은 함수다(Docs/Design/RocksStrata 33.12절 10). 브라우저나 대화상자에
// 넘긴 셸의 함수가 강하게, AssetBrowsingToken이 약하게 쥔다. 답은 한 번이다. 부르는 쪽은 함수를
// 꺼낸 뒤 부르므로, 그 안에서 토큰을 놓거나 바꿔도 된다.
struct AssetBrowsingRequest {
    AssetCreator create{};
    AssetPickerCallback onChosen{};
    ClassPickerDialog::PickedCallback onClassPicked{};
    Delegate<void()> onCancelled{};
    bool isWaiting = true;

    // 받은 함수를 없앤다.
    void Cancel() noexcept;
    // 이름을 지었다. 요청이 끝났으면 Warning을 남기고 Cancelled다.
    Result<AssetId> AnswerCreate(const AssetCreateArgs& args) noexcept;
    // 고르기가 끝났다. ids가 비었으면 고르지 않은 것이다.
    void AnswerPick(Span<const AssetId> ids) noexcept;
    // 클래스를 골랐다.
    void AnswerClass(TypeId type) noexcept;
};

} // namespace rocks::editor
