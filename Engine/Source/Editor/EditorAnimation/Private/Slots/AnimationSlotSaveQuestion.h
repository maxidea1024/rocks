#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorFramework/Dialogs/EditorQuestion.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::ui {

class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AssetEditorWindow;

// object가 쓰는 슬롯 가운데 스켈레톤에는 있지만 저장된 스켈레톤 파일에는 없는 것이 있으면 그
// 스켈레톤이다. 그런 것이 없으면 빈 id다. object는 열린 컴포지션이나 애니메이션 그래프의 대표
// 객체다. 오류: ReadAnimationAssetSlots의 오류, 색인이 없음 NotReady.
Result<AssetId> FindUnsavedSlotSkeleton(Allocator& allocator, EditorPackageSet& packages,
                                        ObjectHandle object, TypeId type) noexcept;

// 컴포지션이나 그래프를 저장하기 전에, 그것이 쓰는 새 슬롯이 든 스켈레톤을 먼저 저장할지
// 묻는다(Docs/Design/AnimationComposition 13.17.8절). 디스크의 에셋이 디스크의 스켈레톤에 없는
// 슬롯을 쓰지 않게 한다. 두 편집기 창이 AssetEditorContent::confirmSave에서 쓴다. UI 스레드
// 전용이다.
//
// 사용 예:
//   return saveQuestion_.Ask(*docks_, shaper_, {.packages = &packages, .window = window_,
//                                               .object = composition_, .type = type},
//                                               Move(reply));
class AnimationSlotSaveQuestion final {
public:
    // 저장을 이어 가면 참이다(AssetEditorCloseReply와 같다).
    using Reply = Delegate<void(bool)>;
    // 시험이 대화상자 대신 물음을 받는다.
    using QuestionHook = Delegate<void(const Text&, EditorQuestion::Answer&&)>;

    struct Args {
        EditorPackageSet* packages = nullptr;
        AssetEditorWindow* window = nullptr;
        ObjectHandle object{};
        TypeId type{};
    };

    explicit AnimationSlotSaveQuestion(Allocator& allocator) noexcept;

    AnimationSlotSaveQuestion(const AnimationSlotSaveQuestion&) = delete;
    AnimationSlotSaveQuestion& operator=(const AnimationSlotSaveQuestion&) = delete;

    // 물을 것이 없으면 바로 참으로 답한다. 확인하지 못해도 저장을 막지 않는다(Warning을 남긴다).
    // Yes면 스켈레톤을 저장하고, 그것이 실패하면 거짓이다. 오류: 이미 묻고 있음 Busy, 대화상자의
    // 오류. 실패하면 reply를 부르지 않는다. args가 가리키는 것은 Cancel까지 산다.
    Result<void> Ask(const ui::Element& from, const SharedPtr<ui::TextShaper>& shaper,
                     const Args& args, Reply&& reply) noexcept;
    // 답하지 않고 닫는다. 창을 놓을 때 부른다.
    void Cancel() noexcept;
    void SetQuestionHook(QuestionHook&& hook) noexcept;

private:
    void OnAnswer(ui::AppReturnType answer) noexcept;

    Allocator& allocator_;
    EditorQuestion question_;
    QuestionHook hook_;
    Reply reply_;
    AssetEditorWindow* window_ = nullptr;
    AssetId skeleton_{};
};

} // namespace rocks::editor
