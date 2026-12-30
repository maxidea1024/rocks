#pragma once

#include "MaterialApplyQuestion.h"

#include <AssetDatabase/AssetCopyUse.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorFramework/Shell/AppliedEditsHold.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetPreviewWriter.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class MaterialEditorPreferences;
class ShellAppliedEdits;

// 적용하기 전에 보일 머티리얼의 오류다.
struct MaterialApplyErrors {
    explicit MaterialApplyErrors(Allocator& allocator) noexcept
        : lines(allocator), instanceLines(allocator) {
    }

    usize count = 0;
    // 앞의 몇 개다(MaterialApplyErrorLines까지).
    Array<String> lines;
    // 셰이더를 따로 갖는 파생 인스턴스에만 있는 오류다(MED117). 줄은 따로 센 앞의 몇 개다.
    usize instanceCount = 0;
    Array<String> instanceLines;
    // 상한을 넘어 보지 못한 인스턴스 수다.
    usize uncheckedInstances = 0;
};

// 적용하는 에셋이다. 함수와 함수 인스턴스는 그대로 그릴 수 없어, 미리보기 에셋이 없으면 보일 것이
// 없다.
enum class MaterialApplySubject : uint8 {
    Material,
    Function,
    // 늘 바로 보인다(UE에도 Live Update가 없다).
    FunctionInstance
};

// 물음에 보이는 오류 줄 수의 상한이다.
inline constexpr usize MaterialApplyErrorLines = 3;

// 미리보기 에셋의 id다. 머티리얼마다 늘 같다(12.2절 MED28 — 창을 다시 열어도 쿠킹 결과가 쌓이지
// 않는다).
AssetId MaterialPreviewAssetId(AssetId material) noexcept;

// 머티리얼 창의 적용한 상태다(Docs/Design/MaterialEditor 12.4절). 그래프의 변경은 이 창의
// 미리보기에만 보이고, 적용하거나 저장해야 레벨에 보인다. 적용·저장·닫기 앞의 물음과 Live Update도
// 여기서 정한다.
//
// 사용 예(창 짓기):
//   auto flow = SharedPtr<MaterialApplyFlow>::TryMake(allocator, allocator);
//   (void)flow.Value()->Start({.edits = args.appliedEdits, .material = id, .preferences = prefs,
//                              .shaper = shaper, .anchor = docks, .readErrors = readErrors});
//   preview.Show(flow.Value()->ShownAsset());
//   flow.Value()->Stop();   // 문서를 닫기 전
//
// 수명: 명령 목록과 셸 연결점은 이 객체를 약하게 잡는다(창보다 오래 산다). preferences와 edits는
// Stop까지 산다. 스레드: UI 스레드 전용이다.
class MaterialApplyFlow final : public EnableSharedFromThis<MaterialApplyFlow> {
public:
    using ReadErrors = Delegate<Result<void>(MaterialApplyErrors&)>;
    // 물음 창 대신 답하는 함수다(시험).
    using QuestionHook =
        Delegate<void(MaterialApplyQuestionKind, const Text&, MaterialApplyQuestion::Answer&&)>;

    struct Args {
        // 없으면(셸 밖) 저장된 머티리얼을 보이고 적용할 것이 없다.
        ShellAppliedEdits* edits = nullptr;
        // 창이 고치는 머티리얼이나 함수나 함수 인스턴스다.
        AssetId material{};
        MaterialApplySubject subject = MaterialApplySubject::Material;
        // 미리보기 에셋을 쓰는 이다(비면 material의 사본이다).
        AssetPreviewWriter writer{};
        // 미리보기 에셋의 부모로 함께 쓸 에셋이다(함수 인스턴스의 바탕 — 비면 없다).
        AssetPreviewBase base{};
        // 엔진이 실패한 머티리얼 대신 그리는 머티리얼이다. 오류가 있으면 적용·저장하지 않는다.
        bool isEngineFallback = false;
        MaterialEditorPreferences* preferences = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
        // 물음 창을 띄울 창의 요소다.
        WeakPtr<ui::Element> anchor{};
        // 그래프를 지금 진단하고 파생 인스턴스의 오류와 함께 준다. 다시 묻지 않기로 했으면 부르지
        // 않는다. 실패하면 물음 없이 적용한다(까닭은 부르는 쪽이
        // 남긴다).
        ReadErrors readErrors{};
        // 적용하거나 저장할 수 없는 그래프면 그 까닭이다(함수가 자기를 다시 부른다). 오류보다 먼저
        // 본다. 실패하면 적용하지 않는다.
        Delegate<Result<Optional<Text>>()> readRefusal{};
        // 물음에 쓰는 머티리얼 이름이다.
        Delegate<Result<void>(String&)> readName{};
    };

    explicit MaterialApplyFlow(Allocator& allocator) noexcept;
    ~MaterialApplyFlow() noexcept;

    MaterialApplyFlow(const MaterialApplyFlow&) = delete;
    MaterialApplyFlow& operator=(const MaterialApplyFlow&) = delete;

    // 지금 상태를 적용한 상태로 붙잡는다. 한 번만 부른다. 붙잡지 못해도 창은 열린다(화면 갱신이
    // 꺼진 실행이면 조용히, 그 밖은 Error 로그). 오류: preferences가 없으면 InvalidArgument.
    Result<void> Start(Args&& args) noexcept;
    // 물음을 닫고 붙잡은 상태를 놓는다(여러 번 불러도 된다). 그 뒤 답을 부르지 않는다.
    void Stop() noexcept;

    // Start와 Stop 사이다.
    bool IsStarted() const noexcept {
        return started_;
    }

    // 미리보기가 보일 에셋이다: 미리보기 에셋, 없으면 머티리얼. 함수나 함수 인스턴스면 null이다.
    AssetId ShownAsset() const noexcept;
    // 미리보기 에셋이 있는가다. 없으면 노드 하나를 보일 수 없다.
    bool HasPreview() const noexcept {
        return hold_.HasPreview();
    }

    // 미리보기 에셋이 없는 까닭이다(있거나 모르면 None).
    UnshownEditsReason WhyNoPreview() const noexcept {
        return hold_.WhyNoPreview();
    }

    bool HasUnapplied() const noexcept;

    // Live Update의 Preview Material이다. 끄면 미리보기와 진단이 멈추고, 켜면 바로 맞춘다. 다음에
    // 여는 창의 처음 값으로 저장한다.
    bool IsLive() const noexcept {
        return isLive_;
    }

    void SetLive(bool live) noexcept;
    // 미리보기가 보이는 메시다(머티리얼이 선언한 입력으로 그려지면 null). 미리보기 에셋에만 그
    // 메시의 셰이더를 더한다. 머티리얼의 용도 칸은 그대로다(12.5절 MED38).
    void SetShownOn(AssetId mesh) noexcept;

    AssetId ShownOn() const noexcept {
        return use_.shownOn;
    }

    // 미리보기가 머티리얼 전체 대신 보일 노드다(없으면 0 — 12.5b절 MED48). Live Update를 꺼
    // 두었어도 새로 고른 노드는 지금 그래프로 보인다. 거짓이면 노드로 바꾸지 못했고 앞에 보이던
    // 대로다(까닭을 물음 창으로 알린다). 멈추기는 늘 참이다.
    bool SetViewedNode(Guid node) noexcept;
    // 미리보기를 만드는 데 쓴 다른 에셋이 바뀌었다(AppliedEditsHold::RenewPreview).
    void RenewPreview() noexcept {
        hold_.RenewPreview();
    }

    // 바뀐 미리보기 에셋이 아직 화면에 가지 않았는가다(AppliedEditsHold::IsUpdating).
    bool IsUpdating() const noexcept {
        return hold_.IsUpdating();
    }

    // 적용한다. 오류가 있으면 먼저 묻는다. 적용할 것이 없으면 무동작이다.
    void Apply() noexcept;

    // 창을 닫기 전에 묻는다(AssetEditorContent::confirmClose). Yes는 적용, No는 적용한 상태로
    // 되돌리기다. 되돌리기는 실행 취소 단계 하나다. 오류: 물음이 열려 있으면 Busy, 창을 띄우지
    // 못함.
    Result<void> AskBeforeClose(AssetEditorCloseReply&& reply) noexcept;
    // 저장하기 전에 묻는다(AssetEditorContent::confirmSave). 오류가 없으면 바로 참이다.
    Result<void> AskBeforeSave(AssetEditorCloseReply&& reply) noexcept;

    void SetQuestionHook(QuestionHook&& hook) noexcept;

private:
    // 물음이 끝난 뒤 할 일이다.
    enum class Purpose : uint8 {
        None,
        Apply,
        Close,
        Save,
        // 알리기만 한다(보이지 못한 노드).
        Notice
    };

    Result<void> Ask(MaterialApplyQuestionKind kind, Text&& message) noexcept;
    void Answer(MaterialApplyQuestionKind kind, ui::AppReturnType answer) noexcept;
    void AnswerClose(ui::AppReturnType answer) noexcept;
    // 오류를 확인하고 purpose_를 이어 간다. 물음을 열면 답이 온 뒤 이어 간다.
    Result<void> CheckErrors() noexcept;
    // CheckErrors와 같고, 물음을 띄우지 못하면 적용하지 않고 끝낸다.
    void CheckErrorsOrFinish() noexcept;
    // 오류 확인이 끝났다. accepted면 purpose_에 따라 적용한다.
    void Continue(bool accepted) noexcept;
    // 적용하지 못한 까닭을 알리고 끝낸다.
    void Refuse(Text&& message) noexcept;
    // purpose_를 끝내고 답을 돌려준다. 답을 받은 셸이 이 객체를 Stop할 수 있다.
    void Finish(bool accepted) noexcept;

    Allocator& allocator_;
    AppliedEditsHold hold_;
    AssetCopyUse use_{};
    AssetId material_{};
    MaterialApplySubject subject_ = MaterialApplySubject::Material;
    bool isEngineFallback_ = false;
    MaterialEditorPreferences* preferences_ = nullptr;
    SharedPtr<ui::TextShaper> shaper_;
    WeakPtr<ui::Element> anchor_;
    ReadErrors readErrors_;
    Delegate<Result<Optional<Text>>()> readRefusal_;
    Delegate<Result<void>(String&)> readName_;
    QuestionHook hook_;
    MaterialApplyQuestion question_;
    AssetEditorCloseReply reply_;
    Purpose purpose_ = Purpose::None;
    bool isLive_ = true;
    bool started_ = false;
};

// 창을 닫거나 저장하기 전에 flow가 묻게 content에 잇는다(12.4절). content는 flow를 약하게 잡는다.
//
// 사용 예(창 공장):
//   AssetEditorContent content{ ... };
//   ConnectApplying(window->Applying(), content);
void ConnectApplying(const SharedPtr<MaterialApplyFlow>& flow,
                     AssetEditorContent& content) noexcept;

} // namespace rocks::editor
