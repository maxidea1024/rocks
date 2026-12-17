#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorRegistration.h"

#include "EditorMaterialLog.h"
#include "MaterialEditorWindow.h"

#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/AssetPreSaveExtension.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorMaterial/MaterialEditorIds.h>

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <Localization/Loc.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/ThemeColors.h>

namespace rocks::editor {

namespace {

// Material 종류다(셸 표에서 옮겨 왔다 — 같은 Loc 키·아이콘·색·분류, 5.8절 Startup 1).
constexpr TextLiteral MaterialKindText = Loc("AssetKind.Material", "Material");
constexpr ui::VectorImageKey MaterialKindIcon =
    ui::VectorImageKey::FromPath("AssetBrowser/Material");
// 편집기 표시 이름이다(UE FMaterialEditor::GetBaseToolkitName "Material Editor").
constexpr TextLiteral MaterialEditorDisplayText = Loc("MaterialEditor.Name", "Material Editor");
// 첫 창 크기와 배치 판이다(5.8절 Startup 2 — UE FallbackWindowSize 1000×600).
constexpr uint32 MaterialEditorWindowWidth = 1000;
constexpr uint32 MaterialEditorWindowHeight = 600;
constexpr uint32 MaterialEditorLayoutVersion = 1;

} // namespace

MaterialEditorRegistration::MaterialEditorRegistration(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

MaterialEditorRegistration::~MaterialEditorRegistration() noexcept {
    Release();
}

Result<void> MaterialEditorRegistration::Register(const Shell& shell, ModuleLease lease) noexcept {
    if (IsRegistered()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const TypeId material = ObjectTypeIdOf<Material>();
    auto kind = shell.kinds.Register({.type = material,
                                      .displayName = Text(MaterialKindText),
                                      .icon = MaterialKindIcon,
                                      .tint = ui::ThemeSlot::AccentGreen,
                                      .categories = AssetCategoryBit(AssetCategory::Material),
                                      .open = {},
                                      .create = {},
                                      .lease = lease});
    if (!kind) {
        Log::Error(LogEditorMaterial, "The Material asset kind could not be registered ({Error})",
                   ErrorCodeName(kind.Error()));
        return Result<void>::Failure(kind.Error());
    }

    MaterialEditorRegistration* self = this;
    auto editor = shell.extensions.RegisterAssetEditor(
        material, {.name = MaterialEditorName,
                   .displayName = Text(MaterialEditorDisplayText),
                   .make = AssetEditorFactory::CreateLambda(
                       [self](const AssetEditorArgs& args) noexcept { return self->Make(args); }),
                   .windowWidth = MaterialEditorWindowWidth,
                   .windowHeight = MaterialEditorWindowHeight,
                   .layoutVersion = MaterialEditorLayoutVersion,
                   .lease = lease});
    if (!editor) {
        Log::Error(LogEditorMaterial, "The material editor could not be registered ({Error})",
                   ErrorCodeName(editor.Error()));
        return Result<void>::Failure(editor.Error());
    }

    auto preSave = shell.extensions.RegisterAssetPreSave(
        {.type = material,
         .hook = AssetPreSaveHook::CreateLambda([](const AssetPreSaveArgs& args) noexcept {
             return MaterialEditorRegistration::SyncReferences(args);
         }),
         .lease = lease});
    if (!preSave) {
        Log::Error(LogEditorMaterial,
                   "The material pre-save reference sync could not be registered ({Error})",
                   ErrorCodeName(preSave.Error()));
        return Result<void>::Failure(preSave.Error());
    }

    kind_ = Move(kind.Value());
    editor_ = Move(editor.Value());
    preSave_ = Move(preSave.Value());
    extensions_ = &shell.extensions;
    commands_ = &shell.commands;
    return Result<void>::Success();
}

void MaterialEditorRegistration::Release() noexcept {
    // 편집기 등록을 먼저 놓는다(host가 그 창 내용을 놓는다 — 내용은 catalog 등록부를 가리킨다).
    editor_.Reset();
    preSave_.Reset();
    kind_.Reset();
    if (catalog_) {
        // 셸이 살아 있으면 이 등록부의 그래프 세션을 닫는다(창을 닫아도 세션은 남는다 — 5.1절).
        // 셸이 끝났으면 세션은 셸 그래프 편집 기반과 함께 이미 없다(5.8절 ME1c 세부 8).
        GraphEditing* graphs = extensions_ != nullptr ? extensions_->Graphs() : nullptr;
        if (graphs != nullptr) {
            if (auto closed = graphs->CloseSessions(catalog_->Registry()); !closed) {
                Log::Error(LogEditorMaterial,
                           "The material graph sessions could not be closed ({Error}); the "
                           "material node registry is kept",
                           ErrorCodeName(closed.Error()));
                // 세션이 등록부를 가리키므로 부수지 않는다(5.5절 사용 예 — 의도한 누수다).
                (void)catalog_.Release();
            }
        }

        catalog_.Reset();
    }

    extensions_ = nullptr;
    commands_ = nullptr;
}

Result<void> MaterialEditorRegistration::SyncReferences(const AssetPreSaveArgs& args) noexcept {
    // 참조 맞춤이 연 의존 패키지는 열어 둔다(5.4절 — 닫으면 저장 경로가 다시 연다).
    uint64 opens = 0;
    EditorDependencyOpener opener(args.packages, opens);
    const MaterialCookGatherContext gather{
        .registry = &args.packages.Registry(), .access = args.packages.Access(), .opener = &opener};
    bool changed = false;
    return SyncMaterialReferences(gather, args.object, changed);
}

Result<AssetEditorContent> MaterialEditorRegistration::Make(const AssetEditorArgs& args) noexcept {
    if (auto ready = EnsureCatalog(args); !ready) {
        return Result<AssetEditorContent>::Failure(ready.Error());
    }

    auto window = SharedPtr<MaterialEditorWindow>::TryMake(allocator_, allocator_);
    if (!window) {
        return Result<AssetEditorContent>::Failure(window.Error());
    }

    const MaterialEditorWindowArgs windowArgs{
        .editor = &args,
        .extensions = extensions_,
        .registry = &catalog_->MutableRegistry(),
        .generic = commands_ != nullptr ? commands_->FindSet(GenericCommandSetName) : nullptr,
        .graphEditor =
            commands_ != nullptr ? commands_->FindSet(GraphEditorCommandSetName) : nullptr};
    if (auto built = window.Value()->Build(windowArgs); !built) {
        return Result<AssetEditorContent>::Failure(built.Error());
    }

    // 창 내용 객체는 release가 쥔다(host가 release를 부른 뒤 놓는다).
    SharedPtr<MaterialEditorWindow> kept = window.Value();
    auto release = Delegate<void()>::TryCreateLambda(
        allocator_, [kept = Move(kept)]() noexcept { kept->Release(); });
    if (!release) {
        window.Value()->Release();
        return Result<AssetEditorContent>::Failure(release.Error());
    }

    const SharedPtr<ui::DockManager>& docks = window.Value()->Docks();
    return Result<AssetEditorContent>::Success({.element = SharedPtr<ui::Element>(docks),
                                                .commands = {},
                                                .docks = docks.Get(),
                                                .release = Move(release.Value())});
}

void MaterialEditorCatalogDeleter::operator()(MaterialCookCatalog* catalog) const noexcept {
    DestroyAt(catalog);
    if (!allocator->Deallocate(catalog)) {
        platform::Fatal("The material editor catalog storage could not be released");
    }
}

Result<void> MaterialEditorRegistration::EnsureCatalog(const AssetEditorArgs& args) noexcept {
    if (catalog_) {
        return Result<void>::Success();
    }

    // 그래프 세션 Open은 결합 등록부와 에셋 Registry의 Name pool이 같기를 요구한다.
    NamePool* names = args.details.assets != nullptr
                          ? args.details.assets->Packages().Registry().Names()
                          : nullptr;
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto storage = allocator_.Allocate(sizeof(MaterialCookCatalog), alignof(MaterialCookCatalog));
    if (!storage) {
        return Result<void>::Failure(storage.Error());
    }

    UniquePtr<MaterialCookCatalog, MaterialEditorCatalogDeleter> made(
        InitializeAt<MaterialCookCatalog>(storage.Value(), allocator_, *names),
        MaterialEditorCatalogDeleter{&allocator_});
    if (auto ready = made->Initialize(); !ready) {
        Log::Error(LogEditorMaterial, "The material node catalog could not be built ({Error})",
                   ErrorCodeName(ready.Error()));
        return ready;
    }

    catalog_ = Move(made);
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
