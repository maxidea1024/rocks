#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/MeshEditorCommands.h"
#include "../Private/MeshEditorWindow.h"
#include "MeshDetailsTestSupport.h"

#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/AssetWindowReimport.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorMesh/MeshEditorIds.h>

#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Overlay.h>

// 메시 편집기 명령 목록 시험이다(Docs/Design/MeshEditor 10.13절 7): 두 명령이 host가 준 재임포트를
// 기록된 원본·새 파일로 부르고, 켜짐은 그 재임포트를 따른다. host가 재임포트를 주지 않았거나 내용을
// 놓았거나 창이 사라지면 꺼진다.
namespace mesh_editor_commands_tests_file {

using namespace rocks;
using namespace mesh_details_test;
using editor::AssetReimportMode;
using editor::MeshEditorKind;
using editor::MeshEditorWindow;

namespace {

// 받은 요청을 적는 재임포트 대역이다.
class CountingReimport final : public editor::AssetWindowReimport {
public:
    bool CanReimport() const noexcept override {
        return enabled;
    }

    Result<void> Request(AssetReimportMode mode) noexcept override {
        ++(mode == AssetReimportMode::Recorded ? recorded : newFile);
        return Result<void>::Success();
    }

    bool enabled = true;
    int recorded = 0;
    int newFile = 0;
};

// 세부 내용 대신 빈 요소를 주는 세부 공장이다.
editor::AssetDetailsExtension EmptyDetails(Allocator& allocator) noexcept {
    Allocator* memory = &allocator;
    return {.make = editor::AssetDetailsFactory::CreateLambda(
                [memory](const editor::AssetDetailsArgs& args) noexcept {
                    (void)args;
                    auto element = SharedPtr<ui::Overlay>::TryMake(*memory, *memory);
                    if (!element) {
                        return Result<editor::AssetDetailsContent>::Failure(element.Error());
                    }

                    editor::AssetDetailsContent content;
                    content.element = SharedPtr<ui::Element>(element.Value());
                    return Result<editor::AssetDetailsContent>::Success(Move(content));
                }),
            .lease = {}};
}

// 창 하나와 그 명령 목록이다.
struct CommandBench {
    CommandBench(Scene& scene, MeshEditorKind kind, editor::AssetWindowReimport* reimport) noexcept
        : extensions(scene.allocator), bindings(scene.allocator) {
        auto details = extensions.RegisterAssetDetails(EmptyDetails(scene.allocator));
        auto madeSet = SharedPtr<ui::CommandSet>::TryMake(scene.allocator, scene.allocator);
        auto madeWindow = SharedPtr<MeshEditorWindow>::TryMake(scene.allocator, scene.allocator);
        if (!details || !madeSet || !madeWindow ||
            !editor::DefineMeshEditorCommands(kind, *madeSet.Value())) {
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
        args.bindings = &bindings;
        args.reimport = reimport;
        if (!madeWindow.Value()->Build(
                {.kind = kind, .editor = &args, .extensions = &extensions})) {
            return;
        }

        window = Move(madeWindow.Value());
        auto made = editor::MakeMeshEditorCommandList(scene.allocator, kind, madeSet.Value(),
                                                      bindings, window);
        if (made) {
            list = Move(made.Value());
        }
    }

    editor::ShellExtensions extensions;
    ui::BindingManager bindings;
    editor::ShellExtensionToken token;
    SharedPtr<MeshEditorWindow> window;
    SharedPtr<ui::CommandList> list;
};

} // namespace

TEST(MeshEditorCommands_Reimport) {
    Scene scene;
    REQUIRE(scene.ready);
    struct Row {
        MeshEditorKind kind;
        Guid reimport;
        Guid newFile;
    };

    const Row rows[] = {
        {MeshEditorKind::Static, editor::StaticMeshReimportCommand,
         editor::StaticMeshReimportNewFileCommand},
        {MeshEditorKind::Skeletal, editor::SkeletalMeshReimportCommand,
         editor::SkeletalMeshReimportNewFileCommand},
    };
    for (const Row& row : rows) {
        CountingReimport reimport;
        CommandBench bench(scene, row.kind, &reimport);
        REQUIRE(bench.list);
        CHECK(bench.list->IsMapped(row.reimport) && bench.list->IsMapped(row.newFile) &&
              bench.list->IsEnabled(row.reimport) && bench.list->IsEnabled(row.newFile));
        CHECK(bench.list->Execute(row.reimport) && reimport.recorded == 1 && reimport.newFile == 0);
        CHECK(bench.list->Execute(row.newFile) && reimport.recorded == 1 && reimport.newFile == 1);

        reimport.enabled = false;
        CHECK(!bench.list->IsEnabled(row.reimport) && !bench.list->IsEnabled(row.newFile) &&
              !bench.list->Execute(row.reimport) && reimport.recorded == 1);

        // 내용을 놓으면 재임포트를 더 보지 않고, 창이 사라져도 목록은 꺼진 채 남는다.
        reimport.enabled = true;
        bench.window->Release();
        CHECK(!bench.list->IsEnabled(row.reimport) && !bench.list->Execute(row.newFile));
        bench.window.Reset();
        CHECK(!bench.list->IsEnabled(row.reimport) && reimport.recorded == 1 &&
              reimport.newFile == 1);
    }

    CommandBench without(scene, MeshEditorKind::Static, nullptr);
    REQUIRE(without.list);
    CHECK(!without.list->IsEnabled(editor::StaticMeshReimportCommand) &&
          !without.list->IsEnabled(editor::StaticMeshReimportNewFileCommand));
}

} // namespace mesh_editor_commands_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
