#pragma once

#include "AnimationGraphQuestion.h"

#include <Core/Delegate.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorFramework/Shell/AppliedEditsHold.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AnimationDocumentNodeRegistry;
class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class AnimationGraphChecker;
class AnimationGraphSignatures;
class AssetEditorWindow;
class ShellAppliedEdits;

// Compile 단추가 보이는 상태다.
enum class AnimationGraphApplyStatus : uint8 {
    Applied,
    // 적용하지 않은 변경이 있다.
    Unapplied,
    // 적용됐고 경고가 있다.
    Warnings,
    // 오류가 있어 적용할 수 없다.
    Errors,
    // 검사하지 못해 적용할 수 있는지 모른다.
    Unknown
};

// 재료다. 포인터가 가리키는 것은 Stop까지 산다.
struct AnimationGraphApplyingArgs {
    // 없으면(셸 밖) 고친 것이 바로 보이고 적용할 것이 없다.
    ShellAppliedEdits* edits = nullptr;
    EditorPackageSet* packages = nullptr;
    const AnimationDocumentNodeRegistry* nodes = nullptr;
    AnimationGraphSignatures* signatures = nullptr;
    // 첫 검사를 마친 것이다.
    AnimationGraphChecker* checker = nullptr;
    // 알림을 띄울 창이다. 없어도 된다.
    AssetEditorWindow* window = nullptr;
    AssetId asset{};
    ObjectHandle object{};
    SharedPtr<ui::TextShaper> shaper{};
    // 물음을 띄울 창의 요소다.
    WeakPtr<ui::Element> anchor{};
    // 물음에 쓰는 에셋의 이름이다.
    Delegate<Result<void>(String&)> readName{};
    // Messages 탭을 앞에 띄운다.
    Delegate<void()> showMessages{};
};

// 그래프 창의 적용한 상태다(Docs/Design/AnimationGraph 24.5절). 고치는 동안 레벨과 Tryout은
// 마지막으로 적용한 그래프를 재생한다. 검사가 끝난 내용만 미리 보기 에셋에 쓰고, Compile이
// 적용하고, 저장된 것을 알아 서명을 다시 읽고, 적용하지 않은 채 닫으면 묻는다.
//
// 사용 예(창):
//   auto applying = SharedPtr<AnimationGraphApplying>::TryMake(allocator, allocator);
//   (void)applying.Value()->Start(Move(args));   // checker.CheckNow() 뒤
//   applying.Value()->Update();                  // 프레임마다, checker.Update() 뒤
//   applying.Value()->Stop();                    // 문서를 닫기 전
//
// 수명: 명령 목록과 셸 연결점은 약하게 잡는다. 스레드: UI 스레드 전용이다.
class AnimationGraphApplying final : public EnableSharedFromThis<AnimationGraphApplying> {
public:
    // 대화상자 대신 답하는 함수다(시험).
    using QuestionHook =
        Delegate<void(AnimationGraphQuestionKind, const Text&, AnimationGraphQuestion::Answer&&)>;

    explicit AnimationGraphApplying(Allocator& allocator) noexcept;
    ~AnimationGraphApplying() noexcept;

    AnimationGraphApplying(const AnimationGraphApplying&) = delete;
    AnimationGraphApplying& operator=(const AnimationGraphApplying&) = delete;

    // 지금 상태를 적용한 상태로 붙잡고 서명을 읽는다. 붙잡지 못해도 성공이다(화면 갱신이 꺼진
    // 실행이면 조용히, 그 밖은 Error 로그). 그때는 고친 것이 바로 보인다. 오류: 재료가 모자람
    // InvalidArgument, 두 번 AlreadyExists.
    Result<void> Start(AnimationGraphApplyingArgs&& args) noexcept;

    // 물음을 닫고 붙잡은 상태와 서명을 놓는다. 그 뒤 답을 부르지 않는다. 여러 번 불러도 된다.
    void Stop() noexcept;

    // 저장된 것을 보고, 맞출 미리 보기가 있으면 쓴다.
    void Update() noexcept;

    // 맞출 미리 보기가 남아 다음 프레임이 필요한지다.
    bool NeedsUpdate() const noexcept;

    // 다시 검사하고, 오류가 없으면 적용한다. 오류가 있으면 Messages를 띄운다. CanCompile이 거짓이면
    // 무동작이다.
    void Compile() noexcept;
    // 끄는 중도 아니고 물음도 떠 있지 않은지다.
    bool CanCompile() const noexcept;

    AnimationGraphApplyStatus Status() const noexcept;
    // 단추의 툴팁이다. Status를 말한다.
    Text StatusToolTip() const noexcept;

    bool HasUnapplied() const noexcept {
        return hold_.HasUnapplied();
    }

    // 창을 닫기 전에 묻는다(AssetEditorContent::confirmClose). 적용하지 않은 변경이 없으면 바로
    // 참을 답한다. 오류: 놓았으면 NotReady, 끄는 중이거나 물음이 떠 있으면 Busy, 이름 읽기와
    // 대화상자의 오류. 실패하면 reply를 부르지 않는다.
    Result<void> AskBeforeClose(AssetEditorCloseReply&& reply) noexcept;

    // 미리 보기의 캐릭터가 재생할 에셋이다. HasPreview가 거짓이면 원래 에셋이다.
    AssetId ShownAsset() const noexcept;
    bool HasPreview() const noexcept {
        return hold_.HasPreview();
    }

    // 미리 보기 에셋을 쓸 수 없는 까닭이다. 쓸 수 있거나 붙잡지 않았으면 None이다.
    UnshownEditsReason WhyNoPreview() const noexcept {
        return hold_.WhyNoPreview();
    }

    // 검사를 통과한 그래프가 아직 미리 보기에 다 가지 않았는지다(쓰기, 쿠킹, 로드).
    bool IsPreviewUpdating() const noexcept;

    void SetQuestionHook(QuestionHook&& hook) noexcept;

private:
    void ReadSignature() noexcept;
    // 저장 수가 바뀌었으면 서명을 다시 읽고, 오류가 있는 채 저장했으면 알린다.
    void NoticeSave() noexcept;
    uint64 SaveCount() const noexcept;
    // 새로 검사했으면 미리 보기를 맞출지 다시 정한다.
    void DecidePreview() noexcept;
    void UpdatePreview() noexcept;
    // 검사가 끝난 문서를 적용한다. 실패하면 까닭을 돌려준다.
    Optional<Text> Apply() noexcept;
    void Notify(Text&& text, Text&& detail) noexcept;

    Result<void> Ask(AnimationGraphQuestionKind kind, Text&& message) noexcept;
    void Answer(AnimationGraphQuestionKind kind, ui::AppReturnType answer) noexcept;
    void ApplyAndClose() noexcept;
    void DiscardAndClose() noexcept;
    // 까닭을 알린 뒤 닫지 않는다고 답한다.
    void Refuse(Text&& message) noexcept;
    // 답을 돌려준다. 답을 받은 셸이 이 객체를 Stop할 수 있다.
    void Finish(bool accepted) noexcept;

    Allocator& allocator_;
    AnimationGraphApplyingArgs args_{};
    AppliedEditsHold hold_;
    AnimationGraphQuestion question_;
    QuestionHook hook_;
    AssetEditorCloseReply reply_;
    // 미리 보기에 있는 내용이다. 없으면 모른다.
    Optional<ContentHash> shown_;
    // 마지막으로 본 검사의 번호다.
    uint64 seenCheck_ = 0;
    uint64 seenSaves_ = 0;
    bool started_ = false;
    bool isAsking_ = false;
    bool needsPreview_ = false;
};

// 창을 닫기 전에 applying이 묻게 content에 잇는다. content는 applying을 약하게 잡는다.
void ConnectAnimationGraphApplying(const SharedPtr<AnimationGraphApplying>& applying,
                                   AssetEditorContent& content) noexcept;

} // namespace rocks::editor
