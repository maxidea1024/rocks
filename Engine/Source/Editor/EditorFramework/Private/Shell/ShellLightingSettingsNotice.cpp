#include "ShellLightingSettingsNotice.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

namespace rocks::editor {

namespace ShellLightingSettingsNotice_cpp {

namespace {

constexpr TextLiteral TitleText = Loc("Shell.Lighting.SettingTitle", "Baked Lighting");
constexpr TextLiteral MessageText =
    Loc("Shell.Lighting.SettingMessage",
        "Build lighting once to apply this change. It removes the existing baked lighting.");

} // namespace

} // namespace ShellLightingSettingsNotice_cpp

ShellLightingSettingsNotice::ShellLightingSettingsNotice(Allocator& allocator,
                                                         EditorLevelSession& levels,
                                                         SharedPtr<ui::TextShaper> shaper) noexcept
    : allocator_(allocator), levels_(levels), shaper_(Move(shaper)) {
}

ShellLightingSettingsNotice::~ShellLightingSettingsNotice() = default;

void ShellLightingSettingsNotice::AttachWindow(const SharedPtr<ui::Element>& anchor) noexcept {
    anchor_ = anchor;
}

void ShellLightingSettingsNotice::DetachWindow() noexcept {
    if (dialog_ && dialog_->IsOpen()) {
        (void)dialog_->Close();
    }

    dialog_.Reset();
    anchor_.Reset();
}

void ShellLightingSettingsNotice::Tick() noexcept {
    const uint64 revision = levels_.IsOpen() ? levels_.Document()->Revision() : 0;
    if (generation_ != levels_.Generation()) {
        generation_ = levels_.Generation();
        revision_ = revision;
        seen_ = ReadFlags();
        return;
    }

    if (revision_ == revision) {
        return;
    }

    revision_ = revision;
    const Flags now = ReadFlags();
    const bool isTurnedOn = (now.noPrecomputedLighting && !seen_.noPrecomputedLighting) ||
                            (now.volumeLightmapsOnly && !seen_.volumeLightmapsOnly);
    seen_ = now;
    if (isTurnedOn) {
        ++notices_;
        Show();
    }
}

ShellLightingSettingsNotice::Flags ShellLightingSettingsNotice::ReadFlags() const noexcept {
    Flags flags;
    if (World* world = levels_.GetWorld(); world != nullptr) {
        (void)world->WithWorldSettings<WorldSettings>([&flags](WorldSettings& settings) noexcept {
            flags.noPrecomputedLighting = settings.forceNoPrecomputedLighting;
            flags.volumeLightmapsOnly = settings.forceVolumeLightmapsOnly;
        });
    }

    return flags;
}

void ShellLightingSettingsNotice::Show() noexcept {
    using namespace ShellLightingSettingsNotice_cpp;
    if (!anchor_ || (dialog_ && dialog_->IsOpen())) {
        return;
    }

    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(
        allocator_, allocator_, shaper_,
        ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                     .writeClipboardText = &platform::WriteClipboardText});
    Result<void> shown = dialog ? Result<void>::Success() : Result<void>::Failure(dialog.Error());
    if (shown) {
        shown = dialog.Value()->Initialize({.category = ui::AppMessageCategory::Warning,
                                            .type = ui::AppMessageType::Ok,
                                            .message = Text(MessageText),
                                            .title = Text(TitleText)});
    }

    if (shown) {
        dialog_ = dialog.Value();
        shown = dialog_->Show(*anchor_, ui::MessageDialog::ResultCallback::CreateLambda(
                                            [](ui::AppReturnType) noexcept {}));
    }

    if (!shown) {
        Log::Warning(LogEditorFramework, "The baked lighting notice could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace rocks::editor
