#include "FoliageTypeAdder.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"
#include "../Mode/FoliageEditorMode.h"
#include "FoliageAssetEntry.h"
#include "FoliagePanelLink.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/AssetEditing/AssetNameChoice.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorFramework/Shell/PathPickerMode.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellPathDialogArgs.h>
#include <Foliage/FoliageTypeActor.generated.h>
#include <Foliage/FoliageTypeActor.h>
#include <Foliage/FoliageTypeStaticMesh.generated.h>
#include <Foliage/FoliageTypeStaticMesh.h>
#include <Localization/Loc.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/NativeClass.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

namespace {

constexpr TextLiteral SaveTypeTitle = Loc("Foliage.Add.SaveTitle", "Create Foliage Type");
constexpr TextLiteral SaveTypesTitle =
    Loc("Foliage.Add.SaveSeveralTitle", "Choose a Folder for the Foliage Types");

// 새 타입의 처음 자리다. 엔진 폴더의 메시는 그 옆에 둘 수 없다.
constexpr StringView NewTypeFolder = "/Game";
constexpr StringView EngineFolder = "/Engine/";
constexpr StringView NewMeshTypeName = "NewFoliageType";
constexpr StringView NewActorTypeName = "NewActorFoliageType";
constexpr StringView MeshTypeSuffix = "_FoliageType";

bool IsFoliageTypeClass(const TypeId& type) noexcept {
    return type == ObjectTypeIdOf<FoliageTypeStaticMesh>() ||
           type == ObjectTypeIdOf<FoliageTypeActor>();
}

bool IsMeshClass(const TypeId& type) noexcept {
    return type == ObjectTypeIdOf<StaticMesh>();
}

} // namespace

FoliageTypeAdder::FoliageTypeAdder(const FoliagePaletteServices& services,
                                   SharedPtr<FoliagePanelLink> link) noexcept
    : services_(services), link_(Move(link)) {
}

bool FoliageTypeAdder::CanEdit() const noexcept {
    return link_->mode != nullptr && link_->mode->CanUse(FoliageToolKind::Paint);
}

bool FoliageTypeAdder::CanAdd(Span<const editor::AssetDragItem> items) const noexcept {
    for (const editor::AssetDragItem& item : items) {
        if (IsFoliageTypeClass(item.type) || IsMeshClass(item.type)) {
            return CanEdit();
        }
    }

    return false;
}

void FoliageTypeAdder::Fail(ErrorCode error) noexcept {
    Log::Warning(LogFoliageEditor, "The foliage type could not be added: {Error}",
                 ErrorCodeName(error));
    if (link_->mode != nullptr) {
        link_->mode->Notify({.kind = FoliageEditNoticeKind::EditFailed});
    }
}

// --- 있는 것을 더하기

void FoliageTypeAdder::Add(Span<const AssetId> assets) noexcept {
    if (!CanEdit()) {
        return;
    }

    link_->mode->Session().EndPress();
    Array<AssetId> types(FoliageAllocator());
    Array<AssetId> listed(FoliageAllocator());
    meshes_.Clear();
    if (auto sorted = Sort(assets, types, listed); !sorted) {
        Fail(sorted.Error());
        return;
    }

    if (!types.IsEmpty() && !AddToPalette(types.View())) {
        meshes_.Clear();
        return;
    }

    if (!types.TryAppend(listed)) {
        types.Clear();
    }

    if (!types.IsEmpty()) {
        onAdded_.ExecuteIfBound(static_cast<const Array<AssetId>&>(types).View());
    }

    if (!meshes_.IsEmpty()) {
        AskForMeshTypes();
    }
}

Result<void> FoliageTypeAdder::Sort(Span<const AssetId> assets, Array<AssetId>& types,
                                    Array<AssetId>& listed) noexcept {
    for (const AssetId& asset : assets) {
        const AssetIndexEntry* const entry = FindFoliageAsset(services_.assets, asset);
        const TypeId assetClass = entry != nullptr ? entry->type : TypeId{};
        Array<AssetId>* target = IsFoliageTypeClass(assetClass) ? &types : nullptr;
        AssetId added = asset;
        if (IsMeshClass(assetClass)) {
            const AssetId existing = FindTypeOf(asset);
            target = existing.IsNull() ? &meshes_ : &listed;
            added = existing.IsNull() ? asset : existing;
        }

        if (target != nullptr) {
            if (auto kept = target->TryPushBack(added); !kept) {
                return kept;
            }
        }
    }

    return Result<void>::Success();
}

AssetId FoliageTypeAdder::FindTypeOf(const AssetId& mesh) noexcept {
    const FoliageToolTypes& types = link_->mode->Session().Types();
    for (usize index = 0; index < types.Count(); ++index) {
        const FoliageToolType& type = types.At(index);
        if (!type.isActor && MeshOf(type.type.asset) == mesh) {
            return type.type.asset;
        }
    }

    return {};
}

AssetId FoliageTypeAdder::MeshOf(const AssetId& type) noexcept {
    EditorPackageSet& packages = services_.assets->Packages();
    FoliagePackageTypeOpener opener(packages);
    const auto source = opener.Open(type);
    if (!source) {
        return {};
    }

    AssetId found;
    (void)WithOpenFoliageType<FoliageTypeStaticMesh>(
        source.Value(), [&](const FoliageTypeStaticMesh& value) noexcept {
            const auto package =
                packages.Registry().GetOutermost(packages.Access(), value.mesh.Handle());
            const EditorPackageInfo* const info =
                package ? packages.FindByPackage(package.Value()) : nullptr;
            found = info != nullptr ? info->id : AssetId{};
            return Result<void>::Success();
        });
    return found;
}

bool FoliageTypeAdder::AddToPalette(Span<const AssetId> types) noexcept {
    Array<SoftObjectRef<FoliageType>> references(FoliageAllocator());
    for (const AssetId& type : types) {
        SoftObjectRef<FoliageType> reference(FoliageAllocator());
        auto kept = reference.TryAssign(type, StringView());
        if (kept) {
            kept = references.TryPushBack(Move(reference));
        }

        if (!kept) {
            Fail(kept.Error());
            return false;
        }
    }

    // 하지 못한 까닭은 이 안에서 알린다.
    return link_->mode->Session().Palette().Add(references.View());
}

// --- 새로 만들기

bool FoliageTypeAdder::CanCreate() const noexcept {
    const bool canAsk = askPath_.IsBound() ||
                        (services_.browsing != nullptr && services_.browsing->CanOpenPathDialog());
    return CanEdit() && owner_ != nullptr && services_.assets != nullptr && canAsk;
}

Result<void> FoliageTypeAdder::OpenNameDialog(const Text& title, StringView folder, StringView name,
                                              Delegate<void(StringView)>&& accept) noexcept {
    if (!CanCreate()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (askPath_.IsBound()) {
        return askPath_.Execute(title, folder, name, Move(accept));
    }

    return services_.browsing->OpenPathDialog(*owner_,
                                              {.title = title.Clone(),
                                               .mode = name.IsEmpty()
                                                           ? editor::PathPickerMode::Folder
                                                           : editor::PathPickerMode::AssetName,
                                               .defaultFolder = folder,
                                               .defaultName = name},
                                              Move(accept));
}

void FoliageTypeAdder::AskForMeshTypes() noexcept {
    const AssetIndexEntry* const first = FindFoliageAsset(services_.assets, meshes_[0]);
    const StringView path = first != nullptr ? first->path.View() : StringView();
    const StringView folder =
        path.IsEmpty() || path.StartsWith(EngineFolder) ? NewTypeFolder : FoliageAssetFolder(path);
    const bool isSingle = meshes_.Size() == 1;
    StringBuilder<128> name(FoliageAllocator());
    auto asked = Result<void>::Success();
    if (isSingle) {
        asked = name.TryAppend(FoliageAssetName(path));
        asked = asked ? name.TryAppend(MeshTypeSuffix) : Move(asked);
    }

    if (asked) {
        asked = OpenNameDialog(Text(isSingle ? SaveTypeTitle : SaveTypesTitle), folder, name.View(),
                               Delegate<void(StringView)>::CreateWeak(
                                   SharedFromThis(), &FoliageTypeAdder::CreateMeshTypes));
    }

    if (!asked) {
        meshes_.Clear();
        Fail(asked.Error());
    }
}

void FoliageTypeAdder::CreateMeshTypes(StringView path) noexcept {
    const Array<AssetId> meshes = Move(meshes_);
    meshes_ = Array<AssetId>(FoliageAllocator());
    if (!CanEdit()) {
        return;
    }

    Array<AssetId> created(FoliageAllocator());
    const bool isSingle = meshes.Size() == 1;
    for (const AssetId& mesh : meshes) {
        StringBuilder<256> name(FoliageAllocator());
        auto named = name.TryAppend(path);
        const AssetIndexEntry* const entry = FindFoliageAsset(services_.assets, mesh);
        if (!isSingle && named && entry != nullptr) {
            named = name.TryAppend("/");
            named = named ? name.TryAppend(FoliageAssetName(entry->path.View())) : Move(named);
            named = named ? name.TryAppend(MeshTypeSuffix) : Move(named);
        }

        // 그사이 지운 메시는 지나간다.
        if (entry == nullptr) {
            continue;
        }

        const auto made = named ? CreateType(name.View(), NewType::StaticMesh, mesh, isSingle)
                                : Result<AssetId>::Failure(named.Error());
        if (!made || !created.TryPushBack(made.Value())) {
            link_->mode->Notify({.kind = FoliageEditNoticeKind::TypeNotCreated});
            break;
        }
    }

    const Array<AssetId>& types = created;
    if (!types.IsEmpty() && AddToPalette(types.View())) {
        onAdded_.ExecuteIfBound(types.View());
    }
}

void FoliageTypeAdder::CreateNew(NewType kind) noexcept {
    const auto create = [weak = WeakFromThis(), kind](StringView path) noexcept {
        const SharedPtr<FoliageTypeAdder> self = weak.Lock();
        if (!self || !self->CanEdit()) {
            return;
        }

        const auto made = self->CreateType(path, kind, {}, true);
        if (!made) {
            self->link_->mode->Notify({.kind = FoliageEditNoticeKind::TypeNotCreated});
            return;
        }

        const AssetId type = made.Value();
        if (self->AddToPalette(Span<const AssetId>(&type, 1))) {
            self->onAdded_.ExecuteIfBound(Span<const AssetId>(&type, 1));
        }
    };
    auto asked = OpenNameDialog(Text(SaveTypeTitle), NewTypeFolder,
                                kind == NewType::Actor ? NewActorTypeName : NewMeshTypeName,
                                Delegate<void(StringView)>::CreateLambda(create));
    if (!asked) {
        Fail(asked.Error());
    }
}

Result<AssetId> FoliageTypeAdder::CreateType(StringView path, NewType kind, const AssetId& mesh,
                                             bool isExact) noexcept {
    EditorPackageSet& packages = services_.assets->Packages();
    ObjectHandle source;
    if (!mesh.IsNull()) {
        // 만드는 동안에는 다른 패키지를 열 수 없다.
        const auto package = packages.Open(mesh);
        const auto object = package ? packages.Registry().FindChild(packages.Access(),
                                                                    package.Value(), StringView())
                                    : Result<ObjectHandle>::Failure(package.Error());
        if (!object) {
            Log::Error(LogFoliageEditor, "'{Path}' could not open its mesh {Mesh} ({Error})", path,
                       mesh, ErrorCodeName(object.Error()));
            return Result<AssetId>::Failure(object.Error());
        }

        source = object.Value();
    }

    const auto fill = [source](const editor::AssetCreateInitArgs& args) noexcept -> Result<void> {
        if (source.IsNull()) {
            return Result<void>::Success();
        }

        ObjectRegistry& registry = args.packages.Registry();
        const ObjectAccessContext access = args.packages.Access();
        return editor::WriteObject<FoliageTypeStaticMesh>(
            registry, access, args.object, [&](FoliageTypeStaticMesh& type) noexcept {
                return registry.SetReference(access, args.object, type.mesh, source);
            });
    };
    editor::AssetOperationReport report(FoliageAllocator());
    const auto created = services_.assets->CreateAsset(
        path,
        kind == NewType::Actor ? ObjectTypeIdOf<FoliageTypeActor>()
                               : ObjectTypeIdOf<FoliageTypeStaticMesh>(),
        editor::AssetCreateInitializer::CreateLambda(fill), report,
        isExact ? editor::AssetNameChoice::Exact : editor::AssetNameChoice::FirstFree);
    if (!created) {
        Log::Error(LogFoliageEditor, "'{Path}' could not be created ({Error}, {Diagnostic})", path,
                   ErrorCodeName(created.Error()), AssetDiagnosticName(report.diagnostic.code));
        return Result<AssetId>::Failure(created.Error());
    }

    return Result<AssetId>::Success(report.id);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
