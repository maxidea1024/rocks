#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontFaceEditorWindow.h"

#include "EditorFontLog.h"
#include "FontEditorSelfCheck.h"
#include "FontFaceEditorCommands.h"
#include "FontFaceExport.h"
#include "FontFacePreviewPanel.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFont/FontEditorIds.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Localization/Loc.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <UiFramework/Application/Commands.h>

// Docs/Design/Font 17.11절.
namespace rocks::editor {

namespace {

namespace font_face_editor_window_file {

// 미리보기 탭의 몫이다(UE FFontFaceEditor의 기본 배치 — 위 85%, 아래 15%).
constexpr float PreviewShare = 0.15f;
constexpr TextLiteral DetailsTabText = Loc("FontFaceEditor.Tab.Details", "Details");
constexpr TextLiteral PreviewTabText = Loc("FontFaceEditor.Tab.Preview", "Preview");

void SelfExpect(bool condition, StringView what, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorFont, "Font face editor self check failed: {Check}", what);
        passed = false;
    }
}

} // namespace font_face_editor_window_file

} // namespace

using namespace font_face_editor_window_file;

FontFaceEditorWindow::FontFaceEditorWindow(Allocator& allocator) noexcept
    : allocator_(allocator), detailsLayout_(allocator) {
}

FontFaceEditorWindow::~FontFaceEditorWindow() noexcept {
    Release();
}

Result<void> FontFaceEditorWindow::Build(const FontFaceEditorWindowArgs& args) noexcept {
    if (args.editor == nullptr || args.extensions == nullptr || !args.commandSet ||
        args.source == nullptr || args.files == nullptr) {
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
    face_ = editor.details.object;
    reimport_ = editor.reimport;
    Result<void> built = BuildPreview(args, asset->GetAssetId());
    if (built) {
        built = BuildDetails(args, asset->GetAssetId());
    }

    if (built) {
        auto commands = MakeFontFaceEditorCommandList(allocator_, args.commandSet, *editor.bindings,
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

    // 세부를 다 만든 뒤에 듣는다(만드는 동안의 알림이 없는 보기를 부르지 않는다).
    if (built) {
        built = document_->AddListener(*this);
        listening_ = static_cast<bool>(built);
    }

    if (!built) {
        Release();
    }

    return built;
}

Result<void> FontFaceEditorWindow::BuildPreview(const FontFaceEditorWindowArgs& args,
                                                AssetId asset) noexcept {
    const AssetEditorArgs& editor = *args.editor;
    EditorPackageSet* const packages = &editor.details.assets->Packages();
    auto preview = SharedPtr<FontFacePreviewPanel>::TryMake(
        allocator_, allocator_, shaper_,
        FontFacePreviewPanelArgs{.document = document_,
                                 .face = editor.details.object,
                                 .packages = packages,
                                 .text = editor.preview.text,
                                 .source = args.source,
                                 .files = args.files});
    auto exporter =
        SharedPtr<FontFaceExport>::TryMake(allocator_, allocator_,
                                           FontFaceExportArgs{.document = document_,
                                                              .face = editor.details.object,
                                                              .asset = asset,
                                                              .packages = packages,
                                                              .files = args.files,
                                                              .reimport = reimport_,
                                                              .window = editor.window});
    if (!preview || !exporter) {
        return Result<void>::Failure(!preview ? preview.Error() : exporter.Error());
    }

    preview_ = Move(preview.Value());
    export_ = Move(exporter.Value());
    return preview_->Initialize();
}

Result<void> FontFaceEditorWindow::BuildDetails(const FontFaceEditorWindowArgs& args,
                                                AssetId asset) noexcept {
    detailsLayout_.Attach({.window = this,
                           .document = document_,
                           .face = args.editor->details.object,
                           .asset = asset,
                           .packages = &args.editor->details.assets->Packages(),
                           .files = args.files});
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

Result<void> FontFaceEditorWindow::BuildDocks() noexcept {
    auto docks = SharedPtr<ui::DockManager>::TryMake(allocator_, allocator_);
    if (!docks) {
        return Result<void>::Failure(docks.Error());
    }

    ui::DockManager& area = *docks.Value();
    area.SetTextShaper(shaper_);
    auto detailsSpawner = ui::MakeDockTabSpawner(allocator_, shaper_, DetailsTabText,
                                                 details_.element, details_.lease);
    auto previewSpawner = ui::MakeDockTabSpawner(allocator_, shaper_, PreviewTabText,
                                                 SharedPtr<ui::Element>(preview_));
    if (!detailsSpawner || !previewSpawner) {
        return Result<void>::Failure(!detailsSpawner ? detailsSpawner.Error()
                                                     : previewSpawner.Error());
    }

    Result<void> ready =
        area.RegisterSpawner(FontFaceEditorDetailsTab, Text(DetailsTabText), {},
                             ui::DockRole::Panel, true, true, Move(detailsSpawner.Value()));
    if (ready) {
        ready = area.RegisterSpawner(FontFaceEditorPreviewTab, Text(PreviewTabText), {},
                                     ui::DockRole::Panel, true, true, Move(previewSpawner.Value()));
    }

    if (ready) {
        ready = area.SetTabIcon(FontFaceEditorDetailsTab, panel_icons::Details);
    }

    if (ready) {
        ready = area.SetTabIcon(FontFaceEditorPreviewTab, panel_icons::Viewport);
    }

    if (ready) {
        ready = area.OpenTab(FontFaceEditorDetailsTab);
    }

    if (ready) {
        ready = area.DockAtEdge(FontFaceEditorPreviewTab, ui::DockSide::Bottom, PreviewShare);
    }

    if (!ready) {
        return ready;
    }

    docks_ = Move(docks.Value());
    return Result<void>::Success();
}

void FontFaceEditorWindow::Release() noexcept {
    if (released_) {
        return;
    }

    released_ = true;
    if (listening_) {
        document_->RemoveListener(*this);
        listening_ = false;
    }

    if (preview_) {
        preview_->Release();
    }

    if (details_.release.IsBound()) {
        Delegate<void()> release = Move(details_.release);
        release.Execute();
    }

    detailsLayout_.Detach();
    if (export_) {
        export_->Release();
    }

    reimport_ = nullptr;
    edits_ = nullptr;
    document_ = nullptr;
}

void FontFaceEditorWindow::OnRevisionChanged(const EditDocument&, uint64) noexcept {
    detailsLayout_.OnDocumentChanged();
}

bool FontFaceEditorWindow::CanReimport() const noexcept {
    return reimport_ != nullptr && reimport_->CanReimport();
}

void FontFaceEditorWindow::RequestReimport(AssetReimportMode mode) noexcept {
    if (!CanReimport()) {
        return;
    }

    // 같은 내용의 파일을 다시 읽으면 문서가 바뀌지 않는다. 그래도 경로는 새로 보인다.
    const auto requested =
        reimport_->Request(mode, AssetWindowReimport::DoneCallback::CreateLambda(
                                     [weak = WeakFromThis()](bool reimported) noexcept {
                                         if (const auto live = weak.Lock(); live && reimported) {
                                             live->detailsLayout_.Refresh();
                                         }
                                     }));
    if (!requested) {
        Log::Error(LogEditorFont, "The font face could not be reimported ({Error})",
                   ErrorCodeName(requested.Error()));
    }
}

bool FontFaceEditorWindow::CanExport() const noexcept {
    return !released_ && export_ && export_->CanExport();
}

void FontFaceEditorWindow::RequestExport() noexcept {
    if (CanExport() && docks_) {
        export_->Request(*docks_);
    }
}

bool FontFaceEditorWindow::SelfCheck(const PanelSelfCheckContext& context) const noexcept {
    bool passed = true;
    SelfExpect(docks_ && details_.element && preview_,
               "the window has its dock area and tab contents", passed);
    if (!passed) {
        return false;
    }

    SelfExpect(docks_->IsOpen(FontFaceEditorDetailsTab) && docks_->IsOpen(FontFaceEditorPreviewTab),
               "the details and preview tabs are open", passed);
    // 미리보기는 다음 프레임에 채운다.
    if (context.drawFrames.IsBound()) {
        SelfExpect(context.drawFrames.Execute(), "the window draws", passed);
        SelfExpect(preview_->ShownRows() != 0 || !preview_->Problem().IsEmpty(),
                   "the preview shows text or why it cannot", passed);
        if (context.scratchProject) {
            passed = SelfCheckEdit(context) && passed;
        }
    }

    return passed;
}

bool FontFaceEditorWindow::SelfCheckEdit(const PanelSelfCheckContext& context) const noexcept {
    const auto edited = EnableSelfCheckDistanceField(allocator_, *document_, *edits_, face_);
    if (!edited) {
        Log::Error(LogEditorFont, "The font face self check could not edit the face ({Error})",
                   ErrorCodeName(edited.Error()));
        return false;
    }

    bool passed = true;
    SelfExpect(context.drawFrames.Execute(), "the edited window draws", passed);
    SelfExpect(preview_->Problem().IsEmpty() &&
                   (preview_->CanChooseRows() || preview_->ShowsProjectNote()),
               "the preview follows the distance field setting", passed);
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
