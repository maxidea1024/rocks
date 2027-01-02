#pragma once

#include "MeshEditorExtensions.h"

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>
#include <ToolElements/Dialogs/MessageDialog.h>

namespace rocks::ui {

class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class EditorAssetSession;

// 창을 닫기 전에 확장이 적용하지 않은 메시를 묻는다(Docs/Design/MeshModeling 4.1절): 적용, 버리기,
// 취소. 버리기는 닫아도 된다고만 답한다. 창이 쥐고 Release로 닫는다. UI 스레드 전용이다.
class MeshEditCloseQuestion final : public EnableSharedFromThis<MeshEditCloseQuestion> {
public:
    using Reply = Delegate<void(bool)>;
    using Answer = Delegate<void(ui::AppReturnType)>;
    // 시험이 대화상자 대신 받는다.
    using Hook = Delegate<void(const Text& message, Answer&& answer)>;

    // extensions와 assets는 Release까지 산다. assets가 null이면 묻지 못한다(NotReady).
    MeshEditCloseQuestion(Allocator& allocator, MeshEditorExtensions& extensions,
                          EditorAssetSession* assets, ObjectHandle mesh,
                          SharedPtr<ui::TextShaper> shaper) noexcept;

    MeshEditCloseQuestion(const MeshEditCloseQuestion&) = delete;
    MeshEditCloseQuestion& operator=(const MeshEditCloseQuestion&) = delete;

    // from이 있는 창에 묻고 답을 reply로 돌려준다. 적용하지 않은 것이 없으면 바로 참을 부른다.
    // 실패를 돌려주면 reply를 부르지 않는다. 오류: 이미 묻고 있음 Busy, Release 뒤 NotReady, 이름
    // 읽기와 대화상자의 오류.
    Result<void> Ask(const ui::Element& from, Reply&& reply) noexcept;
    // 열린 물음을 닫고 답하지 않는다.
    void Release() noexcept;

    void SetHook(Hook&& hook) noexcept;

private:
    void Take(ui::AppReturnType answer) noexcept;

    Allocator& allocator_;
    MeshEditorExtensions* extensions_;
    EditorAssetSession* assets_;
    ObjectHandle mesh_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::MessageDialog> dialog_;
    Reply reply_{};
    Hook hook_{};
};

} // namespace rocks::editor
