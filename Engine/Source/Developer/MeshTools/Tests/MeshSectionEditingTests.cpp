#include "MeshToolsTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshSourceLod.h>
#include <MeshTools/MeshSectionEditing.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 메시 섹션 공용 함수 시험(Docs/Design/MeshEditor 8.5절·8.10절).
using namespace rocks;
namespace mesh_section_editing_tests_file {

using namespace rocks::mesh_tools_test;

MeshSectionInfoEntry Entry(int32 lod, int32 section, int32 materialIndex) noexcept {
    MeshSectionInfoEntry entry;
    entry.lod = lod;
    entry.section = section;
    entry.info.materialIndex = materialIndex;
    return entry;
}

bool Push(Array<MeshSectionInfoEntry>& table, const MeshSectionInfoEntry& entry) noexcept {
    return table.TryPushBack(entry).IsOk();
}

// 묶음 수만큼 같은 삼각형 하나씩인 메시에 묶음 슬롯 이름을 단다.
bool BuildGroups(MeshSource& mesh, Span<const StringView> groupNames) noexcept {
    const Vec3 points[] = {Vec3(0, 0, 0), Vec3(100, 0, 0), Vec3(0, 100, 0)};
    const uint32 triangle[] = {0, 1, 2};
    PolygonSpec polygons[8];
    if (groupNames.Size() > 8) {
        return false;
    }

    for (uint32 group = 0; group < groupNames.Size(); ++group) {
        polygons[group] = {Span<const uint32>(triangle, 3), group};
    }

    const uint32 groups = static_cast<uint32>(groupNames.Size());
    return BuildPolygonMesh(mesh, points, Span<const PolygonSpec>(polygons, groups), groups,
                            false) &&
           SlotNames(mesh, groupNames);
}

// ChooseSectionInfo: 그 LOD 항목 → LOD 0 항목(disabled 거짓·generateUpToLodIndex -1, 접선 값은
// 물려받음) → 없음.
TEST(MeshSectionEditing_ChooseSectionInfo) {
    SystemAllocator allocator;
    Array<MeshSectionInfoEntry> table(allocator);
    MeshSectionInfoEntry base = Entry(0, 1, 2);
    base.info.disabled = true;
    base.info.castShadow = false;
    base.info.generateUpToLodIndex = 2;
    base.info.recomputeTangent = true;
    base.info.recomputeTangentsVertexMaskChannel = SkinVertexColorChannel::Green;
    REQUIRE(Push(table, base));
    REQUIRE(Push(table, Entry(1, 0, 3)));

    MeshSectionChoice own = ChooseSectionInfo(table.View(), 0, 1);
    CHECK(own.found && own.info.materialIndex == 2 && own.info.disabled);
    CHECK(own.info.generateUpToLodIndex == 2 && own.info.recomputeTangent);
    MeshSectionChoice fallback = ChooseSectionInfo(table.View(), 2, 1);
    CHECK(fallback.found && fallback.info.materialIndex == 2 && !fallback.info.castShadow);
    CHECK(!fallback.info.disabled && fallback.info.generateUpToLodIndex == -1);
    CHECK(fallback.info.recomputeTangent &&
          fallback.info.recomputeTangentsVertexMaskChannel == SkinVertexColorChannel::Green);
    MeshSectionChoice lodOne = ChooseSectionInfo(table.View(), 1, 0);
    CHECK(lodOne.found && lodOne.info.materialIndex == 3);
    MeshSectionChoice none = ChooseSectionInfo(table.View(), 1, 5);
    CHECK(!none.found && none.info.materialIndex == 0 && none.info.castShadow);
}

// SectionSourceOf: 생성 LOD에 baked가 있으면 baked, 아니면 원본, 둘 다 없으면 줄이는 기준 LOD의
// 소스다. 기준도 없는 LOD(쿠킹에서 빠진다)만 null이다(쿠킹과 같다).
TEST(MeshSectionEditing_SectionSourceOf) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    const auto add = [&mesh, &allocator](bool source, bool baked) noexcept {
        StaticMeshSourceLod lod(allocator);
        lod.hasSource = source;
        lod.hasBakedSource = baked;
        return mesh.sourceLods.TryPushBack(Move(lod)).IsOk();
    };

    REQUIRE(add(true, false));
    REQUIRE(add(false, true));
    REQUIRE(add(false, false));
    REQUIRE(add(true, true));
    CHECK(SectionSourceOf(mesh, 0) == &mesh.sourceLods[0].source);
    CHECK(SectionSourceOf(mesh, 1) == &mesh.sourceLods[1].bakedSource);
    CHECK(SectionSourceOf(mesh, 2) == &mesh.sourceLods[0].source);
    // 원본이 있는 생성 아닌 LOD는 baked가 있어도 원본이다.
    CHECK(SectionSourceOf(mesh, 3) == &mesh.sourceLods[3].source);
    // 축소 설정이 켜진 LOD는 생성 LOD라 baked를 쓴다.
    mesh.sourceLods[3].reduction.percentTriangles = 0.5f;
    CHECK(IsStaticMeshLodGenerated(mesh.sourceLods[3]));
    CHECK(SectionSourceOf(mesh, 3) == &mesh.sourceLods[3].bakedSource);
    // LOD 0에 소스가 없으면 줄일 기준이 없다.
    mesh.sourceLods[0].hasSource = false;
    CHECK(SectionSourceOf(mesh, 0) == nullptr);
    CHECK(SectionSourceOf(mesh, 2) == nullptr);

    SkeletalMesh skeletal(allocator);
    SkeletalMeshSourceLod first(allocator);
    first.hasSource = true;
    REQUIRE(skeletal.sourceLods.TryPushBack(Move(first)));
    SkeletalMeshSourceLod second(allocator);
    second.hasBakedSource = true;
    REQUIRE(skeletal.sourceLods.TryPushBack(Move(second)));
    SkeletalMeshSourceLod third(allocator);
    REQUIRE(skeletal.sourceLods.TryPushBack(Move(third)));
    CHECK(SectionSourceOf(skeletal, 0) == &skeletal.sourceLods[0].source);
    CHECK(SectionSourceOf(skeletal, 1) == &skeletal.sourceLods[1].bakedSource);
    // 원본이 없으면 줄일 기준의 것이다. LOD 0에 원본이 없으면 기준이 없다.
    CHECK(SectionSourceOf(skeletal, 2) == &skeletal.sourceLods[0].source);
    skeletal.sourceLods[2].reduction.baseLod = 1;
    CHECK(SectionSourceOf(skeletal, 2) == &skeletal.sourceLods[1].bakedSource);
    skeletal.sourceLods[2].reduction.baseLod = 0;
    skeletal.sourceLods[0].hasSource = false;
    CHECK(SectionSourceOf(skeletal, 0) == nullptr && SectionSourceOf(skeletal, 2) == nullptr);
}

// ResolveSectionSlots: lodMaterialMap(범위 안) → 항목 materialIndex(0 이상) → 이름 → 묶음 번호,
// 결과가 빌드 섹션 materialIndex와 같다.
TEST(MeshSectionEditing_ResolveSectionSlotsMatchesBuild) {
    SystemAllocator allocator;
    MeshSource mesh(allocator);
    const StringView groupNames[] = {"Paint", "Glass", "Chrome", "", "Body"};
    REQUIRE(BuildGroups(mesh, groupNames));
    const StringView slots[] = {"glass", "PAINT", "Trim", "body"};
    Array<MeshSectionInfoEntry> table(allocator);
    REQUIRE(Push(table, Entry(0, 2, 2)));
    REQUIRE(Push(table, Entry(0, 4, -1)));

    Array<StringView> read(allocator);
    REQUIRE(ReadGroupSlotNames(mesh, read));
    REQUIRE(read.Size() == 5);
    CHECK(read[0] == StringView("Paint") && read[3].IsEmpty());

    Array<SectionSlot> resolved(allocator);
    REQUIRE(ResolveSectionSlots(read.View(), slots, table.View(), 0, {}, resolved));
    REQUIRE(resolved.Size() == 5);
    CHECK(resolved[0].slot == 1 && resolved[0].origin == SectionSlotOrigin::Name);
    CHECK(resolved[1].slot == 0 && resolved[1].origin == SectionSlotOrigin::Name);
    CHECK(resolved[2].slot == 2 && resolved[2].origin == SectionSlotOrigin::Entry);
    CHECK(resolved[3].slot == 3 && resolved[3].origin == SectionSlotOrigin::Group);
    // 항목 -1은 덮어쓰기가 아니라 이름 대응이다.
    CHECK(resolved[4].slot == 3 && resolved[4].origin == SectionSlotOrigin::Name);

    // 빌드 결과와 같다(쿠킹 ChooseSections와 같은 섹션 입력).
    MeshBuildSectionInfo info[5];
    for (uint32 section = 0; section < 5; ++section) {
        const MeshSectionChoice choice = ChooseSectionInfo(table.View(), 0, section);
        if (choice.found && choice.info.materialIndex >= 0) {
            info[section].materialIndex = static_cast<uint32>(choice.info.materialIndex);
        }
    }

    StaticMeshBuildInput input = InputFor(mesh);
    input.slotNames = slots;
    input.sectionInfo = info;
    StaticMeshBuildResult built(allocator);
    REQUIRE(BuildStaticMeshLod(input, built));
    REQUIRE(built.sections.Size() == 5);
    for (uint32 section = 0; section < 5; ++section) {
        CHECK(built.sections[section].materialIndex == resolved[section].slot);
    }

    // lodMaterialMap은 슬롯 범위 안 값만 덮어쓴다(-1·범위 밖은 다음 단계).
    const int32 map[] = {-1, 3, 9};
    REQUIRE(ResolveSectionSlots(read.View(), slots, table.View(), 0, map, resolved));
    CHECK(resolved[0].slot == 1 && resolved[0].origin == SectionSlotOrigin::Name);
    CHECK(resolved[1].slot == 3 && resolved[1].origin == SectionSlotOrigin::Map);
    CHECK(resolved[2].slot == 2 && resolved[2].origin == SectionSlotOrigin::Entry);
    CHECK(resolved[3].origin == SectionSlotOrigin::Group);

    // 다른 LOD는 LOD 0 항목을 물려받는다.
    REQUIRE(ResolveSectionSlots(read.View(), slots, table.View(), 1, {}, resolved));
    CHECK(resolved[2].slot == 2 && resolved[2].origin == SectionSlotOrigin::Entry);
    CHECK(MatchMaterialSlot("TRIM", slots) == 2);
    CHECK(MatchMaterialSlot("Missing", slots) == MeshNoIndex);
}

// SetSectionInfo: 정렬 넣기, 같은 값이면 넣지 않음, LOD 0 대체는 disabled 거짓, LOD 0 항목이 없으면
// materialIndex -1로 넣어 슬롯이 그대로다.
TEST(MeshSectionEditing_SetSectionInfo) {
    SystemAllocator allocator;
    Array<MeshSectionInfoEntry> table(allocator);
    MeshSectionInfoEntry base = Entry(0, 1, 2);
    base.info.disabled = true;
    REQUIRE(Push(table, base));
    REQUIRE(Push(table, Entry(2, 0, 1)));

    // 같은 값이면 넣지 않는다(항목 없는 섹션의 유효 값).
    MeshSectionInfo same = SectionInfoForEdit(table.View(), 1, 0);
    CHECK(same.materialIndex == -1);
    auto unchanged = SetSectionInfo(table, 1, 0, same);
    REQUIRE(unchanged);
    CHECK(!unchanged.Value() && table.Size() == 2);

    // 항목이 없고 LOD 0 항목도 없으면 -1로 넣는다(정렬 자리 — LOD 1은 LOD 2 앞).
    MeshSectionInfo shadow = SectionInfoForEdit(table.View(), 1, 0);
    shadow.castShadow = false;
    auto inserted = SetSectionInfo(table, 1, 0, shadow);
    REQUIRE(inserted);
    CHECK(inserted.Value());
    REQUIRE(table.Size() == 3);
    CHECK(table[1].lod == 1 && table[1].section == 0);
    CHECK(table[1].info.materialIndex == -1 && !table[1].info.castShadow);

    // 넣은 뒤에도 슬롯은 이름 대응 그대로다.
    const StringView groupNames[] = {"B"};
    const StringView slots[] = {"A", "B"};
    Array<SectionSlot> resolved(allocator);
    REQUIRE(ResolveSectionSlots(groupNames, slots, table.View(), 1, {}, resolved));
    CHECK(resolved[0].slot == 1 && resolved[0].origin == SectionSlotOrigin::Name);

    // LOD 0 대체: 사본은 disabled 거짓이고, disabled만 켜면 바뀜이다.
    MeshSectionInfo copy = SectionInfoForEdit(table.View(), 3, 1);
    CHECK(copy.materialIndex == 2 && !copy.disabled);
    copy.disabled = true;
    auto disabled = SetSectionInfo(table, 3, 1, copy);
    REQUIRE(disabled);
    CHECK(disabled.Value() && table.Size() == 4);
    CHECK(table[3].lod == 3 && table[3].section == 1 && table[3].info.disabled);

    // 있는 항목 고치기와 같은 값.
    MeshSectionInfo existing = SectionInfoForEdit(table.View(), 0, 1);
    auto again = SetSectionInfo(table, 0, 1, existing);
    REQUIRE(again);
    CHECK(!again.Value());
    existing.forceOpaque = true;
    auto edited = SetSectionInfo(table, 0, 1, existing);
    REQUIRE(edited);
    CHECK(edited.Value() && table[0].info.forceOpaque && table.Size() == 4);

    // 스킨 값 셋은 하나만 달라도 바뀜이고, 다시 같은 값이면 바뀌지 않는다.
    using Edit = void (*)(MeshSectionInfo&) noexcept;
    const Edit edits[] = {[](MeshSectionInfo& info) noexcept { info.generateUpToLodIndex = 3; },
                          [](MeshSectionInfo& info) noexcept { info.recomputeTangent = true; },
                          [](MeshSectionInfo& info) noexcept {
                              info.recomputeTangentsVertexMaskChannel =
                                  SkinVertexColorChannel::Blue;
                          }};
    for (const Edit edit : edits) {
        MeshSectionInfo info = SectionInfoForEdit(table.View(), 0, 1);
        edit(info);
        auto changed = SetSectionInfo(table, 0, 1, info);
        REQUIRE(changed);
        CHECK(changed.Value());
        auto repeated = SetSectionInfo(table, 0, 1, info);
        REQUIRE(repeated);
        CHECK(!repeated.Value());
    }

    CHECK(table[0].info.generateUpToLodIndex == 3 && table[0].info.recomputeTangent &&
          table[0].info.recomputeTangentsVertexMaskChannel == SkinVertexColorChannel::Blue);
    // 항목 없는 LOD의 시작 값은 제한 없음이다(넣어도 LOD 0 값을 옮기지 않는다).
    CHECK(SectionInfoForEdit(table.View(), 4, 1).generateUpToLodIndex == -1);
}

// ShiftSlotIndicesAfterRemove(정적 메시): 명시 번호 큼·같음·작음, 묶음 번호 대체 섹션에 줄인 번호를
// 써 넣음, 이름 대응 섹션 그대로. 고친 뒤 섹션이 같은 슬롯(번호 하나 줄인 값)을 쓴다.
TEST(MeshSectionEditing_ShiftStaticSlots) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    StaticMeshSourceLod lod(allocator);
    lod.hasSource = true;
    REQUIRE(mesh.sourceLods.TryPushBack(Move(lod)));
    REQUIRE(Push(mesh.sectionInfo, Entry(0, 0, 4)));
    REQUIRE(Push(mesh.sectionInfo, Entry(0, 1, 1)));
    REQUIRE(Push(mesh.sectionInfo, Entry(0, 2, 0)));

    // 슬롯 A B C D E, 묶음 이름: 0·1·2 명시, 3 "Z"(대체 — 묶음 3 = D), 4 "E"(이름), 5 "Q"(대체 —
    // 묶음 5는 범위 밖이어도 빌드와 같다).
    const StringView before[] = {"A", "B", "C", "D", "E"};
    const StringView groupNames[] = {"A", "A", "A", "Z", "E", "Q"};
    Array<SectionSlot> resolvedLod(allocator);
    REQUIRE(ResolveSectionSlots(groupNames, before, mesh.sectionInfo.View(), 0, {}, resolvedLod));
    Array<Array<SectionSlot>> resolved(allocator);
    REQUIRE(resolved.TryPushBack(Move(resolvedLod)));

    auto shifted = ShiftSlotIndicesAfterRemove(mesh, resolved.View(), 1);
    REQUIRE(shifted);
    CHECK(shifted.Value());

    const StringView after[] = {"A", "C", "D", "E"};
    Array<SectionSlot> now(allocator);
    REQUIRE(ResolveSectionSlots(groupNames, after, mesh.sectionInfo.View(), 0, {}, now));
    CHECK(now[0].slot == 3); // E: 4 → 3
    CHECK(now[1].slot == 0); // 지운 슬롯 B를 가리키던 명시 번호는 -1 → 이름 A
    CHECK(now[1].origin == SectionSlotOrigin::Name);
    CHECK(now[2].slot == 0);                                              // A 그대로
    CHECK(now[3].slot == 2 && now[3].origin == SectionSlotOrigin::Entry); // D: 3 → 2
    CHECK(now[4].slot == 3 && now[4].origin == SectionSlotOrigin::Name);  // 이름 E
    CHECK(now[5].slot == 4 && now[5].origin == SectionSlotOrigin::Entry); // 묶음 5 → 4

    // resolved 수가 LOD 수와 다르면 InvalidArgument다.
    auto wrong = ShiftSlotIndicesAfterRemove(mesh, Span<const Array<SectionSlot>>{}, 0);
    CHECK(!wrong && wrong.Error() == ErrorCode::InvalidArgument);
}

// LOD 0–3이다: 0은 섹션 셋인 원본, 1은 섹션 둘인 원본, 2는 LOD 1을, 3은 LOD 2를 줄인다.
bool MakeReducedLods(StaticMesh& mesh) noexcept {
    for (uint32 index = 0; index < 4; ++index) {
        StaticMeshSourceLod lod(mesh.sourceLods.GetAllocator());
        lod.hasSource = index < 2;
        lod.source.polygonGroupCount = index == 0 ? 3 : index == 1 ? 2 : 0;
        lod.reduction.baseLod = index < 2 ? 0 : static_cast<int32>(index) - 1;
        if (!mesh.sourceLods.TryPushBack(Move(lod))) {
            return false;
        }
    }

    return true;
}

// 줄인 LOD는 자기 섹션이 표에 모두 있을 때만 자기 값을 쓴다. 기준도 이어받으면 그 기준까지 간다.
TEST(MeshSectionEditing_StaticMeshSectionLod) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    REQUIRE(MakeReducedLods(mesh));
    const uint32 inherited[] = {0, 1, 1, 1};
    for (uint32 lod = 0; lod < 4; ++lod) {
        CHECK(StaticMeshSectionLod(mesh, lod) == inherited[lod]);
    }

    // 섹션 하나만 있으면 아직 이어받는다. 범위 밖 섹션은 세지 않는다.
    REQUIRE(Push(mesh.sectionInfo, Entry(1, 1, 3)));
    REQUIRE(Push(mesh.sectionInfo, Entry(2, 0, 4)));
    REQUIRE(Push(mesh.sectionInfo, Entry(2, 2, 5)));
    CHECK(StaticMeshSectionLod(mesh, 2) == 1);
    CHECK(StaticMeshSectionInfoForEdit(mesh, 3, 1).materialIndex == 3);
    CHECK(StaticMeshSectionInfoForEdit(mesh, 3, 0).materialIndex == -1);
    mesh.sectionInfo[2].section = 1;
    CHECK(StaticMeshSectionLod(mesh, 2) == 2);
    CHECK(StaticMeshSectionLod(mesh, 3) == 2);
    CHECK(StaticMeshSectionInfoForEdit(mesh, 3, 0).materialIndex == 4);

    // baked 원본을 쓰는 LOD와 자기 원본을 줄이는 LOD는 자기 번호다.
    mesh.sectionInfo.Clear();
    mesh.sourceLods[2].hasBakedSource = true;
    mesh.sourceLods[2].bakedSource.polygonGroupCount = 2;
    CHECK(StaticMeshSectionLod(mesh, 2) == 2 && StaticMeshSectionLod(mesh, 3) == 2);
    mesh.sourceLods[1].reduction.percentTriangles = 0.5f;
    CHECK(StaticMeshSectionLod(mesh, 1) == 0);
    mesh.sourceLods[1].reduction.baseLod = 1;
    CHECK(StaticMeshSectionLod(mesh, 1) == 1);

    // 줄일 기준이 없는 LOD도 자기 번호다.
    mesh.sourceLods[0].hasSource = false;
    CHECK(StaticMeshSectionLod(mesh, 0) == 0);
}

// 이어받던 LOD를 고치면 모든 섹션이 이어받던 값으로 채워지고 고친 섹션만 달라진다. 그 LOD를
// 이어받던 뒤 LOD는 함께 바뀐다.
TEST(MeshSectionEditing_SetStaticMeshSectionInfo) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    REQUIRE(MakeReducedLods(mesh));
    // LOD 0과 LOD 1의 값이 다르다. LOD 2의 옛 항목은 쓰이지 않던 값이다.
    REQUIRE(Push(mesh.sectionInfo, Entry(0, 0, 1)));
    REQUIRE(Push(mesh.sectionInfo, Entry(1, 0, 2)));
    REQUIRE(Push(mesh.sectionInfo, Entry(2, 0, 9)));

    MeshSectionInfo same = StaticMeshSectionInfoForEdit(mesh, 2, 1);
    auto changed = SetStaticMeshSectionInfo(mesh, 2, 1, same);
    CHECK(changed && !changed.Value());
    CHECK(mesh.sectionInfo.Size() == 3 && StaticMeshSectionLod(mesh, 2) == 1);

    same.castShadow = false;
    changed = SetStaticMeshSectionInfo(mesh, 2, 1, same);
    REQUIRE(changed && changed.Value());
    CHECK(StaticMeshSectionLod(mesh, 2) == 2);
    REQUIRE(mesh.sectionInfo.Size() == 4);
    CHECK(mesh.sectionInfo[2].lod == 2 && mesh.sectionInfo[2].section == 0);
    CHECK(mesh.sectionInfo[2].info.materialIndex == 2);
    CHECK(mesh.sectionInfo[3].lod == 2 && mesh.sectionInfo[3].section == 1);
    CHECK(!mesh.sectionInfo[3].info.castShadow && mesh.sectionInfo[3].info.materialIndex == -1);
    CHECK(!StaticMeshSectionInfoForEdit(mesh, 3, 1).castShadow);
    CHECK(StaticMeshSectionInfoForEdit(mesh, 1, 1).castShadow);

    // 직접 만든 LOD는 고친 섹션 하나만 쓴다.
    changed = SetStaticMeshSectionInfo(mesh, 1, 1, same);
    CHECK(changed && changed.Value() && mesh.sectionInfo.Size() == 5);
    changed = SetStaticMeshSectionInfo(mesh, 4, 0, same);
    CHECK(!changed && changed.Error() == ErrorCode::InvalidArgument);
}

// 표를 늘리지 못하면 그대로다.
TEST(MeshSectionEditing_SetStaticMeshSectionInfoOutOfMemory) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    StaticMesh mesh(allocator);
    REQUIRE(MakeReducedLods(mesh));
    MeshSectionInfo value = StaticMeshSectionInfoForEdit(mesh, 2, 0);
    value.castShadow = false;
    allocator.FailFromAttempt(1);
    auto changed = SetStaticMeshSectionInfo(mesh, 2, 0, value);
    CHECK(!changed && changed.Error() == ErrorCode::OutOfMemory);
    CHECK(mesh.sectionInfo.IsEmpty());
}

// 슬롯을 지울 때 이어받는 LOD에는 항목이 생기지 않는다. 기준 LOD가 맞으면 함께 맞는다.
TEST(MeshSectionEditing_ShiftStaticSlotsKeepsInheritance) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    REQUIRE(MakeReducedLods(mesh));
    // LOD 1의 섹션 1은 묶음 번호(1)로 정한다. 줄인 LOD들도 같은 답이다.
    const StringView slots[] = {"A", "B"};
    const StringView groups[] = {"A", "Z"};
    Array<Array<SectionSlot>> resolved(allocator);
    for (uint32 lod = 0; lod < 4; ++lod) {
        Array<SectionSlot> answer(allocator);
        REQUIRE(ResolveSectionSlots(groups, slots, mesh.sectionInfo.View(),
                                    StaticMeshSectionLod(mesh, lod), {}, answer));
        REQUIRE(resolved.TryPushBack(Move(answer)));
    }

    auto shifted = ShiftSlotIndicesAfterRemove(mesh, resolved.View(), 0);
    REQUIRE(shifted && shifted.Value());
    for (const MeshSectionInfoEntry& entry : mesh.sectionInfo) {
        CHECK(entry.lod < 2);
    }

    CHECK(StaticMeshSectionInfoForEdit(mesh, 1, 1).materialIndex == 0);
    CHECK(StaticMeshSectionInfoForEdit(mesh, 3, 1).materialIndex == 0);
}

// ShiftSlotIndicesAfterRemove(스킨 메시): lodMaterialMap 명시 번호와 대체 섹션 덮어쓰기(짧으면 -1로
// 늘림), 원본 없는 LOD의 map도 고친다.
TEST(MeshSectionEditing_ShiftSkeletalSlots) {
    SystemAllocator allocator;
    SkeletalMesh mesh(allocator);
    SkeletalMeshSourceLod first(allocator);
    first.hasSource = true;
    REQUIRE(first.lodMaterialMap.TryPushBack(3));
    REQUIRE(mesh.sourceLods.TryPushBack(Move(first)));
    SkeletalMeshSourceLod second(allocator);
    REQUIRE(second.lodMaterialMap.TryPushBack(2));
    REQUIRE(second.lodMaterialMap.TryPushBack(0));
    REQUIRE(mesh.sourceLods.TryPushBack(Move(second)));
    REQUIRE(Push(mesh.sectionInfo, Entry(0, 1, 2)));

    const StringView before[] = {"A", "B", "C", "D"};
    const StringView groupNames[] = {"A", "A", "Z", "Z"};
    Array<SectionSlot> resolvedLod(allocator);
    REQUIRE(ResolveSectionSlots(groupNames, before, mesh.sectionInfo.View(), 0,
                                mesh.sourceLods[0].lodMaterialMap.View(), resolvedLod));
    CHECK(resolvedLod[0].origin == SectionSlotOrigin::Map);
    CHECK(resolvedLod[2].origin == SectionSlotOrigin::Group);
    Array<Array<SectionSlot>> resolved(allocator);
    REQUIRE(resolved.TryPushBack(Move(resolvedLod)));
    REQUIRE(resolved.TryEmplaceBack(allocator));

    auto shifted = ShiftSlotIndicesAfterRemove(mesh, resolved.View(), 0);
    REQUIRE(shifted);
    CHECK(shifted.Value());

    const Array<int32>& map = mesh.sourceLods[0].lodMaterialMap;
    REQUIRE(map.Size() == 4);
    CHECK(map[0] == 2);  // 3 → 2
    CHECK(map[1] == -1); // 늘린 칸
    CHECK(map[2] == 1);  // 대체 묶음 2 → 1
    CHECK(map[3] == 2);  // 대체 묶음 3 → 2
    CHECK(mesh.sectionInfo[0].info.materialIndex == 1);
    // 원본 없는 LOD의 map: 2 → 1, 0(지운 슬롯) → -1.
    CHECK(mesh.sourceLods[1].lodMaterialMap[0] == 1);
    CHECK(mesh.sourceLods[1].lodMaterialMap[1] == -1);

    const StringView after[] = {"B", "C", "D"};
    Array<SectionSlot> now(allocator);
    REQUIRE(ResolveSectionSlots(groupNames, after, mesh.sectionInfo.View(), 0, map.View(), now));
    CHECK(now[0].slot == 2 && now[1].slot == 1 && now[2].slot == 1 && now[3].slot == 2);

    // 바꿀 것이 없으면 거짓이다(지운 슬롯이 마지막이고 명시·대체가 그보다 작음).
    SkeletalMesh plain(allocator);
    Array<Array<SectionSlot>> empty(allocator);
    auto nothing = ShiftSlotIndicesAfterRemove(plain, empty.View(), 3);
    REQUIRE(nothing);
    CHECK(!nothing.Value());
}

} // namespace mesh_section_editing_tests_file
