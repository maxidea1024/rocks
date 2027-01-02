// 식물 그래프 인스턴스 편집기의 시험이다(Docs/Design/Foliage 21.9절). 세부 정보를 진짜 Inspector로
// 만든다.
#include "../Private/Parameters/PlantParameterEditing.h"
#include "../Private/Instance/PlantInstanceValue.h"
#include "PlantInspectorTestSupport.h"

#include <AssetDatabase/AssetIndex.h>
#include <Base/Compiler.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <PlantGraph/Nodes/PlantPointScatterSettings.generated.h>
#include <PlantGraph/Nodes/PlantPointScatterSettings.h>
#include <PlantGraph/PlantGraphInstance.generated.h>
#include <PlantGraph/PlantGraphInstance.h>
#include <PlantGraphEditor/PlantGraphEditorIds.h>
#include <PlantGraphTools/Graph/PlantNodeType.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks::test::plant_instance_view_file {

using namespace rocks::plant;
using namespace rocks::plant_graph_editor_test;

namespace {

constexpr StringView InstancePath = "/Game/Plants/PG_Test_Inst";
constexpr TextLiteral GraphEditTitle = Loc("PlantInstanceViewTests.EditGraph", "Edit Graph");
constexpr Guid CountId{7, 1};
constexpr Guid ToggleId{7, 2};
constexpr Guid MaterialId{7, 3};
constexpr Guid UnknownId{7, 9};

// 값의 줄과 쓰지 않는 값의 줄의 tag다.
struct RowTag {
    RowTag(StringView kind, Guid id) noexcept : text(allocator) {
        CHECK(text.TryAppendFormat("{}.{}", kind, id));
    }

    operator StringView() const noexcept {
        return text.View();
    }

    SystemAllocator allocator;
    StringBuilder<> text;
};

// 점의 수, 켜고 끄는 값, 머티리얼을 낸 그래프와 그 인스턴스의 창이다.
struct InstanceScene : PlantInspectorScene {
    explicit InstanceScene(const char* project, bool withGraph = true) noexcept
        : PlantInspectorScene(project, "plant-instance-engine") {
        ready = ready && Register() && OpenNew() && AddPlant() && Settle();
        graphDocument = opened;
        ready = ready && AddParameters();
        CloseContent();
        ready = ready && OpenInstance(withGraph ? asset : AssetId{}) && Settle();
    }

    ~InstanceScene() noexcept {
        CloseInstance();
    }

    bool AddPlant() noexcept {
        if (!AddFromMenu("Mesh Builder") || !AddFromMenu("Export")) {
            return false;
        }

        const Guid builder = FindNode("Plant.MeshBuilder");
        scatter = FindNode(PlantPointScatterNode);
        return Connect(FindNode(PlantSeedGeneratorNode), PlantNodeOutputPin, builder, "Skeleton") &&
               Connect(builder, PlantNodeOutputPin, FindNode("Plant.Export"), "Mesh");
    }

    ObjectHandle ObjectOf(AssetId id) noexcept {
        const EditorPackageInfo* const info = Packages().Find(id);
        auto object = info != nullptr
                          ? Packages().Registry().FindChild(Packages().Access(), info->package, "")
                          : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        return object ? object.Value() : ObjectHandle{};
    }

    // 그래프를 저장하지 않고 고친다.
    template <class Edit>
    bool EditGraph(Edit&& edit) noexcept {
        PlantParameterEditing editing;
        editing.Connect({.packages = &Packages(),
                         .commands = &edits,
                         .document = graphDocument,
                         .graph = ObjectOf(asset)});
        const auto done = editing.Change(GraphEditTitle, PlantParameterEditing::Edit::CreateLambda(
                                                             [&](PlantGraph& graph) noexcept {
                                                                 edit(graph.parameters);
                                                                 return Result<bool>::Success(true);
                                                             }));
        editing.Release();
        return done.IsOk();
    }

    static bool Add(Array<PlantGraphParameter>& parameters, Guid id, StringView name,
                    PlantParameterType type) noexcept {
        PlantGraphParameter added(parameters.GetAllocator());
        added.id = id;
        added.type = type;
        return added.name.TryAssign(name) && parameters.TryPushBack(Move(added));
    }

    bool AddParameters() noexcept {
        bool isMade = false;
        const bool isWritten = EditGraph([&](Array<PlantGraphParameter>& parameters) noexcept {
            isMade = Add(parameters, CountId, "Trees", PlantParameterType::Integer) &&
                     Add(parameters, ToggleId, "Leaves", PlantParameterType::Toggle) &&
                     Add(parameters, MaterialId, "Bark", PlantParameterType::Material);
            if (!isMade) {
                return;
            }

            PlantGraphParameter& count = parameters[0];
            count.number = 1;
            count.minimum = 1;
            count.maximum = 8;
            PlantParameterTarget target(parameters.GetAllocator());
            target.node = scatter;
            PropertyBindingSegment segment;
            for (const FieldSchema& field :
                 GeneratedType<PlantPointScatterSettings>::Schema().fields) {
                if (StringView(field.name.Data(), field.name.Size()) == "count") {
                    segment.field = field.id;
                }
            }

            isMade = target.path.TryPushBack(segment) && count.targets.TryPushBack(Move(target)) &&
                     parameters[1].group.TryAssign("Foliage");
        });
        return isWritten && isMade;
    }

    bool OpenInstance(AssetId graph) noexcept {
        auto made = registration.Instances().Create(
            {.path = InstancePath, .type = ObjectTypeIdOf<PlantGraphInstance>()}, graph);
        if (!made) {
            return false;
        }

        instance = made.Value();
        auto shown = MakeContent(instance, false, ObjectTypeIdOf<PlantGraphInstance>());
        if (!shown) {
            return false;
        }

        content = Move(shown.Value());
        view = madeViews - 1;
        editor = registration.InstanceWindowOf(*content.element);
        return editor && root->TryAddSlot(content.element, 0) && Paint();
    }

    void CloseInstance() noexcept {
        editor.Reset();
        CloseContent();
    }

    template <class Reader>
    bool ReadInstance(Reader&& reader) noexcept {
        return editor::ReadObject<PlantGraphInstance>(
                   Packages().Registry(), Packages().Access(), ObjectOf(instance),
                   [&](const PlantGraphInstance& value) noexcept {
                       reader(value);
                       return Result<void>::Success();
                   })
            .IsOk();
    }

    usize OverrideCount() noexcept {
        usize count = 99;
        CHECK(ReadInstance(
            [&](const PlantGraphInstance& value) noexcept { count = value.overrides.Size(); }));
        return count;
    }

    // id에 적은 수다. 적지 않았으면 -1이다.
    double NumberOf(Guid id) noexcept {
        double number = -1.0;
        CHECK(ReadInstance([&](const PlantGraphInstance& value) noexcept {
            for (const PlantParameterOverride& item : value.overrides) {
                number = item.id == id ? item.number : number;
            }
        }));
        return number;
    }

    bool Describe(StringView tag, ui::PropertyGridItem& item) const noexcept {
        const uint64 key = Find(view, tag);
        return key != 0 && Source(view).Describe(key, item);
    }

    bool Undo() noexcept {
        return edits.Undo({.document = opened->Id()}).IsSuccess() && Settle();
    }

    editor::EditDocument* graphDocument = nullptr;
    SharedPtr<PlantInstanceWindow> editor;
    AssetId instance{};
    Guid scatter{};
    usize view = 0;
};

const RowTag& CountRow() noexcept {
    static const RowTag tag("Value", CountId);
    return tag;
}

} // namespace

// 값을 적지 않은 인스턴스는 그래프의 기본값을 보이고, 바꾸면 적고, 화살표는 지운다.
TEST(PlantInstanceView_SetsAndResetsANumber) {
    InstanceScene scene("plant-instance-number");
    REQUIRE(scene.ready);
    CHECK(scene.editor->Session()->State() == PlantSessionState::Current);
    CHECK(scene.OverrideCount() == 0);
    const SharedPtr<ui::Element> cell = scene.Cell(scene.view, CountRow());
    ui::NumericEntryBox* const box = FindElement<ui::NumericEntryBox>(cell.Get());
    REQUIRE(box != nullptr && box->Spin() != nullptr);
    CHECK(box->Value() == Optional<double>(1.0));
    const uint64 job = scene.editor->Session()->Shown()->job;
    REQUIRE(box->Spin()->PerformAccessibleAction(ui::AccessibleAction::SetNumber, {.number = 3}) &&
            scene.Settle());
    CHECK(scene.OverrideCount() == 1 && scene.NumberOf(CountId) == 3.0);
    CHECK(scene.editor->Session()->Shown()->job != job);
    ui::PropertyGridItem item;
    REQUIRE(scene.Describe(CountRow(), item));
    CHECK(item.customResetVisible);

    REQUIRE(scene.Undo());
    CHECK(scene.OverrideCount() == 0);
    // 만들어 둔 칸도 따라온다.
    CHECK(box->Value() == Optional<double>(1.0));
}

// 끌기는 되돌리기 하나다. 적지 않은 값도 끌 수 있고, 취소하면 적은 것이 없다.
TEST(PlantInstanceView_DraggingIsOneUndo) {
    InstanceScene scene("plant-instance-drag");
    REQUIRE(scene.ready);
    PlantInstanceEditing editing(scene.allocator);
    editing.Connect({.packages = &scene.Packages(),
                     .commands = &scene.edits,
                     .document = scene.opened,
                     .instance = scene.ObjectOf(scene.instance)});
    editing.BeginDrag(CountId, PlantParameterType::Integer, 1);
    REQUIRE(editing.IsDragging());
    CHECK(editing.SetNumber(CountId, PlantParameterType::Integer, 4));
    scene.Step();
    CHECK(scene.editor->NeedsFrames());
    CHECK(editing.SetNumber(CountId, PlantParameterType::Integer, 5));
    editing.EndDrag(6);
    REQUIRE(scene.Settle());
    CHECK(!editing.IsDragging() && scene.NumberOf(CountId) == 6.0);
    REQUIRE(scene.Undo());
    CHECK(scene.OverrideCount() == 0);

    editing.BeginDrag(CountId, PlantParameterType::Integer, 1);
    CHECK(editing.SetNumber(CountId, PlantParameterType::Integer, 4));
    editing.CancelDrag();
    REQUIRE(scene.Settle());
    CHECK(scene.OverrideCount() == 0 && scene.opened->OpenDrags() == 0);
    editing.Release();
}

TEST(PlantInstanceView_SetsAToggleAndAnAsset) {
    InstanceScene scene("plant-instance-toggle");
    REQUIRE(scene.ready);
    // 묶음의 이름이 범주다.
    bool hasGroup = false;
    for (uint32 index = 0; index < scene.Source(scene.view).RootCount(); ++index) {
        ui::PropertyGridItem item;
        hasGroup =
            hasGroup ||
            (scene.Source(scene.view).Describe(scene.Source(scene.view).RootKey(index), item) &&
             item.displayName.text.SourcePattern() == StringView("Foliage"));
    }

    CHECK(hasGroup);
    const SharedPtr<ui::Element> cell = scene.Cell(scene.view, RowTag("Value", ToggleId));
    ui::CheckBox* const check = FindElement<ui::CheckBox>(cell.Get());
    REQUIRE(check != nullptr && scene.root->TryAddSlot(cell, 2) && scene.Settle());
    REQUIRE(check->GetState() == ui::CheckState::Unchecked);
    REQUIRE(check->PerformAccessibleAction(ui::AccessibleAction::Toggle, {}) && scene.Settle());
    CHECK(scene.NumberOf(ToggleId) == 1.0);
    CHECK(check->GetState() == ui::CheckState::Checked);
    CHECK(scene.Cell(scene.view, RowTag("Value", MaterialId)));
}

// 그래프에 없는 값은 Unused에 모으고 지울 수 있다. 저장하지 않은 그래프의 편집도 줄에 보인다.
TEST(PlantInstanceView_FollowsTheGraph) {
    InstanceScene scene("plant-instance-follow");
    REQUIRE(scene.ready);
    PlantInstanceEditing editing(scene.allocator);
    editing.Connect({.packages = &scene.Packages(),
                     .commands = &scene.edits,
                     .document = scene.opened,
                     .instance = scene.ObjectOf(scene.instance)});
    REQUIRE(editing.SetNumber(CountId, PlantParameterType::Integer, 8) &&
            editing.SetNumber(UnknownId, PlantParameterType::Number, 1) && scene.Settle());
    editing.Release();
    const RowTag unusedRow("Unused", UnknownId);
    CHECK(scene.Find(scene.view, unusedRow) != 0);
    const SharedPtr<ui::Element> unused = scene.Cell(scene.view, unusedRow);
    ui::Button* const remove = FindElement<ui::Button>(unused.Get());
    REQUIRE(remove != nullptr &&
            remove->PerformAccessibleAction(ui::AccessibleAction::Invoke, {}) && scene.Settle());
    CHECK(scene.OverrideCount() == 1 && scene.Find(scene.view, unusedRow) == 0);

    // 범위가 줄면 그 끝을 쓰고 알린다.
    REQUIRE(scene.EditGraph([](Array<PlantGraphParameter>& parameters) noexcept {
        parameters[0].maximum = 2;
    }) && scene.Settle());
    const SharedPtr<ui::Element> cell = scene.Cell(scene.view, CountRow());
    ui::NumericEntryBox* const box = FindElement<ui::NumericEntryBox>(cell.Get());
    REQUIRE(box != nullptr);
    CHECK(box->Value() == Optional<double>(2.0) && scene.NumberOf(CountId) == 8.0);

    // 형식이 바뀌면 기본값을 쓴다.
    REQUIRE(scene.EditGraph([](Array<PlantGraphParameter>& parameters) noexcept {
        parameters[0].type = PlantParameterType::Number;
    }) && scene.Settle());
    REQUIRE(scene.EditGraph([](Array<PlantGraphParameter>& parameters) noexcept {
        (void)parameters.TryRemoveAt(0);
    }) && scene.Settle());
    CHECK(scene.Find(scene.view, CountRow()) == 0);
    CHECK(scene.Find(scene.view, RowTag("Unused", CountId)) != 0);
}

TEST(PlantInstanceView_ReadsAValue) {
    SystemAllocator allocator;
    PlantGraphParameter parameter(allocator);
    parameter.id = CountId;
    parameter.type = PlantParameterType::Number;
    parameter.number = 3;
    parameter.maximum = 5;
    PlantParameterOverride value(allocator);
    value.id = CountId;
    value.type = PlantParameterType::Number;
    value.number = 9;
    const Span<const PlantParameterOverride> one(&value, 1);
    CHECK(ReadPlantInstanceValue(parameter, {}).number == 3.0);
    CHECK(!ReadPlantInstanceValue(parameter, {}).isSet);
    CHECK(ReadPlantInstanceValue(parameter, one).number == 5.0);
    CHECK(ReadPlantInstanceValue(parameter, one).issue == PlantInstanceIssue::OutOfRange);
    value.type = PlantParameterType::Toggle;
    CHECK(ReadPlantInstanceValue(parameter, one).number == 3.0);
    CHECK(ReadPlantInstanceValue(parameter, one).issue == PlantInstanceIssue::TypeChanged);
    CHECK(ReadPlantInstanceValue(parameter, one).isSet);
}

// 그래프를 정하지 않은 인스턴스도 열린다. 내보낼 수 없고 그래프를 열 수 없다.
TEST(PlantInstanceView_OpensWithoutAGraph) {
    InstanceScene scene("plant-instance-empty", false);
    REQUIRE(scene.ready);
    CHECK(scene.Find(scene.view, "Note") != 0 && scene.Find(scene.view, CountRow()) == 0);
    const SharedPtr<ui::CommandList>& commands = scene.editor->Commands();
    CHECK(!commands->IsEnabled(PlantGraphEditorExportCommand));
    CHECK(!commands->IsEnabled(PlantGraphEditorOpenGraphCommand));
}

TEST(PlantInstanceView_OpensItsGraph) {
    InstanceScene scene("plant-instance-open");
    REQUIRE(scene.ready);
    AssetId opened{};
    const auto token = scene.kinds.SetFallbackOpener(
        editor::AssetOpener::CreateLambda([&opened](AssetId id) noexcept {
            opened = id;
            return Result<void>::Success();
        }));
    (void)token;
    const SharedPtr<ui::CommandList> commands = scene.editor->Commands();
    REQUIRE(commands->IsEnabled(PlantGraphEditorOpenGraphCommand));
    CHECK(commands->Execute(PlantGraphEditorOpenGraphCommand) && opened == scene.asset);
    CHECK(commands->IsEnabled(PlantGraphEditorExportCommand));
    // 창을 닫은 뒤에는 명령이 아무 일도 하지 않는다.
    scene.CloseInstance();
    CHECK(!commands->IsEnabled(PlantGraphEditorOpenGraphCommand));
}

// 그래프 에셋의 메뉴에서 만든다.
TEST(PlantInstanceView_MakesAnInstanceBesideTheGraph) {
    InstanceScene scene("plant-instance-create");
    REQUIRE(scene.ready);
    const AssetId graphs[] = {scene.asset};
    scene.registration.Instances().CreateFrom(graphs, nullptr);
    // 앞의 이름이 차 있어 번호가 붙는다.
    usize made = 0;
    const AssetIndex& index = scene.scene.session.Service().Index();
    for (usize at = 0; at < index.Count(); ++at) {
        made += index.At(at).path.View().StartsWith(InstancePath) ? 1 : 0;
    }

    CHECK(made == 2);
}

} // namespace rocks::test::plant_instance_view_file

#endif // ROCKS_WITH_EDITOR_DATA
