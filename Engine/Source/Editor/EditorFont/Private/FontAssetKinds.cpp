#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontAssetKinds.h"

#include "EditorFontLog.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetCreateArgs.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Font/FontFace.generated.h>
#include <Font/FontFace.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Notifications/NotificationInfo.h>

// Docs/Design/Font 17.3절.
namespace rocks::editor {

namespace {

namespace font_asset_kinds_file {

constexpr TextLiteral FontKindText = Loc("AssetKind.Font", "Font");
constexpr TextLiteral FontSectionText = Loc("AssetKind.Section.Font", "Font");
constexpr TextLiteral FontFaceKindText = Loc("AssetKind.FontFace", "Font Face");
constexpr TextLiteral CreateFailedText =
    Loc("FontEditor.CreateFailed", "{Name} could not be created");
constexpr ui::VectorImageKey FontKindIcon = ui::VectorImageKey::FromPath("AssetBrowser/Font");

Result<AssetId> CreateFont(Allocator& allocator, const ShellExtensions& extensions,
                           EditorNotifications* notifications,
                           const AssetCreateArgs& args) noexcept {
    EditorAssetSession* const session = extensions.AssetSession();
    if (session == nullptr || !session->IsOpen()) {
        Log::Error(LogEditorFont,
                   "'{Path}' could not be created without an open editor asset session", args.path);
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    AssetOperationReport report(allocator);
    const Result<void> created = session->CreateAsset(args.path, args.type, {}, report);
    if (created) {
        return Result<AssetId>::Success(report.id);
    }

    Log::Error(LogEditorFont, "'{Path}' could not be created ({Error}, {Diagnostic})", args.path,
               ErrorCodeName(created.Error()), AssetDiagnosticName(report.diagnostic.code));
    if (notifications != nullptr) {
        ui::NotificationInfo info(allocator);
        info.text = Text::Format(CreateFailedText, {{"Name", Text::FromValue(args.path)}});
        info.subText = Text::FromValue(ErrorCodeName(created.Error()));
        info.defaultState = ui::NotificationCompletionState::Fail;
        (void)notifications->AddShowLogLink(info);
        (void)notifications->Add(Move(info));
    }

    return Result<AssetId>::Failure(created.Error());
}

} // namespace font_asset_kinds_file

} // namespace

using namespace font_asset_kinds_file;

Result<void> FontAssetKinds::Register(AssetKindRegistry& kinds, ShellExtensions& extensions,
                                      EditorNotifications* notifications,
                                      const ModuleLease& lease) noexcept {
    const auto add = [&](TypeId type, const TextLiteral& name, AssetCreator&& create) noexcept {
        auto kind = kinds.Register({.type = type,
                                    .displayName = Text(name),
                                    .icon = FontKindIcon,
                                    .tint = ui::ThemeSlot::AccentYellow,
                                    .categories = AssetCategoryBit(AssetCategory::UI),
                                    .open = {},
                                    .create = Move(create),
                                    .createSection = Text(FontSectionText),
                                    .lease = lease});
        if (!kind) {
            Log::Error(LogEditorFont, "The {Kind} asset kind could not be registered ({Error})",
                       Text(name).SourcePattern(), ErrorCodeName(kind.Error()));
        }

        return kind;
    };

    auto font =
        add(ObjectTypeIdOf<Font>(), FontKindText,
            AssetCreator::CreateLambda([&allocator = allocator_, &extensions,
                                        notifications](const AssetCreateArgs& args) noexcept {
                return CreateFont(allocator, extensions, notifications, args);
            }));
    if (!font) {
        return Result<void>::Failure(font.Error());
    }

    auto face = add(ObjectTypeIdOf<FontFace>(), FontFaceKindText, {});
    if (!face) {
        return Result<void>::Failure(face.Error());
    }

    font_ = Move(font.Value());
    face_ = Move(face.Value());
    return Result<void>::Success();
}

void FontAssetKinds::Release() noexcept {
    face_.Reset();
    font_.Reset();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
