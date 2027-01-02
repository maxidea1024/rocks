#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Toolbox/EditSkinWeightsLayout.h"
#include "../Private/Toolbox/SkinWeightTable.h"
#include "../Private/Toolbox/SkinWeightTableRow.h"
#include "SkeletalMeshModelingTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Text/String.h>
#include <Inspector/InspectorView.h>
#include <MeshModelingTools/Tools/EditSkinWeightsActions.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.generated.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SegmentedControl.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Lists/ListView.h>

// 고른 정점의 가중치를 고치는 패널의 시험이다(Docs/Design/MeshModeling 7.1절, 7.6절). 도구 대신
// 부른 것을 적는 것을 잇는다.
namespace edit_selected_weights_panel_tests_file {

using namespace skeletal_mesh_modeling_test;
using editor::EditSkinWeightsCommand;
using Layout = editor::EditSkinWeightsLayout;
using Row = editor::EditSelectedWeightsRows::Row;

struct RecordedActions final : editor::EditSkinWeightsActions {
    RecordedActions() noexcept : averages(allocator) {
    }

    uint64 Revision() const noexcept override {
        return revision;
    }
    bool HasSelection() const noexcept override {
        return hasSelection;
    }
    void Run(EditSkinWeightsCommand command) noexcept override {
        last = command;
        ++runs;
    }
    void SetElement(editor::EditSkinWeightsElement element, bool) noexcept override {
        picked = element;
    }
    void SelectAffected(MeshSelectionAction action) noexcept override {
        affected = action;
        ++runs;
    }
    bool BeginSlide(editor::EditSkinWeightsSlide kind, uint32 bone) noexcept override {
        slide = kind;
        slideBone = bone;
        ++begins;
        return canSlide;
    }
    void Slide(float value) noexcept override {
        slideValue = value;
    }
    void EndSlide() noexcept override {
        ++ends;
    }
    Result<void>
    ReadBoneAverages(Array<editor::EditSkinWeightsBoneAverage>& out) const noexcept override {
        out.Clear();
        return out.TryAppend(averages.View());
    }
    Result<void> ReadBoneName(uint32 bone, String& name) const noexcept override {
        return name.TryAssign(bone == 0 ? StringView("root") : StringView("arm"));
    }
    void SetBoneWeight(uint32 bone, float weight) noexcept override {
        setBone = bone;
        setWeight = weight;
        ++sets;
    }
    void PruneBone(uint32 bone) noexcept override {
        pruned = bone;
    }
    Optional<uint32> CurrentBone() const noexcept override {
        return current;
    }
    void SelectBone(uint32 bone) noexcept override {
        current = bone;
    }

    SystemAllocator allocator;
    Array<editor::EditSkinWeightsBoneAverage> averages;
    Optional<uint32> current;
    Optional<uint32> pruned;
    EditSkinWeightsCommand last = EditSkinWeightsCommand::Paste;
    editor::EditSkinWeightsElement picked = editor::EditSkinWeightsElement::Faces;
    MeshSelectionAction affected = MeshSelectionAction::Toggle;
    editor::EditSkinWeightsSlide slide = editor::EditSkinWeightsSlide::Scale;
    uint64 revision = 1;
    uint32 slideBone = 0;
    uint32 setBone = 0;
    uint32 runs = 0;
    uint32 begins = 0;
    uint32 ends = 0;
    uint32 sets = 0;
    float slideValue = 0.0f;
    float setWeight = 0.0f;
    bool hasSelection = false;
    bool canSlide = true;
};

// 가짜 도구를 켜고 Mesh 방식의 묶음을 모두 편다.
struct PanelBench {
    PanelBench() noexcept {
        if (!bench.ready ||
            !bench.AddTool("Weights", "Skin", TypeIdOf<editor::EditSkinWeightsToolSettings>(),
                           probe, token)) {
            return;
        }

        bench.modeling->StartTool("Weights");
        bench.Frame();
        settings = Panel().PanelLink().Settings();
        if (settings == nullptr) {
            return;
        }

        settings->actions = &actions;
        Press(*Panel().BarOf(Layout::Bar::Editing)->Segment(1));
        ready = settings->editingMode == editor::EditSkinWeightsEditingMode::Mesh && Settle() &&
                bench.modeling->Toolbox()->Settings()->Grid()->ExpandAll() && Settle();
    }

    ~PanelBench() noexcept {
        if (settings != nullptr) {
            settings->actions = nullptr;
        }
    }

    Layout& Panel() noexcept {
        return *bench.modeling->Toolbox()->SkinWeights();
    }
    const editor::EditSelectedWeightsRows& Rows() noexcept {
        return Panel().Selected();
    }
    bool Settle() noexcept {
        bench.modeling->Toolbox()->ScheduleRefresh();
        bench.Frame();
        bench.modeling->Toolbox()->Settings()->FlushPending();
        bench.Frame();
        return true;
    }
    bool Shows(StringView row) noexcept {
        String id(actions.allocator);
        CHECK(id.TryAssign("EditSkinWeightsToolSettings/") && id.TryAppend(row));
        return bench.modeling->Toolbox()->Settings()->FindField(id.View()).IsValid();
    }
    bool Select(float root, float arm) noexcept {
        actions.averages.Clear();
        actions.hasSelection = true;
        ++actions.revision;
        return actions.averages.TryPushBack({0, root}) && actions.averages.TryPushBack({1, arm}) &&
               Settle();
    }

    ModelingBench bench;
    ToolProbe probe;
    MeshToolToken token;
    RecordedActions actions;
    editor::EditSkinWeightsToolSettings* settings = nullptr;
    bool ready = false;
};

// 편집 방식마다 보이는 묶음이 다르고, 화면 표시의 묶음은 늘 있다.
TEST(EditSelectedWeightsPanel_Modes) {
    PanelBench panel;
    REQUIRE(panel.ready);
    CHECK(panel.Shows("Edit Selection/SelectionElement") &&
          panel.Shows("Edit Weights/BoneWeights") && !panel.Shows("Brush/ModeBar"));
    CHECK(panel.Shows("Mesh Display/ColorBar") &&
          panel.Shows("Mesh Element Display/showPolygroupEdges"));
    const SharedPtr<ui::SegmentedControl> modes = panel.Panel().BarOf(Layout::Bar::Editing);
    REQUIRE(modes && modes->SegmentCount() == 3u);
    Press(*modes->Segment(2));
    REQUIRE(panel.Settle());
    CHECK(!panel.Shows("Edit Selection/SelectionElement") && !panel.Shows("Brush/ModeBar") &&
          panel.Shows("Mesh Display/ColorBar"));
    Press(*panel.Panel().BarOf(Layout::Bar::Editing)->Segment(0));
    REQUIRE(panel.Settle());
    CHECK(panel.Shows("Brush/ModeBar") && !panel.Shows("Edit Weights/BoneWeights"));
}

// 고른 것이 없으면 안내 글이 보이고 가중치의 행이 꺼진다. 행은 새로 짓지 않는다.
TEST(EditSelectedWeightsPanel_FollowsTheSelection) {
    PanelBench panel;
    REQUIRE(panel.ready);
    const editor::EditSelectedWeightsRows& rows = panel.Rows();
    const SharedPtr<ui::Element> empty = rows.ShownRow(Row::Empty);
    const SharedPtr<ui::Element> add = rows.ShownRow(Row::Add);
    REQUIRE(empty && add && rows.ShownRow(Row::Grow) && rows.ShownRow(Row::InfluenceCount));
    CHECK(empty->GetVisibility() != ui::Visibility::Collapsed && !add->IsEnabled() &&
          !rows.ShownRow(Row::Grow)->IsEnabled());
    // 고른 것이 없어도 되는 두 단추다.
    CHECK(rows.ShownRow(Row::InfluenceCount)->IsEnabled() &&
          rows.ShownRow(Row::Affected)->IsEnabled() &&
          !rows.ButtonOf(EditSkinWeightsCommand::SelectBorder)->IsEnabled());
    REQUIRE(panel.Select(0.75f, 0.25f));
    CHECK(rows.ShownRow(Row::Add) == add && add->IsEnabled() &&
          empty->GetVisibility() == ui::Visibility::Collapsed &&
          rows.ButtonOf(EditSkinWeightsCommand::SelectBorder)->IsEnabled());
}

TEST(EditSelectedWeightsPanel_Commands) {
    PanelBench panel;
    REQUIRE(panel.ready && panel.Select(0.75f, 0.25f));
    const editor::EditSelectedWeightsRows& rows = panel.Rows();
    for (const EditSkinWeightsCommand command :
         {EditSkinWeightsCommand::GrowSelection, EditSkinWeightsCommand::ShrinkSelection,
          EditSkinWeightsCommand::FloodSelection, EditSkinWeightsCommand::SelectBorder,
          EditSkinWeightsCommand::SelectByInfluenceCount, EditSkinWeightsCommand::Add,
          EditSkinWeightsCommand::Replace, EditSkinWeightsCommand::Average,
          EditSkinWeightsCommand::Relax, EditSkinWeightsCommand::Mirror,
          EditSkinWeightsCommand::Normalize, EditSkinWeightsCommand::Hammer,
          EditSkinWeightsCommand::Prune, EditSkinWeightsCommand::Clamp,
          EditSkinWeightsCommand::Copy, EditSkinWeightsCommand::Paste}) {
        const SharedPtr<ui::Button> button = rows.ButtonOf(command);
        REQUIRE(button);
        const uint32 before = panel.actions.runs;
        Press(*button);
        CHECK(panel.actions.last == command && panel.actions.runs == before + 1);
    }

    // 숫자는 설정에 남고 되돌릴 수 있다. 되돌린 값이 칸에 보인다.
    const SharedPtr<ui::SpinBox> relax = rows.NumberOf(Row::Relax);
    REQUIRE(relax && relax->Value() == 0.5);
    ui::AccessibleArgument argument;
    argument.number = 0.25;
    REQUIRE(relax->PerformAccessibleAction(ui::AccessibleAction::SetNumber, argument));
    CHECK(panel.settings->relaxStrength == 0.25f);
    REQUIRE(panel.bench.History().Undo() && panel.Settle());
    CHECK(panel.settings->relaxStrength == 0.5f && relax->Value() == 0.5);
}

// 쳐 넣은 값은 끌기 한 번으로 적용하고 칸은 중립값으로 돌아간다.
TEST(EditSelectedWeightsPanel_Flood) {
    PanelBench panel;
    REQUIRE(panel.ready && panel.Select(0.75f, 0.25f));
    const SharedPtr<ui::SpinBox> flood = panel.Rows().NumberOf(Row::Flood);
    REQUIRE(flood && flood->Value() == 0.0);
    ui::AccessibleArgument argument;
    argument.number = -0.5;
    REQUIRE(flood->PerformAccessibleAction(ui::AccessibleAction::SetNumber, argument));
    CHECK(panel.actions.begins == 1u && panel.actions.ends == 1u &&
          panel.actions.slide == editor::EditSkinWeightsSlide::Add &&
          panel.actions.slideValue == -0.5f && flood->Value() == 0.0);

    panel.Panel().PanelLink().SetEnum(
        "floodMode", TypeIdOf<editor::EditSkinWeightsFloodMode>(),
        static_cast<uint64>(editor::EditSkinWeightsFloodMode::Multiply));
    REQUIRE(panel.Settle());
    CHECK(flood->Value() == 1.0);
    argument.number = 1.5;
    REQUIRE(flood->PerformAccessibleAction(ui::AccessibleAction::SetNumber, argument));
    CHECK(panel.actions.slide == editor::EditSkinWeightsSlide::Multiply &&
          panel.actions.slideValue == 1.5f && flood->Value() == 1.0);

    // 지금 본이 없어 시작하지 못하면 끝내지도 않는다.
    panel.actions.canSlide = false;
    REQUIRE(flood->PerformAccessibleAction(ui::AccessibleAction::SetNumber, argument));
    CHECK(panel.actions.begins == 3u && panel.actions.ends == 2u && flood->Value() == 1.0);
}

// 표는 줄 수만큼 높고, 같은 본의 줄은 남는다.
TEST(EditSelectedWeightsPanel_Table) {
    PanelBench panel;
    REQUIRE(panel.ready);
    const SharedPtr<editor::SkinWeightTable> table = panel.Rows().Table();
    REQUIRE(table && table->GetVisibility() == ui::Visibility::Collapsed);
    REQUIRE(panel.Select(0.75f, 0.25f));
    CHECK(table->GetVisibility() == ui::Visibility::Visible && table->BoneCount() == 2u);
    editor::SkinWeightTableRow* const arm = table->RowOf(1);
    REQUIRE(arm != nullptr && table->RowOf(0) != nullptr);
    CHECK(arm->Name()->GetText() == "arm" && arm->Weight()->Value() == Optional<double>(0.25));
    REQUIRE(panel.Select(0.5f, 0.5f));
    CHECK(table->RowOf(1) == arm && arm->Weight()->Value() == Optional<double>(0.5));

    // 쳐 넣은 값은 모든 정점의 값이 된다.
    ui::AccessibleArgument argument;
    argument.number = 0.125;
    REQUIRE(
        arm->Weight()->Spin()->PerformAccessibleAction(ui::AccessibleAction::SetNumber, argument));
    CHECK(panel.actions.sets == 1u && panel.actions.setBone == 1u &&
          panel.actions.setWeight == 0.125f);
    Press(*arm->PruneButton());
    CHECK(panel.actions.pruned == Optional<uint32>(1u));

    ++panel.actions.revision;
    REQUIRE(panel.actions.averages.TryRemoveAt(0) && panel.Settle());
    CHECK(table->BoneCount() == 1u && table->RowOf(1) == arm && table->RowOf(0) == nullptr);
}

} // namespace edit_selected_weights_panel_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
