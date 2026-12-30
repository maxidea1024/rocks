// Splines 도구의 패널과 Inspector 줄의 시험이다(Docs/Design/Terrain 8.12.6절, 8.12.8절 TN10a5 —
// 에디터 데이터 빌드): 묶음의 줄, 고르기 단추, 설정, 안내와 layer 만들기, 고른 점과 segment의
// Inspector.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorView.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Splines/TerrainSplineSegment.generated.h>
#include <Terrain/Splines/TerrainSplineSegment.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Text/TextLabel.h>

#include "../../../Developer/TerrainTools/Tests/TerrainTestSplineMeshes.h"
#include "../../../Runtime/Terrain/Tests/TerrainSplineSocketTestSupport.h"
#include "../Private/Mode/TerrainEditText.h"
#include "../Private/Panel/Spline/TerrainSplineDetails.h"
#include "../Private/Panel/Spline/TerrainSplineSocketChoices.h"
#include "../Private/Tools/Spline/TerrainSplineStep.h"
#include "TerrainPanelTestSupport.h"
#include "TerrainSplineModeTestSupport.h"

namespace rocks::test::terrain_editor::spline_panel_tests_file {

using namespace rocks::test::terrain_spline;
using namespace panel_support;
using namespace spline_mode_support;

namespace {

// 단추의 차례다: 앞의 셋, 이어진 모두, 뒤의 셋, 종류 바꾸기.
constexpr usize DetailsAllButton = 3;
constexpr usize DetailsNextButton = 4;
constexpr usize DetailsSwitchButton = 7;
constexpr usize DetailsButtonCount = 8;

constexpr StringView DetailsMeshPath = "/Game/Meshes/Crossing";
constexpr double DetailsReach = 100.0;

using SplinePanelScene = PanelSceneOf<SplineModeScene>;

// 고른 것을 보이는 Inspector 하나를 더한 장면이다.
struct SplineDetailsScene : SplinePanelScene {
    explicit SplineDetailsScene(AssetEnv& env) noexcept
        : SplinePanelScene(env), layouts(env.allocator) {
    }

    ~SplineDetailsScene() {
        socketCell.Reset();
        inspector.Reset();
        details.Reset();
    }

    bool MakeDetails() noexcept {
        auto made = SharedPtr<TerrainSplineDetails>::TryMake(allocator, allocator, modes);
        auto view =
            SharedPtr<editor::InspectorView>::TryMake(allocator, allocator, shaper, ui::Platform{});
        if (!made || !view || !made.Value()->Register(layouts) ||
            !view.Value()->Initialize({.editors = &editors, .layouts = &layouts})) {
            return false;
        }

        details = made.Value();
        inspector = view.Value();
        return true;
    }

    bool Inspect(Span<const ObjectHandle> objects) noexcept {
        editor::EditorLevelSession& levels = *tools.setup.level.levels;
        const bool isSet = inspector
                               ->SetTargets({.document = levels.Document(),
                                             .commands = &levels.Commands(),
                                             .objects = objects})
                               .IsOk();
        inspector->FlushPending();
        return isSet;
    }

    // 맨 위 범주에서 이름표가 tag인 줄을 찾아 item에 담는다. 같은 범주에 보통 필드의 줄도 있다.
    bool FindDetail(StringView tag, ui::PropertyGridItem& item) noexcept {
        ui::PropertyGridSource& rows = inspector->Grid()->Source();
        const uint64 top = rows.RootCount() > 0 ? rows.RootKey(0) : 0;
        for (uint32 index = 0; top != 0 && index < rows.ChildCount(top); ++index) {
            StringView before;
            StringView name;
            if (rows.Describe(rows.ChildKey(top, index), item) &&
                item.persistId.Split("/Terrain Spline/", before, name) && name == tag) {
                return true;
            }
        }

        return false;
    }

    bool HasDetail(StringView tag) noexcept {
        ui::PropertyGridItem item;
        return FindDetail(tag, item);
    }

    // tag 줄의 칸을 새로 만든다. 없으면 null이다.
    SharedPtr<ui::Element> DetailCell(StringView tag) noexcept {
        ui::PropertyGridSource& rows = inspector->Grid()->Source();
        ui::PropertyGridItem item;
        if (!FindDetail(tag, item)) {
            return {};
        }

        auto whole = rows.MakeWholeRowElement(item, allocator);
        if (whole && whole.Value()) {
            return whole.Value();
        }

        auto made = rows.MakeValueElement(item, allocator);
        return made ? made.Value() : SharedPtr<ui::Element>{};
    }

    // side("start"나 "end") 아래 "Socket Name"의 칸을 새로 만든다. 목록이 아니면 null이다.
    ui::SearchableComboBox* SocketCombo(StringView side) noexcept {
        ui::PropertyGridSource& rows = inspector->Grid()->Source();
        ui::PropertyGridItem item;
        socketCell.Reset();
        if (!FindDetail(side, item)) {
            return nullptr;
        }

        const uint64 key = item.key;
        for (uint32 index = 0; index < rows.ChildCount(key); ++index) {
            if (rows.Describe(rows.ChildKey(key, index), item) &&
                item.internalName == "socketName") {
                auto made = rows.MakeValueElement(item, allocator);
                socketCell = made ? made.Value() : SharedPtr<ui::Element>{};
            }
        }

        return ui::ElementCast<ui::SearchableComboBox>(socketCell.Get());
    }

    // segment 0의 끝의 목록에서 label을 고른다.
    bool PickEndSocket(StringView label) noexcept {
        inspector->FlushPending();
        ui::SearchableComboBox* combo = SocketCombo("end");
        for (usize index = 0; combo != nullptr && index < combo->OptionCount(); ++index) {
            if (combo->OptionAt(index) == label) {
                return combo->Combo()
                           ->Select(static_cast<int32>(index), ui::SelectionCause::Pointer)
                           .IsOk() &&
                       Settle();
            }
        }

        return false;
    }

    bool PressDetail(const SharedPtr<ui::Element>& cell, usize button) noexcept {
        auto* pressed = Part<ui::Button>(cell, button);
        CHECK(pressed != nullptr);
        if (pressed == nullptr) {
            return false;
        }

        // 화면에 붙은 칸은 프레임마다 한다.
        pressed->UpdateBoundAttributes();
        if (!pressed->IsEnabled()) {
            return false;
        }

        PressElement(*pressed);
        return Settle();
    }

    editor::InspectorClassLayouts layouts;
    SharedPtr<TerrainSplineDetails> details;
    SharedPtr<editor::InspectorView> inspector;
    // SocketCombo가 만든 칸이다.
    SharedPtr<ui::Element> socketCell;
};

} // namespace

TEST(TerrainSplinePanel_Rows) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplinePanelScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceBend() && scene.MakePanel() && scene.Update());
    REQUIRE(scene.HasCategory(0, "Splines",
                              {{"SplineSelectAll", "SplineAutoRotate", "SplineAutoRotateForward",
                                "SplineNotice", "SplineCreateLayer"}}));
    CHECK(scene.HasEditLayers(1) && scene.Rows().RootCount() == 3);

    const SharedPtr<ui::Element> all = scene.MakeCell("SplineSelectAll");
    REQUIRE(all && Part<ui::Button>(all, 0) != nullptr && Part<ui::Button>(all, 1) != nullptr);
    PressElement(*Part<ui::Button>(all, 0));
    REQUIRE(scene.Update());
    CHECK(scene.Shows({scene.Point(0), scene.Point(1), scene.Point(2)}));
    PressElement(*Part<ui::Button>(all, 1));
    REQUIRE(scene.Update());
    CHECK(scene.Shows({scene.Segment(0), scene.Segment(1)}));

    // 두 설정은 따로고 도구 문서의 undo에 남지 않는다.
    const usize undo = scene.SettingsUndo();
    const SharedPtr<ui::Element> rotates = scene.MakeCell("SplineAutoRotate");
    const SharedPtr<ui::Element> forward = scene.MakeCell("SplineAutoRotateForward");
    REQUIRE(rotates && forward);
    auto* rotatesBox = Part<ui::CheckBox>(rotates);
    auto* forwardBox = Part<ui::CheckBox>(forward);
    REQUIRE(rotatesBox != nullptr && forwardBox != nullptr);
    CHECK(rotatesBox->GetState() == ui::CheckState::Checked);
    CHECK(forwardBox->GetState() == ui::CheckState::Unchecked);
    PressElement(*forwardBox);
    PressElement(*rotatesBox);
    REQUIRE(scene.Update());
    CHECK(!scene.Mode()->SplineOptions().autoRotates);
    CHECK(scene.Mode()->SplineOptions().rotatesForward && scene.SettingsUndo() == undo);
    // 다른 창이 바꾼 값도 따라온다.
    scene.Mode()->SetSplineOptions(TerrainSplineOptions{});
    REQUIRE(scene.Update());
    CHECK(rotatesBox->GetState() == ui::CheckState::Checked);
    CHECK(forwardBox->GetState() == ui::CheckState::Unchecked);
}

// spline layer가 없으면 알리고 만들 수 있다. 고른 edit layer는 그대로다.
TEST(TerrainSplinePanel_CreatesLayer) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplinePanelScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.MakePanel() && scene.Update());
    const Guid chosen = scene.Mode()->EditLayer();
    const SharedPtr<ui::Element> notice = scene.MakeCell("SplineNotice");
    auto* box = Part<ui::NoticeBox>(notice);
    REQUIRE(box != nullptr);
    CHECK(box->GetVisibility() == ui::Visibility::Visible);
    CHECK(PanelShowsAs(TerrainSplinesNoLayerText(), box->Message()));

    const SharedPtr<ui::Element> create = scene.MakeCell("SplineCreateLayer");
    auto* button = Part<ui::Button>(create);
    REQUIRE(button != nullptr);
    const usize undo = scene.Level().UndoCount();
    PressElement(*button);
    REQUIRE(scene.Update());
    CHECK(!scene.Mode()->LacksSplineLayer() && scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Mode()->EditLayer() == chosen && scene.RowKey("SplineCreateLayer") == 0);
    const SharedPtr<ui::Element> after = scene.MakeCell("SplineNotice");
    REQUIRE(Part<ui::NoticeBox>(after) != nullptr);
    CHECK(Part<ui::NoticeBox>(after)->GetVisibility() != ui::Visibility::Visible);
    REQUIRE(scene.Undo() && scene.Update());
    CHECK(scene.RowKey("SplineCreateLayer") != 0);

    // 다른 도구에는 없다.
    REQUIRE(scene.Mode()->SetTool(TerrainToolKind::Select) && scene.Update());
    CHECK(scene.RowKey("SplineSelectAll") == 0 && scene.RowKey("SplineNotice") == 0);
    CHECK(scene.HasNoLogs());
}

// 지형에 없는 칠 layer의 이름을 쓰면 알린다.
TEST(TerrainSplinePanel_ShowsIssue) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplinePanelScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceRoad() && scene.MakePanel());
    scene.Mode()->CreateSplineLayer(*scene.panel);
    REQUIRE(scene.Update() && !scene.Mode()->SplineNotice());
    World& world = scene.tools.setup.GetWorld();
    auto gravel = world.Objects().Names()->TryIntern("Gravel");
    REQUIRE(gravel && scene.Edit([&](TerrainSplineEdit& edit) noexcept {
        TerrainSplineSegmentValues values = edit.Network().segments[0];
        values.layerName = gravel.Value();
        return edit.SetSegment(0, values).IsOk();
    }));
    REQUIRE(scene.Update());
    const Optional<TerrainEditNotice> notice = scene.Mode()->SplineNotice();
    REQUIRE(notice);
    CHECK(notice->kind == ui::NoticeKind::Warning);
    CHECK(PanelShowsAs(notice->message,
                       "The splines name the paint layer \"Gravel\", but this terrain has no such "
                       "target layer, so it is not painted."));
    REQUIRE(scene.Undo() && scene.Update());
    CHECK(!scene.Mode()->SplineNotice());
}

// socket의 이름은 보이는 segment 모두의 점 메시에 있는 것만 낸다. 없는 까닭은 지금 이름에 붙는다.
TEST(TerrainSplineDetails_SocketChoices) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineDetailsScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceBend());
    World& world = scene.tools.setup.GetWorld();
    const auto intern = [&](StringView text) noexcept {
        auto name = world.Objects().Names()->TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name();
    };
    const auto make = [&](const auto& names) noexcept {
        TerrainSplineMeshInfo info;
        for (const StringView name : names) {
            CHECK(info.sockets.TryPushBack(SplineTestSocket(intern(name), Vec3d())));
        }

        return info;
    };
    TerrainFakeSplineMeshes meshes;
    const StringView crossing[] = {"North", "East", "North", "West"};
    const StringView bridge[] = {"West", "North"};
    REQUIRE(meshes.Set(SplineCrossing, make(crossing)));
    REQUIRE(meshes.Set(SplineBridge, make(bridge)));
    const auto place = [&](uint32 point, const AssetId& mesh) noexcept {
        return scene.Edit([&](TerrainSplineEdit& edit) noexcept {
            TerrainSplinePointValues values = edit.Network().points[point];
            return SetSplineTestMesh(values, mesh) && edit.SetPoint(point, values).IsOk();
        });
    };

    TerrainSplineSocketChoices choices;
    REQUIRE(choices.segments.TryPushBack(scene.Segment(0)));
    REQUIRE(choices.segments.TryPushBack(scene.Segment(1)));
    Array<String> names(env.allocator);
    const auto shows = [&](StringView name, StringView label) noexcept {
        String shown(env.allocator);
        CHECK(choices.Describe(name, shown));
        return shown.View() == label;
    };

    // 두 segment의 시작은 점 0과 1이다.
    REQUIRE(place(0, SplineCrossing));
    REQUIRE(choices.Read(world, meshes, names));
    CHECK(names.IsEmpty() && shows("North", "North (no mesh)"));
    REQUIRE(place(1, SplineBridge));
    REQUIRE(choices.Read(world, meshes, names));
    CHECK(names.Size() == 2 && names[0].View() == "North" && names[1].View() == "West");
    CHECK(shows("West", "West") && shows("East", "East (missing)"));

    // 하나라도 읽지 못하면 그 까닭이 먼저다. 끝은 점 1과, 메시가 없는 2다.
    names.Clear();
    REQUIRE(place(1, AssetId{Guid{7, 7}}));
    REQUIRE(choices.Read(world, meshes, names));
    CHECK(names.IsEmpty() && shows("West", "West (mesh not loaded)"));
    choices.isEnd = true;
    REQUIRE(choices.Read(world, meshes, names));
    CHECK(names.IsEmpty() && shows("West", "West (mesh not loaded)"));
}

// Inspector에서 "Socket Name"은 목록이다. 메시가 없으면 빈 값만 있다.
TEST(TerrainSplineDetails_SocketRow) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineDetailsScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceBend() && scene.MakePanel());
    REQUIRE(scene.MakeDetails() && scene.Click(scene.AtSegment(0)));
    const ObjectHandle segment[] = {scene.Segment(0)};
    REQUIRE(scene.Inspect(segment));
    for (const StringView side : {StringView("start"), StringView("end")}) {
        ui::SearchableComboBox* combo = scene.SocketCombo(side);
        REQUIRE(combo != nullptr && combo->Combo() != nullptr);
        CHECK(combo->OptionCount() == 1 && combo->Combo()->SelectedIndex() == 0);
    }

    CHECK(scene.HasNoLogs());
}

// 목록에서 고른 socket으로 끝이 옮겨 간다. undo 한 번이 모두 되돌린다. 빈 값을 고르면 가장 잘 보는
// socket이다.
TEST(TerrainSplineDetails_SocketRowPicks) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineDetailsScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceBend() && scene.MakePanel());
    const auto intern = [&](StringView text) noexcept {
        auto name = scene.tools.setup.GetWorld().Objects().Names()->TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name();
    };
    const TerrainSplineSocket north =
        SplineTestSocket(intern("North"), Vec3d(0.0, DetailsReach, 0.0), 90.0);
    const TerrainSplineSocket west =
        SplineTestSocket(intern("West"), Vec3d(-DetailsReach, 0.0, 0.0), 180.0);
    const TerrainSplineSocket sockets[] = {north, west};
    REQUIRE(scene.tools.setup.MakeSocketMesh(DetailsMeshPath, SplineCrossing, sockets));
    REQUIRE(scene.Edit([](TerrainSplineEdit& edit) noexcept {
        TerrainSplinePointValues values = edit.Network().points[1];
        values.rotation = Rotator<double>();
        return SetSplineTestMesh(values, SplineCrossing) && edit.SetPoint(1, values).IsOk();
    }));
    REQUIRE(scene.Settle());
    // 이웃인 점 0은 서쪽에 있다.
    const TerrainSplineNetwork placed = scene.Network();
    REQUIRE(placed.segments[0].endSocket == west);

    REQUIRE(scene.MakeDetails() && scene.Click(scene.AtSegment(0)));
    const ObjectHandle segment[] = {scene.Segment(0)};
    REQUIRE(scene.Inspect(segment));
    const usize undo = scene.Level().UndoCount();
    REQUIRE(scene.PickEndSocket("North"));
    const TerrainSplineSegmentValues picked = scene.Network().segments[0];
    CHECK(picked.endSocket == north && picked.endTangentLength > 0.0f);
    CHECK(picked.startSocket == placed.segments[0].startSocket);
    CHECK(scene.Level().UndoCount() == undo + 1);
    REQUIRE(scene.Undo());
    CHECK(scene.Network().IsSame(placed));
    REQUIRE(scene.Redo());
    CHECK(scene.Network().segments[0].endSocket == north);

    REQUIRE(scene.PickEndSocket("None"));
    CHECK(scene.Network().segments[0].endSocket == west);
    CHECK(scene.Level().UndoCount() == undo + 2 && scene.HasNoLogs());
}

// 도구가 고른 것을 보일 때만 맨 위에 줄이 있다.
TEST(TerrainSplineDetails_Rows) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineDetailsScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceBend() && scene.MakePanel());
    REQUIRE(scene.MakeDetails());
    const ObjectHandle points[] = {scene.Point(0), scene.Point(1)};
    const ObjectHandle segment[] = {scene.Segment(0)};
    REQUIRE(scene.Click(scene.AtPoint(0)));

    // 고르지 않은 점이 섞이면 보통 속성만 보인다.
    REQUIRE(scene.Inspect(points));
    CHECK(!scene.HasDetail("Owner") && !scene.HasDetail("SelectSplineElements"));
    CHECK(scene.HasDetail("location"));
    REQUIRE(scene.Inspect({points, 1}));
    CHECK(!scene.HasDetail("FlipSegments"));
    const SharedPtr<ui::Element> owner = scene.DetailCell("Owner");
    REQUIRE(owner && Part<ui::TextLabel>(owner) != nullptr);
    CHECK(Part<ui::TextLabel>(owner)->GetText().StartsWith("Owner: ",
                                                           StringComparison::CaseSensitive));

    const SharedPtr<ui::Element> steps = scene.DetailCell("SelectSplineElements");
    REQUIRE(steps && Part<ui::Button>(steps, DetailsButtonCount - 1) != nullptr);
    CHECK(Part<ui::Button>(steps, DetailsButtonCount) == nullptr);
    // 처음 점이라 앞으로 갈 수 없다.
    CHECK(!scene.PressDetail(steps, 0) && scene.Shows({scene.Point(0)}));
    CHECK(scene.PressDetail(steps, DetailsNextButton) && scene.Shows({scene.Point(1)}));
    CHECK(scene.PressDetail(steps, DetailsAllButton));
    CHECK(scene.Shows({scene.Point(0), scene.Point(1), scene.Point(2)}));
    CHECK(scene.PressDetail(steps, DetailsSwitchButton));
    CHECK(scene.Shows({scene.Segment(0), scene.Segment(1)}));

    // segment에는 뒤집기가 있다.
    REQUIRE(scene.Inspect(segment));
    const SharedPtr<ui::Element> flip = scene.DetailCell("FlipSegments");
    REQUIRE(flip && scene.HasDetail("Owner"));
    const uint32 start = scene.Network().segments[0].startPoint;
    CHECK(scene.PressDetail(flip, 0));
    CHECK(scene.Network().segments[0].endPoint == start);

    // 점과 segment를 함께 보이면 아무 줄도 없다.
    const ObjectHandle mixed[] = {scene.Point(0), scene.Segment(0)};
    REQUIRE(scene.Click(scene.AtPoint(0)));
    REQUIRE(scene.Click(scene.AtSegment(0), SplineTestShift));
    REQUIRE(scene.Shows({mixed[0], mixed[1]}) && scene.Inspect(mixed));
    CHECK(scene.inspector->Grid()->Source().RootCount() == 0);

    // 다른 도구로 가면 단추가 꺼지고, 다시 보이면 줄이 없다.
    REQUIRE(scene.Click(scene.AtSegment(0)) && scene.Inspect(segment));
    const SharedPtr<ui::Element> stale = scene.DetailCell("SelectSplineElements");
    REQUIRE(stale && scene.Mode()->SetTool(TerrainToolKind::Select) && scene.Settle());
    CHECK(!scene.PressDetail(stale, DetailsAllButton));
    REQUIRE(scene.Inspect(segment));
    CHECK(!scene.HasDetail("Owner") && scene.HasDetail("start"));

    // 등록을 풀면 배치가 없다.
    CHECK(scene.layouts.Size() == 2);
    scene.details->Unregister();
    CHECK(scene.layouts.Size() == 0);
    CHECK(scene.HasNoLogs());
}

} // namespace rocks::test::terrain_editor::spline_panel_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
