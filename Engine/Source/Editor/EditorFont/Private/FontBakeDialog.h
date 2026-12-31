#pragma once

#include "FontBakeDocument.h"

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <EditorFramework/Import/ImportFileDialog.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>

namespace rocks::ui {

class CustomDialog;
class Element;

} // namespace rocks::ui

namespace rocks::editor {

class FontIssueLine;
class ShellExtensions;
struct FontIssueNotes;

// Bake Settings 창을 여는 재료다. 포인터는 창이 닫힐 때까지 산다. details와 글은 여는 동안만
// 읽는다.
struct FontBakeDialogArgs {
    // 글꼴 창의 세부 재료다. 문서·명령·객체는 이 창의 것으로 바꿔 쓴다.
    const AssetDetailsArgs* details = nullptr;
    ShellExtensions* extensions = nullptr;
    SharedPtr<ImportFileDialog> files{};
    // 기록된 원본 파일과 그 파일이 있는지다. 기록이 없으면 비어 있다.
    StringView source{};
    bool sourceExists = false;
    // 기록된 옵션이다(ImportRecord::options). 비면 기본값으로 시작한다.
    Span<const uint8> options{};
    // 구운 뒤 손질한 페이지가 있는지다. 다시 구우면 손질이 사라진다고 알린다.
    bool hasEditedPages = false;
};

// 고른 굽기다. 부르는 동안만 산다.
struct FontBakeChoice {
    // 새로 고른 글꼴 파일이다. 기록된 파일 그대로면 비어 있다.
    StringView source{};
    Span<const reflection_text::TextAssignment> options{};
};

// 글꼴을 구울 파일과 설정을 고르는 창이다(Docs/Design/Font 17.6절 — UE의 글꼴 임포트 설정). 설정은
// 자기 문서에서 고치므로 취소하면 아무것도 바뀌지 않는다. 구울 수 없는 동안 Bake가 꺼지고 까닭이
// 보인다.
//
// 사용 예:
//   auto dialog = SharedPtr<FontBakeDialog>::TryMake(memory, memory);
//   auto opened = dialog.Value()->Open(*docks, args, FontBakeDialog::BakeCallback::CreateLambda(
//       [](const Result<FontBakeChoice>& choice) noexcept { /* 임포트한다 */ }));
//   dialog.Value()->Close();                 // 글꼴 창을 놓을 때
//
// 수명: SharedPtr로 만들고 한 번만 연다. UI 스레드 전용이다.
class FontBakeDialog final : public EnableSharedFromThis<FontBakeDialog>, private DocumentListener {
public:
    // Bake를 눌렀을 때 창이 닫힌 뒤 한 번 부른다. 취소하면 부르지 않는다. 실패는 설정을 글로 바꾸지
    // 못한 오류다.
    using BakeCallback = Delegate<void(const Result<FontBakeChoice>&)>;

    // 단추의 차례다.
    static constexpr int32 BakeButton = 0;
    static constexpr int32 CancelButton = 1;

    explicit FontBakeDialog(Allocator& allocator) noexcept;
    ~FontBakeDialog() noexcept;

    FontBakeDialog(const FontBakeDialog&) = delete;
    FontBakeDialog& operator=(const FontBakeDialog&) = delete;

    // from이 붙은 창 위에 연다. 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 설정
    // 문서·세부 공장·대화상자의 오류. 실패하면 bake를 부르지 않는다.
    Result<void> Open(const ui::Element& from, const FontBakeDialogArgs& args,
                      BakeCallback&& bake) noexcept;
    bool IsOpen() const noexcept;
    // 굽지 않고 닫는다. 열려 있지 않으면 아무 일도 없다.
    void Close() noexcept;

    // 글꼴 파일을 고른다(찾아보기 다음의 길 — 시험이 바로 부른다). 오류: 할당 실패.
    Result<void> SetFontFile(StringView path) noexcept;
    StringView FontFile() const noexcept {
        return file_.View();
    }

    // 지금 보이는 까닭이다. 열려 있을 때 부른다.
    const FontIssueNotes& Shown() const noexcept;
    // 설정 문서다. 열려 있지 않으면 null이다(시험).
    // 글꼴 파일을 고르는 창을 연다(Font File 행의 단추). 열지 못하면 까닭을 창에 보인다. 닫힌
    // 창이면 아무 일도 없다.
    void Browse() noexcept;

    FontBakeDocument* Settings() const noexcept {
        return document_.Get();
    }

    ui::CustomDialog* Dialog() const noexcept {
        return dialog_.Get();
    }

private:
    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;

    Result<void> Build(const FontBakeDialogArgs& args) noexcept;
    Result<void> BuildDialog(const FontBakeDialogArgs& args) noexcept;
    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept;
    Result<SharedPtr<ui::Element>> MakeFileValue(Allocator& allocator) noexcept;
    void OnPicked(const Result<bool>& chosen, Span<const String> files) noexcept;
    // 글꼴 파일을 고르지 못한 까닭을 보인다.
    void ShowPickFailure(ErrorCode error) noexcept;
    // 까닭과 Bake의 켜짐을 지금 설정에 맞춘다.
    Result<void> UpdateState() noexcept;
    void Finish(int32 result) noexcept;
    void ReleaseContent() noexcept;

    Allocator& allocator_;
    BakeCallback bake_{};
    SharedPtr<ImportFileDialog> files_{};
    String file_;
    // 마지막으로 파일을 고르지 못한 까닭이다. 다시 고르기 시작하면 지운다.
    ErrorCode pickError_ = ErrorCode::None;
    bool fileExists_ = false;
    // file_이 임포트 기록의 파일 그대로인지다.
    bool isRecordedFile_ = false;
    bool hasEditedPages_ = false;
    // 세부 보기가 부르므로 보기의 내용보다 먼저 선언해 나중에 부순다.
    InspectorInstanceLayout layouts_[1]{};
    InspectorRefreshRequest refresh_{};
    InspectorRowUi rowUi_{};
    UniquePtr<FontBakeDocument> document_;
    AssetDetailsContent details_{};
    SharedPtr<FontIssueLine> line_{};
    SharedPtr<ui::CustomDialog> dialog_{};
    bool listens_ = false;
};

} // namespace rocks::editor
