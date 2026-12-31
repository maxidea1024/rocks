#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshDetailsTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>

// 메시 편집기 LOD 범주·섹션 행 시험이다(Docs/Design/MeshEditor 8.6절 10 MX2b2b): 범주 이름·머리 글,
// 섹션 수·No Sections·처음 펼침, 슬롯 콤보(글·Modified·Default·되돌리면 -1·천·범위 밖·읽지 못한
// 원본), 체크마다 쓰기·제목·실행 취소와 다른 LOD 값, 충돌 체크 조건, Generate Up To, Recompute
// Tangents 다섯 항목, Enable·Disable, 행·목록 복사 붙여넣기, 행 상한, 검색 글, 창에 붙은 보기.
namespace mesh_details_section_tests_file {

using namespace mesh_details_test;

namespace {

using SectionFlag = MeshDetailsLayout::SectionFlag;

// 섹션 체크 하나의 기대다.
struct FlagCase {
    SectionFlag flag;
    bool MeshSectionInfo::* value;
    StringView label;
    StringView set;
    StringView clear;
};

} // namespace

// 정적 메시: "LOD 0" 범주가 Material Slots 뒤에 있고 머리에 삼각형 수가 있다. 묶음은 처음 접혀
// 있고 섹션 행 둘, 슬롯 콤보는 이름 대응·항목 번호를 보인다. 이름 칸은 기본이다.
TEST(MeshDetailsSections_StaticCategoryAndRows) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Static);
    REQUIRE(details.ready);
    CHECK(details.layout->LodCount() == 1u);
    CHECK(details.layout->SectionCount(0) == 2u);
    CHECK(details.layout->SectionCount(1) == 0u);
    CHECK(details.layout->FindSection(0, 2) == nullptr);
    CHECK(details.RootName(0) == CategoryName);
    CHECK(details.CategoryOf("LOD 0") != 0u);
    CHECK(details.CategoryOf("LOD 1") == 0u);

    SharedPtr<ui::Element> header = details.Header("LOD 0");
    REQUIRE(header);
    CHECK(FindText(header.Get(), "Triangles: 2") != nullptr);
    CHECK(FindText(header.Get(), "[generated]") == nullptr);

    const uint64 group = details.GroupKey(0);
    REQUIRE(group != 0u);
    CHECK(details.Source().ChildCount(group) == 2u);
    CHECK(!details.StartsExpanded(0, true));
    CHECK(details.SectionKey(0, 1) != 0u);
    CHECK(details.KeyOf(0, "Sections/NoSections") == 0u);
    CHECK(details.Source().CanCopy(group));
    // 정적 메시 이름 칸은 이름과 강조·격리 체크다.
    CHECK(FindCheck(details.NameCell(0, 0).Get(), "Highlight") != nullptr);
    CHECK(FindCheck(details.NameCell(0, 0).Get(), "Generate Up To") == nullptr);

    SharedPtr<ui::Element> first = details.Value(0, 0);
    SharedPtr<ui::Element> second = details.Value(0, 1);
    REQUIRE(FindCombo(first.Get(), "[0] Red") != nullptr);
    CHECK(FindCombo(first.Get(), "[0] Red")->IsEnabled());
    CHECK(FindCombo(second.Get(), "[3] Extra") != nullptr);

    // 생성 LOD면 머리 글이 늘고, 되돌리면 없어진다.
    const StringView lods[] = {"sourceLods"};
    REQUIRE(scene.EditBox(lods, [](StaticMesh& mesh) noexcept {
        mesh.sourceLods[0].reduction.percentTriangles = 0.5f;
    }));
    header = details.Header("LOD 0");
    REQUIRE(header);
    CHECK(FindText(header.Get(), "[generated]") != nullptr);
    // 줄인 LOD의 수는 쿠킹해야 안다.
    CHECK(FindText(header.Get(), "Triangles: 2") == nullptr);
}

// 머리의 수: 쿠킹 결과가 오면 살아 있는 글이 바뀌고, 결과의 LOD 수가 메시와 다르면 쓰지 않는다.
TEST(MeshDetailsSections_HeaderCounts) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Static);
    REQUIRE(details.ready);
    SharedPtr<ui::Element> header = details.Header("LOD 0");
    REQUIRE(header);
    CHECK(FindText(header.Get(), "Triangles: 2") != nullptr);
    CHECK(FindText(header.Get(), "Vertices: 6") == nullptr);
    const MeshDetailsLayout::BuiltLod built[] = {
        {.triangles = 1200, .vertices = 6, .screenSize = 1.0f},
        {.triangles = 5, .vertices = 7, .screenSize = 0.5f}};
    details.layout->SetBuiltLods(Span<const MeshDetailsLayout::BuiltLod>(built, 1));
    CHECK(FindText(header.Get(), "Triangles: 1,200") != nullptr);
    CHECK(FindText(header.Get(), "Vertices: 6") != nullptr);

    details.layout->SetBuiltLods(Span<const MeshDetailsLayout::BuiltLod>(built));
    CHECK(FindText(header.Get(), "Triangles: 2") != nullptr);
    CHECK(FindText(header.Get(), "Vertices: 6") == nullptr);
    details.layout->Release();
    details.layout->SetBuiltLods(Span<const MeshDetailsLayout::BuiltLod>(built, 1));
}

// 줄인 LOD의 섹션 행은 기준 LOD의 값을 보이고, 하나를 고치면 이어받던 값이 모두 그 LOD에 쓰인다.
TEST(MeshDetailsSections_ReducedLodInheritsValues) {
    Scene scene;
    REQUIRE(scene.ready);
    const StringView lods[] = {"sourceLods", "sectionInfo"};
    bool added = true;
    REQUIRE(scene.EditBox(lods, [&](StaticMesh& mesh) noexcept {
        // LOD 2는 LOD 1을 줄인다. LOD 1의 값은 LOD 0과 다르다.
        StaticMeshSourceLod authored(scene.allocator);
        authored.hasSource = true;
        authored.reduction.baseLod = 1;
        added = detail::TryCopyValue(authored.source, mesh.sourceLods[0].source, scene.allocator)
                    .IsOk() &&
                mesh.sourceLods.TryPushBack(Move(authored)).IsOk();
        StaticMeshSourceLod reduced(scene.allocator);
        reduced.reduction.baseLod = 1;
        reduced.reduction.percentTriangles = 0.5f;
        added = added && mesh.sourceLods.TryPushBack(Move(reduced)).IsOk();
        for (int32 section = 0; section < 2; ++section) {
            MeshSectionInfoEntry entry;
            entry.lod = 1;
            entry.section = section;
            entry.info.materialIndex = 1 - section;
            entry.info.forceOpaque = true;
            added = added && mesh.sectionInfo.TryPushBack(entry).IsOk();
        }
    }) && added);
    Sections details(scene, MeshEditorKind::Static);
    REQUIRE(details.ready);
    REQUIRE(details.layout->SectionCount(2) == 2u);
    for (uint32 section = 0; section < 2; ++section) {
        const auto* reduced = details.layout->FindSection(2, section);
        REQUIRE(reduced != nullptr);
        CHECK(reduced->slot == 1u - section && reduced->info.forceOpaque);
    }

    details.layout->SetSectionSlot(2, 0, 0);
    CHECK(details.layout->FindSection(2, 0)->slot == 0u);
    CHECK(details.layout->FindSection(2, 1)->slot == 0u);
    CHECK(details.layout->FindSection(2, 1)->info.forceOpaque);
    CHECK(details.layout->FindSection(1, 0)->slot == 1u);
    CHECK(scene.ReadBox([](const StaticMesh& mesh) noexcept {
        uint32 own = 0;
        for (const MeshSectionInfoEntry& entry : mesh.sectionInfo) {
            own += entry.lod == 2 ? 1 : 0;
        }

        return own == 2;
    }));
}

// 정적 메시 슬롯: 섹션 정보 materialIndex를 쓰고, 다시 짓지 않고 살아 있는 콤보 글을 맞춘다. 같은
// 슬롯은 기록이 없고 없는 슬롯은 쓰지 않는다. 슬롯 수 밖 번호는 번호만 보이며 고칠 수 있다.
TEST(MeshDetailsSections_StaticSlot) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Static);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.boxDoc->History();
    const usize before = history.UndoCount();
    const uint64 rowKey = details.SectionKey(0, 0);
    SharedPtr<ui::Element> value = details.Value(0, 0);
    ui::ComboButton* combo = FindCombo(value.Get(), "[0] Red");
    REQUIRE(combo != nullptr);

    details.layout->SetSectionSlot(0, 0, 1);
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() ==
          StringView("Staticmesh editor: Section material slot changed"));
    CHECK(scene.ReadBox([](const StaticMesh& mesh) noexcept {
        return mesh.sectionInfo.Size() == 2 && mesh.sectionInfo[0].section == 0 &&
               mesh.sectionInfo[0].info.materialIndex == 1 &&
               mesh.sectionInfo[1].info.materialIndex == 3;
    }));
    CHECK(details.SectionKey(0, 0) == rowKey);
    CHECK(FindCombo(value.Get(), "[1] Green") == combo);
    // 사용 표도 따라간다(Material Slots 범주 지우기 단추).
    CHECK(!details.layout->IsSlotUsed(0));
    CHECK(details.layout->IsSlotUsed(1));

    details.layout->SetSectionSlot(0, 0, 1);
    details.layout->SetSectionSlot(0, 0, 4);
    details.layout->SetSectionSlot(0, 2, 0);
    CHECK(history.UndoCount() == before + 1);
    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
    CHECK(FindCombo(value.Get(), "[0] Red") == combo);

    // 슬롯 이름 바꾸기도 콤보 글을 맞춘다.
    details.layout->RenameSlot(0, "Body");
    CHECK(FindCombo(value.Get(), "[0] Body") == combo);
    details.layout->RenameSlot(0, "");
    CHECK(FindCombo(value.Get(), "[0] None") == combo);

    const StringView table[] = {"sectionInfo"};
    REQUIRE(scene.EditBox(
        table, [](StaticMesh& mesh) noexcept { mesh.sectionInfo[0].info.materialIndex = 9; }));
    SharedPtr<ui::Element> missing = details.Value(0, 1);
    combo = FindCombo(missing.Get(), "[9]");
    REQUIRE(combo != nullptr);
    CHECK(combo->IsEnabled());
    details.layout->SetSectionSlot(0, 1, 2);
    CHECK(FindCombo(missing.Get(), "[2] None") == combo);
}

// 정적 메시 체크: 다섯 모두 누르면 섹션 정보 한 칸만 바뀌고 UE 제목이며, 다시 누르면 되돌리는
// 제목, 실행 취소면 체크가 따라간다. 섹션 1의 슬롯 번호는 그대로다.
TEST(MeshDetailsSections_StaticFlags) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Static);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.boxDoc->History();
    SharedPtr<ui::Element> value = details.Value(0, 1);
    const FlagCase cases[] = {
        {SectionFlag::CastShadow, &MeshSectionInfo::castShadow, "Cast Shadow",
         "Staticmesh editor: Set Shadow Casting For section",
         "Staticmesh editor: Clear Shadow Casting For section"},
        {SectionFlag::EnableCollision, &MeshSectionInfo::enableCollision, "Enable Collision",
         "Staticmesh editor: Set Collision For section",
         "Staticmesh editor: Clear Collision For section"},
        {SectionFlag::VisibleInRayTracing, &MeshSectionInfo::visibleInRayTracing,
         "Visible In Ray Tracing",
         "Staticmesh editor: Set VisibleInRayTracing For section, the section will be visible in "
         "ray tracing effects",
         "Staticmesh editor: Clear VisibleInRayTracing For section"},
        {SectionFlag::AffectDistanceFieldLighting, &MeshSectionInfo::affectDistanceFieldLighting,
         "Affect Distance Field Lighting",
         "Staticmesh editor: Set AffectDistanceFieldLighting For section, the section will be "
         "affect distance field lighting",
         "Staticmesh editor: Clear AffectDistanceFieldLighting For section"},
        {SectionFlag::ForceOpaque, &MeshSectionInfo::forceOpaque, "Force Opaque",
         "Staticmesh editor: Set Force Opaque For section, the section will be considered opaque "
         "in ray tracing effects",
         "Staticmesh editor: Clear Force Opaque For section"},
    };
    MeshSectionInfo expected;
    REQUIRE(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
        expected = mesh.sectionInfo[0].info;
        return true;
    }));
    const auto stored = [&]() noexcept {
        return scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            const MeshSectionInfo& info = mesh.sectionInfo[0].info;
            for (const FlagCase& one : cases) {
                if (info.*one.value != expected.*one.value) {
                    return false;
                }
            }

            return mesh.sectionInfo.Size() == 1 && info.materialIndex == 3;
        });
    };

    for (const FlagCase& one : cases) {
        ui::CheckBox* check = FindCheck(value.Get(), one.label);
        REQUIRE(check != nullptr);
        CHECK(check->IsEnabled());
        const bool start = expected.*one.value;
        CHECK((check->GetState() == ui::CheckState::Checked) == start);
        const usize before = history.UndoCount();
        for (const bool on : {!start, start}) {
            Press(*check);
            expected.*one.value = on;
            CHECK(stored());
            CHECK((check->GetState() == ui::CheckState::Checked) == on);
            CHECK(history.NextUndoTitle() == (on ? one.set : one.clear));
        }

        CHECK(history.UndoCount() == before + 2);
        REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
        expected.*one.value = !start;
        CHECK((check->GetState() == ui::CheckState::Checked) == !start);
        REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
        expected.*one.value = start;
        CHECK(stored());

        // 같은 값은 기록이 없다.
        details.layout->SetSectionFlag(0, 1, one.flag, start);
        CHECK(history.UndoCount() == before);
    }
}

// Enable Collision은 lodForCollision이 이 LOD일 때만 켜지고 툴팁이 바뀐다(다시 짓지 않음).
TEST(MeshDetailsSections_CollisionLod) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Static);
    REQUIRE(details.ready);
    SharedPtr<ui::Element> value = details.Value(0, 0);
    ui::CheckBox* check = FindCheck(value.Get(), "Enable Collision");
    REQUIRE(check != nullptr);
    CHECK(check->IsEnabled());
    CHECK(TipShows(check, "Controls whether this section ever has per-poly collision. Disabling "
                          "this where possible will lower memory usage for this mesh."));
    const StringView fields[] = {"lodForCollision"};
    REQUIRE(scene.EditBox(fields, [](StaticMesh& mesh) noexcept { mesh.lodForCollision = 1; }));
    CHECK(!check->IsEnabled());
    CHECK(TipShows(check, "This LOD is not used for collision, see the LODForCollision setting."));
    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
    CHECK(check->IsEnabled());
}

// 원본을 읽지 못한 LOD: 섹션 수는 헤더 값이고, 이름으로 고르던 슬롯은 "Unknown", 항목 번호는 그대로
// 보인다. 슬롯 콤보는 꺼지고 플래그는 쓸 수 있다. 복사는 모르는 슬롯을 적지 않고, 붙여넣은 슬롯은
// 건너뛴다.
TEST(MeshDetailsSections_UnreadableLod) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Static);
    REQUIRE(details.ready);
    const StringView lods[] = {"sourceLods"};
    REQUIRE(scene.EditBox(lods, [](StaticMesh& mesh) noexcept {
        BulkDataRef& topology = mesh.sourceLods[0].source.topology;
        topology.bulkId = 7700;
        ++topology.rawBytes;
    }));
    CHECK(details.layout->SectionCount(0) == 2u);
    SharedPtr<ui::Element> first = details.Value(0, 0);
    SharedPtr<ui::Element> second = details.Value(0, 1);
    ui::ComboButton* unknown = FindCombo(first.Get(), "Unknown");
    ui::ComboButton* entry = FindCombo(second.Get(), "[3] Extra");
    REQUIRE(unknown != nullptr);
    REQUIRE(entry != nullptr);
    CHECK(!unknown->IsEnabled());
    CHECK(!entry->IsEnabled());
    CHECK(TipShows(unknown, "Cannot change the material slot because the source mesh of this LOD "
                            "could not be read."));

    editor::TransactionHistory& history = scene.boxDoc->History();
    const usize before = history.UndoCount();
    details.layout->SetSectionSlot(0, 0, 1);
    CHECK(history.UndoCount() == before);
    details.layout->SetSectionFlag(0, 0, SectionFlag::CastShadow, false);
    CHECK(history.UndoCount() == before + 1);
    // 플래그 쓰기가 슬롯을 명시 번호로 굳히지 않는다.
    CHECK(scene.ReadBox([](const StaticMesh& mesh) noexcept {
        return mesh.sectionInfo.Size() == 2 && mesh.sectionInfo[0].info.materialIndex == -1 &&
               !mesh.sectionInfo[0].info.castShadow;
    }));

    details.Source().OnCopy(details.SectionKey(0, 0));
    CHECK(!TestClipboard().View().Contains("materialIndex", StringComparison::CaseSensitive));
    CHECK(
        TestClipboard().View().Contains("\"castShadow\": false", StringComparison::CaseSensitive));
    REQUIRE(WriteTestClipboard("{\"materialIndex\": 2, \"castShadow\": true}"));
    details.Source().OnPaste(details.SectionKey(0, 0));
    CHECK(history.UndoCount() == before + 2);
    CHECK(scene.ReadBox([](const StaticMesh& mesh) noexcept {
        return mesh.sectionInfo[0].info.materialIndex == -1 && mesh.sectionInfo[0].info.castShadow;
    }));
}

// 스킨 메시: LOD마다 범주가 있고 머리 글은 생성 LOD에만 있다. 원본 없이 앞 LOD를 줄이는 LOD는 그
// LOD의 섹션을 보인다. 묶음은 처음 펼친다. Generate Up To는 LOD 0에만 있다.
TEST(MeshDetailsSections_SkeletalCategories) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    CHECK(details.layout->LodCount() == 3u);
    CHECK(details.layout->SectionCount(0) == 2u);
    CHECK(details.layout->SectionCount(1) == 2u);
    CHECK(details.layout->SectionCount(2) == 2u);
    CHECK(!details.Header("LOD 0"));
    SharedPtr<ui::Element> reduced = details.Header("LOD 1");
    SharedPtr<ui::Element> generated = details.Header("LOD 2");
    CHECK(FindText(reduced.Get(), "[inline reduced]") != nullptr);
    CHECK(FindText(generated.Get(), "[generated]") != nullptr);
    CHECK(FindText(generated.Get(), "[inline reduced]") == nullptr);

    CHECK(details.StartsExpanded(0, false));
    CHECK(details.Source().CanCopy(details.GroupKey(0)));
    CHECK(details.Source().CanCopy(details.GroupKey(2)));

    SharedPtr<ui::Element> name = details.NameCell(0, 0);
    CHECK(FindText(name.Get(), "Section 0") != nullptr);
    CHECK(FindCheck(name.Get(), "Generate Up To") != nullptr);
    CHECK(FindCheck(details.NameCell(1, 0).Get(), "Generate Up To") == nullptr);

    // 정적 메시 체크는 없다.
    SharedPtr<ui::Element> value = details.Value(0, 0);
    CHECK(FindCheck(value.Get(), "Cast Shadows") != nullptr);
    CHECK(FindCheck(value.Get(), "Visible In RayTracing") != nullptr);
    CHECK(FindCheck(value.Get(), "Force Opaque") == nullptr);
    CHECK(FindCombo(value.Get(), "Disabled") != nullptr);
}

// 줄일 원본도 없는 LOD는 "No Sections"이고 복사가 꺼진다.
TEST(MeshDetailsSections_SkeletalWithoutSource) {
    Scene scene;
    REQUIRE(scene.ready);
    const StringView lods[] = {"sourceLods"};
    REQUIRE(scene.EditBody(
        lods, [](SkeletalMesh& mesh) noexcept { mesh.sourceLods[0].hasSource = false; }));
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    CHECK(details.layout->SectionCount(1) == 2u && details.layout->SectionCount(2) == 0u);
    CHECK(!details.Source().CanCopy(details.GroupKey(2)));
    const uint64 none = details.KeyOf(2, "Sections/NoSections");
    REQUIRE(none != 0u);
    ui::PropertyGridItem item;
    REQUIRE(details.Source().Describe(none, item));
    auto whole = details.Source().MakeWholeRowElement(item, scene.allocator);
    REQUIRE(whole);
    CHECK(FindText(whole.Value().Get(), "No Sections") != nullptr);
}

// 좁은 값 칸: 콤보는 이름 아래 줄로 내려가 글이 모두 보이고, 정적 메시 체크는 다음 줄로 넘어가
// 모두 칸 안에 있다. 더 좁으면 콤보 글의 끝을 줄인다.
TEST(MeshDetailsSections_NarrowValueFits) {
    Scene scene;
    REQUIRE(scene.ready);
    constexpr Vec2 NarrowValue{150, 600};
    // 감싼 체크 줄의 높이는 배치 뒤 다시 잰다.
    constexpr uint32 SettleFrames = 3;
    // 같은 줄의 두 글은 이보다 가깝고 다음 줄의 글은 이보다 멀다.
    constexpr float LineStep = 10.0f;
    for (const MeshEditorKind kind : {MeshEditorKind::Static, MeshEditorKind::Skeletal}) {
        Sections details(scene, kind);
        REQUIRE(details.ready);
        SharedPtr<ui::Element> value = details.Value(0, 0);
        REQUIRE(value);
        ui::Application app(scene.allocator);
        app.SetRoot(value);
        for (uint32 frame = 0; frame < SettleFrames; ++frame) {
            app.BeginFrame();
            REQUIRE(app.PrepareLayout(ui::Geometry::Root(NarrowValue, {}), SectionTestDpi));
        }

        const auto inside = [](const ui::Element& element) noexcept {
            const auto bounds = element.GetGeometry().WindowBounds();
            return bounds.IsOk() && bounds.Value().max.x <= NarrowValue.x;
        };
        if (kind == MeshEditorKind::Static) {
            for (const StringView check : {"Cast Shadow", "Enable Collision", "Force Opaque"}) {
                const ui::CheckBox* box = FindCheck(value.Get(), check);
                REQUIRE(box != nullptr);
                CHECK(inside(*box));
            }

            // 줄인 이름의 전체는 체크의 툴팁이 보인다. 다 보이는 이름은 툴팁이 없다.
            constexpr StringView LongName = "Affect Distance Field Lighting";
            ui::CheckBox* shortened = FindCheck(value.Get(), LongName);
            REQUIRE(shortened != nullptr);
            const ui::TextLabel* name = FindText(shortened, LongName);
            REQUIRE(name != nullptr);
            CHECK(inside(*shortened) && name->IsElided() && TipShows(shortened, LongName));
            ui::CheckBox* whole = FindCheck(value.Get(), "Cast Shadow");
            CHECK(!FindText(whole, "Cast Shadow")->IsElided() && !whole->MakeToolTip());
        } else {
            const ui::TextLabel* tangents = FindText(value.Get(), "Disabled");
            REQUIRE(tangents != nullptr);
            CHECK(inside(*tangents) && !tangents->IsElided());
            const auto top = [&value](StringView text) noexcept {
                const ui::TextLabel* label = FindText(value.Get(), text);
                const auto bounds = label != nullptr
                                        ? label->GetGeometry().WindowBounds()
                                        : Result<Box2<float>>::Failure(ErrorCode::NotFound);
                return bounds ? bounds.Value().min.y : -1.0f;
            };
            CHECK(top("Recompute Tangents") >= 0 &&
                  top("Disabled") > top("Recompute Tangents") + LineStep);
            constexpr Vec2 WideValue{250, 600};
            constexpr Vec2 TinyValue{56, 600};
            const auto settle = [&app](Vec2 size) noexcept {
                for (uint32 frame = 0; frame < SettleFrames; ++frame) {
                    app.BeginFrame();
                    if (!app.PrepareLayout(ui::Geometry::Root(size, {}), SectionTestDpi)) {
                        return false;
                    }
                }

                return true;
            };
            REQUIRE(settle(WideValue));
            CHECK(math::Abs(top("Disabled") - top("Recompute Tangents")) < LineStep);
            REQUIRE(settle(TinyValue));
            CHECK(tangents->IsElided());
        }

        app.SetRoot({});
        app.Shutdown();
    }
}

// 스킨 메시 슬롯: 그 LOD lodMaterialMap에 쓰고(짧으면 -1로 늘림) 콤보에 Modified·기본 번호 툴팁이
// 붙는다. 메뉴는 지금 슬롯을 빼고 기본 슬롯을 표시하며, 기본을 고르면 -1로 돌아간다. 다른 LOD는
// 그대로다.
TEST(MeshDetailsSections_SkeletalSlot) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.bodyDoc->History();
    const usize before = history.UndoCount();
    SharedPtr<ui::Element> value = details.Value(0, 1);
    ui::ComboButton* combo = FindCombo(value.Get(), "[1] Green");
    REQUIRE(combo != nullptr);

    details.layout->SetSectionSlot(0, 1, 2);
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == StringView("Persona editor: Section material slot changed"));
    CHECK(scene.ReadBody([](const SkeletalMesh& mesh) noexcept {
        const Array<int32>& map = mesh.sourceLods[0].lodMaterialMap;
        return map.Size() == 2 && map[0] == SkeletalMeshNoMaterialRemap && map[1] == 2 &&
               mesh.sourceLods[1].lodMaterialMap.IsEmpty() && mesh.sectionInfo.IsEmpty();
    }));
    CHECK(FindCombo(value.Get(), "[2] Extra (Modified)") == combo);
    CHECK(TipShows(combo, "This section material slot was change from the default value [1]."));
    // 살아 있는 이름표 툴팁도 함께 바뀐다.
    CHECK(TipShows(FindText(value.Get(), "Material Slot"),
                   "This section material slot was change from the default value [1]."));
    CHECK(details.layout->FindSection(1, 1)->slot == 1u);

    {
        MenuBench bench(scene.allocator, value);
        REQUIRE(bench.Open(*combo));
        CHECK(bench.Row(*combo, "[0] Red") != nullptr);
        CHECK(bench.Row(*combo, "[2] Extra") == nullptr);
        ui::MenuRow* original = bench.Row(*combo, "[1] Green (Default)");
        REQUIRE(original != nullptr);
        original->Invoke();
        CHECK(history.UndoCount() == before + 2);
    }

    CHECK(scene.ReadBody([](const SkeletalMesh& mesh) noexcept {
        return mesh.sourceLods[0].lodMaterialMap[1] == SkeletalMeshNoMaterialRemap;
    }));
    CHECK(FindCombo(value.Get(), "[1] Green") == combo);

    // 천에 묶인 섹션은 콤보가 꺼지고 쓰지 않는다. 다른 섹션은 그대로다.
    const StringView lods[] = {"sourceLods"};
    REQUIRE(scene.EditBody(lods, [](SkeletalMesh& mesh) noexcept {
        CHECK(mesh.sourceLods[0].clothBindings.TryPushBack({.section = 1}));
    }));
    CHECK(!combo->IsEnabled());
    CHECK(TipShows(combo, "Cannot change the material slot when the mesh section use the cloth "
                          "system."));
    const usize bound = history.UndoCount();
    details.layout->SetSectionSlot(0, 1, 0);
    CHECK(history.UndoCount() == bound);
    CHECK(details.layout->CanChangeSectionSlot(0, 0));
    CHECK(details.layout->CanChangeSectionSlot(1, 1));
}

// 스킨 메시 체크와 다른 LOD: LOD 1에서 바꾸면 그 LOD 항목만 생기고 LOD 0 값은 그대로다.
TEST(MeshDetailsSections_SkeletalFlags) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.bodyDoc->History();
    SharedPtr<ui::Element> value = details.Value(1, 0);
    const FlagCase cases[] = {
        {SectionFlag::CastShadow, &MeshSectionInfo::castShadow, "Cast Shadows",
         "Persona editor: Set Shadow Casting For Section",
         "Persona editor: Clear Shadow Casting For Section"},
        {SectionFlag::VisibleInRayTracing, &MeshSectionInfo::visibleInRayTracing,
         "Visible In RayTracing", "Persona editor: Set Visible In RayTracing For Section",
         "Persona editor: Clear Visible In RayTracing For Section"},
    };
    for (const FlagCase& one : cases) {
        ui::CheckBox* check = FindCheck(value.Get(), one.label);
        REQUIRE(check != nullptr);
        CHECK(check->GetState() == ui::CheckState::Checked);
        Press(*check);
        CHECK(history.NextUndoTitle() == one.clear);
        CHECK(!(details.layout->FindSection(1, 0)->info.*one.value));
        CHECK(details.layout->FindSection(0, 0)->info.*one.value);
        Press(*check);
        CHECK(history.NextUndoTitle() == one.set);
    }

    CHECK(scene.ReadBody([](const SkeletalMesh& mesh) noexcept {
        return mesh.sectionInfo.Size() == 1 && mesh.sectionInfo[0].lod == 1 &&
               mesh.sectionInfo[0].info.materialIndex == -1;
    }));
    // 스킨 메시에 없는 체크는 쓰지 않는다.
    const usize before = history.UndoCount();
    details.layout->SetSectionFlag(0, 0, SectionFlag::ForceOpaque, true);
    CHECK(history.UndoCount() == before);
}

// 스킨 메시 LOD 0 쓰기는 항목이 없던 다른 LOD로 번지지 않는다(UE는 섹션 값이 LOD마다 따로다). 한
// 번의 실행 취소로 모두 되돌린다. 정적 메시는 LOD 0으로 대신하는 규칙 그대로다.
TEST(MeshDetailsSections_SkeletalLodZeroStaysLocal) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.bodyDoc->History();
    const usize before = history.UndoCount();
    details.layout->SetSectionFlag(0, 0, SectionFlag::CastShadow, false);
    CHECK(history.UndoCount() == before + 1);
    CHECK(!details.layout->FindSection(0, 0)->info.castShadow);
    CHECK(details.layout->FindSection(1, 0)->info.castShadow);
    REQUIRE(scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess());
    CHECK(details.layout->FindSection(0, 0)->info.castShadow);
    CHECK(scene.ReadBody(
        [](const SkeletalMesh& mesh) noexcept { return mesh.sectionInfo.IsEmpty(); }));

    REQUIRE(WriteTestClipboard("{\"castShadow\": false, \"visibleInRayTracing\": false}"));
    details.Source().OnPaste(details.SectionKey(0, 1));
    CHECK(history.UndoCount() == before + 1);
    CHECK(!details.layout->FindSection(0, 1)->info.castShadow);
    CHECK(!details.layout->FindSection(0, 1)->info.visibleInRayTracing);
    CHECK(details.layout->FindSection(1, 1)->info.castShadow);
    CHECK(details.layout->FindSection(1, 1)->info.visibleInRayTracing);
    CHECK(details.layout->FindSection(1, 0)->info.castShadow);

    // LOD 1에 이미 항목이 있으면 그 값이 남는다.
    details.layout->SetSectionFlag(1, 0, SectionFlag::CastShadow, false);
    details.layout->SetSectionFlag(0, 0, SectionFlag::VisibleInRayTracing, false);
    CHECK(!details.layout->FindSection(1, 0)->info.castShadow);
    CHECK(details.layout->FindSection(1, 0)->info.visibleInRayTracing);
}

// 글자 모드인 Generate Up To 칸: 편집하지 않은 글은 실행 취소를 따라가 늦은 확정이 값을 되무르지
// 않고, 편집 중인 글은 그대로 남아 확정된다.
TEST(MeshDetailsSections_GenerateUpToTextMode) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.bodyDoc->History();
    const auto upTo = [&]() noexcept {
        return details.layout->FindSection(0, 0)->info.generateUpToLodIndex;
    };
    details.layout->SetGenerateUpTo(0, 0, 2);
    details.layout->SetGenerateUpTo(0, 0, 5);
    SharedPtr<ui::Element> name = details.NameCell(0, 0);
    ui::NumericEntryBox* box = FindNumber(name.Get());
    REQUIRE(box != nullptr);
    ui::SpinBox* spin = box->Spin();
    REQUIRE(spin != nullptr);
    input::InputEvent enter;
    enter.type = input::InputEventType::KeyDown;
    enter.key = input::Key::Enter;
    (void)spin->OnKeyEvent({.user = SectionTestUser, .input = enter});
    REQUIRE(spin->IsEditing());
    REQUIRE(spin->Editor() != nullptr);
    spin->Editor()->OnFocusReceived(SectionTestUser);
    CHECK(spin->Editor()->GetText() == StringView("5"));
    REQUIRE(scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess());
    CHECK(upTo() == 2);
    CHECK(spin->Editor()->GetText() == StringView("2"));
    const usize undone = history.UndoCount();
    spin->Editor()->OnFocusLost(SectionTestUser);
    CHECK(upTo() == 2);
    CHECK(history.UndoCount() == undone);

    (void)spin->OnKeyEvent({.user = SectionTestUser, .input = enter});
    REQUIRE(spin->IsEditing());
    spin->Editor()->OnFocusReceived(SectionTestUser);
    REQUIRE(spin->Editor()->SetText("7"));
    const StringView table[] = {"sectionInfo"};
    REQUIRE(scene.EditBody(table, [](SkeletalMesh& mesh) noexcept {
        mesh.sectionInfo[0].info.generateUpToLodIndex = 3;
    }));
    CHECK(upTo() == 3);
    CHECK(spin->Editor()->GetText() == StringView("7"));
    spin->Editor()->OnFocusLost(SectionTestUser);
    CHECK(upTo() == 7);
}

// 다시 지은 뒤 옛 칸이 늦게 확정해도 쓰지 않는다(값이 켜져 있어도).
TEST(MeshDetailsSections_OldGenerateUpToBox) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    details.layout->SetGenerateUpTo(0, 0, 2);
    SharedPtr<ui::Element> old = details.NameCell(0, 0);
    ui::NumericEntryBox* oldBox = FindNumber(old.Get());
    REQUIRE(oldBox != nullptr);
    details.layout->SetSectionEnabled(0, 1, false);
    SharedPtr<ui::Element> now = details.NameCell(0, 0);
    ui::NumericEntryBox* box = FindNumber(now.Get());
    REQUIRE(box != nullptr);
    REQUIRE(box != oldBox);
    const usize before = scene.bodyDoc->History().UndoCount();
    REQUIRE(TypeNumber(*oldBox, "6"));
    CHECK(scene.bodyDoc->History().UndoCount() == before);
    CHECK(details.layout->FindSection(0, 0)->info.generateUpToLodIndex == 2);
    REQUIRE(TypeNumber(*box, "4"));
    CHECK(details.layout->FindSection(0, 0)->info.generateUpToLodIndex == 4);
}

// 행 상한을 넘는 LOD만 알림 행 하나가 되고 Material Slots와 다른 LOD는 그대로 보인다.
TEST(MeshDetailsSections_TooManySections) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    const uint32 slotRows = details.CategoryRows();
    WarningCapture logs;
    const StringView lods[] = {"sourceLods"};
    REQUIRE(scene.EditBody(lods, [](SkeletalMesh& mesh) noexcept {
        for (usize lod = 0; lod < 2; ++lod) {
            mesh.sourceLods[lod].source.topology.bulkId = 7700 + lod;
            mesh.sourceLods[lod].source.polygonGroupCount = LimitedSections;
        }
    }));
    CHECK(logs.Take() > 0u);
    CHECK(details.layout->SectionCount(0) == LimitedSections);
    CHECK(details.layout->SectionCount(1) == LimitedSections);
    CHECK(details.RootName(0) == CategoryName);
    CHECK(details.CategoryRows() == slotRows);
    CHECK(details.Source().ChildCount(details.GroupKey(0)) == LimitedSections);
    CHECK(details.Source().ChildCount(details.GroupKey(1)) == 1u);
    // LOD 2는 LOD 0의 섹션을 보이므로 함께 넘친다.
    CHECK(details.KeyOf(2, "Sections/TooManySections") != 0u);
    const uint64 note = details.KeyOf(1, "Sections/TooManySections");
    REQUIRE(note != 0u);
    ui::PropertyGridItem item;
    REQUIRE(details.Source().Describe(note, item));
    auto whole = details.Source().MakeWholeRowElement(item, scene.allocator);
    REQUIRE(whole);
    CHECK(FindText(whole.Value().Get(), "Too many sections to show (1,536)") != nullptr);

    REQUIRE(scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess());
    CHECK(details.SectionKey(1, 1) != 0u);
    CHECK(details.KeyOf(1, "Sections/TooManySections") == 0u);
}

// 행 검색 글은 섹션 머티리얼 이름이고(없으면 행 이름), 머티리얼이 바뀌면 따라간다.
TEST(MeshDetailsSections_FilterText) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Static);
    REQUIRE(details.ready);
    const auto filterShows = [&](uint32 section, StringView text) noexcept {
        ui::PropertyGridItem item;
        return details.Source().Describe(details.SectionKey(0, section), item) &&
               StringView(item.filterText).Contains(text, StringComparison::CaseSensitive);
    };
    CHECK(filterShows(0, "Section"));
    details.layout->SetSlotMaterial(0, scene.red);
    CHECK(filterShows(0, "M_Red"));
    CHECK(filterShows(1, "Section"));
    details.layout->SetSectionSlot(0, 1, 0);
    CHECK(filterShows(1, "M_Red"));
    details.layout->SetSlotMaterial(0, scene.blue);
    CHECK(filterShows(0, "M_Blue"));
}

// 창에 붙은 보기는 다시 짓기를 다음 프레임으로 미룬다. 그 사이에도 옛 행 편집이 안전하고, 프레임
// 뒤에는 새 행이다.
TEST(MeshDetailsSections_AttachedViewRebuild) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    MenuBench bench(scene.allocator, details.view);
    CHECK(FindText(details.NameCell(1, 0).Get(), "Disabled") == nullptr);
    details.layout->SetSectionEnabled(1, 0, false);
    details.layout->SetSectionFlag(1, 0, SectionFlag::CastShadow, false);
    CHECK(!details.layout->FindSection(1, 0)->info.castShadow);
    bench.Frame();
    bench.Frame();
    CHECK(FindText(details.NameCell(1, 0).Get(), "Disabled") != nullptr);

    // 붙여넣기 delegate 안에서 행 구성이 바뀌는 경우다.
    REQUIRE(WriteTestClipboard("{\"Section_0\": {\"disabled\": false}, "
                               "\"Section_1\": {\"disabled\": true}}"));
    details.Source().OnPaste(details.GroupKey(1));
    bench.Frame();
    bench.Frame();
    CHECK(FindText(details.NameCell(1, 0).Get(), "Disabled") == nullptr);
    CHECK(FindText(details.NameCell(1, 1).Get(), "Disabled") != nullptr);
}

// Generate Up To: 체크를 켜면 그 LOD 번호, 숫자 확정은 한 번 쓰기, 끄면 -1이다. 꺼져 있으면 숫자
// 칸이 없는 자리다. LOD 번호보다 작은 값은 쓰지 않는다. 다른 LOD로 물려받지 않는다.
TEST(MeshDetailsSections_GenerateUpTo) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.bodyDoc->History();
    const usize before = history.UndoCount();
    const auto upTo = [&](uint32 lod) noexcept {
        return details.layout->FindSection(lod, 0)->info.generateUpToLodIndex;
    };
    SharedPtr<ui::Element> name = details.NameCell(0, 0);
    ui::CheckBox* check = FindCheck(name.Get(), "Generate Up To");
    ui::NumericEntryBox* box = FindNumber(name.Get());
    REQUIRE(check != nullptr);
    REQUIRE(box != nullptr);
    CHECK(check->GetState() == ui::CheckState::Unchecked);
    CHECK(box->GetVisibility() == ui::Visibility::Collapsed);
    CHECK(TipShows(check, "Generated LODs will use section 0 up to the specified value, and "
                          "ignore it for lower quality LODs"));

    Press(*check);
    CHECK(upTo(0) == 0);
    CHECK(upTo(1) == -1);
    CHECK(history.NextUndoTitle() == StringView("Set Generate Up To"));
    CHECK(box->GetVisibility() == ui::Visibility::Visible);
    CHECK(history.UndoCount() == before + 1);

    REQUIRE(TypeNumber(*box, "5"));
    CHECK(upTo(0) == 5);
    CHECK(history.UndoCount() == before + 2);
    REQUIRE(scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess());
    CHECK(upTo(0) == 0);
    REQUIRE(box->Value().HasValue());
    CHECK(*box->Value() == 0.0);

    Press(*check);
    CHECK(upTo(0) == -1);
    CHECK(box->GetVisibility() == ui::Visibility::Collapsed);
    // 숨은 칸이 늦게 확정해도 쓰지 않는다.
    const usize off = history.UndoCount();
    REQUIRE(TypeNumber(*box, "3"));
    CHECK(upTo(0) == -1);
    details.layout->SetGenerateUpTo(1, 0, 0);
    details.layout->SetGenerateUpTo(0, 0, 128);
    CHECK(history.UndoCount() == off);
}

// Recompute Tangents: 메뉴는 다섯 항목이고 고른 항목이 켬·채널 둘을 쓴다. 콤보 글이 따라간다.
TEST(MeshDetailsSections_RecomputeTangents) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.bodyDoc->History();
    struct Choice {
        StringView label;
        bool on;
        SkinVertexColorChannel channel;
    };

    const Choice choices[] = {
        {"Enabled with no mask", true, SkinVertexColorChannel::None},
        {"Enabled using red mask", true, SkinVertexColorChannel::Red},
        {"Enabled using green mask", true, SkinVertexColorChannel::Green},
        {"Enabled using blue mask", true, SkinVertexColorChannel::Blue},
        {"Disabled", false, SkinVertexColorChannel::None},
    };
    SharedPtr<ui::Element> value = details.Value(0, 0);
    ui::ComboButton* combo = FindCombo(value.Get(), "Disabled");
    REQUIRE(combo != nullptr);
    CHECK(TipShows(combo, "Specifies how tangents are recomputed after skinning, at runtime. "
                          "Requires skin cache to be enabled for this mesh."));
    MenuBench bench(scene.allocator, value);
    for (const Choice& one : choices) {
        const usize before = history.UndoCount();
        REQUIRE(bench.Open(*combo));
        ui::MenuRow* row = bench.Row(*combo, one.label);
        REQUIRE(row != nullptr);
        row->Invoke();
        CHECK(history.UndoCount() == before + 1);
        CHECK(history.NextUndoTitle() ==
              StringView("Persona editor: Set Recompute Tangent Vertex Color Mask For Section"));
        const MeshSectionInfo& info = details.layout->FindSection(0, 0)->info;
        CHECK(info.recomputeTangent == one.on);
        CHECK(info.recomputeTangentsVertexMaskChannel == one.channel);
        CHECK(FindCombo(value.Get(), one.label) == combo);
    }

    const usize last = history.UndoCount();
    details.layout->SetRecomputeTangents(0, 0, 0);
    details.layout->SetRecomputeTangents(0, 0, 5);
    CHECK(history.UndoCount() == last);
}

// Enable·Disable: disabled를 쓰고 다시 지어 이름 칸이 "Disabled" 글이 된다. 다른 LOD는 꺼지지
// 않는다. 정적 메시에는 없다.
TEST(MeshDetailsSections_EnableDisable) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.bodyDoc->History();
    const usize before = history.UndoCount();
    details.layout->SetSectionEnabled(0, 0, true);
    CHECK(history.UndoCount() == before);
    details.layout->SetSectionEnabled(0, 0, false);
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == StringView("Set section disabled flag."));
    CHECK(details.layout->FindSection(0, 0)->info.disabled);
    CHECK(!details.layout->FindSection(1, 0)->info.disabled);
    SharedPtr<ui::Element> name = details.NameCell(0, 0);
    ui::TextLabel* disabled = FindText(name.Get(), "Disabled");
    REQUIRE(disabled != nullptr);
    CHECK(TipShows(disabled, "The section will not be rendered."));
    CHECK(FindCheck(name.Get(), "Generate Up To") == nullptr);

    // 꺼지면 체크가 글로 바뀐다.
    details.layout->SetSectionEnabled(1, 1, false);
    CHECK(FindText(details.NameCell(1, 1).Get(), "Disabled") != nullptr);
    details.layout->SetSectionEnabled(1, 1, true);
    CHECK(FindText(details.NameCell(1, 1).Get(), "Disabled") == nullptr);
    CHECK(FindCheck(details.NameCell(1, 1).Get(), "Highlight") != nullptr);
    REQUIRE(scene.commands.Undo(scene.Header(scene.bodyDoc)).IsSuccess());
    CHECK(details.layout->FindSection(1, 1)->info.disabled);

    Sections box(scene, MeshEditorKind::Static);
    REQUIRE(box.ready);
    const usize boxBefore = scene.boxDoc->History().UndoCount();
    box.layout->SetSectionEnabled(0, 0, false);
    CHECK(scene.boxDoc->History().UndoCount() == boxBefore);
}

// 정적 메시 복사·붙여넣기: 행은 객체, 목록은 Section_n마다 객체다. 있는 키만 쓰고(한 번 기록), 없는
// 슬롯은 그 키만 건너뛰며, 지금 LOD에 없는 섹션은 무시한다. 형식이 다르면 아무것도 쓰지 않는다.
TEST(MeshDetailsSections_StaticCopyPaste) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Static);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.boxDoc->History();
    details.layout->SetSectionFlag(0, 1, SectionFlag::ForceOpaque, true);
    const usize before = history.UndoCount();
    details.Source().OnCopy(details.SectionKey(0, 1));
    const StringView copied = TestClipboard().View();
    CHECK(copied.Contains("\"materialIndex\": 3", StringComparison::CaseSensitive));
    CHECK(copied.Contains("\"forceOpaque\": true", StringComparison::CaseSensitive));
    for (const StringView key :
         {StringView("\"enableCollision\""), StringView("\"castShadow\""),
          StringView("\"visibleInRayTracing\""), StringView("\"affectDistanceFieldLighting\"")}) {
        CHECK(copied.Contains(key, StringComparison::CaseSensitive));
    }

    CHECK(!copied.Contains("recomputeTangent", StringComparison::CaseSensitive));
    CHECK(!copied.Contains("disabled", StringComparison::CaseSensitive));

    details.Source().OnPaste(details.SectionKey(0, 0));
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == StringView("Staticmesh editor: Pasted section item"));
    CHECK(details.layout->FindSection(0, 0)->slot == 3u);
    CHECK(details.layout->FindSection(0, 0)->info.forceOpaque);
    details.Source().OnPaste(details.SectionKey(0, 0));
    CHECK(history.UndoCount() == before + 1);

    details.Source().OnCopy(details.GroupKey(0));
    CHECK(TestClipboard().View().Contains("\"Section_0\"", StringComparison::CaseSensitive));
    CHECK(TestClipboard().View().Contains("\"Section_1\"", StringComparison::CaseSensitive));
    REQUIRE(scene.commands.Undo(scene.Header(scene.boxDoc)).IsSuccess());
    details.Source().OnPaste(details.GroupKey(0));
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == StringView("Staticmesh editor: Pasted section list"));
    CHECK(details.layout->FindSection(0, 0)->slot == 3u);

    // 빠진 키는 그대로이고 없는 슬롯은 건너뛴다. Section_7은 없는 섹션이다.
    REQUIRE(WriteTestClipboard("{\"Section_0\": {\"materialIndex\": 40, \"castShadow\": false}, "
                               "\"Section_7\": {\"castShadow\": false}}"));
    details.Source().OnPaste(details.GroupKey(0));
    CHECK(history.UndoCount() == before + 2);
    CHECK(details.layout->FindSection(0, 0)->slot == 3u);
    CHECK(!details.layout->FindSection(0, 0)->info.castShadow);
    CHECK(details.layout->FindSection(0, 0)->info.forceOpaque);
    CHECK(details.layout->FindSection(0, 1)->info.castShadow);

    // 형식이 다르거나 맞는 섹션이 없으면 쓰지 않는다.
    for (const StringView wrong :
         {StringView("not json"), StringView("[]"), StringView("{\"Section_7\": {}}"),
          StringView("{\"Section_0\": {\"castShadow\": 3}}"), StringView("{\"Section_0\": 1}")}) {
        REQUIRE(WriteTestClipboard(wrong));
        details.Source().OnPaste(details.GroupKey(0));
    }

    REQUIRE(WriteTestClipboard("{\"materialIndex\": \"three\"}"));
    details.Source().OnPaste(details.SectionKey(0, 1));
    CHECK(history.UndoCount() == before + 2);

    // 아는 키가 없는 객체는 조용히 끝나지 않는다(행·목록 모두 Warning).
    WarningCapture logs;
    REQUIRE(WriteTestClipboard("{\"slotName\": \"Red\"}"));
    details.Source().OnPaste(details.SectionKey(0, 1));
    CHECK(logs.Take() == 1u);
    REQUIRE(WriteTestClipboard("{\"Section_0\": {\"slotName\": \"Red\"}}"));
    details.Source().OnPaste(details.GroupKey(0));
    CHECK(logs.Take() == 1u);
    CHECK(history.UndoCount() == before + 2);
}

// 스킨 메시 복사·붙여넣기: 채널은 enum 이름이고, 슬롯은 lodMaterialMap에 쓴다. 붙인 값이 섹션을
// 끄면 붙여넣기 중에 행을 다시 짓는다. LOD보다 작은 Generate Up To와 천에 묶인 섹션의 슬롯은
// 건너뛴다. 지금 슬롯이면 명시 번호로 굳히지 않는다.
TEST(MeshDetailsSections_SkeletalCopyPaste) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal);
    REQUIRE(details.ready);
    editor::TransactionHistory& history = scene.bodyDoc->History();
    details.layout->SetRecomputeTangents(0, 0, 3);
    details.layout->SetGenerateUpTo(0, 0, 0);
    details.layout->SetSectionEnabled(0, 0, false);
    const usize before = history.UndoCount();
    details.Source().OnCopy(details.GroupKey(0));
    const StringView copied = TestClipboard().View();
    CHECK(copied.Contains("\"recomputeTangentsVertexMaskChannel\": \"Green\"",
                          StringComparison::CaseSensitive));
    CHECK(copied.Contains("\"generateUpToLodIndex\": 0", StringComparison::CaseSensitive));
    CHECK(copied.Contains("\"disabled\": true", StringComparison::CaseSensitive));
    CHECK(!copied.Contains("forceOpaque", StringComparison::CaseSensitive));

    details.Source().OnPaste(details.GroupKey(1));
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == StringView("Persona editor: Pasted section list"));
    const MeshDetailsLayout::SectionState* pasted = details.layout->FindSection(1, 0);
    REQUIRE(pasted != nullptr);
    CHECK(pasted->info.disabled);
    CHECK(pasted->info.recomputeTangent);
    CHECK(pasted->info.recomputeTangentsVertexMaskChannel == SkinVertexColorChannel::Green);
    CHECK(pasted->info.generateUpToLodIndex == -1);
    CHECK(FindText(details.NameCell(1, 0).Get(), "Disabled") != nullptr);
    CHECK(scene.ReadBody([](const SkeletalMesh& mesh) noexcept {
        return mesh.sourceLods[1].lodMaterialMap.IsEmpty();
    }));

    REQUIRE(WriteTestClipboard("{\"materialIndex\": 2}"));
    details.Source().OnPaste(details.SectionKey(1, 1));
    CHECK(history.NextUndoTitle() == StringView("Persona editor: Pasted section item"));
    CHECK(details.layout->FindSection(1, 1)->slot == 2u);
    CHECK(details.layout->FindSection(1, 1)->defaultSlot == 1u);

    const StringView lods[] = {"sourceLods"};
    REQUIRE(scene.EditBody(lods, [](SkeletalMesh& mesh) noexcept {
        CHECK(mesh.sourceLods[1].clothBindings.TryPushBack({.section = 1}));
    }));
    REQUIRE(WriteTestClipboard("{\"materialIndex\": 0, \"castShadow\": false}"));
    details.Source().OnPaste(details.SectionKey(1, 1));
    CHECK(details.layout->FindSection(1, 1)->slot == 2u);
    CHECK(!details.layout->FindSection(1, 1)->info.castShadow);

    const usize last = history.UndoCount();
    REQUIRE(WriteTestClipboard("{\"recomputeTangentsVertexMaskChannel\": \"Alpha\"}"));
    details.Source().OnPaste(details.SectionKey(1, 1));
    CHECK(history.UndoCount() == last);
}

} // namespace mesh_details_section_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
