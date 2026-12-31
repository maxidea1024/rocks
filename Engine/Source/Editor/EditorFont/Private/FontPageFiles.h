#pragma once

#include "FontPages.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Dialogs/EditorQuestion.h>
#include <EditorFramework/Import/FolderDialog.h>
#include <EditorFramework/Import/ImportFileDialog.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks::ui {

class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AssetEditorWindow;
class EditDocument;

// 페이지 파일을 다룰 글꼴과 그 창의 서비스다. 포인터는 모두 Release까지 산다. window는 null일 수
// 있다(시험).
struct FontPageFilesArgs {
    EditDocument* document = nullptr;
    // 문서의 Font 객체다(Prebaked).
    ObjectHandle font{};
    AssetId asset{};
    EditorPackageSet* packages = nullptr;
    AssetEditorWindow* window = nullptr;
    SharedPtr<ui::TextShaper> shaper{};
};

// 구운 페이지를 그림 파일로 내보내고, 손질한 파일을 다시 넣는다(Docs/Design/Font 17.7절 — UE
// FFontEditor의 Export·Export All·Update·Update All). 이름은 `<글꼴>_Page_<번호>.png`이고 모두 읽을
// 때는 없으면 tga를 찾는다. 읽기는 모두 검사한 뒤 실행 취소 하나로 고치므로, 하나라도 잘못이면
// 아무것도 바뀌지 않는다. 결과는 창의 알림이고 까닭은 오류 창이다.
//
// 사용 예:
//   auto files = SharedPtr<FontPageFiles>::TryMake(memory, memory, Move(args));
//   files.Value()->RequestExport(docks, page->texture);   // 페이지 하나
//   files.Value()->RequestUpdate(docks, {});              // 모두
//   ...
//   files.Value()->Release();                // 문서를 닫기 전
//
// 수명: SharedPtr로 쥔다. 대화상자가 열린 동안 놓으면 결과를 버린다. allocator는 글꼴 창보다 오래
// 산다. UI 스레드 전용이다.
class FontPageFiles final : public EnableSharedFromThis<FontPageFiles> {
public:
    FontPageFiles(Allocator& allocator, FontPageFilesArgs&& args) noexcept;
    ~FontPageFiles() noexcept;

    FontPageFiles(const FontPageFiles&) = delete;
    FontPageFiles& operator=(const FontPageFiles&) = delete;

    // 앞 대화상자가 닫혔는지다. 매 프레임 물어도 된다.
    bool CanExport() const noexcept;
    // CanExport이고 글꼴을 고칠 수 있는지다.
    bool CanUpdate() const noexcept;

    // 폴더를 묻고 페이지를 쓴다. page는 페이지의 Texture2D이고, 비면 모든 페이지다.
    void RequestExport(const SharedPtr<ui::Element>& from, ObjectHandle page) noexcept;
    // page를 바꿀 그림 파일을 묻는다. 비면 폴더를 묻고 모든 페이지를 바꾼다.
    void RequestUpdate(const SharedPtr<ui::Element>& from, ObjectHandle page) noexcept;

    // 대화상자 다음의 길이다(시험이 바로 부른다). 폴더에 페이지를 쓴다. 이미 있는 파일이 있으면
    // 먼저 묻는다.
    void ExportTo(StringView folder) noexcept;
    void UpdateFromFile(StringView file) noexcept;
    void UpdateFromFolder(StringView folder) noexcept;

    // 열린 물음을 닫고 문서를 놓는다.
    void Release() noexcept;

    // 덮어쓸지 묻는 중인지다.
    bool IsAsking() const noexcept {
        return question_.IsOpen();
    }

    // OS 대화상자를 바꾼다(시험).
    void SetFolderPresenter(FolderDialog::Presenter&& presenter) noexcept;
    void SetFilePresenter(ImportFileDialog::Presenter&& presenter) noexcept;

private:
    // 쓰거나 읽을 파일 하나다. page는 pages_의 번호다.
    struct PageFile {
        uint32 page = 0;
        String path;
    };

    Result<void> OpenFolder(const Text& title, void (FontPageFiles::*picked)(StringView)) noexcept;
    Result<void> OpenFile() noexcept;
    // 파일이나 폴더를 고르는 창이 실패한 까닭을 알린다.
    void ShowPickFailure(ErrorCode error) noexcept;
    // 지금 페이지들과, 고른 페이지(없으면 모두)의 번호를 읽는다. 끊긴 페이지는 뺀다. 오류: 다룰
    // 페이지가 없음 NotFound.
    Result<void> ReadChosen(Array<uint32>& chosen) noexcept;
    Result<void> ListExports(StringView folder, usize& existing) noexcept;
    void WriteExports() noexcept;
    Result<String> FindUpdate(StringView folder, uint32 page, Text& problem) const noexcept;
    Result<void> ReadUpdate(StringView path, uint32 page, Array<FontPageUpdate>& updates,
                            Text& problem) const noexcept;
    void Apply(Array<FontPageUpdate>&& updates, const Result<void>& read, Text&& problem) noexcept;
    void Notify(Text&& message) const noexcept;
    void ShowError(const Text& title, Text&& message) const noexcept;

    Allocator& allocator_;
    FontPageFilesArgs args_;
    WeakPtr<ui::Element> from_{};
    // 고른 페이지다. 비면 모두다.
    ObjectHandle page_{};
    // 고르는 창을 연 까닭이 내보내기인지다(아니면 읽기).
    bool isExport_ = false;
    Array<FontPageView> pages_;
    // 덮어쓸지 묻는 동안 들고 있는 파일들이다.
    Array<PageFile> exports_;
    EditorQuestion question_;
    // 마지막에 고른 폴더를 기억한다.
    SharedPtr<FolderDialog> folders_{};
    SharedPtr<ImportFileDialog> files_{};
    bool released_ = false;
};

} // namespace rocks::editor
