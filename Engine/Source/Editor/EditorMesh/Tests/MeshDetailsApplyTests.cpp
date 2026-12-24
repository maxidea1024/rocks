#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshDetailsTestSupport.h"

#include <Base/InitializerList.h>
#include <Mesh/MeshBuildSettings.generated.h>
#include <Object/EditorDisplayText.h>
#include <ToolElements/Dialogs/AppReturnType.h>
#include <UiFramework/Controls/VectorInputBox.h>

// 정적 메시 LOD Settings 범주와 빌드 설정 모으기·적용 시험이다(Docs/Design/MeshEditor 9.11절).
namespace mesh_details_apply_tests_file {

using namespace mesh_details_test;

namespace {

constexpr StringView LodFields[] = {"sourceLods"};
constexpr StringView SlotFields[] = {"materialSlots"};
constexpr StringView AutoFields[] = {"autoComputeLodScreenSize", "sourceLods"};
constexpr StringView PolyteFields[] = {"virtualGeometry"};

// 빌드 묶음의 행 차례다(9.5절 2).
constexpr StringView BuildTags[] = {"recomputeNormals",
                                    "recomputeTangents",
                                    "useMikkTSpace",
                                    "computeWeightedNormals",
                                    "removeDegenerates",
                                    "buildReversedIndexBuffer",
                                    "useHighPrecisionTangentBasis",
                                    "useFullPrecisionUVs",
                                    "generateLightmapUVs",
                                    "minLightmapResolution",
                                    "srcLightmapIndex",
                                    "dstLightmapIndex",
                                    "buildScale",
                                    "distanceFieldResolutionScale",
                                    "generateDistanceFieldAsIfTwoSided",
                                    "maxLumenMeshCards",
                                    "ApplyChanges"};

// 정적 메시의 LOD Settings 범주와 빌드 묶음까지 보는 Details다.
struct Builds : Sections {
    explicit Builds(Scene& scene, bool allLods = true) noexcept
        : Sections(scene, MeshEditorKind::Static, allLods, false), scene(scene) {
    }

    uint64 SettingsKey(StringView tag) noexcept {
        StringBuilder<> persist(allocator);
        CHECK(persist.TryAppendFormat("StaticMesh/LOD Settings/{}", tag));
        return view->FindField(persist.View()).Key();
    }

    uint64 BuildKey(uint32 lod, StringView tag) noexcept {
        StringBuilder<> path(allocator);
        CHECK(path.TryAppendFormat("BuildSettings/{}", tag));
        return KeyOf(lod, path.View());
    }

    SharedPtr<ui::Element> Cell(uint64 key) noexcept {
        ui::PropertyGridItem item;
        if (!Source().Describe(key, item)) {
            return {};
        }

        auto made = Source().MakeValueElement(item, allocator);
        return made ? made.Value() : SharedPtr<ui::Element>{};
    }

    bool RowEnabled(uint64 key) noexcept {
        ui::PropertyGridItem item;
        CHECK(Source().Describe(key, item));
        return item.enabled;
    }

    MeshBuildSettings Stored(usize lod) noexcept {
        MeshBuildSettings build;
        CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            build = mesh.sourceLods[lod].build;
            return true;
        }));
        return build;
    }

    float ScreenSize(usize lod) noexcept {
        float size = -1;
        CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            size = mesh.sourceLods[lod].screenSize.defaultValue;
            return true;
        }));
        return size;
    }

    bool AutoScreenSize() noexcept {
        bool automatic = false;
        CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            automatic = mesh.autoComputeLodScreenSize;
            return true;
        }));
        return automatic;
    }

    // LOD lod의 법선 다시 계산을 끈 값을 모은다.
    bool StageNormals(uint32 lod) noexcept {
        const MeshBuildSettings* now = layout->FindBuild(lod);
        if (now == nullptr) {
            return false;
        }

        MeshBuildSettings next = *now;
        next.recomputeNormals = false;
        return layout->StageBuild(lod, next);
    }

    bool Undo() noexcept {
        const bool done = scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess();
        view->FlushPending();
        return done;
    }

    bool Redo() noexcept {
        const bool done = scene.commands.Redo(scene.Header(scene.boxDoc)).IsSuccess();
        view->FlushPending();
        return done;
    }

    Scene& scene;
};

// Box에 LOD를 count개 더한다. 빈 원본도 정상 원본이다.
bool AddLods(Scene& scene, uint32 count, bool hasSource = true) noexcept {
    bool added = true;
    return scene.EditBox(LodFields, [&](StaticMesh& mesh) noexcept {
        for (uint32 index = 0; index < count; ++index) {
            StaticMeshSourceLod lod(scene.allocator);
            lod.hasSource = hasSource;
            added = mesh.sourceLods.TryPushBack(Move(lod)).IsOk() && added;
        }
    }) && added;
}

ui::CheckBox* AsCheck(const SharedPtr<ui::Element>& cell) noexcept {
    return ui::ElementCast<ui::CheckBox>(cell.Get());
}

ui::Button* ButtonIn(const SharedPtr<ui::Element>& cell) noexcept {
    return FindPart<ui::Button>(cell.Get(), [](const ui::Button&) noexcept { return true; });
}

// 스핀 칸을 글자 모드로 바꾸고 초점을 준다.
bool BeginTyping(ui::NumericEntryBox& box) noexcept {
    ui::SpinBox* spin = box.Spin();
    if (spin == nullptr || spin->Editor() == nullptr) {
        return false;
    }

    input::InputEvent enter;
    enter.type = input::InputEventType::KeyDown;
    enter.key = input::Key::Enter;
    (void)spin->OnKeyEvent({.user = SectionTestUser, .input = enter});
    spin->Editor()->OnFocusReceived(SectionTestUser);
    return spin->IsEditing();
}

// 배율 칸의 한 성분에 text를 쳐서 초점을 잃으며 확정한다.
bool TypeAxis(ui::VectorInputBox& box, uint32 axis, StringView text) noexcept {
    ui::NumericEntryBox* entry = box.Entry(axis);
    if (entry == nullptr || entry->TextBox() == nullptr) {
        return false;
    }

    ui::EditableText& editor = entry->TextBox()->Editor();
    editor.OnFocusReceived(SectionTestUser);
    const bool typed = editor.SetText(text).IsOk();
    editor.OnFocusLost(SectionTestUser);
    return typed;
}

// 닫기 물음 하나를 잡아 두고 시험이 답한다(9.7절).
struct CloseQuestion {
    explicit CloseQuestion(Builds& details) noexcept : layout(*details.layout) {
        layout.SetCloseHook(MeshDetailsLayout::CloseHook::CreateRaw(this, &CloseQuestion::Ask));
    }

    ~CloseQuestion() noexcept {
        layout.SetCloseHook({});
    }

    void Ask(const Text& text, MeshDetailsLayout::CloseAnswer&& answer) noexcept {
        ++asked;
        named = ShowsAs(text, "Would you like to apply level of detail changes to Box?\n\n"
                              "(No will lose all changes!)");
        pending = Move(answer);
    }

    // 묻기를 부른다(from은 hook이 있으면 쓰지 않는다).
    ErrorCode Begin(const ui::Element& from) noexcept {
        auto begun = layout.AskBeforeClose(
            from, MeshDetailsLayout::CloseReply::CreateLambda([this](bool close) noexcept {
                ++replies;
                closed = close;
            }));
        return begun ? ErrorCode::None : begun.Error();
    }

    void Answer(ui::AppReturnType answer) noexcept {
        MeshDetailsLayout::CloseAnswer call = Move(pending);
        pending = {};
        call.ExecuteIfBound(answer);
    }

    MeshDetailsLayout& layout;
    MeshDetailsLayout::CloseAnswer pending{};
    // 글이 에셋 이름을 넣은 UE 글인지다.
    bool named = false;
    uint32 asked = 0;
    uint32 replies = 0;
    bool closed = false;
};

} // namespace

// LOD 지우기 물음 하나를 잡아 두고 시험이 답한다(9.8절).
struct RemoveQuestion {
    explicit RemoveQuestion(Builds& details) noexcept : layout(details.layout) {
        layout->SetRemoveLodHook(
            MeshDetailsLayout::RemoveLodHook::CreateRaw(this, &RemoveQuestion::Ask));
    }

    ~RemoveQuestion() noexcept {
        layout->SetRemoveLodHook({});
    }

    void Ask(const Text& text, MeshDetailsLayout::ConfirmReply&& reply) noexcept {
        ++asked;
        namesLodOne = ShowsAs(text, "Are you sure you want to remove LOD 1 from Box?");
        pending = Move(reply);
    }

    void Answer(bool accepted) noexcept {
        MeshDetailsLayout::ConfirmReply call = Move(pending);
        pending = {};
        call.ExecuteIfBound(accepted);
    }

    SharedPtr<MeshDetailsLayout> layout;
    MeshDetailsLayout::ConfirmReply pending{};
    bool namesLodOne = false;
    uint32 asked = 0;
};

// Box에 화면 크기로 구분되는 LOD 둘을 더해 셋으로 만든다(1은 0.5, 2는 0.25).
bool MakeThreeLods(Scene& scene) noexcept {
    return AddLods(scene, 2) && scene.EditBox(LodFields, [](StaticMesh& mesh) noexcept {
        mesh.sourceLods[1].screenSize.defaultValue = 0.5f;
        mesh.sourceLods[2].screenSize.defaultValue = 0.25f;
    });
}

// LOD Settings 범주: 행 차례와 켜짐(LOD 하나면 Minimum LOD·Num Streamed LODs 꺼짐, LOD 수는 늘
// 꺼짐), 대신 보이는 기본 필드 행은 없다.
TEST(MeshDetailsApply_LodSettingsRows) {
    Scene scene;
    REQUIRE(scene.ready);
    Builds details(scene);
    REQUIRE(details.ready);
    const uint64 category = details.CategoryOf("LOD Settings");
    REQUIRE(category != 0u);
    const StringView tags[] = {"LODGroup",     "LODImport",      "MinLOD",      "NumStreamedLODs",
                               "NumberOfLODs", "AutoComputeLOD", "ApplyChanges"};
    REQUIRE(details.Source().ChildCount(category) == 7u);
    for (uint32 index = 0; index < 7; ++index) {
        const uint64 row = details.SettingsKey(tags[index]);
        CHECK(row != 0u);
        CHECK(details.Source().ChildKey(category, index) == row);
    }

    CHECK(details.SettingsKey("lodGroup") == 0u);
    CHECK(details.SettingsKey("minLod") == 0u);
    CHECK(details.SettingsKey("autoComputeLodScreenSize") == 0u);
    CHECK(details.RowEnabled(details.SettingsKey("LODGroup")));
    // LOD 임포트가 없는 창이면 콤보가 꺼진다.
    CHECK(!details.RowEnabled(details.SettingsKey("LODImport")));
    CHECK(!details.RowEnabled(details.SettingsKey("MinLOD")));
    CHECK(!details.RowEnabled(details.SettingsKey("NumStreamedLODs")));
    CHECK(!details.RowEnabled(details.SettingsKey("NumberOfLODs")));
    CHECK(details.RowEnabled(details.SettingsKey("AutoComputeLOD")));

    SharedPtr<ui::Element> count = details.Cell(details.SettingsKey("NumberOfLODs"));
    ui::NumericEntryBox* box = FindNumber(count.Get());
    REQUIRE(box != nullptr);
    CHECK(box->Value() && box->Value().Value() == 1.0);
    CHECK(TipShows(box, "Automatic mesh reduction is not available. Import LOD levels instead."));

    REQUIRE(AddLods(scene, 2));
    details.view->FlushPending();
    CHECK(details.RowEnabled(details.SettingsKey("MinLOD")));
    CHECK(details.RowEnabled(details.SettingsKey("NumStreamedLODs")));
    CHECK(!details.RowEnabled(details.SettingsKey("NumberOfLODs")));
    count = details.Cell(details.SettingsKey("NumberOfLODs"));
    box = FindNumber(count.Get());
    REQUIRE(box != nullptr);
    CHECK(box->Value() && box->Value().Value() == 3.0);
}

// 축소기가 없으면 스킨 메시에도 축소 묶음이 없고 빌드 묶음은 그대로다.
TEST(MeshDetailsApply_NoReducerHidesReduction) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal, true, false);
    REQUIRE(details.ready);
    for (uint32 lod = 0; lod < 3; ++lod) {
        CHECK(details.KeyOf(lod, "ReductionSettings") == 0u);
    }

    CHECK(details.KeyOf(0, "BuildSettings") != 0u);
    CHECK(details.view->FindField("SkeletalMesh/LOD Settings/ApplyChanges").Key() == 0u);
}

// Auto Compute를 끄면 자동 값이 LOD에 옮겨지고, 실행 취소 한 번에 둘 다 돌아온다. 체크도 따라온다.
TEST(MeshDetailsApply_AutoScreenSize) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(AddLods(scene, 1));
    Builds details(scene);
    REQUIRE(details.ready);
    SharedPtr<ui::Element> cell = details.Cell(details.SettingsKey("AutoComputeLOD"));
    ui::CheckBox* check = AsCheck(cell);
    REQUIRE(check != nullptr);
    CHECK(check->GetState() == ui::CheckState::Checked);
    editor::TransactionHistory& history = scene.boxDoc->History();
    const usize before = history.UndoCount();
    Press(*check);
    CHECK(!details.AutoScreenSize());
    CHECK(details.ScreenSize(0) == 1.0f);
    CHECK(details.ScreenSize(1) == 0.75f);
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == StringView("Set Auto Compute LOD Distances"));
    REQUIRE(details.Undo());
    CHECK(details.AutoScreenSize());
    CHECK(details.ScreenSize(0) == 0.0f);
    CHECK(details.ScreenSize(1) == 0.0f);
    CHECK(check->GetState() == ui::CheckState::Checked);

    // 밖에서 끄면 값은 그대로고 체크만 따라온다.
    REQUIRE(scene.EditBox(
        AutoFields, [](StaticMesh& mesh) noexcept { mesh.autoComputeLodScreenSize = false; }));
    CHECK(check->GetState() == ui::CheckState::Unchecked);
    details.layout->SetAutoScreenSize(true);
    CHECK(details.AutoScreenSize());
    CHECK(details.ScreenSize(1) == 0.0f);
}

// 빌드 묶음: 접혀 있고 행 차례·이름·범위가 필드 메타데이터와 같다. 원본 없는 LOD에는 없다.
TEST(MeshDetailsApply_BuildRows) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(AddLods(scene, 1, false));
    Builds details(scene);
    REQUIRE(details.ready);
    const uint64 group = details.KeyOf(0, "BuildSettings");
    REQUIRE(group != 0u);
    CHECK(details.KeyOf(1, "BuildSettings") == 0u);
    CHECK(details.layout->FindBuild(1) == nullptr);
    CHECK(details.layout->FindBuild(2) == nullptr);
    ui::PropertyGridItem item;
    REQUIRE(details.Source().Describe(group, item));
    CHECK(ShowsAs(item.displayName.text, "Build Settings"));
    CHECK(!details.Source().InitialExpansion(item, false, true));
    REQUIRE(details.Source().ChildCount(group) == 17u);
    const TypeSchema& schema = GeneratedType<MeshBuildSettings>::Schema();
    for (uint32 index = 0; index < 17; ++index) {
        const uint64 row = details.BuildKey(0, BuildTags[index]);
        CHECK(row != 0u);
        CHECK(details.Source().ChildKey(group, index) == row);
        for (const FieldSchema& field : schema.fields) {
            if (StringView(field.name.Data(), field.name.Size()) == BuildTags[index]) {
                String name(scene.allocator);
                REQUIRE(FieldDisplayNameSource(field, name));
                REQUIRE(details.Source().Describe(row, item));
                CHECK(ShowsAs(item.displayName.text, name.View()));
            }
        }
    }

    REQUIRE(details.Source().Describe(details.BuildKey(0, "buildScale"), item));
    CHECK(!item.toolTip.text.SourcePattern().IsEmpty());

    // 범위 밖 글은 필드 범위(1-2048)로 잘린다.
    SharedPtr<ui::Element> cell = details.Cell(details.BuildKey(0, "minLightmapResolution"));
    ui::NumericEntryBox* box = FindNumber(cell.Get());
    REQUIRE(box != nullptr);
    CHECK(box->Value() && box->Value().Value() == 64.0);
    REQUIRE(TypeNumber(*box, "5000"));
    REQUIRE(details.layout->FindBuild(0) != nullptr);
    CHECK(details.layout->FindBuild(0)->minLightmapResolution == 2048);
}

// 고쳐도 메시·revision·실행 취소 기록은 그대로고 두 단추가 켜진다. 값을 되돌리면 꺼진다.
TEST(MeshDetailsApply_StagingLeavesTheMesh) {
    Scene scene;
    REQUIRE(scene.ready);
    Builds details(scene);
    REQUIRE(details.ready);
    SharedPtr<ui::Element> topCell = details.Cell(details.SettingsKey("ApplyChanges"));
    SharedPtr<ui::Element> groupCell = details.Cell(details.BuildKey(0, "ApplyChanges"));
    SharedPtr<ui::Element> normals = details.Cell(details.BuildKey(0, "recomputeNormals"));
    ui::Button* top = ButtonIn(topCell);
    ui::Button* group = ButtonIn(groupCell);
    ui::CheckBox* check = AsCheck(normals);
    REQUIRE(top != nullptr);
    REQUIRE(group != nullptr);
    REQUIRE(check != nullptr);
    CHECK(static_cast<ui::Element*>(top) != topCell.Get());
    CHECK(!top->IsEnabled());
    CHECK(!group->IsEnabled());

    const uint64 revision = scene.boxDoc->Revision();
    const usize undo = scene.boxDoc->History().UndoCount();
    Press(*check);
    CHECK(details.layout->IsApplyNeeded());
    CHECK(details.layout->IsBuildStaged(0));
    CHECK(top->IsEnabled());
    CHECK(group->IsEnabled());
    CHECK(!details.layout->FindBuild(0)->recomputeNormals);
    CHECK(details.Stored(0).recomputeNormals);
    CHECK(scene.boxDoc->Revision() == revision);
    CHECK(scene.boxDoc->History().UndoCount() == undo);

    Press(*check);
    CHECK(!details.layout->IsApplyNeeded());
    CHECK(!top->IsEnabled());
    CHECK(!group->IsEnabled());
    CHECK(details.layout->ApplyChanges());
    CHECK(scene.boxDoc->History().UndoCount() == undo);
}

// 다른 LOD를 보고 돌아와도 모은 값이 남고, 새로 만든 칸이 그 값을 보인다.
TEST(MeshDetailsApply_StagedValueSurvivesLodSwitch) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(AddLods(scene, 1));
    Builds details(scene, false);
    REQUIRE(details.ready);
    REQUIRE(details.StageNormals(0));
    details.layout->SelectLod(1);
    CHECK(details.BuildKey(0, "recomputeNormals") == 0u);
    SharedPtr<ui::Element> other = details.Cell(details.BuildKey(1, "recomputeNormals"));
    REQUIRE(AsCheck(other) != nullptr);
    CHECK(AsCheck(other)->GetState() == ui::CheckState::Checked);
    SharedPtr<ui::Element> apply = details.Cell(details.BuildKey(1, "ApplyChanges"));
    REQUIRE(ButtonIn(apply) != nullptr);
    CHECK(ButtonIn(apply)->IsEnabled());
    details.layout->SelectLod(0);
    SharedPtr<ui::Element> again = details.Cell(details.BuildKey(0, "recomputeNormals"));
    REQUIRE(AsCheck(again) != nullptr);
    CHECK(AsCheck(again)->GetState() == ui::CheckState::Unchecked);
}

// 단추를 누르면 모은 LOD가 실행 취소 하나로 쓰이고 Warning이 없다. 실행 취소·다시 하기에 칸이
// 따라온다.
TEST(MeshDetailsApply_ApplyUndoRedo) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(AddLods(scene, 2));
    Builds details(scene);
    REQUIRE(details.ready);
    SharedPtr<ui::Element> apply = details.Cell(details.SettingsKey("ApplyChanges"));
    SharedPtr<ui::Element> cell = details.Cell(details.BuildKey(2, "maxLumenMeshCards"));
    ui::NumericEntryBox* box = FindNumber(cell.Get());
    REQUIRE(ButtonIn(apply) != nullptr);
    REQUIRE(box != nullptr);
    REQUIRE(details.StageNormals(0));
    REQUIRE(TypeNumber(*box, "20"));
    editor::TransactionHistory& history = scene.boxDoc->History();
    const usize before = history.UndoCount();
    WarningCapture logs;
    Press(*ButtonIn(apply));
    CHECK(logs.Take() == 0u);
    CHECK(!details.Stored(0).recomputeNormals);
    CHECK(AreMeshBuildSettingsEqual(details.Stored(1), MeshBuildSettings{}));
    CHECK(details.Stored(2).maxLumenMeshCards == 20);
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == StringView("Apply Changes"));
    CHECK(!details.layout->IsApplyNeeded());
    CHECK(!ButtonIn(apply)->IsEnabled());
    // 화면 크기가 자동이면 건드리지 않는다.
    CHECK(details.ScreenSize(0) == 0.0f);

    REQUIRE(details.Undo());
    CHECK(details.Stored(0).recomputeNormals);
    CHECK(details.Stored(2).maxLumenMeshCards == 12);
    CHECK(box->Value() && box->Value().Value() == 12.0);
    CHECK(!details.layout->IsApplyNeeded());
    REQUIRE(details.Redo());
    CHECK(details.Stored(2).maxLumenMeshCards == 20);
    CHECK(box->Value() && box->Value().Value() == 20.0);
    CHECK(logs.Take() == 0u);
}

// 메시가 밖에서 바뀔 때: 관련 없는 편집이면 그대로, 그 LOD의 값이 바뀌면 그 LOD만 Warning과 함께
// 버림, 모은 값과 같아지면 조용히 지움.
TEST(MeshDetailsApply_OutsideChanges) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(AddLods(scene, 1));
    Builds details(scene);
    REQUIRE(details.ready);
    REQUIRE(details.StageNormals(0));
    REQUIRE(details.StageNormals(1));
    WarningCapture logs;
    REQUIRE(scene.EditBox(SlotFields, [&](StaticMesh& mesh) noexcept {
        mesh.materialSlots[1].slotName = scene.Intern("Other");
    }));
    CHECK(details.layout->IsBuildStaged(0) && details.layout->IsBuildStaged(1));
    CHECK(logs.Take() == 0u);

    REQUIRE(scene.EditBox(LodFields, [](StaticMesh& mesh) noexcept {
        mesh.sourceLods[1].build.computeWeightedNormals = true;
    }));
    CHECK(details.layout->IsBuildStaged(0));
    CHECK(!details.layout->IsBuildStaged(1));
    CHECK(details.layout->FindBuild(1)->recomputeNormals);
    CHECK(details.layout->FindBuild(1)->computeWeightedNormals);
    CHECK(logs.Take() == 1u);

    REQUIRE(scene.EditBox(LodFields, [](StaticMesh& mesh) noexcept {
        mesh.sourceLods[0].build.recomputeNormals = false;
    }));
    CHECK(!details.layout->IsApplyNeeded());
    CHECK(logs.Take() == 0u);
}

// LOD의 원본이 없어지거나 LOD 수가 바뀌면 모은 값을 버린다.
TEST(MeshDetailsApply_LostLodsDropStagedValues) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(AddLods(scene, 1));
    Builds details(scene);
    REQUIRE(details.ready);
    REQUIRE(details.StageNormals(0));
    REQUIRE(details.StageNormals(1));
    WarningCapture logs;
    REQUIRE(scene.EditBox(LodFields,
                          [](StaticMesh& mesh) noexcept { mesh.sourceLods[1].hasSource = false; }));
    CHECK(details.layout->IsBuildStaged(0));
    CHECK(!details.layout->IsBuildStaged(1));
    CHECK(logs.Take() == 1u);
    REQUIRE(scene.EditBox(LodFields,
                          [](StaticMesh& mesh) noexcept { CHECK(mesh.sourceLods.TryPopBack()); }));
    CHECK(!details.layout->IsApplyNeeded());
    CHECK(logs.Take() == 1u);
}

// 치던 칸: 고치지 않은 글은 실행 취소를 따라가 초점을 잃어도 모이지 않고, 다시 짓기 전의 칸은
// 모으지 못한다.
TEST(MeshDetailsApply_LateCommits) {
    Scene scene;
    REQUIRE(scene.ready);
    Builds details(scene);
    REQUIRE(details.ready);
    MeshBuildSettings changed = *details.layout->FindBuild(0);
    changed.minLightmapResolution = 128;
    REQUIRE(details.layout->StageBuild(0, changed));
    REQUIRE(details.layout->ApplyChanges());
    SharedPtr<ui::Element> cell = details.Cell(details.BuildKey(0, "minLightmapResolution"));
    ui::NumericEntryBox* box = FindNumber(cell.Get());
    REQUIRE(box != nullptr);
    REQUIRE(BeginTyping(*box));
    CHECK(box->Spin()->Editor()->GetText() == StringView("128"));
    REQUIRE(details.Undo());
    CHECK(box->Spin()->Editor()->GetText() == StringView("64"));
    // Esc도 옛 글로 돌리지 않는다.
    input::InputEvent escape;
    escape.type = input::InputEventType::KeyDown;
    escape.key = input::Key::Escape;
    (void)box->Spin()->Editor()->OnKeyEvent({.user = SectionTestUser, .input = escape});
    CHECK(box->Spin()->Editor()->GetText() == StringView("64"));
    box->Spin()->Editor()->OnFocusLost(SectionTestUser);
    CHECK(!details.layout->IsApplyNeeded());
    CHECK(details.layout->FindBuild(0)->minLightmapResolution == 64);

    // LOD를 더하면 다시 짓는다. 옛 칸의 확정은 버린다(체크도 같다).
    SharedPtr<ui::Element> flag = details.Cell(details.BuildKey(0, "recomputeNormals"));
    REQUIRE(AsCheck(flag) != nullptr);
    REQUIRE(AddLods(scene, 1));
    details.view->FlushPending();
    REQUIRE(TypeNumber(*box, "256"));
    Press(*flag);
    CHECK(!details.layout->IsApplyNeeded());
}

// 배율: 0에 가깝거나 빌드가 받지 않는 값은 앞 값으로 돌아간다. 고치지 않은 글을 확정해도 모이지
// 않는다(표시 자리보다 정밀한 값).
TEST(MeshDetailsApply_BuildScale) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.EditBox(LodFields, [](StaticMesh& mesh) noexcept {
        mesh.sourceLods[0].build.buildScale.y = 1.0 / 3.0;
    }));
    Builds details(scene);
    REQUIRE(details.ready);
    SharedPtr<ui::Element> cell = details.Cell(details.BuildKey(0, "buildScale"));
    ui::VectorInputBox* box = ui::ElementCast<ui::VectorInputBox>(cell.Get());
    REQUIRE(box != nullptr);
    for (const StringView text : {StringView("0"), StringView("0.000000001")}) {
        REQUIRE(TypeAxis(*box, 0, text));
        CHECK(!details.layout->IsApplyNeeded());
        CHECK(box->Component(0) && box->Component(0).Value() == 1.0);
    }

    ui::EditableText& second = box->Entry(1)->TextBox()->Editor();
    second.OnFocusReceived(SectionTestUser);
    second.OnFocusLost(SectionTestUser);
    CHECK(!details.layout->IsApplyNeeded());
    CHECK(details.layout->FindBuild(0)->buildScale.y == 1.0 / 3.0);

    REQUIRE(TypeAxis(*box, 2, "-2"));
    CHECK(details.layout->IsApplyNeeded());
    CHECK(details.layout->FindBuild(0)->buildScale.z == -2.0);
    MeshBuildSettings huge = *details.layout->FindBuild(0);
    huge.buildScale.x = 1e39;
    CHECK(!details.layout->StageBuild(0, huge));
    CHECK(details.layout->FindBuild(0)->buildScale.x == 1.0);
}

// 저장된 값이 필드 범위 밖이면 칸은 잘라 보이고, 고치지 않고 초점을 잃어도 모으지 않는다.
TEST(MeshDetailsApply_OutOfRangeStoredValue) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.EditBox(LodFields, [](StaticMesh& mesh) noexcept {
        mesh.sourceLods[0].build.minLightmapResolution = 0;
    }));
    Builds details(scene);
    REQUIRE(details.ready);
    SharedPtr<ui::Element> cell = details.Cell(details.BuildKey(0, "minLightmapResolution"));
    ui::NumericEntryBox* box = FindNumber(cell.Get());
    REQUIRE(box != nullptr);
    REQUIRE(BeginTyping(*box));
    CHECK(box->Spin()->Editor()->GetText() == StringView("1"));
    box->Spin()->Editor()->OnFocusLost(SectionTestUser);
    CHECK(!details.layout->IsApplyNeeded());
    CHECK(details.layout->FindBuild(0)->minLightmapResolution == 0);
    REQUIRE(TypeNumber(*box, "32"));
    CHECK(details.layout->FindBuild(0)->minLightmapResolution == 32);
}

// Polyte를 켜면 Remove Degenerates가 꺼진다.
TEST(MeshDetailsApply_PolyteLocksRemoveDegenerates) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.EditBox(PolyteFields,
                          [](StaticMesh& mesh) noexcept { mesh.virtualGeometry.enabled = false; }));
    Builds details(scene);
    REQUIRE(details.ready);
    CHECK(details.RowEnabled(details.BuildKey(0, "removeDegenerates")));
    REQUIRE(scene.EditBox(PolyteFields,
                          [](StaticMesh& mesh) noexcept { mesh.virtualGeometry.enabled = true; }));
    details.view->FlushPending();
    CHECK(!details.RowEnabled(details.BuildKey(0, "removeDegenerates")));
    CHECK(details.RowEnabled(details.BuildKey(0, "recomputeNormals")));
}

// 읽기 전용 문서: 행과 단추가 꺼지고 모으기는 Warning 뒤 거절된다.
TEST(MeshDetailsApply_ReadOnlyDocument) {
    Scene scene;
    REQUIRE(scene.ready);
    scene.boxDoc->SetReadOnly(true);
    Builds details(scene);
    REQUIRE(details.ready);
    for (const StringView tag :
         {StringView("LODGroup"), StringView("AutoComputeLOD"), StringView("ApplyChanges")}) {
        CHECK(!details.RowEnabled(details.SettingsKey(tag)));
    }

    for (const StringView tag : BuildTags) {
        CHECK(!details.RowEnabled(details.BuildKey(0, tag)));
    }

    WarningCapture logs;
    CHECK(!details.StageNormals(0));
    CHECK(logs.Take() == 1u);
    CHECK(!details.layout->IsApplyNeeded());
    SharedPtr<ui::Element> apply = details.Cell(details.SettingsKey("ApplyChanges"));
    REQUIRE(ButtonIn(apply) != nullptr);
    CHECK(!ButtonIn(apply)->IsEnabled());
}

// 적용하지 못하면 모은 값이 남는다. 창을 닫은 뒤의 동작은 아무 일도 하지 않는다.
TEST(MeshDetailsApply_FailedApplyAndRelease) {
    Scene scene;
    REQUIRE(scene.ready);
    Builds details(scene);
    REQUIRE(details.ready);
    SharedPtr<ui::Element> cell = details.Cell(details.BuildKey(0, "minLightmapResolution"));
    SharedPtr<ui::Element> apply = details.Cell(details.SettingsKey("ApplyChanges"));
    ui::NumericEntryBox* box = FindNumber(cell.Get());
    REQUIRE(box != nullptr);
    REQUIRE(ButtonIn(apply) != nullptr);
    REQUIRE(details.StageNormals(0));
    WarningCapture logs;
    scene.boxDoc->SetReadOnly(true);
    CHECK(!details.layout->ApplyChanges());
    CHECK(logs.Take() == 1u);
    CHECK(details.layout->IsBuildStaged(0));
    scene.boxDoc->SetReadOnly(false);

    const uint64 revision = scene.boxDoc->Revision();
    details.layout->Release();
    CHECK(TypeNumber(*box, "256"));
    Press(*ButtonIn(apply));
    CHECK(!details.layout->ApplyChanges());
    details.layout->SetAutoScreenSize(false);
    CHECK(scene.boxDoc->Revision() == revision);
    CHECK(details.Stored(0).recomputeNormals);
}

// 물을 것이 없으면(모은 값 없음·읽기 전용) 묻지 않고 닫아도 된다고 답한다.
TEST(MeshDetailsApply_CloseWithoutChanges) {
    Scene scene;
    REQUIRE(scene.ready);
    Builds details(scene);
    REQUIRE(details.ready);
    CloseQuestion question(details);
    CHECK(!details.layout->HasUnapplied());
    CHECK(question.Begin(*details.view) == ErrorCode::None);
    CHECK(question.asked == 0u);
    CHECK(question.replies == 1u);
    CHECK(question.closed);

    REQUIRE(details.StageNormals(0));
    CHECK(details.layout->HasUnapplied());
    scene.boxDoc->SetReadOnly(true);
    CHECK(!details.layout->HasUnapplied());
    question.closed = false;
    CHECK(question.Begin(*details.view) == ErrorCode::None);
    CHECK(question.asked == 0u);
    CHECK(question.replies == 2u);
    CHECK(question.closed);
    CHECK(details.layout->IsBuildStaged(0));
    scene.boxDoc->SetReadOnly(false);
}

// Yes: 적용하고 참이다. 글은 에셋 이름을 보이고, 답하기 전의 두 번째 물음은 Busy다.
TEST(MeshDetailsApply_CloseYes) {
    Scene scene;
    REQUIRE(scene.ready);
    Builds details(scene);
    REQUIRE(details.ready);
    CloseQuestion question(details);
    REQUIRE(details.StageNormals(0));
    CHECK(question.Begin(*details.view) == ErrorCode::None);
    CHECK(question.asked == 1u);
    CHECK(question.replies == 0u);
    CHECK(question.named);
    CHECK(question.Begin(*details.view) == ErrorCode::Busy);
    CHECK(question.asked == 1u);

    question.Answer(ui::AppReturnType::Yes);
    CHECK(question.replies == 1u);
    CHECK(question.closed);
    CHECK(!details.Stored(0).recomputeNormals);
    CHECK(!details.layout->HasUnapplied());
}

// Yes인데 적용하지 못하면 거짓이고 모은 값이 남는다.
TEST(MeshDetailsApply_CloseYesFails) {
    Scene scene;
    REQUIRE(scene.ready);
    Builds details(scene);
    REQUIRE(details.ready);
    CloseQuestion question(details);
    REQUIRE(details.StageNormals(0));
    CHECK(question.Begin(*details.view) == ErrorCode::None);
    question.closed = true;
    WarningCapture logs;
    scene.boxDoc->SetReadOnly(true);
    question.Answer(ui::AppReturnType::Yes);
    CHECK(logs.Take() == 1u);
    CHECK(question.replies == 1u);
    CHECK(!question.closed);
    CHECK(details.layout->IsBuildStaged(0));
    scene.boxDoc->SetReadOnly(false);
}

// No는 참, Cancel은 거짓이고 둘 다 메시와 모은 값을 그대로 둔다. 답한 뒤에는 다시 물을 수 있다.
TEST(MeshDetailsApply_CloseNoAndCancel) {
    Scene scene;
    REQUIRE(scene.ready);
    Builds details(scene);
    REQUIRE(details.ready);
    CloseQuestion question(details);
    REQUIRE(details.StageNormals(0));
    const uint64 revision = scene.boxDoc->Revision();
    question.closed = true;
    CHECK(question.Begin(*details.view) == ErrorCode::None);
    question.Answer(ui::AppReturnType::Cancel);
    CHECK(question.replies == 1u);
    CHECK(!question.closed);
    CHECK(details.layout->HasUnapplied());

    CHECK(question.Begin(*details.view) == ErrorCode::None);
    question.Answer(ui::AppReturnType::No);
    CHECK(question.asked == 2u);
    CHECK(question.replies == 2u);
    CHECK(question.closed);
    CHECK(details.layout->HasUnapplied());
    CHECK(scene.boxDoc->Revision() == revision);
}

// 묻는 동안 창이 닫히면 늦은 답이 와도 부르지 않는다. 닫힌 뒤의 물음은 NotReady다.
TEST(MeshDetailsApply_CloseReleasedWhileAsking) {
    Scene scene;
    REQUIRE(scene.ready);
    Builds details(scene);
    REQUIRE(details.ready);
    CloseQuestion question(details);
    REQUIRE(details.StageNormals(0));
    CHECK(question.Begin(*details.view) == ErrorCode::None);
    details.layout->Release();
    question.Answer(ui::AppReturnType::Yes);
    CHECK(question.replies == 0u);
    CHECK(details.Stored(0).recomputeNormals);
    CHECK(!details.layout->HasUnapplied());
    CHECK(question.Begin(*details.view) == ErrorCode::NotReady);
    CHECK(question.replies == 0u);
}

// Remove LOD 행은 LOD 1부터 범주 맨 끝에 있다(원본이 없는 LOD도). 읽기 전용이면 꺼진다.
TEST(MeshDetailsApply_RemoveLodRow) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(AddLods(scene, 1));
    REQUIRE(AddLods(scene, 1, false));
    Builds details(scene);
    REQUIRE(details.ready);
    CHECK(details.KeyOf(0, "RemoveLOD") == 0u);
    const StringView categories[] = {"LOD 1", "LOD 2"};
    for (uint32 lod = 1; lod < 3; ++lod) {
        const uint64 row = details.KeyOf(lod, "RemoveLOD");
        REQUIRE(row != 0u);
        const uint64 category = details.CategoryOf(categories[lod - 1]);
        const uint32 rows = details.Source().ChildCount(category);
        REQUIRE(rows > 0u);
        CHECK(details.Source().ChildKey(category, rows - 1) == row);
        CHECK(details.RowEnabled(row));
    }

    CHECK(details.KeyOf(2, "BuildSettings") == 0u);
    SharedPtr<ui::Element> cell = details.Cell(details.KeyOf(1, "RemoveLOD"));
    ui::Button* button = ButtonIn(cell);
    REQUIRE(button != nullptr);
    CHECK(FindText(cell.Get(), "Remove LOD") != nullptr);
    CHECK(TipShows(button, "Removes this LOD from the Static Mesh"));

    scene.boxDoc->SetReadOnly(true);
    CHECK(!details.RowEnabled(details.KeyOf(1, "RemoveLOD")));
    RemoveQuestion question(details);
    WarningCapture logs;
    details.layout->RemoveLod(1);
    CHECK(question.asked == 0u);
    CHECK(logs.Take() == 1u);
}

// 스킨 메시에는 행이 없다.
TEST(MeshDetailsApply_RemoveLodIsStaticOnly) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    REQUIRE(details.layout->LodCount() > 1u);
    CHECK(details.KeyOf(1, "RemoveLOD") == 0u);
    WarningCapture logs;
    details.layout->RemoveLod(1);
    CHECK(logs.Take() == 1u);
}

// 단추가 묻고, No면 그대로, Yes면 지운다. 실행 취소 한 번에 LOD와 섹션 정보가 돌아온다.
TEST(MeshDetailsApply_RemoveLodUndoRedo) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(MakeThreeLods(scene));
    constexpr StringView InfoFields[] = {"sectionInfo"};
    REQUIRE(scene.EditBox(InfoFields, [](StaticMesh& mesh) noexcept {
        mesh.sectionInfo.Clear();
        for (int32 lod = 1; lod < 3; ++lod) {
            MeshSectionInfoEntry entry;
            entry.lod = lod;
            CHECK(mesh.sectionInfo.TryPushBack(entry));
        }
    }));
    Builds details(scene);
    REQUIRE(details.ready);
    RemoveQuestion question(details);
    SharedPtr<ui::Element> cell = details.Cell(details.KeyOf(1, "RemoveLOD"));
    REQUIRE(ButtonIn(cell) != nullptr);
    const uint64 revision = scene.boxDoc->Revision();
    Press(*ButtonIn(cell));
    CHECK(question.asked == 1u);
    CHECK(question.namesLodOne);
    question.Answer(false);
    CHECK(scene.boxDoc->Revision() == revision);
    CHECK(details.layout->LodCount() == 3u);

    Press(*ButtonIn(cell));
    question.Answer(true);
    CHECK(question.asked == 2u);
    CHECK(scene.boxDoc->History().NextUndoTitle() == StringView("Staticmesh editor: Remove LOD 1"));
    details.view->FlushPending();
    const auto infoCount = [&](usize count, int32 lastLod) noexcept {
        return scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            return mesh.sectionInfo.Size() == count && mesh.sectionInfo[count - 1].lod == lastLod;
        });
    };
    CHECK(details.layout->LodCount() == 2u);
    CHECK(details.ScreenSize(1) == 0.25f);
    CHECK(infoCount(1, 1));
    CHECK(details.KeyOf(2, "RemoveLOD") == 0u);

    REQUIRE(details.Undo());
    CHECK(details.layout->LodCount() == 3u);
    CHECK(details.ScreenSize(1) == 0.5f && details.ScreenSize(2) == 0.25f);
    CHECK(infoCount(2, 2));
    REQUIRE(details.Redo());
    CHECK(details.layout->LodCount() == 2u);
    CHECK(details.ScreenSize(1) == 0.25f);
    CHECK(infoCount(1, 1));
}

// LOD 0과 없는 번호는 묻지 않는다. 묻는 동안 문서가 바뀌었으면 Yes여도 지우지 않고, 닫은 뒤의
// 답은 아무 일도 하지 않는다.
TEST(MeshDetailsApply_RemoveLodRejects) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(MakeThreeLods(scene));
    Builds details(scene);
    REQUIRE(details.ready);
    RemoveQuestion question(details);
    WarningCapture logs;
    details.layout->RemoveLod(0);
    details.layout->RemoveLod(3);
    CHECK(question.asked == 0u);
    CHECK(logs.Take() == 2u);

    details.layout->RemoveLod(1);
    REQUIRE(question.asked == 1u);
    details.layout->AddSlot();
    question.Answer(true);
    CHECK(details.layout->LodCount() == 3u);
    CHECK(logs.Take() == 1u);

    // 묻는 동안 읽기 전용이 되면 편집 명령이 거절한다.
    details.layout->RemoveLod(1);
    REQUIRE(question.asked == 2u);
    scene.boxDoc->SetReadOnly(true);
    question.Answer(true);
    scene.boxDoc->SetReadOnly(false);
    CHECK(details.layout->LodCount() == 3u);
    CHECK(logs.Take() == 1u);

    details.layout->RemoveLod(1);
    REQUIRE(question.asked == 3u);
    details.layout->Release();
    question.Answer(true);
    CHECK(
        scene.ReadBox([](const StaticMesh& mesh) noexcept { return mesh.sourceLods.Size() == 3; }));
}

// 지우면 모은 빌드 설정을 모두 버리고(LOD 수가 바뀜), Custom의 LOD 체크가 번호를 따라간다. 지우기
// 전에 만든 단추는 묻지 않는다.
TEST(MeshDetailsApply_RemoveLodDropsStagedAndMovesChecks) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(MakeThreeLods(scene));
    REQUIRE(AddLods(scene, 1));
    Builds details(scene);
    REQUIRE(details.ready);
    details.layout->SetLodChecked(3, false);
    details.view->FlushPending();
    REQUIRE(details.StageNormals(0));
    REQUIRE(details.StageNormals(2));
    RemoveQuestion question(details);
    SharedPtr<ui::Element> old = details.Cell(details.KeyOf(1, "RemoveLOD"));
    REQUIRE(ButtonIn(old) != nullptr);
    WarningCapture logs;
    details.layout->RemoveLod(1);
    question.Answer(true);
    CHECK(details.layout->LodCount() == 3u);
    CHECK(!details.layout->IsApplyNeeded());
    CHECK(logs.Take() == 2u);
    CHECK(details.layout->IsLodChecked(1));
    CHECK(!details.layout->IsLodChecked(2));

    details.view->FlushPending();
    CHECK(details.KeyOf(1, "RemoveLOD") != 0u);
    CHECK(details.CategoryOf("LOD 2") == 0u);
    SharedPtr<ui::Element> now = details.Cell(details.KeyOf(1, "RemoveLOD"));
    REQUIRE(ButtonIn(now) != nullptr);
    Press(*ButtonIn(old));
    CHECK(question.asked == 1u);
    Press(*ButtonIn(now));
    CHECK(question.asked == 2u);
}

// 물음 창(hook 없음): 한 번에 하나만 열고, 창 X는 지우지 않는다. 열린 동안 닫기 물음은 Busy이고
// Release가 창을 닫는다.
TEST(MeshDetailsApply_RemoveLodWindow) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(MakeThreeLods(scene));
    Builds details(scene);
    REQUIRE(details.ready);
    SharedPtr<ui::Element> cell = details.Cell(details.KeyOf(1, "RemoveLOD"));
    REQUIRE(ButtonIn(cell) != nullptr);
    ui::Application app(scene.allocator);
    ui::Application dialogApp(scene.allocator);
    auto modals = SharedPtr<CountingModals>::TryMake(scene.allocator, dialogApp);
    REQUIRE(modals);
    REQUIRE(app.SetModalWindowService(modals.Value()));
    REQUIRE(dialogApp.SetModalWindowService(modals.Value()));
    app.SetRoot(cell);

    details.layout->RemoveLod(1);
    CHECK(modals.Value()->opens == 1u);
    details.layout->RemoveLod(1);
    CHECK(modals.Value()->opens == 1u);
    auto closing = details.layout->AskBeforeClose(*cell, {});
    CHECK(!closing && closing.Error() == ErrorCode::Busy);
    modals.Value()->PressClose();
    CHECK(modals.Value()->closes == 1u);
    CHECK(details.layout->LodCount() == 3u);

    details.layout->RemoveLod(1);
    CHECK(modals.Value()->opens == 2u);
    details.layout->Release();
    CHECK(modals.Value()->closes == 2u);
    CHECK(modals.Value()->open == 0u);
    CHECK(
        scene.ReadBox([](const StaticMesh& mesh) noexcept { return mesh.sourceLods.Size() == 3; }));
    dialogApp.SetRoot({});
    app.SetRoot({});
}

} // namespace mesh_details_apply_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
