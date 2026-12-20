#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../GraphView/Tests/GraphCanvasTestBench.h"
#include "../Private/MaterialEditorCommands.h"

#include <EditorMaterial/MaterialEditorIds.h>

#include <Core/Memory/SharedPtr.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Commands.h>

// 머티리얼 편집기 창 명령 목록 시험이다(Docs/Design/MaterialEditor 5.8절 ME1c2 세부 3·5, 5.10절
// ME1c2a): 모델이 있으면 Home이 결과 노드 하나를 골라 가운데에 두고(배율 그대로) Line·Curve가
// 모양과 체크를 바꾼다. 창 release와 같이 캔버스 모델을 떼면 모두 꺼지고 실행되지 않으며, 창이
// 닫혀 캔버스가 부서져도 목록(host 메뉴 문맥이 더 오래 쥔다)은 꺼짐·체크 없음이다. 목록은 셋 주인이
// 놓은 뒤에도 셋을 쥐고, 목록을 놓으면 셋도 놓인다.
namespace material_editor_commands_tests_file {

using namespace rocks;
using editor::GraphCanvas;
using editor::GraphWireShape;
using editor::MakeMaterialEditorCommandList;
using editor::test::CanvasBench;

constexpr Guid MaterialCommandIds[] = {editor::MaterialEditorHomeCommand,
                                       editor::MaterialEditorCurveWiresCommand,
                                       editor::MaterialEditorLineWiresCommand};

bool DefineMaterialTestCommands(ui::CommandSet& set) noexcept {
    for (const Guid id : MaterialCommandIds) {
        if (!set.Add(id, Text(Invariant("Material command")), {})) {
            return false;
        }
    }

    return true;
}

TEST(MaterialEditor_WindowCommandsOutliveTheWindow) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    Allocator& allocator = bench.env.allocator;
    auto set = SharedPtr<ui::CommandSet>::TryMake(allocator, allocator);
    REQUIRE(set);
    REQUIRE(DefineMaterialTestCommands(*set.Value()));
    // 결과 노드 종류 대신 표본에 하나뿐인 Toggle 종류를 준다.
    auto made =
        MakeMaterialEditorCommandList(allocator, set.Value(), bench.commands.bindings,
                                      WeakPtr<GraphCanvas>(bench.canvas), bench.env.typeToggle);
    REQUIRE(made);
    SharedPtr<ui::CommandList> list = made.Value();
    // 셋 주인이 놓아도 목록이 셋을 쥔다.
    const WeakPtr<ui::CommandSet> weakSet(set.Value());
    set.Value().Reset();
    REQUIRE(weakSet.Lock());
    CHECK(&list->Definitions() == weakSet.Lock().Get());
    // 빈 결과 노드 이름이나 셋이 없으면 만들지 않는다.
    CHECK(MakeMaterialEditorCommandList(allocator, weakSet.Lock(), bench.commands.bindings,
                                        WeakPtr<GraphCanvas>(bench.canvas), Name{})
              .Error() == ErrorCode::InvalidArgument);
    CHECK(MakeMaterialEditorCommandList(allocator, {}, bench.commands.bindings,
                                        WeakPtr<GraphCanvas>(bench.canvas), bench.env.typeToggle)
              .Error() == ErrorCode::InvalidArgument);

    // 모델이 있으면 켜진다: Home이 그 노드 하나를 고르고 가운데에 둔다(배율 그대로).
    for (const Guid id : MaterialCommandIds) {
        CHECK(list->IsEnabled(id));
    }

    const int32 zoom = bench.canvas->View().zoomLevel;
    REQUIRE(list->Execute(editor::MaterialEditorHomeCommand));
    REQUIRE(bench.Paint());
    REQUIRE(bench.canvas->Selection().Count() == 1);
    CHECK(*bench.canvas->Selection().begin() == nodegraph_test::SampleToggle);
    CHECK(bench.canvas->View().zoomLevel == zoom);
    const Optional<Box2<float>> bounds = bench.canvas->NodeBounds(nodegraph_test::SampleToggle);
    REQUIRE(bounds);
    CHECK((bench.canvas->View().Center(editor::test::CanvasViewport) - bounds->Center()).Length() <
          1.0f);

    // 결과 노드가 없는 그래프(ME1c2c): Home은 보기 가운데를 원점으로 옮기고(배율 그대로) 고름은
    // 그대로다(UE SetViewLocation(Zero, CurrZoomLevel)). 표본에 없는 종류 이름을 결과 노드로
    // 준다(typeUnknown은 표본 SampleUnknown 노드의 종류라 쓰지 않는다).
    const Name absentType = bench.env.Intern("Test.NoResultNode");
    REQUIRE(!absentType.IsNone());
    REQUIRE(editor::GoMaterialEditorHome(*bench.canvas, absentType));
    REQUIRE(bench.Paint());
    CHECK(bench.canvas->View().Center(editor::test::CanvasViewport).Length() < 1.0f);
    CHECK(bench.canvas->View().zoomLevel == zoom);
    CHECK(bench.canvas->Selection().Count() == 1);

    REQUIRE(list->Execute(editor::MaterialEditorLineWiresCommand));
    CHECK(bench.canvas->WireShape() == GraphWireShape::Line);
    CHECK(list->IsChecked(editor::MaterialEditorLineWiresCommand));
    CHECK(!list->IsChecked(editor::MaterialEditorCurveWiresCommand));
    REQUIRE(list->Execute(editor::MaterialEditorCurveWiresCommand));
    CHECK(bench.canvas->WireShape() == GraphWireShape::Curve);
    CHECK(list->IsChecked(editor::MaterialEditorCurveWiresCommand));

    // 창 release처럼 모델을 떼면 꺼지고 실행되지 않는다(모양은 그대로).
    REQUIRE(bench.canvas->SetModel({}));
    for (const Guid id : MaterialCommandIds) {
        CHECK(!list->IsEnabled(id));
    }

    CHECK(!list->Execute(editor::MaterialEditorLineWiresCommand));
    CHECK(bench.canvas->WireShape() == GraphWireShape::Curve);
    CHECK(!list->Execute(editor::MaterialEditorHomeCommand));

    // 창이 닫혀 캔버스가 부서져도 목록은 꺼짐·체크 없음이다.
    const WeakPtr<GraphCanvas> weakCanvas(bench.canvas);
    bench.app.SetRoot({});
    bench.root.Reset();
    bench.canvas.Reset();
    REQUIRE(!weakCanvas.Lock());
    for (const Guid id : MaterialCommandIds) {
        CHECK(!list->IsEnabled(id));
        CHECK(!list->IsChecked(id));
        CHECK(!list->Execute(id));
    }

    // 목록을 놓으면 셋도 놓인다.
    list.Reset();
    made.Value().Reset();
    CHECK(!weakSet.Lock());
}

} // namespace material_editor_commands_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
