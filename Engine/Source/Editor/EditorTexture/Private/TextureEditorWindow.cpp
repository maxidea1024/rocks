#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextureEditorWindow.h"

#include "EditorTextureLog.h"
#include "TextureEditorCommands.h"
#include "TextureEditorPreferences.h"
#include "TextureEditorToolBar.h"
#include "TexturePreviewPanel.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorTexture/TextureEditorIds.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Clock.h>
#include <RenderBase/EngineShaderTypes.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 텍스처 편집기 창이다(Docs/Design/TextureEditor.ko.md 3장·7.3절).
namespace rocks::editor {

namespace {

// 세부 탭의 몫이다(3장 1).
constexpr float TextureEditorDetailsShare = 0.25f;
constexpr TextLiteral TextureEditorViewportText = Loc("TextureEditor.Tab.Viewport", "Viewport");
constexpr TextLiteral TextureEditorDetailsText = Loc("TextureEditor.Tab.Details", "Details");
constexpr StringView TextureWindowCaptureName = "TextureWindow.ppm";
constexpr StringView TextureCubeWindowCaptureName = "TextureCubeWindow.ppm";
// self-test가 텍스처 쿠킹을 기다리는 상한(초)이다(실패 판정만 — 준비 신호로 끝난다).
constexpr double TexturePreviewReadySeconds = 300.0;
// 채널 하나를 껐을 때 바뀌어야 하는 창 그림의 몫이다(툴바 단추 하나보다 훨씬 크고 맞춤으로 놓은
// 텍스처의 넓이보다 작다).
constexpr float TextureImageMinimumShare = 0.05f;

// 탭 하나의 생성기다: 헤더는 탭 이름, 내용은 미리 만든 요소(닫았다 다시 열어도 같은 요소). lease는
// 내용 코드를 독 영역이 사는 동안 보존한다(세부 — Inspector).
Result<ui::DockTabSpawner> MakeTextureTabSpawner(Allocator& allocator,
                                                 SharedPtr<ui::TextShaper> shaper,
                                                 TextLiteral title, SharedPtr<ui::Element> content,
                                                 ModuleLease lease = {}) noexcept {
    return ui::DockTabSpawner::TryCreateLambda(
        allocator,
        [shaper = Move(shaper), title, content = Move(content),
         lease = Move(lease)](Allocator& tabAllocator) noexcept -> Result<ui::DockTabViews> {
            auto header = ui::MakeStyledLabel(tabAllocator, shaper, Text(title), ui::FontStyle{});
            if (!header) {
                return Result<ui::DockTabViews>::Failure(header.Error());
            }

            return Result<ui::DockTabViews>::Success(
                {.header = SharedPtr<ui::Element>(header.Value()), .content = content});
        });
}

// self-check 실패를 Error 로그로 남긴다.
void TextureSelfExpect(bool condition, StringView what, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorTexture, "Texture editor self check failed: {Check}", what);
        passed = false;
    }
}

} // namespace

uint32 InitialTextureChannels(const Texture& texture) noexcept {
    switch (texture.compressionSettings) {
    case TextureCompressionSettings::Normalmap:
    case TextureCompressionSettings::Grayscale:
    case TextureCompressionSettings::Displacementmap:
    case TextureCompressionSettings::VectorDisplacementmap:
    case TextureCompressionSettings::Alpha:
    case TextureCompressionSettings::DistanceFieldFont:
        return render::TextureInspectorColorChannels;
    default:
        break;
    }

    return texture.compressionNoAlpha != 0 ? render::TextureInspectorColorChannels
                                           : TextureViewAllChannels;
}

TextureEditorWindow::TextureEditorWindow(Allocator& allocator) noexcept : allocator_(allocator) {
}

TextureEditorWindow::~TextureEditorWindow() noexcept {
    Release();
}

Result<void> TextureEditorWindow::Build(const TextureEditorWindowArgs& args) noexcept {
    if (args.editor == nullptr || args.extensions == nullptr || !args.commandSet ||
        args.preferences == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const AssetEditorArgs& editor = *args.editor;
    if (editor.details.document == nullptr || editor.details.commands == nullptr ||
        editor.details.object.IsNull() || !editor.details.shaper || editor.bindings == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    shaper_ = editor.details.shaper;
    window_ = editor.window;
    Result<void> built = BuildPanel(args);
    if (built) {
        built = BuildDetails(args);
    }

    if (built) {
        built = BuildDocks();
    }

    if (!built) {
        Release();
        return built;
    }

    // 세부를 다 만든 뒤에 듣는다(만드는 동안의 알림이 없는 보기를 부르지 않는다).
    TextureEditorWindow* self = this;
    panel_->SetOnInfoChanged(Delegate<void()>::CreateLambda([self]() noexcept {
        self->detailsLayout_.Refresh();
        if (self->window_ != nullptr) {
            self->window_->RequestToolBarRebuild();
        }
    }));
    panel_->SetOnToolsChanged(Delegate<void()>::CreateLambda([self]() noexcept {
        if (self->window_ != nullptr) {
            self->window_->RequestToolBarRebuild();
        }
    }));
    return Result<void>::Success();
}

Result<void> TextureEditorWindow::BuildPanel(const TextureEditorWindowArgs& args) noexcept {
    const AssetEditorArgs& editor = *args.editor;
    const AssetDocument* document = editor.details.document->AsAssetDocument();
    if (document == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    TexturePreviewPanelArgs panelArgs{
        .texture = document->GetAssetId(),
        .scenes = editor.preview.scenes,
        .textures = editor.preview.textures,
        .packages = editor.details.assets != nullptr ? &editor.details.assets->Packages() : nullptr,
        .preferences = args.preferences};

    {
        const TransactionHistory& history = document->History();
        auto texture = history.Registry().Resolve<Texture>(history.Access(), editor.details.object);
        if (!texture) {
            return Result<void>::Failure(texture.Error());
        }

        auto pointer = texture.Value().Get();
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        panelArgs.channels = InitialTextureChannels(*pointer.Value());
    }

    auto panel =
        SharedPtr<TexturePreviewPanel>::TryMake(allocator_, allocator_, shaper_, panelArgs);
    if (!panel) {
        return Result<void>::Failure(panel.Error());
    }

    if (auto ready = panel.Value()->Initialize(); !ready) {
        panel.Value()->Release();
        return ready;
    }

    panel_ = Move(panel.Value());
    auto commands = MakeTextureEditorCommandList(allocator_, args.commandSet, *editor.bindings,
                                                 panel_, *args.preferences);
    if (!commands) {
        return Result<void>::Failure(commands.Error());
    }

    commands_ = Move(commands.Value());
    panel_->SetCommands(commands_);
    return Result<void>::Success();
}

Result<void> TextureEditorWindow::BuildDetails(const TextureEditorWindowArgs& args) noexcept {
    detailsLayout_.Attach(*panel_);
    const InspectorInstanceLayout layouts[] = {detailsLayout_.MakeLayout()};
    AssetDetailsArgs detailsArgs = args.editor->details;
    detailsArgs.instanceLayouts = layouts;
    auto details = args.extensions->MakeAssetDetails(detailsArgs);
    if (!details) {
        return Result<void>::Failure(details.Error());
    }

    details_ = Move(details.Value());
    return Result<void>::Success();
}

Result<void> TextureEditorWindow::BuildDocks() noexcept {
    auto docks = SharedPtr<ui::DockManager>::TryMake(allocator_, allocator_);
    if (!docks) {
        return Result<void>::Failure(docks.Error());
    }

    ui::DockManager& area = *docks.Value();
    area.SetTextShaper(shaper_);
    auto viewportSpawner = MakeTextureTabSpawner(allocator_, shaper_, TextureEditorViewportText,
                                                 SharedPtr<ui::Element>(panel_));
    auto detailsSpawner = MakeTextureTabSpawner(allocator_, shaper_, TextureEditorDetailsText,
                                                details_.element, details_.lease);
    if (!viewportSpawner || !detailsSpawner) {
        return Result<void>::Failure(!viewportSpawner ? viewportSpawner.Error()
                                                      : detailsSpawner.Error());
    }

    Result<void> ready =
        area.RegisterSpawner(TextureEditorViewportTab, Text(TextureEditorViewportText), {},
                             ui::DockRole::Panel, true, true, Move(viewportSpawner.Value()));
    if (ready) {
        ready = area.RegisterSpawner(TextureEditorDetailsTab, Text(TextureEditorDetailsText), {},
                                     ui::DockRole::Panel, true, true, Move(detailsSpawner.Value()));
    }

    if (ready) {
        ready = area.SetTabIcon(TextureEditorViewportTab, panel_icons::Viewport);
    }

    if (ready) {
        ready = area.SetTabIcon(TextureEditorDetailsTab, panel_icons::Details);
    }

    // 기본 배치: Viewport가 남은 자리(탭 줄 숨김), 세부가 오른쪽 기둥이다.
    if (ready) {
        ready = area.OpenTab(TextureEditorViewportTab);
    }

    if (ready) {
        ready = area.DockAtEdge(TextureEditorDetailsTab, ui::DockSide::Right,
                                TextureEditorDetailsShare);
    }

    if (ready) {
        ready = area.SetHideTabWell(TextureEditorViewportTab, true);
    }

    if (!ready) {
        return ready;
    }

    docks_ = Move(docks.Value());
    return Result<void>::Success();
}

Result<void> TextureEditorWindow::FillToolBar(ui::ToolBarBuilder& bar) noexcept {
    if (released_ || !panel_) {
        return Result<void>::Success();
    }

    return AppendTextureEditorToolBar(bar, allocator_,
                                      {.panel = panel_, .commands = commands_, .shaper = shaper_});
}

bool TextureEditorWindow::SelfCheck(const PanelSelfCheckContext& context) const noexcept {
    bool passed = true;
    TextureSelfExpect(docks_ && details_.element && panel_,
                      "the window has its dock area and tab contents", passed);
    if (!passed) {
        return false;
    }

    const ui::DockManager& area = *docks_;
    TextureSelfExpect(area.IsOpen(TextureEditorViewportTab) && area.IsOpen(TextureEditorDetailsTab),
                      "the viewport and details tabs are open", passed);
    TextureSelfExpect(area.IsTabWellHidden(TextureEditorViewportTab),
                      "the viewport tab well is hidden", passed);
    TextureSelfExpect(SelfCheckImage(context), "the viewport shows the texture", passed);
    return passed;
}

bool TextureEditorWindow::SelfCheckImage(const PanelSelfCheckContext& context) const noexcept {
    if (!context.drawFrames.IsBound() || !context.capture.IsBound()) {
        // 창 내용만 보는 검사다 — 프레임을 그릴 길이 없으면 그림을 기다릴 수 없다.
        return true;
    }

    if (panel_->Status() == TexturePreviewStatus::Unavailable) {
        return false;
    }

    const double frequency = static_cast<double>(platform::MonotonicTickFrequency());
    const uint64 start = platform::MonotonicTicks();
    while (panel_->Status() != TexturePreviewStatus::None || !panel_->HasImage()) {
        // 기다려서 나아지는 상태는 컴파일뿐이다.
        const bool isStuck = panel_->Status() != TexturePreviewStatus::None &&
                             panel_->Status() != TexturePreviewStatus::Compiling;
        const double elapsed = static_cast<double>(platform::MonotonicTicks() - start) / frequency;
        if (isStuck || elapsed > TexturePreviewReadySeconds || !context.drawFrames.Execute()) {
            return false;
        }
    }

    // 툴바·세부가 텍스처 정보로 다시 지어진 다음 프레임을 찍는다.
    const TextureRenderInfo* info = panel_->Info();
    const bool isCube =
        info != nullptr && info->dimension == graphics::TextureDimension::TextureCube;
    if (info == nullptr || !context.drawFrames.Execute() || !context.drawFrames.Execute() ||
        !context.capture.Execute(isCube ? TextureCubeWindowCaptureName
                                        : TextureWindowCaptureName)) {
        return false;
    }

    if (!context.imageChange.IsBound()) {
        return true;
    }

    // 바탕만 그려져도 창은 그럴듯해 보인다 — 빨강 채널을 끄면 텍스처가 덮은 넓이의 색이 바뀌는지로
    // 텍스처가 정말 그려졌는지 본다.
    const bool isMarked = context.imageChange.Execute() >= 0.0f;
    panel_->PressChannel(render::TextureInspectorChannel::Red, false);
    const float changed = context.imageChange.Execute();
    panel_->PressChannel(render::TextureInspectorChannel::Red, false);
    if (!isMarked || changed < TextureImageMinimumShare) {
        Log::Error(LogEditorTexture,
                   "Turning the red channel off changed only {Share} of the texture window",
                   changed);
        return false;
    }

    return context.drawFrames.Execute();
}

void TextureEditorWindow::Release() noexcept {
    if (released_) {
        return;
    }

    released_ = true;
    window_ = nullptr;
    if (panel_) {
        panel_->Release();
    }

    if (details_.release.IsBound()) {
        Delegate<void()> release = Move(details_.release);
        release.Execute();
    }

    detailsLayout_.Detach();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
