#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../../../../../Source/Editor/EditorMesh/Private/Extensions/MeshEditorExtensionRegistry.h"
#include "../../../../../../Source/Editor/EditorMesh/Tests/SkeletalMeshViewTestSupport.h"
#include "../Private/MeshModelingPreferences.h"
#include "../Private/MeshModelingWindows.h"
#include "../Private/MeshModelingWorkers.h"
#include "../Private/SkeletalMeshModeling.h"
#include "../Private/Toolbox/MeshToolAssetPanel.h"
#include "../Private/Toolbox/MeshToolOverlay.h"
#include "../Private/Toolbox/MeshToolbox.h"

#include <Core/Move.h>
#include <DynamicMesh/DynamicMesh.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionToken.h>
#include <EditorMesh/MeshEditorExtensionDesc.h>
#include <EditorMesh/MeshEditorHost.h>
#include <MeshModelingTools/MeshTool.h>
#include <MeshModelingTools/MeshToolContext.h>
#include <MeshModelingTools/MeshToolDesc.h>
#include <MeshModelingTools/MeshToolRegistry.h>
#include <MeshModelingTools/MeshToolToken.h>
#include <MeshModelingTools/Tools/OffsetToolSettings.generated.h>
#include <MeshModelingTools/Tools/OffsetToolSettings.h>
#include <MeshSource/MeshSource.h>
#include <Object/ModuleRegistration.h>
#include <TestSupport/Test.h>

// 메시 도구 화면의 시험이 함께 쓰는 재료다(Docs/Design/MeshModeling 4.4절): 진짜 스킨 메시 편집기
// 창에 확장을 붙이고, 누를 때마다 정점 0을 옮기는 가짜 도구를 켠다.
namespace skeletal_mesh_modeling_test {

using namespace skeletal_mesh_view_test;
using editor::MeshEditorHost;
using editor::MeshToolContext;
using editor::MeshToolEnd;
using editor::MeshToolToken;
using editor::SkeletalMeshModeling;

// MeshModelingTools의 타입을 등록한다.
bool RegisterToolTypes(ModuleRegistration& modules) noexcept;

// 가짜 도구와 시험이 나누는 값이다. 도구보다 오래 산다.
struct ToolProbe {
    bool hasAccept = true;
    bool canAccept = true;
    // 수락할 때 정점 0이 갈 x다.
    double x = 10.0;
    uint32 starts = 0;
    uint32 alive = 0;
};

class MovingTool final : public editor::MeshTool {
public:
    explicit MovingTool(ToolProbe& probe) noexcept : probe_(probe) {
        ++probe_.alive;
    }
    ~MovingTool() noexcept override {
        --probe_.alive;
    }

    Result<void> Start(MeshToolContext& context) noexcept override {
        ++probe_.starts;
        context_ = &context;
        return Result<void>::Success();
    }

    Result<void> Finish(MeshToolEnd end) noexcept override {
        if (end != MeshToolEnd::Accept) {
            return Result<void>::Success();
        }

        DynamicMesh mesh(context_->GetAllocator());
        if (auto copied = mesh.CopyFrom(context_->Mesh()); !copied) {
            return copied;
        }

        Vec3d place = mesh.Position(0);
        place.x = probe_.x;
        (void)mesh.SetPosition(0, place);
        return context_->Commit(Move(mesh), "Move Vertex");
    }

    bool HasAccept() const noexcept override {
        return probe_.hasAccept;
    }
    bool CanAccept() const noexcept override {
        return probe_.canAccept;
    }

private:
    ToolProbe& probe_;
    MeshToolContext* context_ = nullptr;
};

// 확장을 붙인 창 하나다. 도구는 "Move"(Deform 묶음, 설정 있음)와 "Paint"(Skin 묶음) 둘이다.
struct ModelingBench {
    explicit ModelingBench(bool startsOn = true) noexcept
        : tools(Memory()), workers(Memory()), windows(Memory()), editors(Memory()),
          registry(Memory()) {
        if (!assets.ready || !worlds.registered || !preferences.SetEditingTools(startsOn) ||
            !RegisterToolTypes(assets.scene.env.modules) ||
            !editor::RegisterDefaultValueEditors(editors) ||
            !AddTool("Move", "Deform", TypeIdOf<editor::OffsetToolSettings>(), move, moveToken) ||
            !AddTool("Paint", "Skin", {}, paint, paintToken)) {
            return;
        }

        auto added = registry.Register(
            {.name = "MeshModeling",
             .make = Delegate<Result<UniquePtr<editor::MeshEditorExtension>>(
                 Allocator&, MeshEditorHost&)>::CreateLambda([this](Allocator& allocator,
                                                                    MeshEditorHost& host) noexcept {
                 auto made = SkeletalMeshModeling::Make(allocator, host, Services());
                 if (made) {
                     modeling = static_cast<SkeletalMeshModeling*>(made.Value().Get());
                 }

                 return made;
             })});
        if (!added) {
            return;
        }

        token = Move(added.Value());
        auto made =
            UniquePtr<SectionBench>::TryMake(Memory(), assets.scene, MeshEditorKind::Skeletal,
                                             worlds, nullptr, nullptr, nullptr, &registry);
        if (made && made.Value()->ready) {
            screen = Move(made.Value());
            ready = modeling != nullptr;
        }
    }

    ~ModelingBench() noexcept {
        screen.Reset();
        token.Reset();
    }

    ModelingBench(const ModelingBench&) = delete;
    ModelingBench& operator=(const ModelingBench&) = delete;

    Allocator& Memory() noexcept {
        return assets.scene.allocator;
    }

    editor::SkeletalMeshModelingServices Services() noexcept {
        return {.tools = &tools,
                .workers = &workers,
                .preferences = &preferences,
                .windows = &windows,
                .editors = &editors};
    }

    bool AddTool(StringView id, StringView group, TypeId settings, ToolProbe& probe,
                 MeshToolToken& out) noexcept {
        editor::MeshToolDesc desc;
        desc.id = id;
        desc.displayName = Text::FromValue(id);
        desc.toolTip = Text::FromValue(id);
        desc.group = group;
        desc.settings = settings;
        desc.make = Delegate<Result<UniquePtr<editor::MeshTool>>(Allocator&)>::CreateLambda(
            [target = &probe](Allocator& allocator) noexcept {
                auto made = UniquePtr<MovingTool>::TryMake(allocator, *target);
                return made ? Result<UniquePtr<editor::MeshTool>>::Success(
                                  UniquePtr<editor::MeshTool>(Move(made.Value())))
                            : Result<UniquePtr<editor::MeshTool>>::Failure(made.Error());
            });
        auto added = tools.Register(Move(desc));
        if (added) {
            out = Move(added.Value());
        }

        return added.IsOk();
    }

    MeshEditorHost& Host() noexcept {
        return modeling->Host();
    }
    editor::MeshToolSession& Session() noexcept {
        return modeling->Editing().Session();
    }
    editor::TransactionHistory& History() noexcept {
        return Host().Document().History();
    }

    // 창의 프레임 하나를 돌고 미룬 화면을 맞춘다.
    void Frame() noexcept {
        worlds.Frame(0.1);
        modeling->Toolbox()->FlushPending();
        modeling->Overlay()->FlushPending();
    }

    // 에셋의 LOD lod 원본에서 정점 0의 x다.
    double AssetX(uint32 lod = 0) noexcept {
        MeshSource source(Memory());
        CHECK(Host().ReadLodSource(lod, source));
        return source.Positions().Size() != 0 ? static_cast<double>(source.Positions()[0].x) : -1.0;
    }

    // 편집 사본에서 정점 0의 x다.
    double CopyX() noexcept {
        return modeling->Editing().Mesh().Position(0).x;
    }

    SkeletonScene assets;
    PreviewWorlds worlds;
    ToolProbe move;
    ToolProbe paint;
    editor::MeshToolRegistry tools;
    MeshToolToken moveToken;
    MeshToolToken paintToken;
    editor::MeshModelingWorkers workers;
    editor::MeshModelingPreferences preferences;
    editor::MeshModelingWindows windows;
    editor::InspectorValueEditors editors;
    editor::MeshEditorExtensionRegistry registry;
    editor::MeshEditorExtensionToken token;
    UniquePtr<SectionBench> screen;
    SkeletalMeshModeling* modeling = nullptr;
    bool ready = false;
};

} // namespace skeletal_mesh_modeling_test

#endif // ROCKS_WITH_EDITOR_DATA
