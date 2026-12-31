#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Graph/AnimationGraphNodeActions.h"
#include "../Private/Graph/Preview/AnimationGraphPreviewParameters.h"
#include "../Private/Graph/Preview/AnimationGraphPreviewRows.h"
#include "AnimationGraphPreviewTestBench.h"
#include "InspectorRowsTestSupport.h"

#include <AnimationGraph/AnimationGraphRole.h>
#include <AnimationGraph/Nodes/AnimationTransitionRequestedProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationTransitionRequestedProperties.h>
#include <Base/InitializerList.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <NodeGraph/GraphOwnership.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SuggestionTextBox.h>
#include <WorldIntegration/Components/AnimationGraphParameterValue.h>

// 그래프 창의 Preview Parameters 탭이다(Docs/Design/AnimationGraph 23.7절): 줄의 구조, 타입마다의
// 칸, 끌기, 부르는 그래프, 전이 요청.
namespace animation_graph_preview_parameters_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;

namespace {

using inspector_rows_test_support::Enter;
using inspector_rows_test_support::HasText;
using inspector_rows_test_support::IsChecked;
using inspector_rows_test_support::Number;
using inspector_rows_test_support::Part;
using inspector_rows_test_support::Press;
using inspector_rows_test_support::ShowsAs;
using Rows = AnimationGraphPreviewRows;
using Type = AnimationValueType;

constexpr uint32 MainScope = AnimationGraphPreviewValues::MainScope;
constexpr StringView CallResultPin = "/Pose";
// 프로젝트에 없는 그래프다.
constexpr uint64 MissingGraphId = 0x7a11;
// 불린 그래프를 고치는 다른 창의 미리 보기 에셋이다.
constexpr uint64 OtherPreviewId = 0x7a12;

Vec2 CenterOf(const ui::Element& element) noexcept {
    const ui::Geometry& geometry = element.GetGeometry();
    return geometry.render.Apply(geometry.size * 0.5f);
}

struct ParametersBench : GraphPreviewBench {
    AnimationGraphPreviewParameters& Panel() const noexcept {
        return *graphWindow->PreviewParameters();
    }

    Rows& Lines() const noexcept {
        return *Panel().Rows();
    }

    Name DocumentName(StringView text) noexcept {
        auto name = assets.env.names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name{};
    }

    uint64 Key(StringView name, Type type = Type::Float, uint32 scope = MainScope) noexcept {
        return Lines().ParameterKey(scope, DocumentName(name), type);
    }

    bool Describe(uint64 key, ui::PropertyGridItem& out) const noexcept {
        return key != 0 && Lines().Describe(key, out);
    }

    // 화면이 행을 묶을 때처럼 칸을 새로 만든다. 쥐고 있는 동안 값을 따라간다.
    SharedPtr<ui::Element> Cell(uint64 key) noexcept {
        ui::PropertyGridItem item;
        if (!Describe(key, item)) {
            return {};
        }

        auto made = Lines().MakeValueElement(item, screen.allocator);
        return made ? made.Value() : SharedPtr<ui::Element>();
    }

    bool CanReset(uint64 key) const noexcept {
        ui::PropertyGridItem item;
        return Describe(key, item) && item.differsFromDefault;
    }

    bool IsNamed(uint64 key, StringView text) const noexcept {
        ui::PropertyGridItem item;
        return Describe(key, item) && ShowsAs(item.displayName.text, text);
    }

    // 문서에 파라미터 하나를 더한다.
    bool Declare(StringView name, Type type, const AnimationGraphValue& value = {}) noexcept {
        const Name declared = DocumentName(name);
        return EditGraph("parameters", [&](AnimationGraph& graph, ObjectHandle) noexcept {
            AnimationGraphParameter parameter;
            parameter.name = declared;
            parameter.type = type;
            parameter.defaultValue = value;
            return graph.parameters.TryPushBack(Move(parameter)).IsOk();
        });
    }

    // index번째 파라미터를 fn(파라미터)으로 고친다.
    template <class Fn>
    bool Redeclare(usize index, Fn&& fn) noexcept {
        return EditGraph("parameters", [&](AnimationGraph& graph, ObjectHandle) noexcept {
            if (index >= graph.parameters.Size()) {
                return false;
            }

            fn(graph.parameters[index]);
            return true;
        });
    }

    const AnimationGraphValue* Given(StringView name, Type type = Type::Float,
                                     uint32 scope = MainScope) noexcept {
        return Preview().Values().Find(DocumentName(name), type, scope);
    }

    // 이름이 label인 부르는 노드의 묶음이다. 없으면 MainScope다.
    uint32 ScopeOf(StringView label) const noexcept {
        for (const AnimationGraphPreviewGroup& group : Preview().Tree().Groups()) {
            if (group.scope != MainScope && group.label.View() == label) {
                return group.scope;
            }
        }

        return MainScope;
    }

    // 파라미터 Speed와 Angle이 있는 그래프를 부르는 창이다. 부르는 노드는 아직 이어지지 않았다.
    bool OpenCalling() noexcept {
        return ready && MakePreviewMeshes(assets) && OpenCaller() && Watch();
    }

    bool ConnectCall() noexcept {
        return Connect(call, CallResultPin, FindNode(AnimationOutputNodeKey), "Result") && Settle();
    }

    // 부르는 그래프의 문서를 고친다. fn(그래프)은 bool을 준다.
    template <class Fn>
    bool EditCalled(StringView field, Fn&& fn) noexcept {
        const AssetId shown = graphAsset;
        graphAsset = called;
        const bool edited = editing.OpenDocument(called) &&
                            EditGraph(field, [&](AnimationGraph& graph, ObjectHandle) noexcept {
                                return fn(graph);
                            });
        graphAsset = shown;
        return edited;
    }

    // 화면에 있는 행의 숫자 칸이다.
    ui::SpinBox* ShownSpin(uint64 key) const noexcept {
        ui::NumericEntryBox* const box = Part<ui::NumericEntryBox>(Panel().Grid()->RowElement(key));
        return box != nullptr ? box->Spin() : nullptr;
    }

    // at에서 눌러 끌기를 시작하고 값이 움직이게 한다. 놓지 않는다.
    bool StartDrag(Vec2 at) noexcept {
        return screen.Down(at) && screen.MoveTo(at + Vec2{DragStart, 0}) &&
               screen.MoveTo(at + Vec2{DragLength, 0});
    }

    // 이름이 name인 요청을 기다리는 노드를 그래프에 넣는다. 메뉴는 조건 그래프에만 내지만 이름은
    // 어느 그래프에서든 모은다.
    // 상태 둘을 이어 전이를 만들고 그 조건 그래프를 준다. 보이는 그래프는 그대로다. 실패하면 빈
    // id다.
    Guid MakeCondition() noexcept {
        constexpr Vec2 MachineSpot{-300, 300};
        if (!AddFromMenu("State Machine", MachineSpot) ||
            !DoubleClick(FindNode(AnimationStateMachineNodeKey)) ||
            !AddFromMenu("State", {200, 0})) {
            return {};
        }

        const Guid from = FindNode(AnimationStateNodeKey);
        // 메뉴로 만든 노드는 골라진 채다.
        if (!AddFromMenu("State", {600, 0}) || Canvas().Selection().Count() != 1) {
            return {};
        }

        const Guid to = *Canvas().Selection().begin();
        if (from == to || !Connect(from, "Out", to, "In")) {
            return {};
        }

        Guid condition{};
        const Guid transition = FindNode(AnimationStateTransitionNodeKey);
        {
            auto read = Canvas().Model()->Read();
            const nodegraph::Graph* const owned =
                read ? nodegraph::FindOwnedGraph(read.Value().Document(), transition,
                                                 static_cast<uint32>(AnimationGraphRole::Condition))
                     : nullptr;
            condition = owned != nullptr ? owned->id : Guid{};
        }

        return graphWindow->Navigator().GoToParent() && Settle() ? condition : Guid{};
    }

    // 조건 그래프 graph에 전이 요청 name을 기다리는 노드를 더한다.
    bool AddRequestNode(Guid graph, uint64 id, StringView name) noexcept {
        nodegraph::NodePropertyWriter writer(
            screen.allocator, GeneratedType<AnimationTransitionRequestedProperties>::Schema());
        if (!writer.WriteText("name", name)) {
            return false;
        }

        const auto& catalog = registration.Nodes().Documents().Catalog();
        const Name type = catalog.FindName(AnimationTransitionRequestedNodeKey);
        const AnimationNodeType* const known = catalog.Find(type);
        auto bytes = writer.Finish();
        if (!bytes || known == nullptr) {
            return false;
        }

        nodegraph::GraphNode node(screen.allocator);
        node.id = Guid{0, id};
        node.type = type;
        node.typeSchemaVersion = known->version;
        node.properties.bytes = Move(bytes.Value());
        nodegraph::NodeLayout layout(screen.allocator);
        layout.node = node.id;
        nodegraph::GraphCommandList list(screen.allocator);
        return list.AddNode(graph, node, layout) && Execute(list) && Settle();
    }

    // 부르는 그래프의 안쪽에 파라미터 Depth가 있는 그래프를 부르는 노드를 더하고, 바깥 창을 다시
    // 연다. 두 부르는 노드의 이름은 모두 "Upper"다.
    bool OpenNested() noexcept {
        if (!OpenCalling() || !ConnectCall() || !Save() || !Frame()) {
            return false;
        }

        const AssetId outer = graphAsset;
        const AssetId middle = called;
        CloseContent();
        if (!OpenMembers("/Game/Inner") || AddParameter("Depth") == 0 || !Save() || !Frame()) {
            return false;
        }

        const AssetId inner = graphAsset;
        CloseContent();
        graphAsset = middle;
        if (!Open() || !Attach() || !AddFromMenu("Call Graph", NodeSpot)) {
            return false;
        }

        call = FindNode(AnimationCallGraphNodeKey);
        if (!SetCalled(inner) || !ConnectCall() || !Save() || !Frame()) {
            return false;
        }

        CloseContent();
        graphAsset = outer;
        return Open() && Attach() && Watch() && Settle();
    }

    // 화면에 있는 요청 이름 칸에 초점을 주고 아래 화살표로 목록을 연다.
    ui::SuggestionTextBox* OpenRequestNames() noexcept {
        const SharedPtr<ui::SuggestionTextBox> box = Lines().RequestNameBox();
        const bool opened = box && screen.app.SetFocus(0, box->Box()->Editor()) &&
                            screen.Key(input::Key::Down) && Frame() && box->IsShowingSuggestions();
        return opened ? box.Get() : nullptr;
    }

    bool TypeRequest(StringView name) noexcept {
        const SharedPtr<ui::SuggestionTextBox> box = Lines().RequestNameBox();
        return box &&
               box->Box()->Editor().PerformAccessibleAction(ui::AccessibleAction::SetText,
                                                            {.text = name}) &&
               Step();
    }

    // 끌기로 보는 거리(5px)를 넘긴다.
    static constexpr float DragStart = 8.0f;
    static constexpr float DragLength = 60.0f;
};

} // namespace

// --- 줄의 구조 ---

TEST(EditorAnimation_PreviewParametersFollowTheDocument) {
    ParametersBench bench;
    REQUIRE(bench.OpenPreview());
    // 파라미터가 없으면 전이 요청만 있다.
    REQUIRE(bench.Lines().RootCount() == 1);
    CHECK(bench.Lines().RootKey(0) == Rows::RequestKey());
    CHECK(bench.Lines().ChildCount(Rows::RequestKey()) == 2);

    REQUIRE(bench.Declare("Speed", Type::Float) && bench.Declare("Aim", Type::Bool));
    const uint64 group = Rows::GroupKey(MainScope);
    REQUIRE(bench.Lines().RootCount() == 2 && bench.Lines().ChildCount(group) == 2);
    CHECK(bench.Lines().RootKey(0) == group && bench.IsNamed(group, "Parameters"));
    CHECK(bench.Panel().Grid()->IsExpanded(group));
    // 이름순이 아니라 에셋에 적힌 차례다.
    CHECK(bench.Lines().ChildKey(group, 0) == bench.Key("Speed"));
    CHECK(bench.Lines().ChildKey(group, 1) == bench.Key("Aim", Type::Bool));
    CHECK(bench.IsNamed(bench.Key("Speed"), "Speed"));

    REQUIRE(bench.Undo() && bench.Undo());
    CHECK(bench.Lines().RootCount() == 1 && bench.Key("Speed") == 0);
}

// 이름을 바꾸면 값이 따라가고, 지웠다 되살리면 돌아온다.
TEST(EditorAnimation_PreviewParametersKeepValuesOfTheDocument) {
    ParametersBench bench;
    REQUIRE(bench.OpenPreview() && bench.Declare("Speed", Type::Float));
    REQUIRE(Enter(bench.Cell(bench.Key("Speed")).Get(), 4.0));
    const Name pace = bench.DocumentName("Pace");
    REQUIRE(bench.Redeclare(
        0, [pace](AnimationGraphParameter& parameter) noexcept { parameter.name = pace; }));
    CHECK(bench.Key("Speed") == 0 && bench.CanReset(bench.Key("Pace")));
    CHECK(Number(bench.Cell(bench.Key("Pace")).Get()) == Optional<double>(4.0));
    REQUIRE(bench.Undo() && bench.Undo());
    CHECK(bench.Lines().RootCount() == 1);
    REQUIRE(bench.Redo());
    CHECK(Number(bench.Cell(bench.Key("Speed")).Get()) == Optional<double>(4.0));
}

// --- 칸 ---

TEST(EditorAnimation_PreviewParametersNumbersAndBool) {
    ParametersBench bench;
    AnimationGraphValue defaults;
    defaults.x = 2.0f;
    defaults.intValue = 7;
    defaults.boolValue = true;
    REQUIRE(bench.OpenPreview() && bench.Declare("Speed", Type::Float, defaults) &&
            bench.Declare("Count", Type::Int, defaults) &&
            bench.Declare("Aim", Type::Bool, defaults));
    const usize undos = bench.UndoCount();

    const uint64 speed = bench.Key("Speed");
    const SharedPtr<ui::Element> speedCell = bench.Cell(speed);
    REQUIRE(Number(speedCell.Get()) == Optional<double>(2.0) && !bench.CanReset(speed));
    REQUIRE(Enter(speedCell.Get(), 3.5));
    const AnimationGraphValue* given = bench.Given("Speed");
    CHECK(given != nullptr && given->x == 3.5f && bench.CanReset(speed));

    const uint64 count = bench.Key("Count", Type::Int);
    const SharedPtr<ui::Element> countCell = bench.Cell(count);
    REQUIRE(Number(countCell.Get()) == Optional<double>(7.0));
    REQUIRE(Enter(countCell.Get(), 9.0));
    given = bench.Given("Count", Type::Int);
    CHECK(given != nullptr && given->intValue == 9);

    const uint64 aim = bench.Key("Aim", Type::Bool);
    const SharedPtr<ui::Element> aimCell = bench.Cell(aim);
    REQUIRE(IsChecked(aimCell.Get()));
    REQUIRE(Press(Part<ui::CheckBox>(aimCell)));
    given = bench.Given("Aim", Type::Bool);
    CHECK(given != nullptr && !given->boolValue && !IsChecked(aimCell.Get()));

    // 되돌리면 다음 프레임에 칸이 기본값을 보인다.
    for (const uint64 key : {speed, count, aim}) {
        bench.Lines().OnResetToDefault(key);
        CHECK(!bench.CanReset(key));
    }

    REQUIRE(bench.Step());
    CHECK(Number(speedCell.Get()) == Optional<double>(2.0));
    CHECK(Number(countCell.Get()) == Optional<double>(7.0) && IsChecked(aimCell.Get()));
    // 미리 보기 값은 에셋의 편집이 아니다.
    CHECK(bench.UndoCount() == undos);
}

TEST(EditorAnimation_PreviewParametersVectorsKeepOtherAxes) {
    ParametersBench bench;
    AnimationGraphValue defaults;
    defaults.x = 1.0f;
    defaults.y = 2.0f;
    defaults.z = 3.0f;
    REQUIRE(bench.OpenPreview() && bench.Declare("Lean", Type::Vec2, defaults) &&
            bench.Declare("Look", Type::Vec3, defaults));
    const SharedPtr<ui::Element> lean = bench.Cell(bench.Key("Lean", Type::Vec2));
    CHECK(Number(lean.Get(), 1) == Optional<double>(2.0));
    CHECK(Part<ui::NumericEntryBox>(lean, 2) == nullptr);
    REQUIRE(Enter(lean.Get(), 5.0, 1));
    const AnimationGraphValue* given = bench.Given("Lean", Type::Vec2);
    CHECK(given != nullptr && given->x == 1.0f && given->y == 5.0f);

    const SharedPtr<ui::Element> look = bench.Cell(bench.Key("Look", Type::Vec3));
    REQUIRE(Enter(look.Get(), 8.0, 2));
    given = bench.Given("Look", Type::Vec3);
    CHECK(given != nullptr && given->x == 1.0f && given->y == 2.0f && given->z == 8.0f);
}

TEST(EditorAnimation_PreviewParametersNames) {
    ParametersBench bench;
    REQUIRE(bench.OpenPreview() && bench.Declare("Stance", Type::Name));
    const uint64 key = bench.Key("Stance", Type::Name);
    const SharedPtr<ui::Element> cell = bench.Cell(key);
    ui::EditableTextBox* const box = Part<ui::EditableTextBox>(cell);
    REQUIRE(box != nullptr && box->Editor().GetText() == "None");
    REQUIRE(
        box->Editor().PerformAccessibleAction(ui::AccessibleAction::SetText, {.text = " Crouch "}));
    const AnimationGraphValue* given = bench.Given("Stance", Type::Name);
    CHECK(given != nullptr && given->name == bench.DocumentName("Crouch"));
    CHECK(box->Editor().GetText() == "Crouch" && bench.CanReset(key));
    // 빈 글은 빈 이름을 준 것이다. 거둔 것과 다르다.
    REQUIRE(box->Editor().PerformAccessibleAction(ui::AccessibleAction::SetText, {.text = ""}));
    given = bench.Given("Stance", Type::Name);
    CHECK(given != nullptr && given->name.IsNone() && box->Editor().GetText() == "None");
    bench.Lines().OnResetToDefault(key);
    CHECK(bench.Given("Stance", Type::Name) == nullptr);
}

// 주지 않은 값은 문서의 기본값을 따라가고, 준 값은 그대로다.
TEST(EditorAnimation_PreviewParametersFollowDefaults) {
    ParametersBench bench;
    REQUIRE(bench.OpenPreview() && bench.Declare("Speed", Type::Float) &&
            bench.Declare("Rate", Type::Float));
    const SharedPtr<ui::Element> speed = bench.Cell(bench.Key("Speed"));
    const SharedPtr<ui::Element> rate = bench.Cell(bench.Key("Rate"));
    REQUIRE(Enter(rate.Get(), 3.0));
    const auto setDefault = [](AnimationGraphParameter& parameter) noexcept {
        parameter.defaultValue.x = 6.0f;
    };
    REQUIRE(bench.Redeclare(0, setDefault) && bench.Redeclare(1, setDefault));
    CHECK(Number(speed.Get()) == Optional<double>(6.0));
    CHECK(Number(rate.Get()) == Optional<double>(3.0));
}

// 읽기 전용 에셋도 미리 보기 값은 바꿀 수 있다.
TEST(EditorAnimation_PreviewParametersOfAReadOnlyAsset) {
    ParametersBench bench;
    REQUIRE(bench.OpenPreview() && bench.Declare("Speed", Type::Float));
    bench.editing.FindDocument(bench.graphAsset)->SetReadOnly(true);
    REQUIRE(bench.Step());
    REQUIRE(Enter(bench.Cell(bench.Key("Speed")).Get(), 3.0));
    CHECK(bench.HasGiven("Speed", 3.0f));
}

// 이름이 바뀐 뒤 늦게 확정된 칸은 옛 이름에 값을 남기지 않는다.
TEST(EditorAnimation_PreviewParametersIgnoreLateCells) {
    ParametersBench bench;
    REQUIRE(bench.OpenPreview() && bench.Declare("Stance", Type::Name) &&
            bench.Declare("Speed", Type::Float));
    const SharedPtr<ui::Element> stance = bench.Cell(bench.Key("Stance", Type::Name));
    const SharedPtr<ui::Element> speed = bench.Cell(bench.Key("Speed"));
    const Name pose = bench.DocumentName("Pose");
    const Name pace = bench.DocumentName("Pace");
    REQUIRE(bench.Redeclare(
        0, [pose](AnimationGraphParameter& parameter) noexcept { parameter.name = pose; }));
    REQUIRE(bench.Redeclare(
        1, [pace](AnimationGraphParameter& parameter) noexcept { parameter.name = pace; }));
    (void)Part<ui::EditableTextBox>(stance)->Editor().PerformAccessibleAction(
        ui::AccessibleAction::SetText, {.text = "Crouch"});
    (void)Enter(speed.Get(), 3.0);
    CHECK(bench.Given("Stance", Type::Name) == nullptr && bench.Given("Speed") == nullptr);
    CHECK(bench.Given("Pose", Type::Name) == nullptr && bench.Given("Pace") == nullptr);
}

// --- 끌기 ---

TEST(EditorAnimation_PreviewParametersDragIsLive) {
    ParametersBench bench;
    REQUIRE(bench.OpenPreview() && bench.Declare("Speed", Type::Float));
    const uint64 key = bench.Key("Speed");
    const ui::SpinBox* const spin = bench.ShownSpin(key);
    REQUIRE(spin != nullptr);
    const Vec2 at = CenterOf(*spin);
    REQUIRE(bench.StartDrag(at));
    CHECK(spin->IsDragging() && bench.Lines().IsDragging());
    CHECK(bench.Given("Speed") != nullptr && bench.Given("Speed")->x > 0.0f);

    // 끄는 동안에는 줄을 다시 짓지 않아 끌던 칸이 남는다.
    REQUIRE(bench.Declare("Rate", Type::Float));
    CHECK(bench.Key("Rate") == 0 && bench.ShownSpin(key) == spin && spin->IsDragging());

    // 취소하면 끌기 전처럼 준 값이 없다. 미룬 줄도 그때 짓는다.
    REQUIRE(bench.screen.Send(ui::PointerEventType::Cancel, at));
    CHECK(!bench.Lines().IsDragging() && bench.Given("Speed") == nullptr);
    REQUIRE(bench.Settle());
    CHECK(bench.Key("Rate") != 0 && !bench.CanReset(key));
}

// 끄는 동안 다른 캐릭터를 따라 하기 시작해도 취소하면 준 값이 없다.
TEST(EditorAnimation_PreviewParametersDragCanceledWhileFollowing) {
    ParametersBench bench;
    REQUIRE(bench.OpenPreview() && bench.Declare("Speed", Type::Float));
    const ui::SpinBox* const spin = bench.ShownSpin(bench.Key("Speed"));
    REQUIRE(spin != nullptr);
    const Vec2 at = CenterOf(*spin);
    REQUIRE(bench.StartDrag(at) && bench.Given("Speed") != nullptr);
    bench.Preview().SetFollowing(true);
    REQUIRE(bench.screen.Send(ui::PointerEventType::Cancel, at));
    CHECK(bench.Given("Speed") == nullptr);
}

TEST(EditorAnimation_PreviewParametersDragKeepsTheValue) {
    ParametersBench bench;
    REQUIRE(bench.OpenPreview() && bench.Declare("Speed", Type::Float));
    const uint64 key = bench.Key("Speed");
    REQUIRE(bench.ShownSpin(key) != nullptr);
    const Vec2 at = CenterOf(*bench.ShownSpin(key));
    REQUIRE(bench.StartDrag(at) && bench.screen.Up(at + Vec2{ParametersBench::DragLength, 0}) &&
            bench.Step());
    CHECK(!bench.Lines().IsDragging() && bench.CanReset(key));
    const AnimationGraphValue* const given = bench.Given("Speed");
    REQUIRE(given != nullptr && given->x > 0.0f);

    // 준 값이 있던 칸은 취소해도 그 값이 남는다.
    const float before = given->x;
    REQUIRE(bench.StartDrag(at) && bench.Given("Speed")->x != before);
    REQUIRE(bench.screen.Send(ui::PointerEventType::Cancel, at));
    CHECK(bench.HasGiven("Speed", before));
}

// --- 부르는 그래프 ---

TEST(EditorAnimation_PreviewParametersOfACalledGraph) {
    ParametersBench bench;
    REQUIRE(bench.OpenCalling());
    // 결과에 이어지지 않은 노드의 그래프는 돌지 않으므로 보이지 않는다.
    CHECK(bench.ScopeOf("Upper") == MainScope && bench.Lines().RootCount() == 1);
    REQUIRE(bench.ConnectCall());
    const uint32 upper = bench.ScopeOf("Upper");
    REQUIRE(upper != MainScope && bench.Lines().RootCount() == 2);
    const uint64 group = Rows::GroupKey(upper);
    CHECK(bench.Lines().RootKey(0) == group && bench.IsNamed(group, "Upper"));
    CHECK(bench.Lines().ChildCount(group) == 2 && !bench.Panel().Grid()->IsExpanded(group));

    // 캐릭터에는 경로로 준다.
    REQUIRE(Enter(bench.Cell(bench.Key("Speed", Type::Float, upper)).Get(), 5.0));
    CHECK(bench.Given("Speed") == nullptr);
    NamePool& names = bench.assets.env.names;
    Array<AnimationGraphParameterValue> sent(bench.screen.allocator);
    REQUIRE(bench.Preview().Values().Write({.from = names, .to = names}, sent));
    REQUIRE(sent.Size() == 1);
    CHECK(sent[0].name == bench.DocumentName("Upper/Speed") && sent[0].value.x == 5.0f);

    // 불린 그래프에서 이름을 바꾸면 따라간다.
    const Name pace = bench.DocumentName("Pace");
    REQUIRE(bench.EditCalled("parameters", [pace](AnimationGraph& graph) noexcept {
        graph.parameters[0].name = pace;
        return true;
    }));
    CHECK(bench.ScopeOf("Upper") == upper && bench.Key("Speed", Type::Float, upper) == 0);
    CHECK(Number(bench.Cell(bench.Key("Pace", Type::Float, upper)).Get()) == Optional<double>(5.0));
}

// 다른 창에서 고치는 중인 불린 그래프는 적용한 뒤에 보인다. 캐릭터가 재생하는 것이 그것이다.
TEST(EditorAnimation_PreviewParametersWaitForAppliedEdits) {
    ParametersBench bench;
    REQUIRE(bench.OpenCalling() && bench.ConnectCall());
    const uint32 upper = bench.ScopeOf("Upper");
    REQUIRE(upper != MainScope);
    REQUIRE(Enter(bench.Cell(bench.Key("Speed", Type::Float, upper)).Get(), 5.0));
    auto held = bench.applied.Hold(bench.called, FixedId(OtherPreviewId), false);
    REQUIRE(held);
    const Name pace = bench.DocumentName("Pace");
    REQUIRE(bench.EditCalled("parameters", [pace](AnimationGraph& graph) noexcept {
        graph.parameters[0].name = pace;
        return true;
    }));
    CHECK(bench.Key("Speed", Type::Float, upper) != 0);
    CHECK(bench.Key("Pace", Type::Float, upper) == 0);
    REQUIRE(held.Value().Apply() && bench.Settle());
    CHECK(bench.Key("Speed", Type::Float, upper) == 0);
    CHECK(Number(bench.Cell(bench.Key("Pace", Type::Float, upper)).Get()) == Optional<double>(5.0));
}

// 불린 그래프가 부르는 그래프는 그 안의 묶음이고, 경로가 이어진다.
TEST(EditorAnimation_PreviewParametersOfANestedCall) {
    ParametersBench bench;
    REQUIRE(bench.OpenNested());
    const Span<const AnimationGraphPreviewGroup> groups = bench.Preview().Tree().Groups();
    REQUIRE(groups.Size() == 3 && groups[1].parent == 0 && groups[2].parent == 1);
    const uint32 inner = groups[2].scope;
    const uint64 outerKey = Rows::GroupKey(groups[1].scope);
    const uint64 innerKey = Rows::GroupKey(inner);
    // 안쪽 것은 범주가 아니라 바깥 범주의 마지막 줄이다.
    REQUIRE(bench.Lines().RootCount() == 2 && bench.Lines().ChildCount(outerKey) == 3);
    CHECK(bench.Lines().ChildKey(outerKey, 2) == innerKey);
    ui::PropertyGridItem item;
    REQUIRE(bench.Describe(innerKey, item));
    CHECK(item.kind == ui::PropertyGridItemKind::Group && bench.Lines().ChildCount(innerKey) == 1);

    REQUIRE(Enter(bench.Cell(bench.Key("Depth", Type::Float, inner)).Get(), 2.0));
    NamePool& names = bench.assets.env.names;
    Array<AnimationGraphParameterValue> sent(bench.screen.allocator);
    REQUIRE(bench.Preview().Values().Write({.from = names, .to = names}, sent));
    REQUIRE(sent.Size() == 1);
    CHECK(sent[0].name == bench.DocumentName("Upper/Upper/Depth"));
}

TEST(EditorAnimation_PreviewParametersOfAMissingGraph) {
    ParametersBench bench;
    REQUIRE(bench.OpenCalling() && bench.ConnectCall());
    const uint32 upper = bench.ScopeOf("Upper");
    REQUIRE(upper != MainScope);
    REQUIRE(Enter(bench.Cell(bench.Key("Speed", Type::Float, upper)).Get(), 5.0));

    REQUIRE(bench.SetCalled(FixedId(MissingGraphId)) && bench.Settle());
    const uint32 missing = bench.ScopeOf("Upper");
    REQUIRE(missing != MainScope && missing != upper);
    const uint64 group = Rows::GroupKey(bench.Preview().Values().FirstScope(missing));
    REQUIRE(bench.Lines().ChildCount(group) == 1);
    ui::PropertyGridItem item;
    REQUIRE(bench.Describe(bench.Lines().ChildKey(group, 0), item));
    const auto row = bench.Lines().MakeWholeRowElement(item, bench.screen.allocator);
    REQUIRE(row);
    CHECK(HasText(row.Value().Get(), "This graph could not be read; see Messages"));

    // 앞의 그래프로 돌아오면 준 값도 돌아온다.
    REQUIRE(bench.Undo());
    CHECK(bench.ScopeOf("Upper") == upper);
    CHECK(Number(bench.Cell(bench.Key("Speed", Type::Float, upper)).Get()) ==
          Optional<double>(5.0));
}

// 핀이 정하는 값은 캐릭터가 받은 것을 보이고 고칠 수 없다.
TEST(EditorAnimation_PreviewParametersSetByPins) {
    ParametersBench bench;
    REQUIRE(bench.OpenCalling() && bench.ConnectCall() && !bench.Lines().HasPins());
    bench.graphWindow->NodeActions()->AddParameterPins(bench.call, bench.DocumentName("Speed"));
    REQUIRE(bench.Settle() && bench.HasInput(bench.call, "Speed"));
    CHECK(bench.Lines().HasPins());
    const uint32 upper = bench.ScopeOf("Upper");
    const uint64 speed = bench.Key("Speed", Type::Float, upper);
    ui::PropertyGridItem item;
    REQUIRE(bench.Describe(speed, item));
    CHECK(item.readOnly && !item.differsFromDefault && item.toolTipNote != nullptr);
    // 아직 재생하지 않아 받은 값이 없다.
    const SharedPtr<ui::Element> cell = bench.Cell(speed);
    REQUIRE(cell);
    ui::NumericEntryBox* const box = Part<ui::NumericEntryBox>(cell);
    REQUIRE(box != nullptr && box->TextBox() != nullptr);
    CHECK(!box->Value() && !box->IsEnabled());
    CHECK(box->TextBox()->Editor().GetText().TrimAscii().IsEmpty());

    ui::PropertyGridItem angle;
    REQUIRE(bench.Describe(bench.Key("Angle", Type::Float, upper), angle));
    CHECK(!angle.readOnly && angle.toolTipNote == nullptr);
    REQUIRE(bench.Undo());
    CHECK(!bench.Lines().HasPins());
}

// --- 재생과 전이 요청 ---

TEST(EditorAnimation_PreviewParametersReadPlayedValues) {
    ParametersBench bench;
    REQUIRE(bench.OpenPlayable());
    const Name speed = bench.DocumentName("Speed");
    const auto played = [&]() noexcept {
        const Optional<AnimationGraphValue> value =
            bench.Preview().PlayedValue({}, speed, Type::Float);
        return value ? Optional<float>(value->x) : Optional<float>();
    };
    CHECK(!played());
    REQUIRE(bench.LoadMesh() && bench.LoadGraph());
    CHECK(played() == Optional<float>(1.0f));
    const uint64 advances = bench.Preview().AdvanceCount();
    REQUIRE(bench.Give("Speed", 3.0f) && bench.Step());
    CHECK(played() == Optional<float>(3.0f) && bench.Preview().AdvanceCount() > advances);
    CHECK(!bench.Preview().PlayedValue({}, speed, Type::Bool));
    CHECK(!bench.Preview().PlayedValue(bench.DocumentName("Upper"), speed, Type::Float));

    // 후처리로 재생하면 그 그래프에서 읽는다.
    REQUIRE(bench.LoadMesh(bench.graphAsset) && bench.LoadGraph({.passesInput = true}) &&
            bench.Step());
    REQUIRE(bench.Preview().IsPostProcess());
    CHECK(played() == Optional<float>(3.0f));
}

TEST(EditorAnimation_PreviewParametersRequestTransitions) {
    ParametersBench bench;
    REQUIRE(bench.OpenPlayable());
    const SharedPtr<ui::Element> cell = bench.Cell(Rows::RequestNameKey());
    // 첫 Button은 이름 칸의 목록을 여는 MenuAnchor다.
    ui::Button* const button = Part<ui::Button>(cell, 1);
    REQUIRE(button != nullptr);
    // 이름이 있어도 재생하지 않으면 부탁할 수 없다.
    REQUIRE(bench.TypeRequest("Jump"));
    CHECK(!bench.Lines().CanRequest() && !button->IsEnabled());
    REQUIRE(bench.LoadMesh() && bench.LoadGraph() && bench.Step());
    CHECK(bench.Lines().CanRequest() && button->IsEnabled());
    const int32 notices = bench.window.notices;
    REQUIRE(Press(button) && bench.Step());
    CHECK(bench.window.notices == notices);

    REQUIRE(bench.TypeRequest("  "));
    CHECK(!bench.Lines().CanRequest() && !button->IsEnabled());
    // 후처리 경로만 있고 이름이 없는 요청은 받지 않는다.
    REQUIRE(bench.TypeRequest(AnimationPostProcessPathName));
    REQUIRE(Press(button) && bench.Step());
    CHECK(bench.window.notices == notices + 1);
    CHECK(ShowsAs(bench.window.notice, "The transition could not be requested"));
}

// 목록에서 고른 이름은 확정하지 않아도 바로 부탁할 수 있다.
TEST(EditorAnimation_PreviewParametersSuggestTransitions) {
    ParametersBench bench;
    REQUIRE(bench.OpenPlaying());
    const Guid condition = bench.MakeCondition();
    REQUIRE(condition != Guid{} && bench.AddRequestNode(condition, 0xa1, "Land") &&
            bench.AddRequestNode(condition, 0xa2, "Jump"));
    REQUIRE(!bench.Lines().CanRequest());
    ui::SuggestionTextBox* box = bench.OpenRequestNames();
    REQUIRE(box != nullptr && box->Suggestions().Size() == 2);
    // 이름순이다. 화살표로 고르는 동안에도 칸의 글을 쓴다.
    CHECK(box->GetText() == "Jump" && bench.Lines().CanRequest());
    REQUIRE(bench.screen.Key(input::Key::Escape) && bench.Frame());
    CHECK(box->GetText().IsEmpty() && !bench.Lines().CanRequest());

    box = bench.OpenRequestNames();
    REQUIRE(box != nullptr && Press(Part<ui::Button>(box->SuggestionRow(1))));
    REQUIRE(bench.Frame());
    CHECK(!box->IsShowingSuggestions() && box->GetText() == "Land");
    CHECK(bench.Lines().CanRequest());
}

TEST(EditorAnimation_PreviewParametersRequestLifetime) {
    constexpr double DefaultLifetime = 200.0;
    ParametersBench bench;
    REQUIRE(bench.OpenPreview());
    const uint64 key = Rows::RequestLifetimeKey();
    const SharedPtr<ui::Element> cell = bench.Cell(key);
    CHECK(Number(cell.Get()) == Optional<double>(DefaultLifetime) && !bench.CanReset(key));
    REQUIRE(Enter(cell.Get(), 350.0));
    CHECK(Number(cell.Get()) == Optional<double>(350.0) && bench.CanReset(key));
    // 0 이하의 시간은 부탁할 수 없다.
    REQUIRE(Enter(cell.Get(), 0.0));
    CHECK(Number(cell.Get()) == Optional<double>(1.0));
    bench.Lines().OnResetToDefault(key);
    REQUIRE(bench.Step());
    CHECK(Number(cell.Get()) == Optional<double>(DefaultLifetime) && !bench.CanReset(key));
}

// --- 수명 ---

// 장면이 없어도 값은 줄 수 있다.
TEST(EditorAnimation_PreviewParametersWithoutARenderer) {
    ParametersBench bench;
    bench.previewWorlds = nullptr;
    REQUIRE(bench.ready && MakePreviewMeshes(bench.assets) && bench.OpenMembers());
    REQUIRE(!bench.Shown().HasScene() && bench.Declare("Speed", Type::Float));
    REQUIRE(Enter(bench.Cell(bench.Key("Speed")).Get(), 3.0) && bench.Settle());
    CHECK(bench.HasGiven("Speed", 3.0f));
    CHECK(!bench.Preview().PlayedValue({}, bench.DocumentName("Speed"), Type::Float));
    CHECK(!bench.Preview().CanRequestTransition());
}

TEST(EditorAnimation_PreviewParametersEndWithTheWindow) {
    ParametersBench bench;
    REQUIRE(bench.OpenPreview() && bench.Declare("Speed", Type::Float));
    const SharedPtr<ui::Element> cell = bench.Cell(bench.Key("Speed"));
    const SharedPtr<AnimationGraphPreviewParameters> panel(bench.graphWindow,
                                                           bench.graphWindow->PreviewParameters());
    REQUIRE(cell && bench.Lines().RootCount() == 2);
    bench.CloseContent();
    CHECK(panel->Rows()->RootCount() == 0 && !panel->NeedsUpdate());
    // 남은 칸은 아무 일도 하지 않는다.
    CHECK(Enter(cell.Get(), 9.0));
    panel->Update();
    panel->Release();
}

} // namespace animation_graph_preview_parameters_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
