#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "RenderTargetKinds.h"

#include "EditorTextureLog.h"

#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <Texture/RenderTargetTexture.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Notifications/NotificationInfo.h>

// render target 에셋의 셸 등록이다(Docs/Design/RenderTargetTexture.ko.md 4.3절).
namespace rocks::editor {

namespace {

// 새 에셋의 크기다(UE EditorFactories.cpp의 render target factory 넷).
constexpr uint32 NewRenderTargetSide = 256;
constexpr uint32 NewRenderTargetVolumeSide = 64;

constexpr TextLiteral RenderTargetCreateFailedText =
    Loc("RenderTarget.CreateFailed", "Failed to create asset");

// 만들기 메뉴의 묶음 제목이다. UE처럼 2D만 묶음 밖에 바로 보인다.
constexpr TextLiteral RenderTargetSectionText = Loc("RenderTarget.CreateSection", "Render Target");

constexpr TextLiteral AnyRenderTargetText =
    Loc("AssetKind.RenderTargetTexture", "Any Render Target");

struct RenderTargetKindRow {
    TypeId type;
    TextLiteral text;
    ui::VectorImageKey icon;
};

RenderTargetKindRow RenderTargetKindOf(usize index) noexcept {
    constexpr ui::VectorImageKey flat = ui::VectorImageKey::FromPath("AssetBrowser/Texture");
    constexpr ui::VectorImageKey cube = ui::VectorImageKey::FromPath("AssetBrowser/TextureCube");
    switch (index) {
    case 0:
        return {ObjectTypeIdOf<RenderTargetTexture2D>(),
                Loc("AssetKind.RenderTargetTexture2D", "Render Target"), flat};
    case 1:
        return {ObjectTypeIdOf<RenderTargetTexture2DArray>(),
                Loc("AssetKind.RenderTargetTexture2DArray", "2D Array Render Target"), flat};
    case 2:
        return {ObjectTypeIdOf<RenderTargetTextureCube>(),
                Loc("AssetKind.RenderTargetTextureCube", "Cube Render Target"), cube};
    default:
        return {ObjectTypeIdOf<RenderTargetVolumeTexture>(),
                Loc("AssetKind.RenderTargetVolumeTexture", "Volume Render Target"), flat};
    }
}

} // namespace

TypeId RenderTargetKindType(usize index) noexcept {
    return RenderTargetKindOf(index).type;
}

Result<void> FillNewRenderTarget(ObjectRegistry& objects, const ObjectAccessContext& access,
                                 ObjectHandle object) noexcept {
    auto type = objects.AcquireType(access, object);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    TextureDimension dimension = TextureDimension::Texture2D;
    if (!RenderTargetDimensionOf(type.Value(), dimension)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    auto borrowed = objects.ResolveForWrite<RenderTargetTexture>(access, object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    RenderTargetTexture& texture = *value.Value();
    switch (dimension) {
    case TextureDimension::Texture2D: {
        auto& typed = static_cast<RenderTargetTexture2D&>(texture);
        typed.sizeX = NewRenderTargetSide;
        typed.sizeY = NewRenderTargetSide;
        break;
    }
    case TextureDimension::Texture2DArray: {
        auto& typed = static_cast<RenderTargetTexture2DArray&>(texture);
        typed.sizeX = NewRenderTargetSide;
        typed.sizeY = NewRenderTargetSide;
        break;
    }
    case TextureDimension::TextureCube:
        static_cast<RenderTargetTextureCube&>(texture).sizeX = NewRenderTargetSide;
        break;
    case TextureDimension::Volume: {
        auto& typed = static_cast<RenderTargetVolumeTexture&>(texture);
        typed.sizeX = NewRenderTargetVolumeSide;
        typed.sizeY = NewRenderTargetVolumeSide;
        typed.sizeZ = NewRenderTargetVolumeSide;
        break;
    }
    case TextureDimension::TextureCubeArray:
        // RenderTargetDimensionOf가 주지 않는다.
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<void>::Success();
}

Result<void> RenderTargetKinds::Register(AssetKindRegistry& kinds, ShellExtensions& extensions,
                                         EditorNotifications* notifications,
                                         const ModuleLease& lease) noexcept {
    if (extensions_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto base = kinds.Register({.type = ObjectTypeIdOf<RenderTargetTexture>(),
                                .displayName = Text(AnyRenderTargetText),
                                .icon = RenderTargetKindOf(0).icon,
                                .tint = ui::ThemeSlot::AccentRed,
                                .categories = AssetCategoryBit(AssetCategory::Texture),
                                .isAbstract = true,
                                .lease = lease});
    if (!base) {
        Log::Error(LogEditorTexture, "The {Kind} asset kind could not be registered ({Error})",
                   Text(AnyRenderTargetText).SourcePattern(), ErrorCodeName(base.Error()));
        return Result<void>::Failure(base.Error());
    }

    baseKind_ = Move(base.Value());
    RenderTargetKinds* self = this;
    for (usize index = 0; index < RenderTargetKindCount; ++index) {
        const RenderTargetKindRow row = RenderTargetKindOf(index);
        auto kind = kinds.Register(
            {.type = row.type,
             .displayName = Text(row.text),
             .icon = row.icon,
             .tint = ui::ThemeSlot::AccentRed,
             .categories = AssetCategoryBit(AssetCategory::Texture),
             .open = {},
             .create = AssetCreator::CreateLambda(
                 [self](const AssetCreateArgs& args) noexcept { return self->Create(args); }),
             .createSection = index == 0 ? Text() : Text(RenderTargetSectionText),
             .lease = lease});
        if (!kind) {
            Log::Error(LogEditorTexture, "The {Kind} asset kind could not be registered ({Error})",
                       Text(row.text).SourcePattern(), ErrorCodeName(kind.Error()));
            Release();
            return Result<void>::Failure(kind.Error());
        }

        kinds_[index] = Move(kind.Value());
    }

    extensions_ = &extensions;
    notifications_ = notifications;
    return Result<void>::Success();
}

void RenderTargetKinds::Release() noexcept {
    for (AssetKindToken& kind : kinds_) {
        kind.Reset();
    }

    baseKind_.Reset();

    extensions_ = nullptr;
    notifications_ = nullptr;
}

Result<AssetId> RenderTargetKinds::Create(const AssetCreateArgs& args) noexcept {
    EditorAssetSession* session = extensions_ != nullptr ? extensions_->AssetSession() : nullptr;
    if (session == nullptr || !session->IsOpen()) {
        Log::Error(LogEditorTexture,
                   "The render target '{Path}' could not be created: the editor asset session is "
                   "not attached or not open",
                   args.path);
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    const auto init =
        AssetCreateInitializer::CreateLambda([](const AssetCreateInitArgs& initArgs) noexcept {
            auto filled = FillNewRenderTarget(initArgs.packages.Registry(),
                                              initArgs.packages.Access(), initArgs.object);
            if (!filled && initArgs.failure != nullptr) {
                *initArgs.failure = AssetDiagnostic{};
                initArgs.failure->error = filled.Error();
                initArgs.failure->asset = initArgs.asset;
            }

            return filled;
        });
    AssetOperationReport report(allocator_);
    if (auto created = session->CreateAsset(args.path, args.type, init, report); !created) {
        Log::Error(LogEditorTexture,
                   "The render target '{Path}' could not be created ({Error}, {Diagnostic})",
                   args.path, ErrorCodeName(created.Error()),
                   AssetDiagnosticName(report.diagnostic.code));
        NotifyCreateFailed(created.Error());
        return Result<AssetId>::Failure(created.Error());
    }

    // 편집기는 열지 않는다(Asset Browser가 새 항목을 고른다).
    return Result<AssetId>::Success(report.id);
}

void RenderTargetKinds::NotifyCreateFailed(ErrorCode error) noexcept {
    if (notifications_ == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Text(RenderTargetCreateFailedText);
    info.subText = Text::FromValue(ErrorCodeName(error));
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)notifications_->AddShowLogLink(info);
    // 띄우지 못하면 Add가 원인 Warning을 남긴다.
    (void)notifications_->Add(Move(info));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
