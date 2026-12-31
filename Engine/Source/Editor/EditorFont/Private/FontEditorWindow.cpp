#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontEditorWindow.h"

#include "CompositeFontPanel.h"
#include "CompositeFontView.h"
#include "EditorFontLog.h"
#include "FontEditorCommands.h"
#include "FontFileImport.h"
#include "FontPreviewPanel.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFont/FontEditorIds.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellNewAssetDialogs.h>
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
constexpr ui::VectorImageKey CompositeFontIcon = ui::VectorImageKey::FromPath("AssetBrowser/Font");
constexpr TextLiteral CompositeFontTabText = Loc("FontEditor.Tab.CompositeFont", "Composite Font");
constexpr TextLiteral PreviewTabText = Loc("FontEditor.Tab.Preview", "Preview");
constexpr TextLiteral DetailsTabText = Loc("FontEditor.Tab.Details", "Details");

void SelfExpect(bool condition, StringView what, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorFont, "Font editor self check failed: {Check}", what);
        passed = false;
    }
}

} // namespace font_editor_window_file

} // namespace

using namespace font_editor_window_file;

FontEditorWindow::FontEditorWindow(Allocator& allocator) noexcept : allocator_(allocator) {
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
    packages_ = &editor.details.assets->Packages();
    font_ = editor.details.object;
    asset_ = asset->GetAssetId();
    Result<void> built = BuildImport(editor);
    if (built) {
        built = BuildPanel(args);
    }

    if (built) {
        built = BuildPreview(args);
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
                                 .preferences = args.preferences});
}

Result<void> FontEditorWindow::BuildDetails(const FontEditorWindowArgs& args) noexcept {
    detailsLayout_.Attach(*document_, font_);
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
    Result<void> ready = add(FontEditorCompositeFontTab, CompositeFontTabText, CompositeFontIcon,
                             SharedPtr<ui::Element>(panel_), {});
    if (ready) {
        ready = add(FontEditorPreviewTab, PreviewTabText, panel_icons::Viewport,
                    SharedPtr<ui::Element>(preview_), {});
    }

    if (ready) {
        ready = add(FontEditorDetailsTab, DetailsTabText, panel_icons::Details, details_.element,
                    details_.lease);
    }

    if (ready) {
        ready = area.OpenTab(FontEditorCompositeFontTab);
    }

    if (ready) {
        ready = area.DockAtEdge(FontEditorPreviewTab, ui::DockSide::Bottom, PreviewShare);
    }

    if (ready) {
        ready = area.DockAtEdge(FontEditorDetailsTab, ui::DockSide::Right, DetailsShare);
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

    if (panel_) {
        panel_->Release();
    }

    if (preview_) {
        preview_->Release();
    }

    if (details_.release.IsBound()) {
        Delegate<void()> release = Move(details_.release);
        release.Execute();
    }

    detailsLayout_.Detach();
    packages_ = nullptr;
    document_ = nullptr;
}

void FontEditorWindow::InvalidateContent() noexcept {
    panel_->Invalidate();
    preview_->Invalidate();
}

void FontEditorWindow::OnRevisionChanged(const EditDocument&, uint64) noexcept {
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

bool FontEditorWindow::UsesAnyOf(Span<const AssetId> packages) const noexcept {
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

bool FontEditorWindow::SelfCheck(const PanelSelfCheckContext& context) const noexcept {
    bool passed = true;
    SelfExpect(docks_ && details_.element && panel_ && preview_,
               "the window has its dock area and tab contents", passed);
    if (!passed) {
        return false;
    }

    SelfExpect(docks_->IsOpen(FontEditorCompositeFontTab) && docks_->IsOpen(FontEditorPreviewTab) &&
                   docks_->IsOpen(FontEditorDetailsTab),
               "the composite font, preview, and details tabs are open", passed);
    // 기본과 대체 typeface는 늘 있다.
    SelfExpect(panel_->SectionCount() >= 2, "the composite font panel shows its families", passed);
    // 미리보기는 다음 프레임에 채운다.
    if (context.drawFrames.IsBound()) {
        SelfExpect(context.drawFrames.Execute(), "the window draws", passed);
        SelfExpect(preview_->RowCount() != 0 || !preview_->Problem().IsEmpty(),
                   "the preview shows text or why it cannot", passed);
    }

    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
