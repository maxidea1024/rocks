#include "TranslationEditing.h"
#include "TranslationEditorLog.h"
#include "TranslationPanel.h"
#include "TranslationPanelIds.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Panels/PanelContext.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <EditorFramework/Shell/TextPick.h>
#include <EditorFramework/Shell/UnsavedWorkExtension.h>
#include <EditorShellApi/EditorShell.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <Platform/File.h>
#include <PlatformWindow/Clipboard.h>
#include <Projects/EngineDirectory.h>

namespace rocks::editor {

namespace {

constexpr usize TranslationEnginePathBytes = 4096;
constexpr TextLiteral TranslationPanelName = Loc("TranslationEditor.Panel", "Translations");

// TranslationEditor 모듈이다(Docs/Design/Localization 7.10절 "LZ18b 구현 규칙"). 번역 패널과 Tools
// 메뉴의 항목, 저장하지 않은 번역의 물음을 셸에 등록한다. 편집 상태를 쥐므로 패널을 닫았다 열어도
// 저장하지 않은 글이 남는다.
class TranslationEditorModule final : public ModuleImplementation {
public:
    TranslationEditorModule() noexcept : editing_(allocator_, platform::PhysicalFileSystem()) {
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        shell_ = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        if (shell_ == nullptr) {
            Log::Error(LogTranslationEditor, "The Translations panel needs the shell module");
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        Result<void> registered = Register(context);
        if (!registered) {
            Log::Error(LogTranslationEditor,
                       "The Translations panel could not be registered ({Error})",
                       ErrorCodeName(registered.Error()));
            Shutdown();
        }

        return registered;
    }

    void Shutdown() noexcept override {
        menus_.Reset();
        picker_.Reset();
        unsaved_.Reset();
        panel_.Reset();
    }

private:
    Result<void> Register(ModuleStartContext& context) noexcept {
        auto panel = shell_->Extensions().RegisterPanel(
            {.panel = {.id = TranslationPanelId,
                       .displayName = TranslationPanelName,
                       .owner = TranslationEditorModuleName,
                       .makeContent = PanelContentFactory::CreateRaw(
                           this, &TranslationEditorModule::MakePanel),
                       .windowSize = PanelEditorWindowSize,
                       .menu = PanelMenuPlace::Hidden},
             .lease = context.Lease(),
             .selfCheck = PanelSelfCheck::CreateLambda(
                 [this](ui::Element& content, const PanelSelfCheckContext& check) noexcept {
                     auto* shown = ui::ElementCast<TranslationPanel>(&content);
                     return shown != nullptr && shown->SelfCheck(check, shell_->Menus());
                 }),
             .openOnRegister = false});
        if (!panel) {
            return Result<void>::Failure(panel.Error());
        }

        panel_ = Move(panel.Value());
        auto unsaved = shell_->Extensions().RegisterUnsavedWork(
            {.owner = TranslationEditorModuleName,
             .question =
                 Delegate<Text()>::CreateRaw(this, &TranslationEditorModule::UnsavedQuestion),
             .save = Delegate<Result<void>()>::CreateRaw(this,
                                                         &TranslationEditorModule::SaveUnsavedWork),
             .lease = context.Lease()});
        if (!unsaved) {
            return Result<void>::Failure(unsaved.Error());
        }

        unsaved_ = Move(unsaved.Value());
        auto picker = shell_->Extensions().RegisterTextPicker(
            {.owner = TranslationEditorModuleName,
             .pick = Delegate<void(const TextPick&)>::CreateRaw(
                 this, &TranslationEditorModule::RevealText),
             .lease = context.Lease()});
        if (!picker) {
            return Result<void>::Failure(picker.Error());
        }

        picker_ = Move(picker.Value());
        return RegisterMenu(context);
    }

    Result<void> RegisterMenu(ModuleStartContext& context) noexcept {
        auto owner = shell_->Menus().CreateOwner(TranslationEditorModuleName, context.Lease());
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        menus_ = Move(owner.Value());
        auto section = shell_->Menus().AddSection(
            menus_, ShellToolsMenuName,
            {.name = TranslationToolsSection,
             .heading = Loc("TranslationEditor.Menu.Section", "Localization")});
        if (!section) {
            return section;
        }

        return shell_->Menus().AddEntry(
            menus_, ShellToolsMenuName, TranslationToolsSection,
            {.kind = MenuEntryKind::Action,
             .name = TranslationPanelId,
             .label = TranslationPanelName,
             .action = {.execute =
                            Delegate<void()>::CreateRaw(this, &TranslationEditorModule::OpenPanel),
                        .toolTip = Loc("TranslationEditor.Menu.OpenToolTip",
                                       "Translate the texts of the engine and the project")}});
    }

    void OpenPanel() noexcept {
        if (auto opened = shell_->Extensions().OpenPanel(TranslationPanelId); !opened) {
            Log::Warning(LogTranslationEditor,
                         "The Translations panel could not be opened ({Error})",
                         ErrorCodeName(opened.Error()));
        }
    }

    // 화면에서 고른 문구의 항목을 패널에 보인다(Ctrl+Alt+Shift+K — 7.10절 "LZ18c 구현 규칙").
    void RevealText(const TextPick& pick) noexcept {
        OpenPanel();
        if (const SharedPtr<TranslationPanel> shown = shown_.Lock(); shown) {
            shown->Reveal(pick);
        }
    }

    Text UnsavedQuestion() noexcept {
        const usize count = editing_.DraftCount();
        return count == 0
                   ? Text()
                   : Text::Format(Loc("TranslationEditor.Unsaved.Question",
                                      "{Count, plural, one {# translation is not saved.} other {# "
                                      "translations are not saved.}} Do you want to save?"),
                                  {{"Count", static_cast<int64>(count)}});
    }

    // 모든 언어의 저장하지 않은 번역을 저장한다. 하나라도 쓰지 못하면 그 언어의 패널을 보인다.
    Result<void> SaveUnsavedWork() noexcept {
        const auto saved = editing_.SaveAllDrafts();
        if (saved && saved.Value().left == 0) {
            if (const SharedPtr<TranslationPanel> shown = shown_.Lock(); shown) {
                shown->ShowSaveSummary(saved.Value());
            }

            return Result<void>::Success();
        }

        // 패널을 열면 파일을 다시 읽어 Problem이 바뀐다.
        const Text problem = Text::FromValue(editing_.Workspace().Problem());
        if (!saved) {
            Log::Error(LogTranslationEditor,
                       "The translations could not be saved ({Error}): {Text}",
                       ErrorCodeName(saved.Error()), editing_.Workspace().Problem());
        }

        OpenPanel();
        if (const SharedPtr<TranslationPanel> shown = shown_.Lock(); shown) {
            if (saved) {
                shown->ShowSaveSummary(saved.Value());
            } else {
                shown->ShowSaveFailure(problem);
            }
        }

        return Result<void>::Failure(saved ? ErrorCode::PermissionDenied : saved.Error());
    }

    Result<SharedPtr<ui::Element>> MakePanel(const PanelContext& context) noexcept {
        using Made = Result<SharedPtr<ui::Element>>;
        if (!context.shaper) {
            Log::Error(LogTranslationEditor, "The Translations panel needs the shell text shaper");
            return Made::Failure(ErrorCode::NotReady);
        }

        char engine[TranslationEnginePathBytes];
        const auto found = FindEngineDirectory(Span<char>(engine, sizeof(engine)));
        if (!found) {
            Log::Error(LogTranslationEditor, "The engine directory was not found ({Error})",
                       ErrorCodeName(found.Error()));
            return Made::Failure(found.Error());
        }

        const ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                                    .writeClipboardText = &platform::WriteClipboardText};
        auto panel = SharedPtr<TranslationPanel>::TryMake(context.allocator, context.allocator,
                                                          context.shaper, platform, editing_);
        if (!panel) {
            return Made::Failure(panel.Error());
        }

        // 셸이 연 프로젝트다(설정 문맥은 셸이 프로젝트를 열기 전에 만들어져 비어 있을 수 있다).
        const EditorAssetSession* assets = context.assets;
        const StringView project =
            assets != nullptr && !assets->IsEngineOnly() ? assets->Layout().Root() : StringView();
        const TextContextSnapshot shown = CurrentTextContext();
        const auto ready =
            panel.Value()->Initialize({.engineDirectory = StringView(engine, found.Value()),
                                       .projectDirectory = project,
                                       .preferredCulture = shown.Culture(),
                                       .renderer = context.renderer});
        if (!ready) {
            Log::Error(LogTranslationEditor, "The Translations panel could not be built ({Error})",
                       ErrorCodeName(ready.Error()));
            return Made::Failure(ready.Error());
        }

        shown_ = WeakPtr<TranslationPanel>(panel.Value());
        return Made::Success(panel.Value());
    }

    SystemAllocator allocator_;
    TranslationEditing editing_;
    EditorShell* shell_ = nullptr;
    ShellExtensionToken panel_;
    ShellExtensionToken unsaved_;
    ShellExtensionToken picker_;
    MenuOwnerToken menus_;
    // 열린 패널이다.
    WeakPtr<TranslationPanel> shown_;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::TranslationEditorModule, TranslationEditor)
