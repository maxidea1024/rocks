#pragma once

#include "CompositeFontEdits.h"

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorFramework/Import/ImportFileDialog.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class AssetKindRegistry;
class EditorAssetSession;
class NewAssetDialogs;

// 글꼴 파일을 가져올 Font와 셸의 서비스다. 포인터는 모두 Release까지 산다. kinds는 null일 수 있다
// (새 FontFace 창을 열지 않는다).
struct FontFileImportArgs {
    EditorAssetSession* assets = nullptr;
    // 이 창의 Font다. 새 FontFace를 처음에 그 폴더에 두자고 권한다.
    AssetId font{};
    AssetKindRegistry* kinds = nullptr;
    SharedPtr<NewAssetDialogs> dialogs{};
    // entry에 새 face를 넣는다. 그사이 entry가 바뀌었거나 사라졌으면 NotFound다.
    Delegate<Result<void>(const TypefaceEntryRef&, ObjectHandle)> assign{};
};

// 조합 글꼴 패널의 "파일 고르기"다(Docs/Design/Font 17.5절 — UE
// STypefaceEntryEditor::OnBrowseTypefaceEntryFontPath): 글꼴 파일을 고르고, 새 FontFace를 둘 곳을
// 묻고, 가져와서 entry에 넣고, 그 FontFace의 창을 연다. 새 에셋은 실행 취소되지 않고 entry에 넣는
// 것만 실행 취소 하나다.
//
// 사용 예:
//   auto import = SharedPtr<FontFileImport>::TryMake(allocator, allocator, Move(args));
//   import.Value()->Request(docks, entry);   // 단추에서
//   ...
//   import.Value()->Release();               // 문서를 닫기 전
//
// 수명: SharedPtr로 쥔다. 창이 떠 있는 동안 놓으면 답을 버린다. UI 스레드 전용이다.
class FontFileImport final : public EnableSharedFromThis<FontFileImport> {
public:
    FontFileImport(Allocator& allocator, FontFileImportArgs&& args) noexcept;

    FontFileImport(const FontFileImport&) = delete;
    FontFileImport& operator=(const FontFileImport&) = delete;

    // 새 에셋을 만들 수 있는 세션이고 물을 창이 있는지다.
    bool CanRequest() const noexcept;
    // from이 붙은 창에서 글꼴 파일을 묻는다. 앞 물음이 끝나지 않았으면 아무 일도 없다. 실패는 오류
    // 창과 로그다.
    void Request(const SharedPtr<ui::Element>& from, const TypefaceEntryRef& entry) noexcept;
    // file을 새 에셋 path로 가져와 Request의 entry에 넣는다(경로를 고른 다음의 길 — 시험이 바로
    // 부른다). 가져왔고 entry에도 넣었으면 참이다.
    bool ImportTo(StringView file, StringView path) noexcept;
    // OS 파일 대화상자를 바꾼다(시험).
    void SetPresenter(ImportFileDialog::Presenter&& presenter) noexcept;

    void Release() noexcept;

private:
    Result<void> EnsureDialog() noexcept;
    void OnPicked(const Result<bool>& chosen, Span<const String> files) noexcept;
    Result<void> AskPath(StringView file) noexcept;
    void OnPathChosen(StringView path) noexcept;
    void ShowError(Text&& message) noexcept;

    Allocator& allocator_;
    FontFileImportArgs args_;
    SharedPtr<ImportFileDialog> dialog_{};
    ImportFileDialog::Presenter presenter_{};
    // 물은 창과 그때의 entry다.
    WeakPtr<ui::Element> from_{};
    TypefaceEntryRef entry_{};
    String file_;
    bool released_ = false;
};

} // namespace rocks::editor
