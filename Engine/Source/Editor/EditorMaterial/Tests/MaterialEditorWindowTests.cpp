#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/MaterialEditorWindow.h"
#include "../Private/Preview/MaterialEditorPreferences.h"

#include <EditorFramework/Shell/ShellExtensions.h>

#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <GraphView/GraphVisualRegistry.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Commands.h>

// 머티리얼 편집기 창 열기 실패 시험이다(Docs/Design/MaterialEditor 5.8절 MED12, 5.10절 ME1c2c):
// 재료가 모자라면 InvalidArgument, 그래프 기반(GraphEditing·GraphCommands)이나 셸 명령 셋(Generic·
// GraphEditor)이 없으면 NotReady이고 창 내용(독 영역·캔버스·Details)을 남기지 않는다. host가 이
// 오류로 창을 만들지 않고 Error와 오류 대화상자를 띄우는 것은 host 시험(AssetEditorHost_)이 본다.
namespace material_editor_window_tests_file {

using namespace rocks;
using editor::AssetEditorArgs;
using editor::GraphVisualRegistry;
using editor::MaterialEditorPreferences;
using editor::MaterialEditorWindow;
using editor::MaterialEditorWindowArgs;
using editor::ShellExtensions;

struct WindowBench {
    // catalog가 생성 때 이름을 intern하므로 pool을 먼저 초기화한다(멤버 선언 순서).
    WindowBench() noexcept
        : names(allocator), namesReady(static_cast<bool>(names.Initialize())),
          catalog(allocator, names), extensions(allocator) {
    }

    bool Ready() noexcept {
        if (!namesReady || !catalog.Initialize()) {
            return false;
        }

        auto set = SharedPtr<ui::CommandSet>::TryMake(allocator, allocator);
        auto table = SharedPtr<GraphVisualRegistry>::TryMake(allocator, allocator);
        if (!set || !table) {
            return false;
        }

        commandSet = Move(set.Value());
        visuals = SharedPtr<const GraphVisualRegistry>(Move(table.Value()));
        return true;
    }

    MaterialEditorWindowArgs Args(const AssetEditorArgs& editor) noexcept {
        return {.editor = &editor,
                .commandSet = commandSet,
                .extensions = &extensions,
                .registry = &catalog.MutableRegistry(),
                .nodes = &catalog.Catalog(),
                .catalog = &catalog,
                .visuals = visuals,
                .preferences = &preferences};
    }

    SystemAllocator allocator;
    NamePool names;
    bool namesReady = false;
    MaterialCookCatalog catalog;
    ShellExtensions extensions;
    MaterialEditorPreferences preferences;
    SharedPtr<ui::CommandSet> commandSet;
    SharedPtr<const GraphVisualRegistry> visuals;
};

TEST(MaterialEditor_OpenFailures) {
    WindowBench bench;
    REQUIRE(bench.Ready());
    MaterialEditorWindow window(bench.allocator);

    // 재료가 모자람: 공장 인자·명령 셋·색 테이블·사용자 설정.
    CHECK(window.Build({}).Error() == ErrorCode::InvalidArgument);
    const AssetEditorArgs editor{};
    MaterialEditorWindowArgs noSet = bench.Args(editor);
    noSet.commandSet = {};
    CHECK(window.Build(noSet).Error() == ErrorCode::InvalidArgument);
    MaterialEditorWindowArgs noVisuals = bench.Args(editor);
    noVisuals.visuals = {};
    CHECK(window.Build(noVisuals).Error() == ErrorCode::InvalidArgument);
    MaterialEditorWindowArgs noCatalog = bench.Args(editor);
    noCatalog.catalog = nullptr;
    CHECK(window.Build(noCatalog).Error() == ErrorCode::InvalidArgument);
    MaterialEditorWindowArgs noNodes = bench.Args(editor);
    noNodes.nodes = nullptr;
    CHECK(window.Build(noNodes).Error() == ErrorCode::InvalidArgument);
    MaterialEditorWindowArgs noPreferences = bench.Args(editor);
    noPreferences.preferences = nullptr;
    CHECK(window.Build(noPreferences).Error() == ErrorCode::InvalidArgument);

    // 그래프 기반·셸 명령 셋이 없으면 NotReady이고 내용이 남지 않는다(MED12).
    CHECK(window.Build(bench.Args(editor)).Error() == ErrorCode::NotReady);
    CHECK(!window.Docks() && window.Canvas() == nullptr && !window.Details() && !window.Commands());
    CHECK(!window.Preview());
}

} // namespace material_editor_window_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
