#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshDetailsTestSupport.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/Skeleton.generated.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Base/InitializerList.h>

// 메시 편집기 LOD Picker·LOD 설정 행 시험이다(Docs/Design/MeshEditor 8.7절 8 MX2b3b): 콤보 글·툴팁·
// 메뉴, Custom과 LOD별 체크, 고급 펼침, 보이는 LOD 범주, LOD가 줄 때, 행 상한, LOD Info 행 순서·
// 쓰기, 축소·빌드 묶음의 조건, 종료 기준에 따른 멤버 행, 기본 행 숨김, 정적 메시 Screen Size.
namespace mesh_details_lod_tests_file {

using namespace mesh_details_test;

namespace {

constexpr StringView LodFields[] = {"sourceLods"};

// LOD Picker 범주까지 보는 Details다.
struct Lods : Sections {
    Lods(Scene& scene, MeshEditorKind kind, bool allLods = false) noexcept
        : Sections(scene, kind, allLods) {
    }

    // LOD Picker 범주의 tag 행 key다(없으면 0).
    uint64 PickerKey(StringView tag) noexcept {
        StringBuilder<> persist(allocator);
        CHECK(persist.TryAppendFormat("{}/LODCustomMode/{}", type, tag));
        return view->FindField(persist.View()).Key();
    }

    SharedPtr<ui::Element> PickerValue(StringView tag) noexcept {
        ui::PropertyGridItem item;
        if (!Source().Describe(PickerKey(tag), item)) {
            return {};
        }

        auto made = Source().MakeValueElement(item, allocator);
        return made ? made.Value() : SharedPtr<ui::Element>{};
    }

    // LOD Picker 콤보의 글이 text인지다.
    bool ComboShows(StringView text) noexcept {
        SharedPtr<ui::Element> value = PickerValue("SelectLOD");
        return FindCombo(value.Get(), text) != nullptr;
    }

    bool RowEnabled(uint64 key) noexcept {
        ui::PropertyGridItem item;
        CHECK(Source().Describe(key, item));
        return item.enabled;
    }

    // 사용자처럼 tag 행의 체크를 누른다.
    void Toggle(StringView tag) noexcept {
        SharedPtr<ui::Element> value = PickerValue(tag);
        ui::CheckBox* check =
            FindPart<ui::CheckBox>(value.Get(), [](const ui::CheckBox&) noexcept { return true; });
        REQUIRE(check != nullptr);
        Press(*check);
    }

    bool Checked(StringView tag) noexcept {
        SharedPtr<ui::Element> value = PickerValue(tag);
        ui::CheckBox* check =
            FindPart<ui::CheckBox>(value.Get(), [](const ui::CheckBox&) noexcept { return true; });
        return check != nullptr && check->GetState() == ui::CheckState::Checked;
    }

    // LOD 0·1·2 범주가 보이는지가 기대와 같은지다.
    bool Shows(bool first, bool second, bool third) noexcept {
        return (CategoryOf("LOD 0") != 0) == first && (CategoryOf("LOD 1") != 0) == second &&
               (CategoryOf("LOD 2") != 0) == third;
    }

    bool AdvancedShown() noexcept {
        return view->Grid()->IsAdvancedExpanded(CategoryOf("LOD Picker"));
    }
};

FieldValue FloatValue(Allocator& allocator, float number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Float32;
    value.float32 = number;
    return value;
}

} // namespace

// 처음에는 Auto라 LOD 0만 보인다. 콤보 글·툴팁, 메뉴 항목 넷, 고르면 그 LOD만 보이고 툴팁이 없다.
// 문서는 바뀌지 않는다.
TEST(MeshDetailsLods_PickerCombo) {
    Scene scene;
    REQUIRE(scene.ready);
    Lods details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    const usize before = scene.bodyDoc->History().UndoCount();
    CHECK(details.RootName(1) == StringView("LOD Picker"));
    CHECK(details.Shows(true, false, false));
    CHECK(details.layout->SelectedLod() == MeshDetailsLayout::AutoLod);

    SharedPtr<ui::Element> value = details.PickerValue("SelectLOD");
    ui::ComboButton* combo = FindCombo(value.Get(), "Auto (LOD 0)");
    REQUIRE(combo != nullptr);
    CHECK(combo->IsEnabled());
    CHECK(TipShows(combo, "With Auto LOD selected, LOD 0's properties are shown by default"));
    {
        MenuBench bench(scene.allocator, value);
        REQUIRE(bench.Open(*combo));
        ui::MenuRow* automatic = bench.Row(*combo, "Auto (LOD 0)");
        REQUIRE(automatic != nullptr);
        CHECK(TipShows(automatic,
                       "With Auto LOD selected, LOD 0's properties are visible for editing."));
        CHECK(bench.Row(*combo, "LOD 0") != nullptr);
        CHECK(bench.Row(*combo, "LOD 1") != nullptr);
        CHECK(bench.Row(*combo, "LOD 3") == nullptr);
        ui::MenuRow* last = bench.Row(*combo, "LOD 2");
        REQUIRE(last != nullptr);
        last->Invoke();
    }

    CHECK(details.layout->SelectedLod() == 2);
    CHECK(details.Shows(false, false, true));
    SharedPtr<ui::Element> now = details.PickerValue("SelectLOD");
    ui::ComboButton* selected = FindCombo(now.Get(), "LOD 2");
    REQUIRE(selected != nullptr);
    CHECK(!selected->HasToolTip());

    // 없는 LOD는 고르지 않는다. 다시 지어도 고른 LOD가 남는다.
    details.layout->SelectLod(3);
    details.layout->SelectLod(-2);
    CHECK(details.layout->SelectedLod() == 2);
    REQUIRE(details.view->SetTargets(details.args).IsOk());
    CHECK(details.Shows(false, false, true));
    details.layout->SelectLod(0);
    CHECK(details.ComboShows("LOD 0"));
    details.layout->SelectLod(MeshDetailsLayout::AutoLod);
    CHECK(details.ComboShows("Auto (LOD 0)"));
    CHECK(details.Shows(true, false, false));
    CHECK(scene.bodyDoc->History().UndoCount() == before);
}

// LOD가 하나면 고를 것이 없어 콤보가 꺼진다. 행은 그대로 있다.
TEST(MeshDetailsLods_SingleLod) {
    Scene scene;
    REQUIRE(scene.ready);
    Lods details(scene, MeshEditorKind::Static);
    REQUIRE(details.ready);
    SharedPtr<ui::Element> value = details.PickerValue("SelectLOD");
    ui::ComboButton* combo = FindCombo(value.Get(), "Auto (LOD 0)");
    REQUIRE(combo != nullptr);
    // 격자가 값 칸의 켜짐을 행의 켜짐으로 맞추므로 행이 꺼져 있어야 한다.
    CHECK(!details.RowEnabled(details.PickerKey("SelectLOD")));
    CHECK(details.RowEnabled(details.PickerKey("LODCustomMode")));
    CHECK(details.PickerKey("LOD0") != 0u);
    CHECK(details.PickerKey("LOD1") == 0u);
    CHECK(details.CategoryOf("LOD 0") != 0u);
}

// Custom: 켜면 체크한 LOD가 모두 보이고 고급 행이 펼쳐지며 LOD 고르기가 꺼지고 Auto로 돌아간다.
// LOD 체크는 Custom일 때만 켜지고, 끄고 켜도·다시 지어도 남는다.
TEST(MeshDetailsLods_CustomMode) {
    Scene scene;
    REQUIRE(scene.ready);
    Lods details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    CHECK(!details.AdvancedShown());
    CHECK(!details.Checked("LODCustomMode"));
    CHECK(details.RowEnabled(details.PickerKey("SelectLOD")));
    CHECK(!details.RowEnabled(details.PickerKey("LOD1")));
    CHECK(details.Checked("LOD1"));
    ui::PropertyGridItem item;
    REQUIRE(details.Source().Describe(details.PickerKey("LOD1"), item));
    CHECK(item.advanced);
    REQUIRE(details.Source().Describe(details.PickerKey("LODCustomMode"), item));
    CHECK(!item.advanced);
    constexpr StringView CustomTip =
        "Custom Mode shows multiple LOD's properties at the same time for easier editing.";
    CHECK(ShowsAs(item.toolTip.text, CustomTip));

    // Custom이 꺼져 있으면 LOD 체크를 바꾸지 않는다.
    details.layout->SetLodChecked(1, false);
    CHECK(details.layout->IsLodChecked(1));

    details.layout->SelectLod(1);
    CHECK(details.Shows(false, true, false));
    details.Toggle("LODCustomMode");
    CHECK(details.layout->IsCustomLods());
    CHECK(details.layout->SelectedLod() == MeshDetailsLayout::AutoLod);
    CHECK(details.Shows(true, true, true));
    CHECK(details.AdvancedShown());
    CHECK(details.Checked("LODCustomMode"));
    CHECK(!details.RowEnabled(details.PickerKey("SelectLOD")));
    CHECK(details.RowEnabled(details.PickerKey("LOD1")));
    details.layout->SelectLod(2);
    CHECK(details.layout->SelectedLod() == MeshDetailsLayout::AutoLod);

    details.Toggle("LOD1");
    CHECK(details.Shows(true, false, true));
    CHECK(!details.Checked("LOD1"));
    REQUIRE(details.view->SetTargets(details.args).IsOk());
    CHECK(details.Shows(true, false, true));
    CHECK(details.AdvancedShown());

    details.Toggle("LODCustomMode");
    CHECK(details.Shows(true, false, false));
    CHECK(!details.AdvancedShown());
    details.Toggle("LODCustomMode");
    CHECK(details.Shows(true, false, true));
    details.Toggle("LOD1");
    CHECK(details.Shows(true, true, true));

    // 모두 끄면 LOD 범주가 없다.
    for (const StringView tag : {StringView("LOD0"), StringView("LOD1"), StringView("LOD2")}) {
        details.Toggle(tag);
    }

    CHECK(details.Shows(false, false, false));
}

// 고른 LOD가 없어지면 Auto다. 실행 취소로 LOD가 돌아와도 Auto로 남는다.
TEST(MeshDetailsLods_SelectedLodRemoved) {
    Scene scene;
    REQUIRE(scene.ready);
    Lods details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    details.layout->SelectLod(2);
    REQUIRE(scene.EditBody(
        LodFields, [](SkeletalMesh& mesh) noexcept { CHECK(mesh.sourceLods.TryPopBack()); }));
    CHECK(details.layout->LodCount() == 2u);
    CHECK(details.layout->SelectedLod() == MeshDetailsLayout::AutoLod);
    CHECK(details.Shows(true, false, false));
    CHECK(details.PickerKey("LOD2") == 0u);
    REQUIRE(scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess());
    CHECK(details.PickerKey("LOD2") != 0u);
    CHECK(details.Shows(true, false, false));
}

// 고른 LOD는 창의 미리보기 값이다: viewport 툴바가 바꾸면 Details가 따라가고, 거꾸로도 같다. Custom
// 이면 보이는 범주는 체크가 정하고 미리보기만 바뀐다. Release 뒤에는 듣지 않는다.
TEST(MeshDetailsLods_SharesPreviewState) {
    Scene scene;
    REQUIRE(scene.ready);
    Lods details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    details.preview.SetLod(2);
    CHECK(details.layout->SelectedLod() == 2);
    CHECK(details.Shows(false, false, true));
    CHECK(details.ComboShows("LOD 2"));
    details.layout->SelectLod(1);
    CHECK(details.preview.Lod() == 1);

    // 고른 LOD가 사라지면 미리보기도 자동으로 돌아간다.
    details.preview.SetLod(2);
    REQUIRE(scene.EditBody(
        LodFields, [](SkeletalMesh& mesh) noexcept { CHECK(mesh.sourceLods.TryPopBack()); }));
    CHECK(details.preview.Lod() == editor::MeshPreviewState::AutoLod);
    REQUIRE(scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess());

    details.preview.SetLod(1);
    details.layout->SetCustomLods(true);
    CHECK(details.preview.Lod() == editor::MeshPreviewState::AutoLod);
    details.preview.SetLod(1);
    CHECK(details.Shows(true, true, true));

    details.view.Reset();
    details.layout->Release();
    CHECK(details.layout->SelectedLod() == MeshDetailsLayout::AutoLod);
    details.preview.SetLod(0);
}

// 행 상한은 보이는 LOD만 센다: 섹션 600개인 LOD 둘은 하나씩 볼 때 모두 보이고, 함께 보면 뒤 LOD가
// 알림 행이다.
TEST(MeshDetailsLods_RowLimitCountsShownLods) {
    Scene scene;
    REQUIRE(scene.ready);
    Lods details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    REQUIRE(scene.EditBody(LodFields, [](SkeletalMesh& mesh) noexcept {
        for (usize lod = 0; lod < 2; ++lod) {
            mesh.sourceLods[lod].source.topology.bulkId = 7800 + lod;
            mesh.sourceLods[lod].source.polygonGroupCount = 600;
        }
    }));
    CHECK(details.Source().ChildCount(details.GroupKey(0)) == 600u);
    details.layout->SelectLod(1);
    CHECK(details.Source().ChildCount(details.GroupKey(1)) == 600u);
    details.layout->SetCustomLods(true);
    CHECK(details.Source().ChildCount(details.GroupKey(0)) == 600u);
    CHECK(details.KeyOf(1, "Sections/TooManySections") != 0u);
    // 설정 행은 알림 행과 함께 남는다.
    CHECK(details.KeyOf(1, "LODInfo/ScreenSize") != 0u);
    CHECK(details.KeyOf(1, "BuildSettings") != 0u);
    // LOD 2는 LOD 0의 섹션을 보인다.
    CHECK(details.KeyOf(2, "Sections/TooManySections") != 0u);
}

// 굽는 pose 칸은 메시와 같은 스켈레톤의 클립만 받는다(UE FilterOutBakePose). 스켈레톤이 없는 메시는
// 받는 클립이 없다.
TEST(MeshDetailsLods_BakePoseTakesOwnClips) {
    constexpr uint64 SkeletonId = 7391;
    constexpr uint64 OtherSkeletonId = 7392;
    constexpr uint64 OwnClipId = 7393;
    constexpr uint64 OtherClipId = 7394;
    constexpr uint64 LooseClipId = 7395;
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Create("/Game/SK_Body", ObjectTypeIdOf<Skeleton>(), SkeletonId) &&
            scene.Create("/Game/SK_Other", ObjectTypeIdOf<Skeleton>(), OtherSkeletonId));
    EditorPackageSet& packages = scene.assets.session.Packages();
    const auto addClip = [&](StringView path, uint64 id, uint64 skeleton) noexcept {
        if (!scene.Create(path, ObjectTypeIdOf<AnimationClip>(), id)) {
            return false;
        }

        const ObjectHandle clip = RepresentativeOf(packages, id);
        const ObjectHandle target =
            skeleton != 0 ? RepresentativeOf(packages, skeleton) : ObjectHandle{};
        {
            auto borrowed = scene.Registry().ResolveForWrite<AnimationClip>(scene.Access(), clip);
            if (!borrowed) {
                return false;
            }

            auto value = borrowed.Value().Get();
            if (!value || !scene.Registry().SetReference(scene.Access(), clip,
                                                         value.Value()->skeleton, target)) {
                return false;
            }
        }

        // 색인의 의존은 저장할 때 바뀐다.
        auto scope = scene.assets.session.BeginWrite();
        return scope && packages.MarkDirty(FixedId(id)) &&
               packages.Save(FixedId(id), scope.Value().Lock(), EditorSaveOptions{});
    };
    REQUIRE(addClip("/Game/A_Own", OwnClipId, SkeletonId) &&
            addClip("/Game/A_Other", OtherClipId, OtherSkeletonId) &&
            addClip("/Game/A_Loose", LooseClipId, 0));
    Lods details(scene, MeshEditorKind::Skeletal, true);
    REQUIRE(details.ready);
    constexpr StringView Rows[] = {"SkeletalMesh/LOD1/LODInfo/BakePose",
                                   "SkeletalMesh/LOD1/LODInfo/BakePoseOverride"};
    const auto takes = [&](StringView row, uint64 clip) noexcept {
        return details.view->FindField(row).RowAcceptsAsset(FixedId(clip));
    };
    for (const StringView row : Rows) {
        REQUIRE(details.view->FindField(row).Key() != 0u);
        CHECK(!takes(row, OwnClipId) && !takes(row, LooseClipId));
    }

    constexpr StringView SkeletonField[] = {"skeleton"};
    REQUIRE(scene.EditBody(SkeletonField, [&](SkeletalMesh& mesh) noexcept {
        CHECK(scene.Registry().SetReference(scene.Access(), scene.body, mesh.skeleton,
                                            RepresentativeOf(packages, SkeletonId)));
    }));
    for (const StringView row : Rows) {
        CHECK(takes(row, OwnClipId) && !takes(row, OtherClipId) && !takes(row, LooseClipId) &&
              !takes(row, 7399));
    }
}

// LOD Info 묶음은 섹션 뒤에 접혀 있고 행 순서가 UE와 같다. 쓰기와 실행 취소는 그 LOD에만 간다.
TEST(MeshDetailsLods_LodInfo) {
    Scene scene;
    REQUIRE(scene.ready);
    Lods details(scene, MeshEditorKind::Skeletal, true);
    REQUIRE(details.ready);
    const uint64 info = details.KeyOf(1, "LODInfo");
    REQUIRE(info != 0u);
    ui::PropertyGridItem item;
    REQUIRE(details.Source().Describe(info, item));
    CHECK(ShowsAs(item.displayName.text, "LOD Info"));
    CHECK(!details.Source().InitialExpansion(item, false, true));
    const StringView order[] = {"LODInfo/ScreenSize",
                                "LODInfo/LodHysteresis",
                                "LODInfo/BonesToPrioritize",
                                "LODInfo/SectionsToPrioritize",
                                "LODInfo/WeightOfPrioritization",
                                "LODInfo/BakePose",
                                "LODInfo/BakePoseOverride",
                                "LODInfo/BonesToRemove"};
    constexpr uint32 RowCount = sizeof(order) / sizeof(order[0]);
    REQUIRE(details.Source().ChildCount(info) == RowCount);
    for (uint32 index = 0; index < RowCount; ++index) {
        const uint64 row = details.KeyOf(1, order[index]);
        CHECK(row != 0u);
        CHECK(details.Source().ChildKey(info, index) == row);
    }

    const uint64 category = details.CategoryOf("LOD 1");
    REQUIRE(details.Source().ChildCount(category) == 5u);
    CHECK(details.Source().ChildKey(category, 0) == details.GroupKey(1));
    CHECK(details.Source().ChildKey(category, 1) == info);
    CHECK(details.Source().ChildKey(category, 2) == details.KeyOf(1, "ReductionSettings"));
    CHECK(details.Source().ChildKey(category, 3) == details.KeyOf(1, "BuildSettings"));
    CHECK(details.Source().ChildKey(category, 4) == details.KeyOf(1, "LODButtons"));

    editor::TransactionHistory& history = scene.bodyDoc->History();
    const usize before = history.UndoCount();
    const auto hysteresis = [&](usize lod) noexcept {
        float value = -1;
        CHECK(scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
            value = mesh.sourceLods[lod].lodHysteresis;
            return true;
        }));
        return value;
    };
    auto set = details.view->FindField("SkeletalMesh/LOD1/LODInfo/LodHysteresis")
                   .Set(FloatValue(scene.allocator, 0.25f));
    REQUIRE(set);
    CHECK(set.Value().IsSuccess());
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == StringView("Edit LOD Hysteresis"));
    CHECK(hysteresis(0) == 0.0f);
    CHECK(hysteresis(1) == 0.25f);
    REQUIRE(scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess());
    CHECK(hysteresis(1) == 0.0f);

    // 기본 필드 행은 경로 행이 대신한다.
    CHECK(!details.view->FindField("SkeletalMesh/LOD Settings/sourceLods").IsValid());
}

// 축소 묶음은 원본 없이 자기 자신을 줄이는 LOD에서만 빠지고, 빌드 묶음은 원본을 그대로 쓰거나 자기
// 원본을 줄이는 LOD에만 있다. 종료 기준이 바뀌면 멤버 행이 바뀐다.
TEST(MeshDetailsLods_ReductionAndBuild) {
    Scene scene;
    REQUIRE(scene.ready);
    Lods details(scene, MeshEditorKind::Skeletal, true);
    REQUIRE(details.ready);
    const auto has = [&](uint32 lod, bool reduction, bool build) noexcept {
        return (details.KeyOf(lod, "ReductionSettings") != 0) == reduction &&
               (details.KeyOf(lod, "BuildSettings") != 0) == build;
    };
    CHECK(has(0, true, true));
    CHECK(has(1, true, true));
    CHECK(has(2, true, false));
    ui::PropertyGridItem item;
    REQUIRE(details.Source().Describe(details.KeyOf(0, "ReductionSettings"), item));
    CHECK(ShowsAs(item.displayName.text, "Reduction Settings"));
    CHECK(!details.Source().InitialExpansion(item, false, false));
    REQUIRE(details.Source().Describe(details.KeyOf(0, "BuildSettings"), item));
    CHECK(ShowsAs(item.displayName.text, "Build Settings"));

    // LOD 1이 LOD 0을 줄이면 자기 빌드 설정을 쓰지 않고, 원본 없는 LOD 2가 자기를 줄이면 다시 만들
    // 수 없다.
    REQUIRE(scene.EditBody(LodFields, [](SkeletalMesh& mesh) noexcept {
        mesh.sourceLods[1].reduction.baseLod = 0;
        mesh.sourceLods[2].reduction.baseLod = 2;
    }));
    CHECK(has(0, true, true));
    CHECK(has(1, true, false));
    CHECK(has(2, false, false));
    REQUIRE(scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess());
    CHECK(has(1, true, true));
    CHECK(has(2, true, false));

    CHECK(details.KeyOf(0, "ReductionSettings/percentTriangles") != 0u);
    CHECK(details.KeyOf(0, "ReductionSettings/maxVertices") == 0u);
    REQUIRE(scene.EditBody(LodFields, [](SkeletalMesh& mesh) noexcept {
        mesh.sourceLods[0].reduction.terminationCriterion =
            SkeletalMeshReductionTermination::AbsoluteVertices;
    }));
    details.view->FlushPending();
    CHECK(details.KeyOf(0, "ReductionSettings/percentTriangles") == 0u);
    CHECK(details.KeyOf(0, "ReductionSettings/maxVertices") != 0u);
    CHECK(details.KeyOf(1, "ReductionSettings/percentTriangles") != 0u);
}

// 정적 메시 Screen Size는 섹션 뒤, 빌드 묶음 앞에 있고 자동 계산이면 꺼진다. 축소 묶음은 빌드
// 묶음 뒤에 있고 기본 필드 행은 숨긴다.
TEST(MeshDetailsLods_StaticScreenSize) {
    Scene scene;
    REQUIRE(scene.ready);
    Lods details(scene, MeshEditorKind::Static);
    REQUIRE(details.ready);
    const uint64 row = details.KeyOf(0, "ScreenSize");
    REQUIRE(row != 0u);
    const uint64 category = details.CategoryOf("LOD 0");
    REQUIRE(details.Source().ChildCount(category) == 4u);
    CHECK(details.Source().ChildKey(category, 1) == row);
    CHECK(details.Source().ChildKey(category, 2) == details.KeyOf(0, "BuildSettings"));
    CHECK(!details.RowEnabled(row));
    CHECK(details.Source().ChildKey(category, 3) == details.KeyOf(0, "ReductionSettings"));
    CHECK(details.KeyOf(0, "LODInfo") == 0u);
    CHECK(!details.view->FindField("StaticMesh/LOD Settings/sourceLods").IsValid());

    const StringView automatic[] = {"autoComputeLodScreenSize"};
    REQUIRE(scene.EditBox(
        automatic, [](StaticMesh& mesh) noexcept { mesh.autoComputeLodScreenSize = false; }));
    details.view->FlushPending();
    CHECK(details.RowEnabled(details.KeyOf(0, "ScreenSize")));
    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
    details.view->FlushPending();
    CHECK(!details.RowEnabled(details.KeyOf(0, "ScreenSize")));
}

} // namespace mesh_details_lod_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
