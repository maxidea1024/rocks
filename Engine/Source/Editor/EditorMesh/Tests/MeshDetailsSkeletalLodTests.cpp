#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshDetailsApplyTestSupport.h"

#include <Base/InitializerList.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <Mesh/SkeletalMesh/SkeletalMeshClothBinding.h>

// 스킨 메시의 축소 설정·LOD 수·LOD 단추 시험이다(Docs/Design/MeshEditor 19.10절). Body 메시는 LOD
// 0이 제 원본, LOD 1이 제 원본을 반으로 줄인 것, LOD 2가 원본 없이 LOD 0을 줄인 것이다.
namespace mesh_details_skeletal_lod_tests_file {

using namespace mesh_details_test;
using Scope = MeshDetailsLayout::ApplyScope;
using SectionFlag = MeshDetailsLayout::SectionFlag;

namespace {

constexpr StringView SkeletalLodFields[] = {"sourceLods"};

struct SkeletalLods : Sections {
    explicit SkeletalLods(Scene& scene, bool reduction = true) noexcept
        : Sections(scene, MeshEditorKind::Skeletal, true, reduction), scene(scene) {
    }

    uint64 ReductionKey(uint32 lod, StringView tag) noexcept {
        StringBuilder<> path(allocator);
        CHECK(path.TryAppendFormat("ReductionSettings/{}", tag));
        return KeyOf(lod, path.View());
    }

    uint64 SettingsKey(StringView tag) noexcept {
        StringBuilder<> persist(allocator);
        CHECK(persist.TryAppendFormat("SkeletalMesh/LOD Settings/{}", tag));
        return view->FindField(persist.View()).Key();
    }

    SharedPtr<ui::Element> Cell(uint64 key) noexcept {
        ui::PropertyGridItem item;
        if (!Source().Describe(key, item)) {
            return {};
        }

        auto made = Source().MakeValueElement(item, allocator);
        return made ? made.Value() : SharedPtr<ui::Element>{};
    }

    SharedPtr<ui::Element> Buttons(uint32 lod) noexcept {
        return Cell(KeyOf(lod, "LODButtons"));
    }

    bool RowEnabled(uint64 key) noexcept {
        ui::PropertyGridItem item;
        CHECK(Source().Describe(key, item));
        return item.enabled;
    }

    SkeletalMeshReductionSettings Stored(usize lod) noexcept {
        SkeletalMeshReductionSettings value;
        CHECK(scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
            value = mesh.sourceLods[lod].reduction;
            return true;
        }));
        return value;
    }

    usize LodsInMesh() noexcept {
        usize count = 0;
        CHECK(scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
            count = mesh.sourceLods.Size();
            return true;
        }));
        return count;
    }

    bool HasSource(usize lod) noexcept {
        bool has = false;
        CHECK(scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
            has = mesh.sourceLods[lod].hasSource;
            return true;
        }));
        return has;
    }

    // 섹션 정보에 적힌 LOD lod의 항목 수다.
    usize OwnEntries(int32 lod) noexcept {
        usize count = 0;
        CHECK(scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
            for (const MeshSectionInfoEntry& entry : mesh.sectionInfo) {
                count += entry.lod == lod ? 1 : 0;
            }

            return true;
        }));
        return count;
    }

    bool StagePercent(uint32 lod, float percent) noexcept {
        const SkeletalMeshReductionSettings* now = layout->FindSkeletalReduction(lod);
        if (now == nullptr) {
            return false;
        }

        SkeletalMeshReductionSettings next = *now;
        next.percentTriangles = percent;
        return layout->StageSkeletalReduction(lod, next);
    }

    bool Undo() noexcept {
        const bool done = scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess();
        view->FlushPending();
        return done;
    }

    bool Redo() noexcept {
        const bool done = scene.commands.Redo(scene.Header(scene.bodyDoc)).IsSuccess();
        view->FlushPending();
        return done;
    }

    editor::TransactionHistory& History() noexcept {
        return scene.bodyDoc->History();
    }

    Scene& scene;
};

ui::Button* FindButton(const SharedPtr<ui::Element>& cell, StringView text) noexcept {
    return FindPart<ui::Button>(cell.Get(), [text](ui::Button& button) noexcept {
        return FindText(&button, text) != nullptr;
    });
}

// cell의 단추 글이 차례대로 names인지다.
bool ButtonsAre(const SharedPtr<ui::Element>& cell, Span<const StringView> names) noexcept {
    if (!cell || cell->ChildCount() != names.Size()) {
        return false;
    }

    for (usize index = 0; index < names.Size(); ++index) {
        if (FindText(cell->ChildAt(index), names[index]) == nullptr) {
            return false;
        }
    }

    return true;
}

// LOD Settings 범주에서 tag 행의 차례다(없으면 IndexNone).
usize SettingsIndex(SkeletalLods& details, StringView tag) noexcept {
    const uint64 category = details.CategoryOf("LOD Settings");
    const uint64 row = details.SettingsKey(tag);
    for (uint32 index = 0; row != 0 && index < details.Source().ChildCount(category); ++index) {
        if (details.Source().ChildKey(category, index) == row) {
            return index;
        }
    }

    return IndexNone;
}

} // namespace

// 축소 묶음: 행 차례와 이름. Apply Changes는 묶음이 아니라 단추 행에 있다.
TEST(MeshDetailsSkeletalLods_ReductionRows) {
    Scene scene;
    REQUIRE(scene.ready);
    SkeletalLods details(scene);
    REQUIRE(details.ready);
    const uint64 group = details.KeyOf(1, "ReductionSettings");
    REQUIRE(group != 0u);
    ui::PropertyGridItem item;
    REQUIRE(details.Source().Describe(group, item));
    CHECK(ShowsAs(item.displayName.text, "Reduction Settings"));
    CHECK(!details.Source().InitialExpansion(item, false, true));

    const StringView tags[] = {"terminationCriterion",       "percentTriangles",
                               "maxTrianglesFromPercent",    "remapMorphTargets",
                               "maxBonesPerVertex",          "enforceBoneBoundaries",
                               "mergeCoincidentVertexBones", "lockEdges",
                               "lockColorBoundaries",        "baseLod"};
    const StringView names[] = {"Termination Criterion",
                                "Percent of Triangles",
                                "Max Triangle Count",
                                "Remap Morph Targets",
                                "Max Bones Influence",
                                "Enforce Bone Boundaries",
                                "Merge Coincident Vertices Bones",
                                "Lock Mesh Edges",
                                "Lock Vertex Color Boundaries",
                                "Base LOD"};
    REQUIRE(details.Source().ChildCount(group) == 10u);
    for (uint32 index = 0; index < 10; ++index) {
        const uint64 row = details.ReductionKey(1, tags[index]);
        CHECK(row != 0u && details.Source().ChildKey(group, index) == row);
        REQUIRE(details.Source().Describe(row, item));
        CHECK(ShowsAs(item.displayName.text, names[index]));
        CHECK(item.enabled);
    }
}

// 빈 원본을 가진 LOD를 끝에 더한다. 거래 하나라 한 번 되돌리면 원래 LOD 수다.
TEST(MeshDetailsSkeletalLods_AddSourceLod) {
    Scene scene;
    REQUIRE(scene.ready);
    SkeletalLods details(scene);
    REQUIRE(details.ready);
    const usize lods = details.LodsInMesh();
    const usize records = details.History().UndoCount();
    REQUIRE(details.layout->AddSourceLod());
    CHECK(details.LodsInMesh() == lods + 1 && details.HasSource(lods));
    CHECK(details.layout->LodCount() == lods + 1);
    CHECK(details.History().UndoCount() == records + 1);
    REQUIRE(details.Undo());
    CHECK(details.LodsInMesh() == lods && details.layout->LodCount() == lods);
}

// 칸의 범위: 비율 0–1, 본 수 1–8, 절대 수는 4부터, Base LOD는 원본이 있으면 자기까지다.
TEST(MeshDetailsSkeletalLods_NumberRanges) {
    Scene scene;
    REQUIRE(scene.ready);
    SkeletalLods details(scene);
    REQUIRE(details.ready);
    const auto type = [&details](uint32 lod, StringView tag, StringView text) noexcept {
        SharedPtr<ui::Element> cell = details.Cell(details.ReductionKey(lod, tag));
        ui::NumericEntryBox* box = FindNumber(cell.Get());
        return box != nullptr && TypeNumber(*box, text);
    };
    const auto shown = [&details](uint32 lod) noexcept -> const SkeletalMeshReductionSettings& {
        return *details.layout->FindSkeletalReduction(lod);
    };
    REQUIRE(type(1, "percentTriangles", "0.25"));
    CHECK(shown(1).percentTriangles == 0.25f);
    REQUIRE(type(1, "percentTriangles", "3"));
    CHECK(shown(1).percentTriangles == 1.0f);
    REQUIRE(type(1, "maxBonesPerVertex", "20"));
    CHECK(shown(1).maxBonesPerVertex == 8);
    REQUIRE(type(1, "maxBonesPerVertex", "0"));
    CHECK(shown(1).maxBonesPerVertex == 1);
    REQUIRE(type(1, "maxTrianglesFromPercent", "1"));
    CHECK(shown(1).maxTrianglesFromPercent == 4u);
    for (const uint32 lod : {1u, 2u}) {
        REQUIRE(type(lod, "baseLod", "0"));
        CHECK(shown(lod).baseLod == 0);
        REQUIRE(type(lod, "baseLod", "7"));
        CHECK(shown(lod).baseLod == 1);
    }

    CHECK(details.Stored(1).maxBonesPerVertex == 4 && details.Stored(2).baseLod == 0);
}

// 단추 행: LOD 0은 Apply Changes뿐이고 LOD 1부터 다섯이다. 지울 형상이 없거나 축소기가 없으면
// Remove Geometry가 꺼진다.
TEST(MeshDetailsSkeletalLods_Buttons) {
    Scene scene;
    REQUIRE(scene.ready);
    const StringView all[] = {"Apply Changes", "Remove this LOD", "Remove Geometry", "Reimport",
                              "Reimport (New File)"};
    {
        SkeletalLods details(scene);
        REQUIRE(details.ready);
        SharedPtr<ui::Element> base = details.Buttons(0);
        CHECK(ButtonsAre(base, Span<const StringView>(all, 1)));
        for (const uint32 lod : {1u, 2u}) {
            SharedPtr<ui::Element> cell = details.Buttons(lod);
            CHECK(ButtonsAre(cell, all));
            CHECK(!FindButton(cell, "Apply Changes")->IsEnabled());
            CHECK(FindButton(cell, "Remove this LOD")->IsEnabled());
            ui::Button* geometry = FindButton(cell, "Remove Geometry");
            CHECK(geometry->IsEnabled() == (lod == 1));
            CHECK(TipShows(geometry, "Remove the geometry stored on this LOD. The LOD will instead "
                                     "be automatically generated, based on another LOD."));
        }

        scene.bodyDoc->SetReadOnly(true);
        CHECK(!details.RowEnabled(details.KeyOf(1, "LODButtons")));
        scene.bodyDoc->SetReadOnly(false);
    }

    SkeletalLods plain(scene, false);
    REQUIRE(plain.ready);
    CHECK(plain.KeyOf(0, "LODButtons") == 0u);
    SharedPtr<ui::Element> cell = plain.Buttons(1);
    CHECK(ButtonsAre(cell, Span<const StringView>(all + 1, 4)));
    CHECK(!FindButton(cell, "Remove Geometry")->IsEnabled());
}

// LOD Settings: LOD Import, Number of LODs, Apply Changes가 다른 필드보다 앞이다.
TEST(MeshDetailsSkeletalLods_SettingsRows) {
    Scene scene;
    REQUIRE(scene.ready);
    SkeletalLods details(scene);
    REQUIRE(details.ready);
    CHECK(SettingsIndex(details, "LODImport") == 0u);
    CHECK(SettingsIndex(details, "NumberOfLODs") == 1u);
    CHECK(SettingsIndex(details, "ApplyChanges") == 2u);
    CHECK(details.Source().ChildCount(details.CategoryOf("LOD Settings")) > 3u);
    SharedPtr<ui::Element> cell = details.Cell(details.SettingsKey("NumberOfLODs"));
    ui::NumericEntryBox* count = FindNumber(cell.Get());
    REQUIRE(count != nullptr);
    CHECK(count->Value() && count->Value().Value() == 3.0);
    CHECK(TipShows(count, "The number of LODs for this skeletal mesh. If auto mesh reduction is "
                          "available, setting this number will determine the number of LOD levels "
                          "to auto generate."));
    REQUIRE(TypeNumber(*count, "50"));
    CHECK(details.layout->ShownLodCount() == SkeletalMeshMaxLods);
    REQUIRE(TypeNumber(*count, "3"));
    CHECK(!details.layout->IsLodCountStaged());

    WarningCapture logs;
    scene.bodyDoc->SetReadOnly(true);
    CHECK(!details.RowEnabled(details.SettingsKey("NumberOfLODs")));
    CHECK(!details.RowEnabled(details.ReductionKey(1, "percentTriangles")));
    CHECK(!details.layout->StageLodCount(2) && !details.StagePercent(1, 0.25f));
    CHECK(logs.Take() == 2u);
    scene.bodyDoc->SetReadOnly(false);
}

// 모으기와 적용: 메시는 그대로고 단추만 켜진다. 어느 단추든 모은 것을 실행 취소 하나로 쓴다.
TEST(MeshDetailsSkeletalLods_ApplyUndoRedo) {
    Scene scene;
    REQUIRE(scene.ready);
    SkeletalLods details(scene);
    REQUIRE(details.ready);
    SharedPtr<ui::Element> top = details.Cell(details.SettingsKey("ApplyChanges"));
    SharedPtr<ui::Element> base = details.Buttons(0);
    SharedPtr<ui::Element> first = details.Buttons(1);
    const uint64 revision = scene.bodyDoc->Revision();
    REQUIRE(details.StagePercent(1, 0.25f));
    CHECK(details.layout->IsReductionStaged(1) && details.layout->HasUnapplied());
    for (const auto* cell : {&top, &base, &first}) {
        REQUIRE(FindButton(*cell, "Apply Changes") != nullptr);
        CHECK(FindButton(*cell, "Apply Changes")->IsEnabled());
    }

    CHECK(details.Stored(1).percentTriangles == 0.5f && scene.bodyDoc->Revision() == revision);
    REQUIRE(details.StagePercent(1, 0.5f));
    CHECK(!details.layout->IsApplyNeeded());
    CHECK(!FindButton(first, "Apply Changes")->IsEnabled());

    REQUIRE(details.StagePercent(0, 0.75f));
    REQUIRE(details.StagePercent(1, 0.25f));
    REQUIRE(details.layout->StageLodCount(4));
    const usize before = details.History().UndoCount();
    WarningCapture logs;
    Press(*FindButton(first, "Apply Changes"));
    details.view->FlushPending();
    CHECK(logs.Take() == 0u && !details.layout->IsApplyNeeded());
    CHECK(details.History().UndoCount() == before + 1);
    CHECK(details.History().NextUndoTitle() == StringView("Apply Changes"));
    CHECK(details.Stored(0).percentTriangles == 0.75f);
    CHECK(details.Stored(1).percentTriangles == 0.25f);
    CHECK(details.LodsInMesh() == 4u && details.CategoryOf("LOD 3") != 0u);
    // 새 LOD는 줄여 만든 앞 LOD의 설정에서 비율만 절반이다.
    CHECK(details.Stored(3).percentTriangles == 0.25f && details.Stored(3).baseLod == 0);

    REQUIRE(details.Undo());
    CHECK(details.LodsInMesh() == 3u && details.CategoryOf("LOD 3") == 0u);
    CHECK(details.layout->FindSkeletalReduction(1)->percentTriangles == 0.5f);
    REQUIRE(details.Redo());
    CHECK(details.LodsInMesh() == 4u && details.layout->ShownLodCount() == 4u);
    CHECK(details.layout->FindSkeletalReduction(1)->percentTriangles == 0.25f);
    CHECK(logs.Take() == 0u);
}

// 밖에서 그 설정이 바뀌면 모은 것을 Warning과 함께 버린다. 바로 쓰는 빌드 설정은 건드리지 않는다.
TEST(MeshDetailsSkeletalLods_OutsideChanges) {
    Scene scene;
    REQUIRE(scene.ready);
    SkeletalLods details(scene);
    REQUIRE(details.ready);
    REQUIRE(details.StagePercent(0, 0.75f));
    REQUIRE(details.StagePercent(1, 0.25f));
    WarningCapture logs;
    REQUIRE(scene.EditBody(SkeletalLodFields, [](SkeletalMesh& mesh) noexcept {
        mesh.sourceLods[1].build.recomputeNormals = !mesh.sourceLods[1].build.recomputeNormals;
    }));
    CHECK(details.layout->IsReductionStaged(0) && details.layout->IsReductionStaged(1));
    CHECK(logs.Take() == 0u);
    REQUIRE(scene.EditBody(SkeletalLodFields, [](SkeletalMesh& mesh) noexcept {
        mesh.sourceLods[1].reduction.lockEdges = true;
    }));
    CHECK(details.layout->IsReductionStaged(0) && !details.layout->IsReductionStaged(1));
    CHECK(logs.Take() == 1u);
}

// 닫기 물음의 Yes가 적용한다. 모은 것이 없으면 묻지 않는다.
TEST(MeshDetailsSkeletalLods_Close) {
    Scene scene;
    REQUIRE(scene.ready);
    SkeletalLods details(scene);
    REQUIRE(details.ready);
    CloseQuestion question(details);
    CHECK(question.Begin(*details.view) == ErrorCode::None);
    CHECK(question.asked == 0u && question.closed);
    REQUIRE(details.layout->StageLodCount(2));
    CHECK(question.Begin(*details.view) == ErrorCode::None);
    REQUIRE(question.asked == 1u);
    question.Answer(ui::AppReturnType::Yes);
    CHECK(question.closed && details.LodsInMesh() == 2u);
}

// LOD 지우기: 단추가 묻고, No면 그대로, Yes면 지운다. 실행 취소 한 번에 돌아온다.
TEST(MeshDetailsSkeletalLods_RemoveLod) {
    Scene scene;
    REQUIRE(scene.ready);
    SkeletalLods details(scene);
    REQUIRE(details.ready);
    RemoveQuestion question(details);
    SharedPtr<ui::Element> old = details.Buttons(1);
    REQUIRE(FindButton(old, "Remove this LOD") != nullptr);
    Press(*FindButton(old, "Remove this LOD"));
    REQUIRE(question.asked == 1u);
    CHECK(ShowsAs(question.shown, "Are you sure you want to remove LOD 1 from Body?"));
    question.Answer(false);
    CHECK(details.LodsInMesh() == 3u);

    WarningCapture logs;
    Press(*FindButton(old, "Remove this LOD"));
    question.Answer(true);
    CHECK(details.LodsInMesh() == 2u && !details.HasSource(1));
    CHECK(details.History().NextUndoTitle() == StringView("Persona editor: Remove LOD 1"));
    details.view->FlushPending();
    CHECK(details.CategoryOf("LOD 2") == 0u);
    // 지우기 전에 만든 단추는 다른 LOD를 가리킬 수 있어 묻지 않는다.
    Press(*FindButton(old, "Remove this LOD"));
    CHECK(question.asked == 2u);
    REQUIRE(details.Undo());
    CHECK(details.LodsInMesh() == 3u && details.HasSource(1));
    CHECK(logs.Take() == 0u);

    details.layout->RemoveLod(0);
    details.layout->RemoveLod(3);
    CHECK(question.asked == 2u && logs.Take() == 2u);
}

// 형상 지우기: LOD는 남고 다른 LOD를 줄여 만든다. 단추가 꺼지고, 실행 취소하면 다시 켜진다.
TEST(MeshDetailsSkeletalLods_RemoveGeometry) {
    Scene scene;
    REQUIRE(scene.ready);
    SkeletalLods details(scene);
    REQUIRE(details.ready);
    RemoveQuestion question(details);
    SharedPtr<ui::Element> cell = details.Buttons(1);
    REQUIRE(FindButton(cell, "Remove Geometry") != nullptr);
    WarningCapture logs;
    Press(*FindButton(cell, "Remove Geometry"));
    REQUIRE(question.asked == 1u);
    CHECK(ShowsAs(question.shown,
                  "Are you sure you want to remove all geometry from LOD 1 on Body?"));
    question.Answer(true);
    CHECK(details.LodsInMesh() == 3u && !details.HasSource(1));
    CHECK(details.Stored(1).baseLod == 0);
    CHECK(details.History().NextUndoTitle() == StringView("Remove geometry from LOD 1"));
    details.view->FlushPending();
    cell = details.Buttons(1);
    CHECK(!FindButton(cell, "Remove Geometry")->IsEnabled());
    CHECK(details.KeyOf(1, "BuildSettings") == 0u);
    REQUIRE(details.Undo());
    cell = details.Buttons(1);
    CHECK(details.HasSource(1) && FindButton(cell, "Remove Geometry")->IsEnabled());
    CHECK(logs.Take() == 0u);

    // 묻는 동안 문서가 바뀌면 Yes여도 지우지 않는다.
    details.layout->RemoveLodGeometry(1);
    REQUIRE(question.asked == 2u);
    details.layout->AddSlot();
    question.Answer(true);
    CHECK(details.HasSource(1) && logs.Take() == 1u);
    // LOD 0과 형상이 없는 LOD는 묻지 않는다.
    details.layout->RemoveLodGeometry(0);
    details.layout->RemoveLodGeometry(2);
    CHECK(question.asked == 2u && logs.Take() == 2u);
}

// 제 원본을 줄이려고 모은 값은 그 원본을 지우면 쓸 수 없어 Warning과 함께 버린다. 다른 LOD의 값은
// 남는다. LOD를 지우면 번호가 다른 LOD일 수 있어 모두 버린다.
TEST(MeshDetailsSkeletalLods_RemovalDropsStagedSettings) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.EditBody(SkeletalLodFields, [](SkeletalMesh& mesh) noexcept {
        mesh.sourceLods[1].reduction.baseLod = 0;
    }));
    SkeletalLods details(scene);
    REQUIRE(details.ready);
    SkeletalMeshReductionSettings own = *details.layout->FindSkeletalReduction(1);
    own.baseLod = 1;
    REQUIRE(details.layout->StageSkeletalReduction(1, own) && details.StagePercent(0, 0.75f));
    RemoveQuestion question(details);
    WarningCapture logs;
    details.layout->RemoveLodGeometry(1);
    question.Answer(true);
    CHECK(!details.HasSource(1) && details.Stored(1).baseLod == 0);
    CHECK(!details.layout->IsReductionStaged(1) && details.layout->IsReductionStaged(0) &&
          logs.Take() == 1u);

    details.view->FlushPending();
    details.layout->RemoveLod(1);
    question.Answer(true);
    CHECK(details.LodsInMesh() == 2u && !details.layout->IsReductionStaged(0) && logs.Take() == 1u);
}

// 미리보기는 LOD를 지워도 보던 LOD를 따라가고, 보던 LOD를 지우면 Auto로 돌아간다.
TEST(MeshDetailsSkeletalLods_PreviewFollowsRemoval) {
    struct Case {
        int32 shown;
        int32 after;
    };

    for (const Case& one : {Case{-1, -1}, Case{0, 0}, Case{1, -1}, Case{2, 1}}) {
        Scene scene;
        REQUIRE(scene.ready);
        SkeletalLods details(scene);
        REQUIRE(details.ready);
        details.preview.SetLod(one.shown);
        details.view->FlushPending();
        RemoveQuestion question(details);
        details.layout->RemoveLod(1);
        question.Answer(false);
        CHECK(details.preview.Lod() == one.shown);
        details.layout->RemoveLod(1);
        question.Answer(true);
        CHECK(details.LodsInMesh() == 2u && details.preview.Lod() == one.after);
    }
}

// 묶음이 없어져 떨어진 천은 Warning으로 알린다. 읽지 못한 원본의 섹션은 번호로 짝짓는다.
TEST(MeshDetailsSkeletalLods_LostClothIsWarned) {
    Scene scene;
    REQUIRE(scene.ready);
    const StringView fields[] = {"sourceLods", "clothing"};
    bool made = true;
    REQUIRE(scene.EditBody(fields, [&](SkeletalMesh& mesh) noexcept {
        made = scene.Registry().AddElement(scene.Access(), scene.body, mesh.clothing).IsOk();
        mesh.clothing[0].name = scene.Intern("Cloak");
        made = made && mesh.clothing[0].lods.TryPushBack(ClothingLod(scene.allocator)).IsOk();
        for (const int32 lod : {ClothNoLod, 0, ClothNoLod}) {
            made = made && mesh.clothing[0].lodMap.TryPushBack(lod).IsOk();
        }

        SkeletalMeshSourceLod& lod = mesh.sourceLods[1];
        lod.source.topology.bulkId = 7800;
        lod.source.polygonGroupCount = 3;
        SkeletalMeshClothBinding binding;
        binding.section = 2;
        made = made && lod.clothBindings.TryPushBack(binding).IsOk();
    }) && made);
    SkeletalLods details(scene);
    REQUIRE(details.ready);
    RemoveQuestion question(details);
    details.layout->RemoveLodGeometry(1);
    WarningCapture logs;
    question.Answer(true);
    CHECK(!details.HasSource(1) && logs.Take() == 1u);
    const auto bindings = [&scene]() noexcept {
        usize count = 0;
        CHECK(scene.ReadBody([&count](const SkeletalMesh& mesh) noexcept {
            count = mesh.sourceLods[1].clothBindings.Size();
            return true;
        }));
        return count;
    };
    CHECK(bindings() == 0u);
    REQUIRE(details.Undo());
    CHECK(details.HasSource(1) && bindings() == 1u);
}

// LOD 0을 줄이는 LOD 2는 그 섹션 값을 이어받아 함께 바뀌고, 제 원본을 쓰는 LOD 1은 그대로다. LOD
// 2를 고치면 모든 섹션이 적혀 더는 따라가지 않는다.
TEST(MeshDetailsSkeletalLods_SectionsFollowTheBase) {
    Scene scene;
    REQUIRE(scene.ready);
    SkeletalLods details(scene);
    REQUIRE(details.ready);
    REQUIRE(details.layout->SectionCount(2) == 2u);
    const auto casts = [&details](uint32 lod, uint32 section) noexcept {
        return details.layout->FindSection(lod, section)->info.castShadow;
    };
    details.layout->SetSectionFlag(0, 0, SectionFlag::CastShadow, false);
    CHECK(!casts(0, 0) && casts(1, 0) && !casts(2, 0));
    CHECK(details.OwnEntries(1) == 1u && details.OwnEntries(2) == 0u);

    details.layout->SetSectionFlag(2, 1, SectionFlag::CastShadow, false);
    CHECK(!casts(2, 0) && !casts(2, 1) && casts(0, 1));
    CHECK(details.OwnEntries(2) == 2u);
    details.layout->SetSectionFlag(0, 0, SectionFlag::CastShadow, true);
    CHECK(casts(0, 0) && !casts(2, 0));
    REQUIRE(details.Undo());
    REQUIRE(details.Undo());
    CHECK(details.OwnEntries(2) == 0u && !casts(2, 0) && casts(2, 1));
}

} // namespace mesh_details_skeletal_lod_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
