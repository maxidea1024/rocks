#pragma once

#include "../../SettingsEditor/Tests/SettingsSectionTestSupport.h"
#include "../Private/Clothing/ClothingTab.h"
#include "../Private/MeshEditorCVars.h"
#include "../Private/MeshSettingsServices.h"
#include "../Private/MeshEditorCommands.h"
#include "../Private/MeshEditorWindow.h"
#include "MeshClothTestSupport.h"
#include "MeshEditorWindowTestSupport.h"

#include <Config/ConfigContext.h>
#include <Config/ConfigLoader.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Text/NamePool.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorMesh/ClothEditSettings.generated.h>
#include <EditorMesh/ClothEditSettings.h>
#include <EditorMesh/ClothPaintSettings.generated.h>
#include <EditorMesh/ClothPaintSettings.h>
#include <EditorMesh/EditorMesh.module.generated.h>
#include <EditorMesh/MeshEditorIds.h>
#include <EditorMesh/SkeletonViewSettings.generated.h>
#include <EditorMesh/SkeletonViewSettings.h>
#include <Inspector/InspectorModuleApi.h>
#include <Inspector/InspectorValueEditors.h>
#include <Object/ObjectRegistry.h>
#include <SettingsEditor/SettingsEditor.module.generated.h>
#include <SettingsEditor/SettingsEditorModuleApi.h>
#include <UiFramework/Application/Commands.h>

// 천 칠하기 설정과 스킨 메시 창을 여는 시험 재료다(Docs/Design/MeshEditor 14.6·14.8절 —
// MeshClothPaintTests.cpp·MeshClothPaintInputTests.cpp).
namespace mesh_cloth_paint_window_test {

using namespace mesh_cloth_test;
using editor::ClothPaintSettings;
using editor::MeshEditorKind;
using editor::MeshEditorWindow;
using settings_section_test::SectionSessions;

inline Result<void> RegisterPaintTypes(ModuleRegistration& registration,
                                       const ModuleLease&) noexcept {
    if (auto mesh = generated::EditorMesh::RegisterModuleTypes(registration); !mesh) {
        return mesh;
    }

    return generated::SettingsEditor::RegisterModuleTypes(registration);
}

inline const ModuleEntry& PaintSettingsEntry() noexcept {
    static constexpr ModuleEntry entry = []() constexpr noexcept {
        ModuleEntry made = ::rocks::detail::MakeModuleEntry<::rocks::DefaultModuleImplementation>(
            "ClothPaintProbe");
        made.registerTypes = &RegisterPaintTypes;
        return made;
    }();
    return entry;
}

inline constexpr ModuleTableRow PaintSettingsRows[] = {
    {"ClothPaintProbe", &PaintSettingsEntry, nullptr, 0, LoadingPhase::Default},
};

inline RegistryOptions PaintRegistryOptions(NamePool& pool) noexcept {
    RegistryOptions options;
    options.names = &pool;
    return options;
}

// 설정 문맥과 설정 세션이다. 소멸 순서: 세션 → 문맥 → Registry → 등록 → pool → 형식.
struct PaintRig {
    explicit PaintRig(const config::ConfigContextOptions& options) noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, {0x434C5054, 1}, PaintRegistryOptions(names)) {
        ready = Make(options);
    }

    ~PaintRig() noexcept {
        sessions = nullptr;
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    bool Make(const config::ConfigContextOptions& options) noexcept {
        if (!names.Initialize() || !generated::EditorMesh::RegisterModuleTypes(registration) ||
            !generated::SettingsEditor::RegisterModuleTypes(registration)) {
            return false;
        }

        auto made =
            UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects, options);
        if (!made) {
            return false;
        }

        config = Move(made.Value());
        if (!config->Initialize() || !config->RegisterSettings<ClothPaintSettings>() ||
            !config->RegisterSettings<editor::ClothEditSettings>() ||
            !config->RegisterSettings<editor::SkeletonViewSettings>() ||
            !editor::RegisterMeshEditorCVars(*config) ||
            !config::LoadConfigFiles(*config, platform::PhysicalFileSystem()) || !config->Sync()) {
            return false;
        }

        auto opened = UniquePtr<SectionSessions>::TryMake(
            allocator, allocator, ModuleTable(PaintSettingsRows), "ClothPaintProbe");
        if (!opened) {
            return false;
        }

        sessions = Move(opened.Value());
        return sessions->ready;
    }

    const ClothPaintSettings& Settings() const noexcept {
        return config->Get<ClothPaintSettings>();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> config;
    UniquePtr<SectionSessions> sessions;
    bool ready = false;
};

// rig의 설정을 고치는 설정 화면 모듈이다.
class PaintSettingsApi final : public editor::SettingsEditorModuleApi {
public:
    explicit PaintSettingsApi(PaintRig& owner) noexcept : rig_(owner) {
    }

    editor::SettingsSections& Sections() noexcept override {
        return rig_.sessions->sections;
    }

    bool CanWriteProjectSettings(const config::ConfigContext&) noexcept override {
        return false;
    }

    Result<editor::ProjectSettingWrite>
    WriteProjectSetting(config::ConfigContext&, TypeId, StringView, StringView) noexcept override {
        return Result<editor::ProjectSettingWrite>::Failure(ErrorCode::Unsupported);
    }

    Result<UniquePtr<editor::SettingsSectionEditing>>
    EditSection(config::ConfigContext& config, ModuleLoader&, TypeId type) noexcept override {
        return rig_.sessions->Edit(config, type);
    }

private:
    PaintRig& rig_;
};

// 기본 값 편집기만 있는 Inspector 모듈이다.
class PaintInspectorApi final : public editor::InspectorModuleApi {
public:
    explicit PaintInspectorApi(Allocator& allocator) noexcept
        : layouts_(allocator), editors_(allocator) {
        CHECK(editor::RegisterDefaultValueEditors(editors_));
    }

    editor::InspectorClassLayouts& ClassLayouts() noexcept override {
        return layouts_;
    }

    editor::InspectorValueEditors& ValueEditors() noexcept override {
        return editors_;
    }

private:
    editor::InspectorClassLayouts layouts_;
    editor::InspectorValueEditors editors_;
};

// 창이 칠하기 설정을 고칠 재료다.
struct PaintWindowSettings {
    explicit PaintWindowSettings(PaintRig& rig) noexcept
        : config(rig.config.Get()), modules(rig.sessions->loader.Get()), settings(rig),
          inspector(rig.allocator) {
    }

    config::ConfigContext* config = nullptr;
    ModuleLoader* modules = nullptr;
    PaintSettingsApi settings;
    PaintInspectorApi inspector;
};

// 칠하기 명령까지 있는 스킨 메시 창이다. services가 null이면 설정 모듈이 없다(칠하기 설정은 안내
// 글이다).
struct PaintWindow {
    PaintWindow(Scene& scene, MeshEditorKind kind, PaintWindowSettings* services = nullptr) noexcept
        : extensions(scene.allocator), bindings(scene.allocator) {
        auto details =
            extensions.RegisterAssetDetails(mesh_editor_window_test::EmptyDetails(scene.allocator));
        auto set = SharedPtr<ui::CommandSet>::TryMake(scene.allocator, scene.allocator);
        auto made = SharedPtr<MeshEditorWindow>::TryMake(scene.allocator, scene.allocator);
        if (!details || !set || !made || !editor::DefineMeshEditorCommands(kind, *set.Value())) {
            return;
        }

        token = Move(details.Value());
        const bool skeletal = kind == MeshEditorKind::Skeletal;
        editor::AssetEditorArgs args;
        args.details.allocator = &scene.allocator;
        args.details.document = skeletal ? scene.bodyDoc : scene.boxDoc;
        args.details.commands = &scene.commands;
        args.details.object = skeletal ? scene.body : scene.box;
        args.details.shaper = scene.shaper;
        args.details.assets = &scene.assets.session;
        args.bindings = &bindings;
        editor::MeshEditorWindowArgs built{
            .kind = kind, .editor = &args, .extensions = &extensions, .commandSet = set.Value()};
        if (services != nullptr) {
            args.preview.settings = services->config;
            built.settingsServices = {.settings = &services->settings,
                                      .inspector = &services->inspector,
                                      .modules = services->modules};
        }

        if (!made.Value()->Build(built)) {
            return;
        }

        window = Move(made.Value());
        auto commands =
            editor::MakeMeshEditorCommandList(scene.allocator, kind, set.Value(), bindings, window);
        if (commands) {
            list = Move(commands.Value());
        }
    }

    ~PaintWindow() noexcept {
        if (window) {
            window->Release();
        }
    }

    // 단추가 켜짐을 active로 보이고 글과 도움말도 그런지다.
    bool Shows(bool active) const noexcept {
        const Guid id = editor::SkeletalMeshClothPaintCommand;
        const StringView label = active ? "Deactivate Cloth Paint" : "Activate Cloth Paint";
        return window->IsClothPaintActive() == active && list->IsChecked(id) == active &&
               list->HasLiveLabel(id) && list->LabelOf(id).SourcePattern() == label;
    }

    editor::ShellExtensions extensions;
    ui::BindingManager bindings;
    editor::ShellExtensionToken token;
    SharedPtr<MeshEditorWindow> window;
    SharedPtr<ui::CommandList> list;
};

} // namespace mesh_cloth_paint_window_test
