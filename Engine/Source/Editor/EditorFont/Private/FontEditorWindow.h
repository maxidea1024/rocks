#pragma once

#include "CompositeFontEdits.h"
#include "FontDetailsLayout.h"
#include "FontEditorPreferences.h"
#include "FontPageDetails.h"
#include "FontPageTextures.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <Font/FontEnums.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks::ui {

class CommandList;
class CommandSet;
class DockManager;

} // namespace rocks::ui

namespace rocks::editor {

class AssetEditorWindow;
class CompositeFontPanel;
class EditedFontFiles;
class EditedFontSource;
class FontBaking;
class FontFileImport;
class FontPageFiles;
class FontPagesPanel;
class FontPreviewPanel;
class ShellExtensions;
struct PanelSelfCheckContext;

// Font 창 하나를 지을 재료다(모두 필수). editor는 host의 공장 인자, extensions는 세부
// 공장(Inspector), commandSet은 모듈의 명령 셋, source·files·preferences는 모든 창이 나눈다. 창
// 내용의 release까지 산다.
struct FontEditorWindowArgs {
    const AssetEditorArgs* editor = nullptr;
    ShellExtensions* extensions = nullptr;
    SharedPtr<ui::CommandSet> commandSet{};
    EditedFontSource* source = nullptr;
    EditedFontFiles* files = nullptr;
    FontEditorPreferences* preferences = nullptr;
};

// Font 창 내용이다(Docs/Design/Font 17.4절 — UE FFontEditor). 독 영역 하나에 Composite Font와 그
// 아래 Preview, 오른쪽에 Details를 둔다. Prebaked 글꼴이면 Composite Font 자리에 Texture Pages가
// 있고, Details 아래에 고른 페이지의 Page Details가 있다. 종류는 지을 때 정하고, 열려 있는 동안
// 바뀌면 창에 내용을 다시 만들게 한다.
//
// 문서가 바뀌거나 글꼴이 쓰는 FontFace·페이지가 다른 창에서 바뀌면 패널과 미리보기를 다시 맞춘다.
// Release 뒤에는 문서·명령·객체를 쓰지 않는다(AssetEditorContent 계약). 소유 스레드 전용이다.
//
// 수명: SharedPtr로 만든다. 독 영역과 탭 내용은 셸 창이 쥐고, 이 객체는 host가 쥔 release가 쥔다.
//
// 사용 예(등록의 창 공장):
//   auto window = SharedPtr<FontEditorWindow>::TryMake(allocator, allocator);
//   if (auto built = window.Value()->Build(args); !built) { … }
//   // Docks()를 창 내용으로, Commands()를 창 명령 목록으로 넘긴다
class FontEditorWindow final : public EnableSharedFromThis<FontEditorWindow>,
                               private DocumentListener,
                               private TransactionListener {
public:
    explicit FontEditorWindow(Allocator& allocator) noexcept;
    ~FontEditorWindow() noexcept;

    FontEditorWindow(const FontEditorWindow&) = delete;
    FontEditorWindow& operator=(const FontEditorWindow&) = delete;

    // 탭과 명령 목록을 짓는다. 오류: 재료가 모자람 InvalidArgument, 패널·미리보기·세부 공장·독
    // 영역의 오류(지은 것은 놓는다).
    Result<void> Build(const FontEditorWindowArgs& args) noexcept;
    // 문서와 글꼴을 놓는다(한 번 — 두 번째는 아무것도 하지 않는다).
    void Release() noexcept;

    // Preview 탭을 보이고 그 위에 색 고르기를 연다.
    void RequestColor(FontPreviewColor which) noexcept;
    bool CanChooseColor() const noexcept;

    // 종류를 바꾼다(Details의 Font Type). 먼저 묻고, 바뀌면 창의 내용을 다시 만든다.
    void RequestType(FontCacheType type) noexcept;

    // 아래는 Prebaked 글꼴의 명령이다(17.6·17.7절). On Demand면 Can…이 모두 거짓이다. 청한 일은
    // Can…이 거짓이면 아무것도 하지 않는다. 결과와 까닭은 창이 알린다.
    bool CanReimport() const noexcept;
    void RequestReimport() noexcept;
    bool CanBake() const noexcept;
    void RequestBake() noexcept;
    // 고른 페이지가 있어야 한다.
    bool CanUpdatePage() const noexcept;
    void RequestUpdatePage() noexcept;
    bool CanExportPage() const noexcept;
    void RequestExportPage() noexcept;
    // 페이지가 하나라도 있어야 한다.
    bool CanUpdateAllPages() const noexcept;
    void RequestUpdateAllPages() noexcept;
    bool CanExportAllPages() const noexcept;
    void RequestExportAllPages() noexcept;

    const SharedPtr<ui::DockManager>& Docks() const noexcept {
        return docks_;
    }

    const SharedPtr<ui::CommandList>& Commands() const noexcept {
        return commands_;
    }

    // 지을 때 글꼴이 Prebaked였는지다.
    bool IsPrebaked() const noexcept {
        return isPrebaked_;
    }

    // 함께 저장할 페이지 에셋을 out 끝에 붙인다(AssetEditorContent::companions). 문서가 바뀐 뒤에만
    // 다시 읽는다. 오류: 할당 실패.
    Result<void> AppendCompanions(Array<AssetId>& out) noexcept;

    // Composite Font 탭이다. Prebaked면 null이다.
    const SharedPtr<CompositeFontPanel>& Panel() const noexcept {
        return panel_;
    }

    // Texture Pages 탭이다. On Demand면 null이다.
    const SharedPtr<FontPagesPanel>& PagesPanel() const noexcept {
        return pagesPanel_;
    }

    const FontPageDetails& PageDetails() const noexcept {
        return pageDetails_;
    }

    const SharedPtr<FontPreviewPanel>& Preview() const noexcept {
        return preview_;
    }

    const FontDetailsLayout& DetailsLayout() const noexcept {
        return detailsLayout_;
    }

    // 글꼴 파일 가져오기다(셸의 에셋 찾아가기가 없으면 null — 시험).
    const SharedPtr<FontFileImport>& Import() const noexcept {
        return import_;
    }

    // 다시 굽기와 종류 바꾸기다.
    const SharedPtr<FontBaking>& Baking() const noexcept {
        return baking_;
    }

    // 페이지 파일이다. On Demand면 null이다.
    const SharedPtr<FontPageFiles>& PageFiles() const noexcept {
        return pageFiles_;
    }

    // 셸 self-test 내용 검사다: 그 종류의 탭이 모두 열려 있고, 패널이 typeface나 페이지를 보이고,
    // 미리보기가 글자나 그릴 것이 없는 까닭을 보인다. scratchProject면 entry 하나를 더해 미리보기의
    // 줄이 느는지도 본다(고친 글꼴은 저장하지 않는다). 실패는 Error 로그와 거짓이다.
    bool SelfCheck(const PanelSelfCheckContext& context) const noexcept;

private:
    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;
    void OnTransactionEvent(const TransactionEvent& event) noexcept override;

    Result<void> BuildImport(const AssetEditorArgs& editor) noexcept;
    Result<void> BuildPanel(const FontEditorWindowArgs& args) noexcept;
    Result<void> BuildPages(const FontEditorWindowArgs& args) noexcept;
    Result<void> BuildPreview(const FontEditorWindowArgs& args) noexcept;
    Result<void> BuildDetails(const FontEditorWindowArgs& args) noexcept;
    Result<void> BuildBaking(const FontEditorWindowArgs& args) noexcept;
    Result<void> BuildDocks() noexcept;
    Result<void> Listen() noexcept;
    void ChooseFile(const TypefaceEntryRef& entry) noexcept;
    void ShowChosenPage() noexcept;
    // 끊기지 않은 페이지가 하나라도 있는지다.
    bool HasPages() const noexcept;
    // 글꼴의 지금 종류다. 읽지 못하면 지을 때의 종류다.
    bool ReadsPrebaked() const noexcept;
    // 글꼴이 packages 가운데 하나의 face나 페이지를 쓰는지다.
    bool UsesAnyOf(Span<const AssetId> packages) noexcept;
    bool UsesAnyPageOf(Span<const AssetId> packages) noexcept;
    bool UsesAnyFaceOf(Span<const AssetId> packages) const noexcept;
    // 페이지 에셋의 목록을 문서에 맞춘다.
    Result<void> SyncPageAssets() const noexcept;
    // 구운 뒤 손질한 페이지가 지금 있는지다. 탭이 닫혀 있으면 패널은 낡으므로 글꼴에서 바로 읽는다.
    // 읽지 못하면 묻도록 참이다.
    bool HasEditedPages() const noexcept;
    bool SelfCheckTabs() const noexcept;
    bool SelfCheckEdit(const PanelSelfCheckContext& context) const noexcept;
    void InvalidateContent() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    EditDocument* document_ = nullptr;
    EditCommands* edits_ = nullptr;
    EditorPackageSet* packages_ = nullptr;
    ObjectHandle font_{};
    AssetId asset_{};
    // 세부 보기가 부른다 — 세부 내용보다 먼저 선언해 나중에 부순다.
    FontDetailsLayout detailsLayout_;
    // 세부 보기가 빌려 다시 지을 때마다 읽는다. 세부 내용보다 먼저 선언해 나중에 부순다.
    InspectorInstanceLayout detailsLayouts_[1]{};
    AssetDetailsContent details_{};
    AssetEditorWindow* window_ = nullptr;
    SharedPtr<FontFileImport> import_;
    SharedPtr<CompositeFontPanel> panel_;
    // 페이지를 그리는 텍스처다. 렌더러가 없으면 null이다. 패널과 미리보기를 놓은 뒤에 놓는다.
    UniquePtr<FontPageTextures> pageTextures_;
    SharedPtr<FontPagesPanel> pagesPanel_;
    FontPageDetails pageDetails_;
    // 글꼴의 페이지 에셋과, 그것을 읽은 문서의 revision이다.
    mutable Array<AssetId> pageAssets_;
    mutable Optional<uint64> pageAssetsRevision_{};
    SharedPtr<FontPreviewPanel> preview_;
    SharedPtr<FontBaking> baking_;
    SharedPtr<FontPageFiles> pageFiles_;
    SharedPtr<ui::CommandList> commands_;
    SharedPtr<ui::DockManager> docks_;
    bool isPrebaked_ = false;
    bool hearsDocument_ = false;
    bool hearsHistory_ = false;
    bool released_ = false;
};

} // namespace rocks::editor
