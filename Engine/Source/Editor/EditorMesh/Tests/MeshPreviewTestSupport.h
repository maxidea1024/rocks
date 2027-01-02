#pragma once

#include "../Private/MeshEditorCVars.h"
#include "../Private/MeshEditorWindow.h"
#include "../Private/Preview/MeshPreview.h"
#include "MeshDetailsTestSupport.h"
#include "MeshEditorWindowTestSupport.h"

#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Rendering/PreviewWorldHost.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorViewport/EditorPreviewViewport.h>

#include <Config/ConfigContext.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/World.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.generated.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldIntegration/WorldIntegrationSettings.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// 메시 편집기 미리보기 시험들이 함께 쓰는 재료다: 가짜 World 서비스, 설정 문맥, 창 하나, 로드된
// 스킨 메시.
namespace mesh_preview_test {

using namespace rocks;
using namespace mesh_details_test;
using editor::EditorPreviewViewport;
using editor::MeshEditorWindow;
using mesh_editor_window_test::EmptyDetails;

// 타입을 등록하고 미리보기 World를 만드는 가짜 셸 서비스다. 갱신은 더한 차례로 부른다.
struct PreviewWorlds final : editor::PreviewWorldHost {
    PreviewWorlds() noexcept : types(allocator), modules(types, allocator), clients(allocator) {
        registered =
            RegisterWorldTypes(modules).IsOk() && RegisterWorldIntegrationTypes(modules).IsOk();
    }

    ~PreviewWorlds() {
        CHECK(clients.IsEmpty());
        CHECK(modules.Unregister().IsOk());
    }

    bool IsReady() const noexcept override {
        return ready;
    }

    Result<UniquePtr<World>> MakeWorld(StringView name) noexcept override {
        WorldDesc desc;
        desc.name = name;
        desc.kind = WorldKind::Preview;
        desc.context = {0x4D45534850524556ull, ++made};
        const WorldSubsystemType subsystems[] = {RenderSceneSubsystem::Type(),
                                                 PhysicsWorldSubsystem::Type()};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, physics ? 2 : 1);
        desc.objects.names = names;
        auto world = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (world) {
            if (auto initialized = world.Value()->Initialize(); !initialized) {
                return Result<UniquePtr<World>>::Failure(initialized.Error());
            }

            last = world.Value().Get();
        }

        return world;
    }

    Result<void> AddFrameClient(editor::PreviewWorldFrameClient& added) noexcept override {
        return clients.Size() == clientLimit ? Result<void>::Failure(ErrorCode::OutOfMemory)
                                             : clients.TryPushBack(&added);
    }

    void RemoveFrameClient(editor::PreviewWorldFrameClient& removed) noexcept override {
        for (usize index = 0; index < clients.Size(); ++index) {
            if (clients[index] == &removed) {
                CHECK(clients.TryRemoveAt(index));
                return;
            }
        }
    }

    void Frame(double seconds = 0.1) noexcept {
        for (editor::PreviewWorldFrameClient* client : clients) {
            client->UpdateFrame(seconds);
        }
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    Array<editor::PreviewWorldFrameClient*> clients;
    // 마지막으로 만든 World다(장면이 쥔다).
    World* last = nullptr;
    uint64 made = 0;
    usize clientLimit = 8;
    bool registered = false;
    bool ready = true;
    // World의 이름 pool이다(없으면 이름을 쓰지 못한다).
    NamePool* names = nullptr;
    // World에 물리 장면을 둔다(천을 돌리는 시험).
    bool physics = false;
};

// 스킨 메시가 LOD를 고를 때 읽는 CVar의 설정 문맥이다.
struct PreviewConfig {
    explicit PreviewConfig(PreviewWorlds& worlds) noexcept
        : names(worlds.allocator),
          objects(worlds.allocator, worlds.types, {0x4D45534843464721ull, 1}, Named(names)) {
        ready = names.Initialize(NamePoolConfig{}).IsOk();
        config::ConfigContextOptions options;
        options.releaseRules = false;
        auto created = UniquePtr<config::ConfigContext>::TryMake(worlds.allocator, worlds.allocator,
                                                                 objects, options);
        ready = ready && created.IsOk();
        if (created) {
            context = Move(created.Value());
            ready = ready && context->Initialize().IsOk() &&
                    RegisterWorldIntegrationSettings(*context).IsOk() &&
                    editor::RegisterMeshEditorCVars(*context).IsOk() && context->Sync().IsOk();
        }
    }

    ~PreviewConfig() {
        context.Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }

    static RegistryOptions Named(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> context;
    bool ready = false;
};

// 진짜 Inspector 세부를 만드는 공장이다(Inspector 모듈의 공장과 같은 차례). 창보다 오래 산다.
struct InspectorDetails {
    explicit InspectorDetails(Allocator& allocator) noexcept : editors(allocator) {
        ready = editor::RegisterDefaultValueEditors(editors).IsOk();
    }

    editor::AssetDetailsExtension Extension() noexcept {
        return {.make = editor::AssetDetailsFactory::CreateLambda(
                    [this](const editor::AssetDetailsArgs& args) noexcept { return Make(args); }),
                .lease = {}};
    }

    Result<editor::AssetDetailsContent> Make(const editor::AssetDetailsArgs& args) noexcept {
        using ContentResult = Result<editor::AssetDetailsContent>;
        auto made = SharedPtr<InspectorView>::TryMake(*args.allocator, *args.allocator, args.shaper,
                                                      ui::Platform{});
        if (!made) {
            return ContentResult::Failure(made.Error());
        }

        const SharedPtr<InspectorView> view = made.Value();
        const ObjectHandle objects[] = {args.object};
        auto shown =
            view->Initialize({.editors = &editors, .instanceLayouts = args.instanceLayouts});
        if (shown) {
            view->SetAssetContext({.assets = args.assets});
            shown = view->SetTargets(
                {.document = args.document, .commands = args.commands, .objects = objects});
        }

        if (!shown) {
            return ContentResult::Failure(shown.Error());
        }

        editor::AssetDetailsContent content;
        content.element = SharedPtr<ui::Element>(view);
        content.release =
            Delegate<void()>::CreateLambda([view]() noexcept { CHECK(view->SetTargets({})); });
        return ContentResult::Success(Move(content));
    }

    InspectorValueEditors editors;
    bool ready = false;
};

// 창 하나다. inspector가 없으면 세부는 빈 요소다. commands가 없으면 viewport 명령도 없다. notices는
// 알림을 받을 창이다. menus가 없으면 viewport에 툴바가 없다.
struct PreviewWindow {
    PreviewWindow(Scene& scene, MeshEditorKind kind, editor::PreviewWorldHost* worlds,
                  editor::EditorCommands* commands = nullptr, InspectorDetails* inspector = nullptr,
                  editor::AssetEditorWindow* notices = nullptr,
                  editor::MenuRegistry* menus = nullptr,
                  const editor::MeshEditorExtensionRegistry* meshExtensions = nullptr) noexcept
        : extensions(scene.allocator) {
        auto details = extensions.RegisterAssetDetails(
            inspector != nullptr ? inspector->Extension() : EmptyDetails(scene.allocator));
        auto made = SharedPtr<MeshEditorWindow>::TryMake(scene.allocator, scene.allocator);
        if (!details || !made) {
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
        args.preview.worlds = worlds;
        args.preview.commands = commands;
        args.preview.menus = menus;
        args.window = notices;
        if (made.Value()->Build({.kind = kind,
                                 .editor = &args,
                                 .extensions = &extensions,
                                 .meshExtensions = meshExtensions})) {
            window = Move(made.Value());
        }
    }

    ~PreviewWindow() noexcept {
        if (window) {
            window->Release();
        }
    }

    EditorPreviewViewport* Viewport() noexcept {
        return ui::ElementCast<EditorPreviewViewport>(window->Viewport().Get());
    }

    editor::ShellExtensions extensions;
    editor::ShellExtensionToken token;
    SharedPtr<MeshEditorWindow> window;
};

// 미리보기 world의 스킨 메시 하나에 edit를 부른다. 스킨 메시가 하나가 아니면 거짓이다.
template <class Edit>
bool EditSkinnedMesh(World& world, Edit&& edit) noexcept {
    uint32 found = 0;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        auto component =
            world.With<SkeletalMeshActor>(actor, [](SkeletalMeshActor& value) noexcept {
                return value.SkeletalMeshComponentHandle();
            });
        if (component) {
            CHECK(world.With<SkeletalMeshComponent>(component.Value(), edit));
            ++found;
        }
    });
    return found == 1;
}

// 미리보기 world의 스킨 메시 하나에 로드 사본 shared를 넣는다.
inline bool GiveSkinnedMesh(World& world,
                            const SharedPtr<const SkinnedMeshShared>& shared) noexcept {
    return EditSkinnedMesh(world, [&shared](SkeletalMeshComponent& value) noexcept {
        CHECK(value.ApplyLoadedSkinnedMesh(value.GetSkinnedAsset().asset, shared));
    });
}

// 시험의 World에는 렌더 연결이 없다. 렌더 장면이 화면 크기로 lod를 고른 것처럼 알린다.
inline bool SelectSkinnedLod(World& world, int32 lod) noexcept {
    return EditSkinnedMesh(world, [lod](SkeletalMeshComponent& value) noexcept {
        value.SetDesiredLodFromRender(lod);
    });
}

// 스킨 메시 미리보기에 LOD가 count개인 로드 사본을 넣는다(본 없음 — LOD 고르기만 본다).
inline bool GiveSkinnedLods(World& world, Allocator& allocator, uint32 count, int32 minimumLod = 0,
                            double radius = 0.0) noexcept {
    auto made = SharedPtr<SkinnedMeshShared>::TryMake(allocator, allocator);
    if (!made) {
        return false;
    }

    made.Value()->generation = 1;
    made.Value()->meshMinLod = minimumLod;
    made.Value()->bounds.boxExtent = Vec3d::Splat(radius * 0.5);
    made.Value()->bounds.sphereRadius = radius;
    for (uint32 lod = 0; lod < count; ++lod) {
        SkinnedMeshLodInfo info(allocator);
        info.hasData = true;
        if (!made.Value()->lods.TryPushBack(Move(info))) {
            return false;
        }
    }

    return GiveSkinnedMesh(world, SharedPtr<const SkinnedMeshShared>(Move(made.Value())));
}

} // namespace mesh_preview_test
