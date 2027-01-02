#include "FoliageAssetRegistration.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"
#include "../Mode/FoliageNotification.h"
#include "FoliageTypeThumbnail.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/SiblingAssetPath.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetContextMenuContext.h>
#include <EditorFramework/Shell/AssetInlineCreateArgs.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliageSpawner.generated.h>
#include <Foliage/FoliageSpawner.h>
#include <Foliage/Volumes/FoliageVolume.generated.h>
#include <Foliage/Volumes/FoliageVolume.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks {

namespace {

struct FoliageKindLook {
    FoliageTypeKind kind;
    TextLiteral name;
    ui::VectorImageKey icon;
};

constexpr FoliageKindLook KindLooks[] = {
    {FoliageTypeKind::StaticMesh, Loc("Foliage.Asset.StaticMesh", "Static Mesh Foliage"),
     ui::VectorImageKey::FromPath("Foliage/StaticMeshType")},
    {FoliageTypeKind::Actor, Loc("Foliage.Asset.Actor", "Actor Foliage"),
     ui::VectorImageKey::FromPath("Foliage/ActorType")}};

constexpr TextLiteral SpawnerName = Loc("Foliage.Asset.Spawner", "Foliage Spawner");
constexpr ui::VectorImageKey SpawnerIcon = ui::VectorImageKey::FromPath("Foliage/Spawner");
constexpr StringView NewSpawnerName = "NewFoliageSpawner";
// FoliageVolume의 필드다.
constexpr StringView VolumeSpawnerField = "spawner";

constexpr StringView MenuOwnerName = "FoliageEditor.Assets";
constexpr StringView MeshMenuSection = "Foliage";
constexpr TextLiteral MeshMenuHeading = Loc("Foliage.Asset.MeshMenuHeading", "Foliage");
constexpr TextLiteral MeshMenuText =
    Loc("Foliage.Asset.CreateFromMesh", "Create Static Mesh Foliage");
constexpr TextLiteral MeshMenuToolTip =
    Loc("Foliage.Asset.CreateFromMeshToolTip",
        "Creates a foliage type that places each selected static mesh.");

// 메뉴는 고른 에셋을 다음 메뉴까지만 빌려 준다. 명령이 떠서 쥔다.
struct MeshMenuRequest {
    Array<AssetId> meshes{FoliageAllocator()};
    editor::ShellAssetBrowsing* browsing = nullptr;
};

} // namespace

FoliageAssetRegistration::~FoliageAssetRegistration() noexcept {
    Release();
}

// --- 등록

Result<void> FoliageAssetRegistration::Register(const Shell& shell,
                                                const ModuleLease& lease) noexcept {
    if (kinds_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    kinds_ = &shell.kinds;
    menus_ = &shell.menus;
    extensions_ = &shell.extensions;
    notifications_ = &shell.notifications;
    auto registered = RegisterKinds(lease);
    registered = registered ? RegisterSpawner(lease) : Move(registered);
    registered = registered ? RegisterMenu(lease) : Move(registered);
    registered = registered ? RegisterThumbnails(shell.extensions, lease) : Move(registered);
    if (!registered) {
        Release();
    }

    return registered;
}

void FoliageAssetRegistration::Release() noexcept {
    naming_.Reset();
    thumbnails_.Reset();
    menuOwner_.Reset();
    spawnerCreation_.Reset();
    spawnerKind_.Reset();
    for (usize index = 0; index < Span<const FoliageKindLook>(KindLooks).Size(); ++index) {
        creationTokens_[index].Reset();
        kindTokens_[index].Reset();
    }

    kinds_ = nullptr;
    menus_ = nullptr;
    extensions_ = nullptr;
    notifications_ = nullptr;
}

Result<void> FoliageAssetRegistration::RegisterKinds(const ModuleLease& lease) noexcept {
    for (usize index = 0; index < Span<const FoliageKindLook>(KindLooks).Size(); ++index) {
        const FoliageKindLook& look = KindLooks[index];
        const TypeId type = FoliageTypeClassOf(look.kind);
        auto kind =
            kinds_->Register({.type = type,
                              .displayName = Text(look.name),
                              .icon = look.icon,
                              .tint = ui::ThemeSlot::AccentGreen,
                              .categories = AssetCategoryBit(editor::AssetCategory::Foliage),
                              .lease = lease});
        if (!kind) {
            return Result<void>::Failure(kind.Error());
        }

        kindTokens_[index] = Move(kind.Value());
        // 종류 자신의 만드는 방법은 처음 이름을 정하지 못한다.
        auto creation = kinds_->RegisterCreation(
            {.type = type,
             .displayName = Text(look.name),
             .defaultName = NewFoliageTypeName(look.kind),
             .icon = look.icon,
             .categories = AssetCategoryBit(editor::AssetCategory::Foliage),
             .create = editor::AssetCreator::CreateLambda(
                 [this, made = look.kind](const editor::AssetCreateArgs& args) noexcept {
                     return Create({.path = args.path, .kind = made, .choice = args.choice});
                 }),
             .lease = lease});
        if (!creation) {
            return Result<void>::Failure(creation.Error());
        }

        creationTokens_[index] = Move(creation.Value());
    }

    return Result<void>::Success();
}

Result<void> FoliageAssetRegistration::RegisterSpawner(const ModuleLease& lease) noexcept {
    const TypeId type = ObjectTypeIdOf<FoliageSpawner>();
    auto kind = kinds_->Register({.type = type,
                                  .displayName = Text(SpawnerName),
                                  .icon = SpawnerIcon,
                                  .tint = ui::ThemeSlot::AccentGreen,
                                  .categories = AssetCategoryBit(editor::AssetCategory::Foliage),
                                  .placement = {.actor = ObjectTypeIdOf<FoliageVolume>(),
                                                .rootField = VolumeSpawnerField,
                                                .isActorField = true},
                                  .lease = lease});
    if (!kind) {
        return Result<void>::Failure(kind.Error());
    }

    spawnerKind_ = Move(kind.Value());
    auto creation = kinds_->RegisterCreation(
        {.type = type,
         .displayName = Text(SpawnerName),
         .defaultName = NewSpawnerName,
         .icon = SpawnerIcon,
         .categories = AssetCategoryBit(editor::AssetCategory::Foliage),
         .create = editor::AssetCreator::CreateRaw(this, &FoliageAssetRegistration::CreateSpawner),
         .lease = lease});
    if (!creation) {
        return Result<void>::Failure(creation.Error());
    }

    spawnerCreation_ = Move(creation.Value());
    return Result<void>::Success();
}

Result<void> FoliageAssetRegistration::RegisterMenu(const ModuleLease& lease) noexcept {
    auto owner = menus_->CreateOwner(MenuOwnerName, lease);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    menuOwner_ = Move(owner.Value());
    return menus_->AddDynamicSection(menuOwner_, MeshMenuName,
                                     {.name = MeshMenuSection,
                                      .heading = Text(MeshMenuHeading),
                                      .insert = {.position = editor::MenuInsertPosition::Last}},
                                     {.menu = editor::MenuDynamicFill::CreateRaw(
                                          this, &FoliageAssetRegistration::FillMeshMenu)});
}

Result<void> FoliageAssetRegistration::RegisterThumbnails(editor::ShellExtensions& extensions,
                                                          const ModuleLease& lease) noexcept {
    const TypeId types[] = {FoliageTypeClassOf(FoliageTypeKind::StaticMesh),
                            FoliageTypeClassOf(FoliageTypeKind::Actor)};
    auto registered = extensions.RegisterAssetThumbnail(
        types, {.make = editor::AssetThumbnailMaker::CreateLambda(
                    [](const editor::AssetThumbnailArgs& args) noexcept {
                        return MakeFoliageTypeThumbnail(args);
                    }),
                .version = FoliageTypeThumbnailVersion,
                .lease = lease});
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    thumbnails_ = Move(registered.Value());
    return Result<void>::Success();
}

Result<void>
FoliageAssetRegistration::FillMeshMenu(ui::MenuBuilder& menu,
                                       const editor::MenuFillContext& context) noexcept {
    const auto* const selected = context.Find<editor::AssetContextMenuContext>();
    if (selected == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto request = SharedPtr<MeshMenuRequest>::TryMake(FoliageAllocator());
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    request.Value()->browsing = selected->browsing;
    if (auto copied = request.Value()->meshes.TryAppend(selected->assets); !copied) {
        return copied;
    }

    menu.AddEntry(
        Text(MeshMenuText),
        {.execute = Delegate<void()>::CreateLambda([this, asked = request.Value()]() noexcept {
             CreateFromMeshes(static_cast<const Array<AssetId>&>(asked->meshes).View(),
                              asked->browsing);
         }),
         .icon = KindLooks[0].icon,
         .toolTip = Text(MeshMenuToolTip)});
    return Result<void>::Success();
}

// --- 만들기

void FoliageAssetRegistration::CreateFromMeshes(Span<const AssetId> meshes,
                                                editor::ShellAssetBrowsing* browsing) noexcept {
    editor::EditorAssetSession* const session =
        extensions_ != nullptr ? extensions_->AssetSession() : nullptr;
    if (session == nullptr || !session->IsOpen()) {
        Log::Error(LogFoliageEditor, "Foliage types need an open editor asset session");
        NotifyFailure(FoliageEditNoticeKind::TypeNotCreated);
        return;
    }

    Array<AssetId> made(FoliageAllocator());
    String folder(FoliageAllocator());
    String name(FoliageAllocator());
    for (const AssetId& mesh : meshes) {
        auto done = editor::SuggestSiblingAssetPath(
            *session, mesh, {.suffix = FoliageTypeNameSuffix}, folder, name);
        if (done && meshes.Size() == 1 && browsing != nullptr) {
            done = BeginNaming(mesh, folder.View(), name.View(), *browsing);
        } else if (done) {
            done = folder.TryAppend("/");
            done = done ? folder.TryAppend(name.View()) : Move(done);
            // 만들지 못한 것은 Create가 알린다.
            const auto created = done ? Create({.path = folder.View(), .mesh = mesh})
                                      : Result<AssetId>::Failure(done.Error());
            if (created) {
                done = made.TryPushBack(created.Value());
            }
        }

        if (!done) {
            Log::Error(LogFoliageEditor,
                       "A foliage type of the mesh {Mesh} could not be made "
                       "({Error})",
                       mesh, ErrorCodeName(done.Error()));
            NotifyFailure(FoliageEditNoticeKind::TypeNotCreated);
        }
    }

    if (!made.IsEmpty() && browsing != nullptr) {
        (void)browsing->ShowAssets(static_cast<const Array<AssetId>&>(made).View());
    }
}

Result<void> FoliageAssetRegistration::BeginNaming(const AssetId& mesh, StringView folder,
                                                   StringView name,
                                                   editor::ShellAssetBrowsing& browsing) noexcept {
    auto begun = browsing.BeginCreate(
        {.folder = folder,
         .name = name,
         .type = FoliageTypeClassOf(FoliageTypeKind::StaticMesh),
         .create = editor::AssetCreator::CreateLambda(
             [this, mesh](const editor::AssetCreateArgs& args) noexcept {
                 return Create({.path = args.path, .mesh = mesh, .choice = args.choice});
             })});
    if (!begun) {
        return Result<void>::Failure(begun.Error());
    }

    naming_ = Move(begun.Value());
    return Result<void>::Success();
}

Result<AssetId> FoliageAssetRegistration::Create(const FoliageTypeCreateArgs& args) noexcept {
    editor::EditorAssetSession* const session = extensions_->AssetSession();
    auto made = session != nullptr && session->IsOpen()
                    ? CreateFoliageType(*session, args)
                    : Result<AssetId>::Failure(ErrorCode::NotReady);
    if (!made) {
        NotifyFailure(FoliageEditNoticeKind::TypeNotCreated);
    }

    return made;
}

Result<AssetId>
FoliageAssetRegistration::CreateSpawner(const editor::AssetCreateArgs& args) noexcept {
    editor::EditorAssetSession* const session = extensions_->AssetSession();
    editor::AssetOperationReport report(FoliageAllocator());
    const auto created = session != nullptr && session->IsOpen()
                             ? session->CreateAsset(args.path, ObjectTypeIdOf<FoliageSpawner>(), {},
                                                    report, args.choice)
                             : Result<void>::Failure(ErrorCode::NotReady);
    if (!created) {
        Log::Error(LogFoliageEditor, "'{Path}' could not be created ({Error}, {Diagnostic})",
                   args.path, ErrorCodeName(created.Error()),
                   AssetDiagnosticName(report.diagnostic.code));
        NotifyFailure(FoliageEditNoticeKind::SpawnerNotCreated);
        return Result<AssetId>::Failure(created.Error());
    }

    return Result<AssetId>::Success(report.id);
}

void FoliageAssetRegistration::NotifyFailure(FoliageEditNoticeKind kind) noexcept {
    if (notifications_ != nullptr) {
        // 띄우지 못하면 Add가 까닭을 남긴다.
        (void)notifications_->Add(MakeFoliageNotification({.kind = kind}, *notifications_));
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
