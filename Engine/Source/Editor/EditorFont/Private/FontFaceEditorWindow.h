#pragma once

#include "FontFaceDetailsLayout.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetWindowReimport.h>

namespace rocks::ui {

class CommandList;
class CommandSet;
class DockManager;

} // namespace rocks::ui

namespace rocks::editor {

class EditedFontFiles;
class EditedFontSource;
class FontFaceExport;
class FontFacePreviewPanel;
class ShellExtensions;
struct PanelSelfCheckContext;

// FontFace 창 하나를 지을 재료다(모두 필수). editor는 host의 공장 인자, extensions는 세부
// 공장(Inspector), commandSet은 모듈의 명령 셋, source와 files는 모든 창이 나누는 글꼴이다. 창
// 내용의 release까지 산다.
struct FontFaceEditorWindowArgs {
    const AssetEditorArgs* editor = nullptr;
    ShellExtensions* extensions = nullptr;
    SharedPtr<ui::CommandSet> commandSet{};
    EditedFontSource* source = nullptr;
    EditedFontFiles* files = nullptr;
};

// FontFace 창 내용이다(Docs/Design/Font 17.11절 — UE FFontFaceEditor). 독 영역 하나에 Details와 그
// 아래 Preview(FontFacePreviewPanel)를 둔다. Release 뒤에는 문서·명령·객체를 쓰지 않는다
// (AssetEditorContent 계약). 소유 스레드 전용이다.
//
// 수명: SharedPtr로 만든다. 독 영역과 탭 내용은 셸 창이 쥐고, 이 객체는 host가 쥔 release가 쥔다.
//
// 사용 예(등록의 창 공장):
//   auto window = SharedPtr<FontFaceEditorWindow>::TryMake(allocator, allocator);
//   if (auto built = window.Value()->Build(args); !built) { … }
//   // Docks()를 창 내용으로, Commands()를 창 명령 목록으로 넘긴다
class FontFaceEditorWindow final : public EnableSharedFromThis<FontFaceEditorWindow>,
                                   private DocumentListener {
public:
    explicit FontFaceEditorWindow(Allocator& allocator) noexcept;
    ~FontFaceEditorWindow() noexcept;

    FontFaceEditorWindow(const FontFaceEditorWindow&) = delete;
    FontFaceEditorWindow& operator=(const FontFaceEditorWindow&) = delete;

    // 탭 둘과 명령 목록을 짓는다. 오류: 재료가 모자람 InvalidArgument, 세부 공장·미리보기·독 영역의
    // 오류(지은 것은 놓는다).
    Result<void> Build(const FontFaceEditorWindowArgs& args) noexcept;
    // 문서와 글꼴을 놓는다(한 번 — 두 번째는 아무것도 하지 않는다).
    void Release() noexcept;

    // 원본 파일을 다시 읽는다. 시작하지 못한 까닭은 로그에 남는다.
    void RequestReimport(AssetReimportMode mode) noexcept;
    bool CanReimport() const noexcept;
    // 저장할 파일을 묻고 글꼴 파일을 그대로 쓴다.
    void RequestExport() noexcept;
    bool CanExport() const noexcept;

    // 이 창의 재임포트다(없거나 Release 뒤면 null).
    const AssetWindowReimport* Reimport() const noexcept {
        return reimport_;
    }

    const SharedPtr<ui::DockManager>& Docks() const noexcept {
        return docks_;
    }

    const SharedPtr<ui::CommandList>& Commands() const noexcept {
        return commands_;
    }

    const SharedPtr<FontFacePreviewPanel>& Preview() const noexcept {
        return preview_;
    }

    const FontFaceDetailsLayout& DetailsLayout() const noexcept {
        return detailsLayout_;
    }

    // 셸 self-test 내용 검사다: 탭 둘이 열려 있고, 미리보기가 글이나 그릴 수 없는 까닭을 보인다.
    // scratchProject면 거리장을 켜 미리보기가 따르는지도 본다(고친 글꼴은 저장하지 않는다). 실패는
    // Error 로그와 거짓이다.
    bool SelfCheck(const PanelSelfCheckContext& context) const noexcept;

private:
    bool SelfCheckEdit(const PanelSelfCheckContext& context) const noexcept;
    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;

    Result<void> BuildPreview(const FontFaceEditorWindowArgs& args, AssetId asset) noexcept;
    Result<void> BuildDetails(const FontFaceEditorWindowArgs& args, AssetId asset) noexcept;
    Result<void> BuildDocks() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    EditDocument* document_ = nullptr;
    EditCommands* edits_ = nullptr;
    ObjectHandle face_{};
    AssetWindowReimport* reimport_ = nullptr;
    // 세부 보기가 부른다 — 세부 내용보다 먼저 선언해 나중에 부순다.
    FontFaceDetailsLayout detailsLayout_;
    // 세부 보기가 빌려 다시 지을 때마다 읽는다. 세부 내용보다 먼저 선언해 나중에 부순다.
    InspectorInstanceLayout detailsLayouts_[1]{};
    AssetDetailsContent details_{};
    SharedPtr<FontFacePreviewPanel> preview_;
    SharedPtr<FontFaceExport> export_;
    SharedPtr<ui::CommandList> commands_;
    SharedPtr<ui::DockManager> docks_;
    bool listening_ = false;
    bool released_ = false;
};

} // namespace rocks::editor
