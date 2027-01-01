#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontEditorWindow.h"

#include "CompositeFontEdits.h"
#include "CompositeFontPanel.h"
#include "CompositeFontView.h"
#include "EditorFontLog.h"
#include "FontBaking.h"
#include "FontEditorCommands.h"
#include "FontEditorSelfCheck.h"
#include "FontFileImport.h"
#include "FontPageFiles.h"
#include "FontPageIssues.h"
#include "FontPages.h"
#include "FontPagesPanel.h"
#include "FontPreviewPanel.h"
#include "PrebakedTextSample.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFont/FontEditorIds.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellNewAssetDialogs.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Inspector/InspectorValueEditors.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <UiFramework/Application/Commands.h>

// Docs/Design/Font 17.4절.
namespace rocks::editor {

namespace {

namespace font_editor_window_file {

// UE FFontEditor의 기본 배치다: 왼쪽 65%(위 85% 글꼴, 아래 15% 미리보기), 오른쪽 세부.
constexpr float PreviewShare = 0.15f;
constexpr float DetailsShare = 0.35f;
// Prebaked는 오른쪽을 글꼴의 세부와 페이지의 세부로 반씩 나눈다.
constexpr float PageDetailsShare = 0.5f;
constexpr ui::VectorImageKey CompositeFontIcon = ui::VectorImageKey::FromPath("AssetBrowser/Font");
constexpr TextLiteral CompositeFontTabText = Loc("FontEditor.Tab.CompositeFont", "Composite Font");
constexpr TextLiteral TexturePagesTabText = Loc("FontEditor.Tab.TexturePages", "Texture Pages");
constexpr TextLiteral PreviewTabText = Loc("FontEditor.Tab.Preview", "Preview");
constexpr TextLiteral DetailsTabText = Loc("FontEditor.Tab.Details", "Details");
constexpr TextLiteral PageDetailsTabText = Loc("FontEditor.Tab.PageDetails", "Page Details");

void SelfExpect(bool condition, StringView what, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorFont, "Font editor self check failed: {Check}", what);
        passed = false;
    }
}

} // namespace font_editor_window_file

} // namespace

using namespace font_editor_window_file;

FontEditorWindow::FontEditorWindow(Allocator& allocator) noexcept
    : allocator_(allocator), pageAssets_(allocator) {
}

FontEditorWindow::~FontEditorWindow() noexcept {
    Release();
}

Result<void> FontEditorWindow::Build(const FontEditorWindowArgs& args) noexcept {
    if (args.editor == nullptr || args.extensions == nullptr || !args.commandSet ||
        args.source == nullptr || args.files == nullptr || args.preferences == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const AssetEditorArgs& editor = *args.editor;
    if (editor.details.document == nullptr || editor.details.commands == nullptr ||
        editor.details.object.IsNull() || editor.details.assets == nullptr ||
        !editor.details.shaper || editor.bindings == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const AssetDocument* const asset = editor.details.document->AsAssetDocument();
    if (asset == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    shaper_ = editor.details.shaper;
    document_ = editor.details.document;
    edits_ = editor.details.commands;
    packages_ = &editor.details.assets->Packages();
    font_ = editor.details.object;
    asset_ = asset->GetAssetId();
    window_ = editor.window;
    isPrebaked_ = ReadsPrebaked();
    Result<void> built = Result<void>::Success();
    if (isPrebaked_) {
        built = BuildPages(args);
    } else {
        built = BuildImport(editor);
        if (built) {
            built = BuildPanel(args);
        }
    }

    if (built) {
        built = BuildPreview(args);
    }

    if (built) {
        built = BuildBaking(args);
    }

    if (built) {
        built = BuildDetails(args);
    }

    if (built) {
        auto commands = MakeFontEditorCommandList(allocator_, args.commandSet, *editor.bindings,
                                                  WeakFromThis());
        if (commands) {
            commands_ = Move(commands.Value());
        } else {
            built = Result<void>::Failure(commands.Error());
        }
    }

    if (built) {
        built = BuildDocks();
    }

    // 내용을 다 만든 뒤에 듣는다(만드는 동안의 알림이 없는 패널을 부르지 않는다).
    if (built) {
        built = Listen();
    }

    if (!built) {
        Release();
    }

    return built;
}

Result<void> FontEditorWindow::BuildImport(const AssetEditorArgs& editor) noexcept {
    // 새 에셋을 둘 곳을 물을 길이 없으면 파일 고르기를 끈다.
    if (editor.details.browsing == nullptr) {
        return Result<void>::Success();
    }

    const ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                                .writeClipboardText = &platform::WriteClipboardText};
    // 열린 대화상자는 창보다 오래 남을 수 있어 에셋 세션의 allocator를 쓴다.
    Allocator& memory = packages_->Registry().ObjectAllocator();
    auto dialogs = SharedPtr<ShellNewAssetDialogs>::TryMake(
        memory, memory, *editor.details.browsing, shaper_, platform);
    if (!dialogs) {
        return Result<void>::Failure(dialogs.Error());
    }

    auto import = SharedPtr<FontFileImport>::TryMake(
        allocator_, allocator_,
        FontFileImportArgs{
            .assets = editor.details.assets,
            .font = asset_,
            .kinds = editor.details.kinds,
            .dialogs = SharedPtr<NewAssetDialogs>(dialogs.Value()),
            .assign = Delegate<Result<void>(const TypefaceEntryRef&, ObjectHandle)>::CreateLambda(
                [weak = WeakFromThis()](const TypefaceEntryRef& entry, ObjectHandle face) noexcept {
                    const auto live = weak.Lock();
                    return live && live->panel_ ? live->panel_->AssignFace(entry, face)
                                                : Result<void>::Failure(ErrorCode::NotReady);
                })});
    if (!import) {
        return Result<void>::Failure(import.Error());
    }

    import_ = Move(import.Value());
    return Result<void>::Success();
}

Result<void> FontEditorWindow::BuildPanel(const FontEditorWindowArgs& args) noexcept {
    auto panel = SharedPtr<CompositeFontPanel>::TryMake(allocator_, allocator_);
    if (!panel) {
        return Result<void>::Failure(panel.Error());
    }

    const AssetDetailsArgs& details = args.editor->details;
    Delegate<void(const TypefaceEntryRef&)> chooseFile;
    if (import_) {
        chooseFile = Delegate<void(const TypefaceEntryRef&)>::CreateWeak(
            SharedFromThis(), &FontEditorWindow::ChooseFile);
    }

    // 반만 지은 패널도 Release가 놓도록 먼저 쥔다.
    panel_ = Move(panel.Value());
    return panel_->Initialize(
        {.document = document_,
         .commands = details.commands,
         .packages = packages_,
         .files = args.files,
         .font = font_,
         .ui = {.shaper = shaper_,
                .platform = {.readClipboardText = &platform::ReadClipboardText,
                             .writeClipboardText = &platform::WriteClipboardText},
                .fontSize = InspectorValueFontSize,
                .assets = {.assets = details.assets,
                           .browsing = details.browsing,
                           .kinds = details.kinds,
                           .thumbnails = details.thumbnails}},
         .chooseFile = Move(chooseFile)});
}

Result<void> FontEditorWindow::BuildPages(const FontEditorWindowArgs& args) noexcept {
    if (ui::UiRenderer* const renderer = args.editor->preview.renderer) {
        auto textures =
            UniquePtr<FontPageTextures>::TryMake(allocator_, allocator_, *packages_, *renderer);
        if (!textures) {
            return Result<void>::Failure(textures.Error());
        }

        pageTextures_ = Move(textures.Value());
    }

    auto panel = SharedPtr<FontPagesPanel>::TryMake(allocator_, allocator_);
    if (!panel) {
        return Result<void>::Failure(panel.Error());
    }

    // 반만 지은 패널도 Release가 놓도록 먼저 쥔다.
    pagesPanel_ = Move(panel.Value());
    auto built =
        pagesPanel_->Initialize({.document = document_,
                                 .font = font_,
                                 .packages = packages_,
                                 .textures = pageTextures_.Get(),
                                 .shaper = shaper_,
                                 .chosenChanged = Delegate<void()>::CreateWeak(
                                     SharedFromThis(), &FontEditorWindow::ShowChosenPage)});
    if (!built) {
        return built;
    }

    // 닫히는 문서의 통지 안이다. 패널이 다음 프레임에 다시 알린다.
    FontPagesPanel* const pages = pagesPanel_.Get();
    return pageDetails_.Initialize({.extensions = args.extensions,
                                    .details = &args.editor->details,
                                    .editing = args.editor->details.assets->ReimportEditing(),
                                    .closed = Delegate<void()>::CreateLambda(
                                        [pages]() noexcept { pages->AnnounceChosen(); })});
}

void FontEditorWindow::ShowChosenPage() noexcept {
    if (released_) {
        return;
    }

    const FontPageView* const page = pagesPanel_->ChosenPage();
    const auto shown =
        page != nullptr ? pageDetails_.Show(page->asset, page->texture) : pageDetails_.Show({}, {});
    if (!shown) {
        Log::Error(LogEditorFont, "The details of a font page could not be shown ({Error})",
                   ErrorCodeName(shown.Error()));
    }
}

Result<void> FontEditorWindow::BuildPreview(const FontEditorWindowArgs& args) noexcept {
    auto preview = SharedPtr<FontPreviewPanel>::TryMake(allocator_, allocator_, shaper_);
    if (!preview) {
        return Result<void>::Failure(preview.Error());
    }

    preview_ = Move(preview.Value());
    return preview_->Initialize({.document = document_,
                                 .font = font_,
                                 .packages = packages_,
                                 .text = args.editor->preview.text,
                                 .source = args.source,
                                 .files = args.files,
                                 .pages = pageTextures_.Get(),
                                 .isPrebaked = isPrebaked_,
                                 .preferences = args.preferences});
}

Result<void> FontEditorWindow::BuildBaking(const FontEditorWindowArgs& args) noexcept {
    // 열린 대화상자는 창보다 오래 남을 수 있어 에셋 세션의 allocator를 쓴다.
    Allocator& memory = packages_->Registry().ObjectAllocator();
    auto baking = SharedPtr<FontBaking>::TryMake(memory, memory,
                                                 FontBakingArgs{.details = args.editor->details,
                                                                .extensions = args.extensions,
                                                                .reimport = args.editor->reimport,
                                                                .window = window_});
    if (!baking) {
        return Result<void>::Failure(baking.Error());
    }

    baking_ = Move(baking.Value());
    if (!isPrebaked_) {
        return Result<void>::Success();
    }

    auto files = SharedPtr<FontPageFiles>::TryMake(memory, memory,
                                                   FontPageFilesArgs{.document = document_,
                                                                     .font = font_,
                                                                     .asset = asset_,
                                                                     .packages = packages_,
                                                                     .window = window_,
                                                                     .shaper = shaper_});
    if (!files) {
        return Result<void>::Failure(files.Error());
    }

    pageFiles_ = Move(files.Value());
    return Result<void>::Success();
}

Result<void> FontEditorWindow::BuildDetails(const FontEditorWindowArgs& args) noexcept {
    detailsLayout_.Attach(*document_, font_,
                          Delegate<void(FontCacheType)>::CreateWeak(
                              SharedFromThis(), &FontEditorWindow::RequestType));
    detailsLayouts_[0] = detailsLayout_.MakeLayout();
    AssetDetailsArgs detailsArgs = args.editor->details;
    detailsArgs.instanceLayouts = detailsLayouts_;
    auto details = args.extensions->MakeAssetDetails(detailsArgs);
    if (!details) {
        return Result<void>::Failure(details.Error());
    }

    details_ = Move(details.Value());
    return Result<void>::Success();
}

Result<void> FontEditorWindow::BuildDocks() noexcept {
    auto docks = SharedPtr<ui::DockManager>::TryMake(allocator_, allocator_);
    if (!docks) {
        return Result<void>::Failure(docks.Error());
    }

    ui::DockManager& area = *docks.Value();
    area.SetTextShaper(shaper_);
    const auto add = [&](StringView id, const TextLiteral& name, ui::VectorImageKey icon,
                         const SharedPtr<ui::Element>& content,
                         const ModuleLease& lease) noexcept -> Result<void> {
        auto spawner = ui::MakeDockTabSpawner(allocator_, shaper_, name, content, lease);
        if (!spawner) {
            return Result<void>::Failure(spawner.Error());
        }

        auto added = area.RegisterSpawner(id, Text(name), {}, ui::DockRole::Panel, true, true,
                                          Move(spawner.Value()));
        return added ? area.SetTabIcon(id, icon) : Move(added);
    };
    // 그 종류에 없는 탭은 등록하지 않는다. 그래서 Window 메뉴에도 없다.
    const StringView mainTab = isPrebaked_ ? FontEditorTexturePagesTab : FontEditorCompositeFontTab;
    Result<void> ready = isPrebaked_ ? add(mainTab, TexturePagesTabText, CompositeFontIcon,
                                           SharedPtr<ui::Element>(pagesPanel_), {})
                                     : add(mainTab, CompositeFontTabText, CompositeFontIcon,
                                           SharedPtr<ui::Element>(panel_), {});
    if (ready) {
        ready = add(FontEditorPreviewTab, PreviewTabText, panel_icons::Viewport,
                    SharedPtr<ui::Element>(preview_), {});
    }

    if (ready) {
        ready = add(FontEditorDetailsTab, DetailsTabText, panel_icons::Details, details_.element,
                    details_.lease);
    }

    if (ready && isPrebaked_) {
        const AssetDetailsContent& page = pageDetails_.Content();
        ready = add(FontEditorPageDetailsTab, PageDetailsTabText, panel_icons::Details,
                    page.element, page.lease);
    }

    if (ready) {
        ready = area.OpenTab(mainTab);
    }

    if (ready) {
        ready = area.DockAtEdge(FontEditorPreviewTab, ui::DockSide::Bottom, PreviewShare);
    }

    if (ready) {
        ready = area.DockAtEdge(FontEditorDetailsTab, ui::DockSide::Right, DetailsShare);
    }

    if (ready && isPrebaked_) {
        ready = area.Dock(FontEditorPageDetailsTab, FontEditorDetailsTab, ui::DockSide::Bottom,
                          PageDetailsShare);
    }

    if (!ready) {
        return ready;
    }

    docks_ = Move(docks.Value());
    return Result<void>::Success();
}

Result<void> FontEditorWindow::Listen() noexcept {
    Result<void> heard = document_->AddListener(*this);
    hearsDocument_ = static_cast<bool>(heard);
    if (heard) {
        heard = document_->History().AddListener(*this);
        hearsHistory_ = static_cast<bool>(heard);
    }

    return heard;
}

void FontEditorWindow::Release() noexcept {
    if (released_) {
        return;
    }

    released_ = true;
    if (hearsHistory_) {
        document_->History().RemoveListener(*this);
        hearsHistory_ = false;
    }

    if (hearsDocument_) {
        document_->RemoveListener(*this);
        hearsDocument_ = false;
    }

    // 묻는 창의 답이 놓인 패널에 닿지 않게 먼저 놓는다.
    if (import_) {
        import_->Release();
    }

    if (baking_) {
        baking_->Release();
    }

    if (pageFiles_) {
        pageFiles_->Release();
    }

    if (panel_) {
        panel_->Release();
    }

    pageDetails_.Release();
    if (pagesPanel_) {
        pagesPanel_->Release();
    }

    if (preview_) {
        preview_->Release();
    }

    // 그리던 요소가 놓은 뒤다.
    if (pageTextures_) {
        pageTextures_->Release();
    }

    if (details_.release.IsBound()) {
        Delegate<void()> release = Move(details_.release);
        release.Execute();
    }

    detailsLayout_.Detach();
    window_ = nullptr;
    packages_ = nullptr;
    edits_ = nullptr;
    document_ = nullptr;
}

void FontEditorWindow::InvalidateContent() noexcept {
    if (isPrebaked_) {
        pagesPanel_->Invalidate();
    } else {
        panel_->Invalidate();
    }

    preview_->Invalidate();
}

bool FontEditorWindow::ReadsPrebaked() const noexcept {
    const TransactionHistory& history = document_->History();
    auto borrowed = history.Registry().Resolve<Font>(history.Access(), font_);
    const auto font = borrowed ? borrowed.Value().Get() : Result<Font*>::Failure(borrowed.Error());
    return font ? font.Value()->cacheType == FontCacheType::Prebaked : isPrebaked_;
}

void FontEditorWindow::OnRevisionChanged(const EditDocument&, uint64) noexcept {
    if (window_ != nullptr && ReadsPrebaked() != isPrebaked_) {
        // 탭이 달라진다. 이 내용은 이번 프레임까지만 보인다.
        window_->RequestContentRebuild();
    }

    InvalidateContent();
    detailsLayout_.OnDocumentChanged();
}

void FontEditorWindow::OnTransactionEvent(const TransactionEvent& event) noexcept {
    switch (event.kind) {
    case TransactionEventKind::Finalized:
    case TransactionEventKind::Canceled:
    case TransactionEventKind::UndoApplied:
    case TransactionEventKind::RedoApplied:
    case TransactionEventKind::Unrecorded:
        // 어느 패키지인지 모르면 바뀐 것으로 본다. 이 문서의 편집은 revision이 이미 알렸고, 겹쳐도
        // 다음 프레임에 한 번만 맞춘다.
        if (event.packages.IsEmpty() || UsesAnyOf(event.packages)) {
            InvalidateContent();
        }

        return;
    case TransactionEventKind::Started:
    case TransactionEventKind::HistoryChanged:
    case TransactionEventKind::StepRecorded:
        return;
    }
}

Result<void> FontEditorWindow::SyncPageAssets() const noexcept {
    const uint64 revision = document_->Revision();
    if (pageAssetsRevision_ == Optional<uint64>(revision)) {
        return Result<void>::Success();
    }

    Array<FontPageView> pages(allocator_);
    if (auto read = ReadFontPages(document_->History(), *packages_, font_, pages); !read) {
        return read;
    }

    pageAssets_.Clear();
    for (const FontPageView& page : pages) {
        if (page.asset.IsNull()) {
            continue;
        }

        if (auto added = pageAssets_.TryPushBack(page.asset); !added) {
            return added;
        }
    }

    pageAssetsRevision_ = revision;
    return Result<void>::Success();
}

Result<void> FontEditorWindow::AppendCompanions(Array<AssetId>& out) noexcept {
    if (released_ || !isPrebaked_) {
        return Result<void>::Success();
    }

    const auto synced = SyncPageAssets();
    return synced ? out.TryAppend(pageAssets_.View()) : Result<void>::Failure(synced.Error());
}

bool FontEditorWindow::UsesAnyOf(Span<const AssetId> packages) noexcept {
    return isPrebaked_ ? UsesAnyPageOf(packages) : UsesAnyFaceOf(packages);
}

bool FontEditorWindow::UsesAnyPageOf(Span<const AssetId> packages) noexcept {
    if (!SyncPageAssets()) {
        // 읽지 못하는 까닭은 패널이 알린다.
        return true;
    }

    for (const AssetId page : pageAssets_) {
        for (const AssetId changed : packages) {
            if (changed == page) {
                return true;
            }
        }
    }

    return false;
}

bool FontEditorWindow::UsesAnyFaceOf(Span<const AssetId> packages) const noexcept {
    CompositeFontView view(allocator_);
    if (!ReadCompositeFont(document_->History(), font_, view)) {
        // 읽지 못하는 까닭은 패널이 알린다.
        return true;
    }

    const ObjectRegistry& registry = packages_->Registry();
    for (const FontFamilyView& family : view.families) {
        for (const TypefaceEntryView& entry : family.entries) {
            if (entry.face.IsNull()) {
                continue;
            }

            const auto outermost = registry.GetOutermost(packages_->Access(), entry.face);
            const EditorPackageInfo* const info =
                outermost ? packages_->FindByPackage(outermost.Value()) : nullptr;
            if (info == nullptr) {
                continue;
            }

            for (const AssetId changed : packages) {
                if (changed == info->id) {
                    return true;
                }
            }
        }
    }

    return false;
}

void FontEditorWindow::ChooseFile(const TypefaceEntryRef& entry) noexcept {
    if (!released_ && import_ && docks_) {
        import_->Request(SharedPtr<ui::Element>(docks_), entry);
    }
}

bool FontEditorWindow::CanChooseColor() const noexcept {
    return !released_ && preview_ && docks_;
}

void FontEditorWindow::RequestColor(FontPreviewColor which) noexcept {
    if (!CanChooseColor()) {
        return;
    }

    if (auto shown = docks_->InvokeTab(FontEditorPreviewTab); !shown) {
        Log::Error(LogEditorFont, "The font preview tab could not be shown ({Error})",
                   ErrorCodeName(shown.Error()));
        return;
    }

    preview_->OpenColorPicker(which);
}

void FontEditorWindow::RequestType(FontCacheType type) noexcept {
    if (!released_ && baking_ && docks_) {
        baking_->RequestType(SharedPtr<ui::Element>(docks_), type);
    }
}

bool FontEditorWindow::CanReimport() const noexcept {
    return !released_ && isPrebaked_ && docks_ && baking_->CanReimport();
}

void FontEditorWindow::RequestReimport() noexcept {
    if (CanReimport()) {
        baking_->RequestReimport(SharedPtr<ui::Element>(docks_), HasEditedPages());
    }
}

bool FontEditorWindow::CanBake() const noexcept {
    return !released_ && isPrebaked_ && docks_ && baking_->CanBake();
}

void FontEditorWindow::RequestBake() noexcept {
    if (CanBake()) {
        baking_->RequestBake(SharedPtr<ui::Element>(docks_), HasEditedPages());
    }
}

bool FontEditorWindow::HasPages() const noexcept {
    if (released_ || !isPrebaked_ || !docks_) {
        return false;
    }

    // 패널의 목록은 탭이 닫혀 있으면 낡는다.
    return SyncPageAssets() && !pageAssets_.IsEmpty();
}

bool FontEditorWindow::HasEditedPages() const noexcept {
    const TransactionHistory& history = document_->History();
    FontPageIssues issues(allocator_);
    if (auto read = ReadFontPageIssues(history.Registry(), history.Access(), font_, issues);
        !read) {
        Log::Error(LogEditorFont, "The font pages could not be checked for edits ({Error})",
                   ErrorCodeName(read.Error()));
        return true;
    }

    return issues.hasEditedPages;
}

bool FontEditorWindow::CanUpdatePage() const noexcept {
    return HasPages() && pagesPanel_->ChosenPage() != nullptr && pageFiles_->CanUpdate();
}

void FontEditorWindow::RequestUpdatePage() noexcept {
    if (CanUpdatePage()) {
        pageFiles_->RequestUpdate(SharedPtr<ui::Element>(docks_),
                                  pagesPanel_->ChosenPage()->texture);
    }
}

bool FontEditorWindow::CanExportPage() const noexcept {
    return HasPages() && pagesPanel_->ChosenPage() != nullptr && pageFiles_->CanExport();
}

void FontEditorWindow::RequestExportPage() noexcept {
    if (CanExportPage()) {
        pageFiles_->RequestExport(SharedPtr<ui::Element>(docks_),
                                  pagesPanel_->ChosenPage()->texture);
    }
}

bool FontEditorWindow::CanUpdateAllPages() const noexcept {
    return HasPages() && pageFiles_->CanUpdate();
}

void FontEditorWindow::RequestUpdateAllPages() noexcept {
    if (CanUpdateAllPages()) {
        pageFiles_->RequestUpdate(SharedPtr<ui::Element>(docks_), {});
    }
}

bool FontEditorWindow::CanExportAllPages() const noexcept {
    return HasPages() && pageFiles_->CanExport();
}

void FontEditorWindow::RequestExportAllPages() noexcept {
    if (CanExportAllPages()) {
        pageFiles_->RequestExport(SharedPtr<ui::Element>(docks_), {});
    }
}

bool FontEditorWindow::SelfCheck(const PanelSelfCheckContext& context) const noexcept {
    if (!SelfCheckTabs()) {
        return false;
    }

    bool passed = true;
    // 기본과 대체 typeface는 늘 있다.
    SelfExpect(isPrebaked_ || panel_->SectionCount() >= 2,
               "the composite font panel shows its families", passed);
    // 페이지와 미리보기는 다음 프레임에 채운다.
    if (context.drawFrames.IsBound()) {
        SelfExpect(context.drawFrames.Execute(), "the window draws", passed);
        SelfExpect(!isPrebaked_ || !pagesPanel_->Pages().IsEmpty() ||
                       !pagesPanel_->Problem().IsEmpty(),
                   "the texture pages show pages or why they cannot", passed);
        const PrebakedTextSample* const baked = preview_->PrebakedSample();
        SelfExpect(preview_->RowCount() != 0 || (baked != nullptr && !baked->Glyphs().IsEmpty()) ||
                       !preview_->Problem().IsEmpty(),
                   "the preview shows text or why it cannot", passed);
        if (context.scratchProject && !isPrebaked_) {
            passed = SelfCheckEdit(context) && passed;
        }
    }

    return passed;
}

bool FontEditorWindow::SelfCheckEdit(const PanelSelfCheckContext& context) const noexcept {
    bool passed = true;
    const usize rows = preview_->RowCount();
    const auto added = AddSelfCheckEntry(allocator_, {document_, edits_, packages_, font_});
    if (!added) {
        Log::Error(LogEditorFont, "The font editor self check could not edit the font ({Error})",
                   ErrorCodeName(added.Error()));
        return false;
    }

    SelfExpect(context.drawFrames.Execute(), "the edited window draws", passed);
    SelfExpect(preview_->RowCount() == rows + 1, "a new entry adds a preview row", passed);
    for (usize row = 0; row < preview_->RowCount(); ++row) {
        SelfExpect(preview_->RowProblem(row).IsEmpty(), "every preview row draws its text", passed);
    }

    return passed;
}

bool FontEditorWindow::SelfCheckTabs() const noexcept {
    bool passed = true;
    const bool hasMain =
        isPrebaked_ ? pagesPanel_ && pageDetails_.Content().element : static_cast<bool>(panel_);
    SelfExpect(docks_ && details_.element && hasMain && preview_,
               "the window has its dock area and tab contents", passed);
    if (!passed) {
        return false;
    }

    const bool showsMain = isPrebaked_ ? docks_->IsOpen(FontEditorTexturePagesTab) &&
                                             docks_->IsOpen(FontEditorPageDetailsTab)
                                       : docks_->IsOpen(FontEditorCompositeFontTab);
    SelfExpect(showsMain && docks_->IsOpen(FontEditorPreviewTab) &&
                   docks_->IsOpen(FontEditorDetailsTab),
               "the tabs of this font type are open", passed);
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
