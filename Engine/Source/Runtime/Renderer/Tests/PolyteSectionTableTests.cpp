#include "PolyteSceneBench.h"

#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/PolyteSectionTable.h>
#include <Renderer/PolyteViewRows.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/PolyteShadingLayout.h>
#include <Shared/PolyteVisibilityLayout.h>
#include <TestSupport/Test.h>

// 섹션 상태 표와, view의 보이는 행을 Polyte와 보통 메시로 나누는 시험이다(Docs/Design/Polyte
// 5.1.1절과 6.3절).
using namespace rocks;
using namespace rocks::render;

namespace polyte_section_table_tests_file {

using polyte_scene_test::PolyteSceneBench;
using renderer_test::DrawMaterialId;
using renderer_test::InstanceId;
using renderer_test::PlainInstanceFlags;
using renderer_test::TranslationOf;

// 섹션 상태의 아래 16 bit다. 위는 셰이딩 bin이다.
constexpr uint32 StateBits = (1u << polyte_layout::PolyteSectionBinShift) - 1u;
// 섹션 하나의 줄 수(값과 상태)다. 상태 앞에 값이 온다.
constexpr uint32 SectionElements = polyte_layout::PolyteSectionValueWords + 1u;
constexpr uint32 FirstStart = SectionElements;

bool SetFlags(PolyteSceneBench& bench, uint32 index, uint32 flags) {
    const RenderInstanceFlagsUpdate update{InstanceId(index), flags};
    SceneChangeList changes;
    changes.flagUpdates = Span<const RenderInstanceFlagsUpdate>(&update, 1);
    return bench.Apply(changes);
}

// 뒷면도 그리는 인스턴스를 더한다.
bool AddWithBackFaces(PolyteSceneBench& bench, uint32 index, RenderMaterialId material) {
    RenderInstanceAdd add = renderer_test::InstanceAddOf(
        index, TranslationOf(200.0 * index), PlainInstanceFlags, renderer_test::BoxMeshId());
    add.id = InstanceId(index);
    add.desc.sectionMaterials = Span<const RenderMaterialId>(&material, 1);
    add.desc.drawBackFaces = true;
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&add, 1);
    return bench.Apply(changes);
}

// 섹션이 하나인 인스턴스의 섹션 상태를 바꾼다.
bool SetSectionState(PolyteSceneBench& bench, uint32 index, uint8 state) {
    const RenderInstanceSectionStates update{InstanceId(index), Span<const uint8>(&state, 1)};
    SceneChangeList changes;
    changes.sectionStateUpdates = Span<const RenderInstanceSectionStates>(&update, 1);
    return bench.Apply(changes);
}

bool Split(PolyteSceneBench& bench, const DrawRows& rows, PolyteViewRows& out, bool velocity = true,
           const InstanceScreenSizeLimit* limit = nullptr) {
    PolyteViewRowsInputs inputs;
    inputs.scene = &bench.scene;
    inputs.gpuScene = &bench.gpu;
    inputs.meshes = &bench.meshes;
    inputs.polyte = &bench.polyte;
    inputs.visibleRows = rows;
    inputs.velocity = velocity;
    inputs.sizeLimit = limit;
    return SplitPolyteRows(inputs, out).IsOk();
}

// 묶음 index의 자리 slotCount개가 이 프레임에 모두 polyteRow1과 Masked 표시를 달고 올라갔는가다.
bool UploadedSlots(const PolyteSceneBench& bench, uint32 index, uint32 slotCount, uint32 polyteRow1,
                   bool isMasked) {
    const uint32 first = bench.SlotRow(index, 0);
    uint32 matching = 0;
    for (const GpuSceneUploadRange& range : bench.gpu.UploadRanges()) {
        for (uint32 at = 0; at < range.rowCount; ++at) {
            const uint32 gpuRow = range.firstRow + at;
            if (gpuRow < first || gpuRow >= first + slotCount) {
                continue;
            }

            const shader::ShaderFloat4* entry =
                &bench.gpu
                     .UploadData()[range.firstFloat4 + usize{at} * GpuSceneInstanceFloat4Count];
            const uint32 flags = static_cast<uint32>(entry[GpuSceneCurrentPositionFloat4].w);
            const bool hasMask = (flags & GpuSceneInstanceFlagPolyteMasked) != 0;
            matching += entry[GpuSceneWorldOffsetFloat4].z == static_cast<float>(polyteRow1) &&
                                hasMask == isMasked
                            ? 1u
                            : 0u;
        }
    }

    return matching == slotCount;
}

// 머티리얼마다 줄의 값과, 고정 기능으로 그릴 수 있는가가 정해진다.
TEST(PolyteSectionTable_StatesFollowTheMaterials) {
    struct Case {
        RenderMaterialId material;
        uint32 state;
        bool drawable;
    };

    const Case cases[] = {
        {DrawMaterialId, 0, true},
        {PolyteSceneBench::TwoSidedId, polyte_layout::PolyteSectionTwoSided, true},
        {PolyteSceneBench::AnimatedId, polyte_layout::PolyteSectionPixelAnimation, true},
        {PolyteSceneBench::MaskedId, polyte_layout::PolyteSectionMaterialRaster, true},
        {PolyteSceneBench::MaskedAnimatedId,
         polyte_layout::PolyteSectionMaterialRaster | polyte_layout::PolyteSectionPixelAnimation,
         true},
        {PolyteSceneBench::WorldOffsetId,
         polyte_layout::PolyteSectionMaterialRaster | polyte_layout::PolyteSectionOffsets, true},
        {PolyteSceneBench::ResponsiveId, 0, true},
        {PolyteSceneBench::DisplacedId,
         polyte_layout::PolyteSectionMaterialRaster | polyte_layout::PolyteSectionDisplaced, true}};
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId));
    PolyteSectionTable* sections = bench.Sections();
    REQUIRE(sections != nullptr);
    const uint32 start = sections->StartOf(0);
    REQUIRE(start == FirstStart);
    for (const Case& value : cases) {
        REQUIRE(bench.Assign(0, value.material));
        CHECK(sections->StartOf(0) == start);
        CHECK((sections->States()[start - 1] & StateBits) == value.state);
        CHECK(sections->IsDrawable(0) == value.drawable);
    }
}

// 섹션의 UV 밀도 넷은 상태 바로 앞의 두 줄에 half로 들어간다. half보다 큰 값은 잘린다.
TEST(PolyteSectionTable_HoldsTheUvDensities) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId) && bench.Add(1, DrawMaterialId));
    const PolyteSectionTable& sections = *bench.Sections();
    const float expected[] = {128.0f, 0.5f, 0.0f, 65504.0f};
    for (uint32 row = 0; row < 2; ++row) {
        const uint32 first = sections.StartOf(row) - SectionElements;
        for (uint32 channel = 0; channel < 4; ++channel) {
            const uint32 word = sections.States()[first + channel / 2];
            const auto half = static_cast<uint16>(channel % 2 == 0 ? word : word >> 16u);
            CHECK(platform::PlatformMath::HalfToFloat(half) == expected[channel]);
        }
    }
}

// 변위가 사라지는 깊이는 밀기만 하는 머티리얼에만 있다. WPO나 마스크를 함께 쓰면 변위가 없어도
// 머티리얼이 래스터한다(9.4.2절).
TEST(PolyteSectionTable_HoldsTheFlatDepth) {
    using Options = renderer_test::TestMaterialOptions;
    struct Case {
        RenderMaterialId material;
        bool fades;
        bool usesWpo;
        bool usesMask;
        float expected;
    };

    const Case cases[] = {{RenderMaterialId{SlotHandle{20, 1}}, true, false, false, 4.0f},
                          {RenderMaterialId{SlotHandle{21, 1}}, false, false, false, 0.0f},
                          {RenderMaterialId{SlotHandle{22, 1}}, true, true, false, 0.0f},
                          {RenderMaterialId{SlotHandle{23, 1}}, true, false, true, 0.0f}};
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId));
    const PolyteSectionTable& sections = *bench.Sections();
    const uint32 place =
        sections.StartOf(0) - SectionElements + polyte_layout::PolyteSectionFlatDepthWord;
    const auto flatDepth = [&]() noexcept {
        return platform::BitCast<float>(sections.States()[place]);
    };
    CHECK(flatDepth() == 0.0f);
    for (const Case& value : cases) {
        REQUIRE(bench.AddMaterial(value.material, [&value](Options& options) {
            options.usesDisplacement = true;
            options.usesWpo = value.usesWpo;
            options.usesOpacityMask = value.usesMask;
            options.blendMode =
                value.usesMask ? rocks::BlendMode::Masked : rocks::BlendMode::Opaque;
            options.displacement.magnitude = 8.0f;
            options.displacement.center = 0.0f;
            options.displacement.fadeStartSizePixels = value.fades ? 4.0f : 0.0f;
            options.displacement.fadeEndSizePixels = value.fades ? 2.0f : 0.0f;
        }));
        REQUIRE(bench.Assign(0, value.material));
        CHECK(flatDepth() == value.expected);
    }

    REQUIRE(bench.Assign(0, DrawMaterialId));
    CHECK(flatDepth() == 0.0f);
    // 변위의 길이가 0이면 보통 섹션이다. WPO를 함께 쓰면 머티리얼이 래스터한다.
    constexpr uint32 Raster =
        polyte_layout::PolyteSectionDisplaced | polyte_layout::PolyteSectionMaterialRaster;
    constexpr bool Offsets[] = {false, true};
    for (const bool usesWpo : Offsets) {
        const RenderMaterialId still{SlotHandle{usesWpo ? 25u : 24u, 1}};
        REQUIRE(bench.AddMaterial(still, [usesWpo](Options& options) {
            options.usesDisplacement = true;
            options.usesWpo = usesWpo;
            options.displacement.magnitude = 0.0f;
        }));
        REQUIRE(bench.Assign(0, still));
        const uint32 state = sections.States()[sections.StartOf(0) - 1u];
        CHECK((state & Raster) == (usesWpo ? Raster : 0u));
    }
}

// 나누기를 끄면 밀기만 하는 머티리얼은 보통 섹션이다. 켜고 끄는 것만으로 모든 줄을 다시 적는다.
TEST(PolyteSectionTable_FollowsTheTessellationSetting) {
    using Options = renderer_test::TestMaterialOptions;
    constexpr uint32 Raster =
        polyte_layout::PolyteSectionDisplaced | polyte_layout::PolyteSectionMaterialRaster;
    const RenderMaterialId moving{SlotHandle{26, 1}};
    const RenderMaterialId waving{SlotHandle{27, 1}};
    PolyteSceneBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.AddMaterial(moving, [](Options& options) {
        options.usesDisplacement = true;
        options.displacement.magnitude = 8.0f;
    }));
    REQUIRE(bench.AddMaterial(waving, [](Options& options) {
        options.usesDisplacement = true;
        options.usesWpo = true;
        options.displacement.magnitude = 8.0f;
    }));
    REQUIRE(bench.Add(0, moving) && bench.Add(1, waving) && bench.Add(2, DrawMaterialId));
    PolyteSectionTable& sections = *bench.Sections();
    const auto raster = [&sections](uint32 row) noexcept {
        return sections.States()[sections.StartOf(row) - 1u] & Raster;
    };
    const uint32 bin = sections.BinsOf(0)[0];
    CHECK(raster(0) == Raster && raster(1) == Raster && raster(2) == 0u);
    sections.MarkUploaded();

    PolyteSettings settings = bench.polyte.Settings();
    settings.tessellation = false;
    bench.polyte.SetSettings(settings);
    REQUIRE(bench.Apply());
    CHECK(raster(0) == 0u && raster(1) == Raster && raster(2) == 0u);
    CHECK(sections.DirtyRanges().Size() == 1);
    CHECK(sections.BinsOf(0)[0] == bin && sections.IsDrawable(0));
    sections.MarkUploaded();
    REQUIRE(bench.Apply());
    CHECK(sections.DirtyRanges().IsEmpty());

    settings.tessellation = true;
    bench.polyte.SetSettings(settings);
    REQUIRE(bench.Apply());
    CHECK(raster(0) == Raster && raster(1) == Raster && raster(2) == 0u);
}

// WPO가 꺼지면 고정 기능으로 그려도 되는 것은, 머티리얼이 래스터하는 까닭이 WPO뿐일 때다. 늘
// 평가하는 WPO는 꺼지지 않고, 변위·마스크·PDO는 WPO가 꺼져도 머티리얼이 깊이를 정한다.
TEST(PolyteSectionTable_MarksSectionsThatOnlyOffset) {
    using Options = renderer_test::TestMaterialOptions;
    struct Case {
        bool usesWpo;
        bool always;
        bool displaces;
        bool masks;
        bool usesPdo;
        bool expected;
    };

    const Case cases[] = {
        {true, false, false, false, false, true},  {true, true, false, false, false, false},
        {true, false, true, false, false, false},  {true, false, false, true, false, false},
        {true, false, false, false, true, false},  {false, false, false, true, false, false},
        {false, false, false, false, true, false}, {false, false, true, false, false, false}};
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId));
    PolyteSectionTable& sections = *bench.Sections();
    uint32 index = 0;
    for (const Case& value : cases) {
        const RenderMaterialId id{SlotHandle{30 + index, 1}};
        ++index;
        REQUIRE(bench.AddMaterial(id, [&value](Options& options) {
            options.usesWpo = value.usesWpo;
            options.alwaysEvaluatesWpo = value.always;
            options.usesDisplacement = value.displaces;
            options.displacement.magnitude = value.displaces ? 8.0f : 0.0f;
            options.blendMode = value.masks ? BlendMode::Masked : BlendMode::Opaque;
            options.usesOpacityMask = value.masks;
            options.usesPdo = value.usesPdo;
        }));
        REQUIRE(bench.Assign(0, id));
        const uint32 state = sections.States()[sections.StartOf(0) - 1u];
        CHECK((state & polyte_layout::PolyteSectionMaterialRaster) != 0);
        CHECK(((state & polyte_layout::PolyteSectionOffsets) != 0) == value.expected);
    }

    REQUIRE(bench.Assign(0, DrawMaterialId));
    CHECK((sections.States()[sections.StartOf(0) - 1u] & polyte_layout::PolyteSectionOffsets) == 0);
}

// 숨긴 섹션과 외곽선에서 뺀 섹션은 줄의 bit로 남는다(Docs/Design/Renderer 49.10절). 숨긴 섹션은
// 셰이딩 bin이 없고, 행은 그대로 Polyte로 그린다. 외곽선 bit만 바뀌어도 줄을 다시 올린다.
TEST(PolyteSectionTable_SectionStates) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, PolyteSceneBench::TwoSidedId));
    PolyteSectionTable& sections = *bench.Sections();
    const uint32 element = sections.StartOf(0) - 1;
    const uint32 plain = sections.States()[element];
    CHECK((plain & StateBits) == polyte_layout::PolyteSectionTwoSided);
    sections.MarkUploaded();

    REQUIRE(SetSectionState(bench, 0, RenderSectionNotOutlined));
    CHECK(sections.States()[element] == (plain | polyte_layout::PolyteSectionNotOutlined));
    CHECK(sections.DirtyRanges().Size() == 1);
    sections.MarkUploaded();
    REQUIRE(SetSectionState(bench, 0, RenderSectionNotOutlined));
    CHECK(sections.DirtyRanges().IsEmpty());

    REQUIRE(SetSectionState(bench, 0, RenderSectionHidden));
    CHECK(sections.States()[element] == polyte_layout::PolyteSectionHidden);
    CHECK(sections.BinsOf(0)[0] == 0 && sections.IsDrawable(0));
    REQUIRE(SetSectionState(bench, 0, 0));
    CHECK((sections.States()[element] & StateBits) == polyte_layout::PolyteSectionTwoSided);
    CHECK(sections.BinsOf(0)[0] != 0);
}

// 그림자를 끈 섹션은 bit 하나만 다르다. 화면에서 숨겨도 bit가 남고, 다시 보여도 그대로다.
TEST(PolyteSectionTable_SectionsWithoutShadow) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId));
    REQUIRE(bench.Add(1, DrawMaterialId, PlainInstanceFlags, PolyteSceneBench::UnshadowedMesh));
    const PolyteSectionTable& sections = *bench.Sections();
    const uint32 shadowed = sections.States()[sections.StartOf(0) - 1] & StateBits;
    const uint32 element = sections.StartOf(1) - 1;
    CHECK((shadowed & polyte_layout::PolyteSectionNoShadow) == 0);
    CHECK((sections.States()[element] & StateBits) ==
          (shadowed | polyte_layout::PolyteSectionNoShadow));
    CHECK(sections.IsDrawable(1));
    REQUIRE(SetSectionState(bench, 1, RenderSectionHidden));
    CHECK(sections.States()[element] ==
          (polyte_layout::PolyteSectionNoShadow | polyte_layout::PolyteSectionHidden));
    REQUIRE(SetSectionState(bench, 1, 0));
    CHECK((sections.States()[element] & StateBits) ==
          (shadowed | polyte_layout::PolyteSectionNoShadow));
}

// Polyte 데이터가 있는 메시의 행만 줄을 갖고, 지금 대체 메시로 그리는 행도 줄을 잃지 않는다.
TEST(PolyteSectionTable_RowsComeFromTheMesh) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId, PlainInstanceFlags, 1));
    REQUIRE(bench.Add(1, PolyteSceneBench::TranslucentId));
    REQUIRE(bench.Add(2, DrawMaterialId, PlainInstanceFlags | RenderInstanceNoPolyte));
    const PolyteSectionTable& sections = *bench.Sections();
    CHECK(sections.StartOf(0) == 0 && !sections.IsDrawable(0));
    CHECK(sections.StartOf(1) != 0 && sections.StartOf(2) != 0);
    CHECK(sections.StartOf(1) != sections.StartOf(2));
    CHECK(sections.StartOf(100) == 0 && !sections.IsDrawable(100));
}

// 바뀐 줄만 올리고, 올리지 못한 구간은 다음 갱신까지 남는다.
TEST(PolyteSectionTable_KeepsDirtyRangesUntilUploaded) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId) && bench.Add(1, DrawMaterialId));
    PolyteSectionTable& sections = *bench.Sections();
    sections.MarkUploaded();
    REQUIRE(bench.Apply());
    CHECK(sections.DirtyRanges().IsEmpty());

    REQUIRE(bench.Assign(1, PolyteSceneBench::TwoSidedId));
    const ElementRange expected{sections.StartOf(1) - 1, 1};
    REQUIRE(sections.DirtyRanges().Size() == 1);
    CHECK(sections.DirtyRanges()[0] == expected);
    REQUIRE(bench.Apply());
    REQUIRE(sections.DirtyRanges().Size() == 1);
    CHECK(sections.DirtyRanges()[0] == expected);
    sections.MarkUploaded();

    // 같은 상태의 머티리얼로 바꾸면 올릴 것이 없다.
    REQUIRE(bench.Assign(1, PolyteSceneBench::TwoSidedId));
    CHECK(sections.DirtyRanges().IsEmpty());
}

// 지운 행의 줄은 다른 인스턴스가 다시 쓴다.
TEST(PolyteSectionTable_ReusesRemovedRows) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, PolyteSceneBench::TwoSidedId));
    REQUIRE(bench.Add(1, DrawMaterialId) && bench.Remove(0));
    const PolyteSectionTable& sections = *bench.Sections();
    CHECK(sections.StartOf(0) == 0);
    REQUIRE(bench.Add(2, DrawMaterialId));
    CHECK(sections.StartOf(2) == FirstStart);
    CHECK((sections.States()[FirstStart - 1] & StateBits) == 0);
    CHECK(sections.States().Size() == SectionElements * 2);
    REQUIRE(bench.Add(0, DrawMaterialId, PlainInstanceFlags, 0, 2));
    CHECK(sections.StartOf(0) == FirstStart + SectionElements * 2);
}

// 자리가 모자란 행은 줄이 없고, 자리가 생긴 뒤 다시 만든 행은 줄을 갖는다.
TEST(PolyteSectionTable_FullTableFallsBack) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId));
    PolyteSectionTable small(bench.allocator, SectionElements);
    RenderScene scene(bench.allocator, PolyteSceneBench::Scene);
    RenderInstanceAdd adds[] = {renderer_test::InstanceAddOf(0, TranslationOf(0.0)),
                                renderer_test::InstanceAddOf(1, TranslationOf(0.0))};
    SceneChangeList changes;
    changes.adds = adds;
    REQUIRE(scene.ApplyInstanceChanges(changes, bench.meshes, bench.materials, 1));
    REQUIRE(small.Update(scene, bench.meshes, bench.materials, true));
    CHECK((small.StartOf(0) != 0) != (small.StartOf(1) != 0));
    CHECK(!small.TakeRecovered());

    // 줄을 가진 인스턴스를 지우고 남은 행을 다시 만들면 그 행이 줄을 얻고 한 번 알린다.
    const uint32 dropped = small.StartOf(0) != 0 ? 0u : 1u;
    const RenderInstanceId removes[] = {renderer_test::InstanceId(dropped)};
    const RenderMaterialAssignment repaint[] = {
        {renderer_test::InstanceId(1u - dropped), 0, PolyteSceneBench::TwoSidedId}};
    REQUIRE(bench.Add(2, PolyteSceneBench::TwoSidedId));
    SceneChangeList swap;
    swap.removes = removes;
    swap.materialAssignments = repaint;
    REQUIRE(scene.ApplyInstanceChanges(swap, bench.meshes, bench.materials, 2));
    REQUIRE(small.Update(scene, bench.meshes, bench.materials, true));
    if (small.StartOf(1u - dropped) == 0) {
        // 지운 행보다 먼저 보았으면 다음 갱신에서 얻는다.
        REQUIRE(small.Update(scene, bench.meshes, bench.materials, true));
    }

    CHECK(small.StartOf(1u - dropped) != 0 && small.StartOf(dropped) == 0);
    CHECK(small.TakeRecovered() && !small.TakeRecovered());
    scene.Clear(bench.meshes, bench.materials);
    REQUIRE(small.Update(scene, bench.meshes, bench.materials, true));
    CHECK(small.StartOf(0) == 0 && small.StartOf(1) == 0);
}

// Polyte 셰이더를 쿠킹하지 않은 머티리얼을 쓰는 행은 대체 메시로 그리고, 셰이더가 생기면 돌아온다.
TEST(PolyteSectionTable_MissingShadersFallBack) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId));
    const PolyteSectionTable& sections = *bench.Sections();
    const uint32 start = sections.StartOf(0);
    REQUIRE(sections.IsDrawable(0));
    const auto setShaders = [&bench](bool present) {
        renderer_test::TestMaterialContext& context = bench.materials.context;
        render::RenderMaterialTable& table = bench.materials.table;
        context.polyteShaders = present;
        table.SetContext(&context.context);
        bench.scene.ApplyMaterialChanges(table, true);
        table.ClearChanged();
        return bench.Apply();
    };
    REQUIRE(setShaders(false));
    CHECK(!sections.IsDrawable(0) && sections.StartOf(0) == start);
    REQUIRE(bench.Add(1, DrawMaterialId));
    CHECK(!sections.IsDrawable(1));
    REQUIRE(setShaders(true));
    CHECK(sections.IsDrawable(0) && sections.IsDrawable(1) && sections.StartOf(0) == start);
}

// 같은 그리기 상태의 섹션은 bin 하나를 나눠 쓰고, bin은 상태 word의 위 16 bit다.
TEST(PolyteSectionTable_BinsFollowTheDrawState) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId) && bench.Add(1, DrawMaterialId));
    REQUIRE(bench.Add(2, PolyteSceneBench::TwoSidedId));
    PolyteSectionTable& sections = *bench.Sections();
    const auto binOf = [&sections](uint32 row) { return sections.BinsOf(row)[0]; };
    CHECK(binOf(0) == 1 && binOf(1) == 1 && binOf(2) == 2);
    CHECK(sections.States()[sections.StartOf(2) - 1] ==
          (2u << polyte_layout::PolyteSectionBinShift | polyte_layout::PolyteSectionTwoSided));
    CHECK(sections.Bins().KeyOf(2).material == PolyteSceneBench::TwoSidedId);
    sections.MarkUploaded();

    // 뒷면을 그리는 인스턴스의 섹션은 머티리얼이 단면이어도 양면이다. bin은 그대로다.
    REQUIRE(AddWithBackFaces(bench, 3, DrawMaterialId));
    CHECK(binOf(3) == 1);
    CHECK(sections.States()[sections.StartOf(3) - 1] ==
          (1u << polyte_layout::PolyteSectionBinShift | polyte_layout::PolyteSectionTwoSided));
    CHECK(sections.States()[sections.StartOf(0) - 1] == 1u << polyte_layout::PolyteSectionBinShift);
    REQUIRE(bench.Remove(3));
    sections.MarkUploaded();

    // 플래그만 바뀌어도 그 행의 줄을 다시 올리고, 그리기 상태가 같으면 올리지 않는다.
    REQUIRE(SetFlags(bench, 1, PlainInstanceFlags | RenderInstanceNoDecals));
    CHECK(binOf(0) == 1 && binOf(1) == 3);
    CHECK(!sections.Bins().KeyOf(3).state.receivesDecals);
    const ElementRange changed{sections.StartOf(1) - 1, 1};
    REQUIRE(sections.DirtyRanges().Size() == 1);
    CHECK(sections.DirtyRanges()[0] == changed);
    sections.MarkUploaded();
    REQUIRE(
        SetFlags(bench, 1, PlainInstanceFlags | RenderInstanceNoDecals | RenderInstanceNoPolyte));
    CHECK(binOf(1) == 3 && sections.DirtyRanges().IsEmpty());

    // 마지막 섹션이 떠난 번호는 다시 쓴다.
    REQUIRE(bench.Assign(2, DrawMaterialId));
    CHECK(binOf(2) == 1);
    REQUIRE(bench.Assign(0, PolyteSceneBench::AnimatedId));
    CHECK(binOf(0) == 2 && binOf(2) == 1);
    REQUIRE(bench.Remove(0) && bench.Remove(1) && bench.Remove(2));
    CHECK(sections.Bins().NumberLimit() == 1 && sections.BinsOf(0).IsEmpty());
}

// 라이트맵 atlas가 다르면 bin이 다르고, 정적 조명을 받지 않는 머티리얼은 atlas를 키에 넣지
// 않는다(Renderer 30.8.1절).
TEST(PolyteSectionTable_BinsFollowTheLightmapAtlas) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready);
    const auto add = [&bench](uint32 index, RenderMaterialId material, RenderLightmapAtlasId atlas,
                              uint32 generation = 1) {
        return bench.Add(index, material, PlainInstanceFlags, 0, generation, atlas);
    };
    const RenderLightmapAtlasId first = PolyteSceneBench::AtlasId(0);
    const RenderLightmapAtlasId second = PolyteSceneBench::AtlasId(1);
    REQUIRE(add(0, PolyteSceneBench::LitId, {}) && add(1, PolyteSceneBench::LitId, first));
    REQUIRE(add(2, PolyteSceneBench::LitId, first) && add(3, PolyteSceneBench::LitId, second));
    PolyteSectionTable& sections = *bench.Sections();
    const auto binOf = [&sections](uint32 row) { return sections.BinsOf(row)[0]; };
    CHECK(binOf(0) == 1 && binOf(1) == 2 && binOf(2) == 2 && binOf(3) == 3);
    CHECK(sections.Bins().KeyOf(1).lightmapAtlas.IsNull());
    CHECK(sections.Bins().KeyOf(2).lightmapAtlas == first);
    CHECK(sections.Bins().KeyOf(3).lightmapAtlas == second);

    // 라이트맵이 바뀐 인스턴스는 다시 만든다. 새 줄은 새 atlas의 bin을 갖고 다시 올린다.
    sections.MarkUploaded();
    REQUIRE(bench.Remove(3) && add(3, PolyteSceneBench::LitId, first, 2));
    CHECK(binOf(3) == 2 && !sections.DirtyRanges().IsEmpty());
    REQUIRE(bench.Remove(3, 2) && add(3, PolyteSceneBench::LitId, {}, 3));
    CHECK(binOf(3) == 1);

    REQUIRE(add(4, DrawMaterialId, first) && add(5, DrawMaterialId, second));
    CHECK(binOf(4) == 3 && binOf(5) == 3);
    CHECK(sections.Bins().KeyOf(3).lightmapAtlas.IsNull());
}

// 같은 키는 같은 번호이고, 가장 작은 빈 번호부터 쓰며, 자리가 없으면 0이다.
TEST(PolyteShadingBinTable_CountsUsers) {
    SystemAllocator allocator;
    PolyteShadingBinTable bins(allocator, 2);
    PolyteShadingKey first;
    first.material = DrawMaterialId;
    PolyteShadingKey second = first;
    second.state.alphaHoldout = true;
    PolyteShadingKey third = first;
    third.state.selfShadowOnly = true;
    const auto acquire = [&bins](const PolyteShadingKey& key) {
        const auto acquired = bins.Acquire(key);
        CHECK(acquired.IsOk());
        return acquired ? acquired.Value() : NumericLimits<uint32>::Max();
    };
    CHECK(acquire(first) == 1 && acquire(second) == 2 && acquire(first) == 1);
    CHECK(acquire(third) == 0 && bins.NumberLimit() == 3);
    bins.Release(0);
    bins.Release(1);
    CHECK(acquire(third) == 0);
    bins.Release(1);
    CHECK(acquire(third) == 1 && bins.KeyOf(1) == third && bins.KeyOf(2) == second);
    bins.Release(1);
    bins.Release(2);
    CHECK(bins.NumberLimit() == 1);
    CHECK(acquire(second) == 1);

    // atlas만 달라도 다른 키다.
    PolyteShadingKey lit = second;
    lit.lightmapAtlas = PolyteSceneBench::AtlasId(0);
    CHECK(acquire(lit) == 2 && bins.KeyOf(2) == lit);
}

// view의 bin은 후보로 그리는 행의 것뿐이고 번호 차례다.
TEST(PolyteViewRows_CollectsTheBins) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready &&
            bench.Add(0, PolyteSceneBench::MaskedId, PlainInstanceFlags | RenderInstanceNoPolyte));
    REQUIRE(bench.Add(1, PolyteSceneBench::TwoSidedId) && bench.Add(2, DrawMaterialId));
    REQUIRE(bench.Add(3, PolyteSceneBench::TwoSidedId));
    const uint32 rows[] = {3, 2, 1, 0};
    PolyteViewRows out(bench.allocator);
    REQUIRE(bench.Apply() && Split(bench, Span<const uint32>(rows), out));
    REQUIRE(out.candidates.Size() == 3 && out.bins.Size() == 2);
    CHECK(out.bins[0].number == 2 && out.bins[1].number == 3);
    CHECK(out.bins[0].key.material == PolyteSceneBench::TwoSidedId);
    CHECK(out.bins[1].key.material == DrawMaterialId);

    REQUIRE(Split(bench, Span<const uint32>(&rows[3], 1), out));
    CHECK(out.candidates.IsEmpty() && out.bins.IsEmpty());
}

// 조건을 모두 만족한 행만 후보가 되고, 나머지는 순서대로 보통 메시 쪽에 남는다.
TEST(PolyteViewRows_SplitsByTheConditions) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId));
    REQUIRE(bench.Add(1, DrawMaterialId, PlainInstanceFlags, 1));
    REQUIRE(bench.Add(2, PolyteSceneBench::MaskedId));
    REQUIRE(bench.Add(3, DrawMaterialId, PlainInstanceFlags | RenderInstanceNoMainPass));
    REQUIRE(bench.Add(4, DrawMaterialId, PlainInstanceFlags | RenderInstanceNoPolyte));
    REQUIRE(bench.Add(5, PolyteSceneBench::TwoSidedId));
    const uint32 rows[] = {0, 1, 2, 3, 4, 5};
    PolyteViewRows out(bench.allocator);
    REQUIRE(bench.Apply() && Split(bench, Span<const uint32>(rows), out));
    REQUIRE(out.candidates.Size() == 3 && out.meshRows.Size() == 3);
    CHECK(out.candidates[0].row == bench.gpu.GpuRowOf(0));
    CHECK(out.candidates[1].row == bench.gpu.GpuRowOf(2));
    CHECK(out.candidates[2].row == bench.gpu.GpuRowOf(5));
    CHECK(out.meshRows[0] == 1 && out.meshRows[1] == 3 && out.meshRows[2] == 4);
    CHECK(!out.writesVelocity);

    // GPU가 그리지 못하면 다음 프레임부터 모두 보통 메시다. 렌더 lane은 능력을 프레임마다 다시
    // 넣는다.
    bench.polyte.MarkUnavailable("test");
    PolyteCaps caps;
    caps.supported = true;
    caps.maxBufferBytes = 64ull * 1024ull * 1024ull;
    for (uint32 frame = 0; frame < 2; ++frame) {
        bench.polyte.SetCaps(caps);
        REQUIRE(bench.Apply() && Split(bench, Span<const uint32>(rows), out));
        CHECK(out.candidates.IsEmpty() && out.meshRows.Size() == 6);
    }

    bench.polyte.MarkAvailable();
    REQUIRE(bench.Apply() && Split(bench, Span<const uint32>(rows), out));
    CHECK(out.candidates.Size() == 3);
}

// 묶음은 그리는 인스턴스마다 후보 하나다. 고르지 않은 자리와 빈 자리는 없다.
TEST(PolyteViewRows_GroupsGiveACandidatePerInstance) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId));
    REQUIRE(bench.AddGroup(1, DrawMaterialId, 70, 100.0));
    REQUIRE(bench.AddGroup(2, PolyteSceneBench::TranslucentId, 3, 100.0) && bench.Apply());
    const uint32 rows[] = {0, 1, 2};
    PolyteViewRows out(bench.allocator);
    REQUIRE(Split(bench, Span<const uint32>(rows), out));
    REQUIRE(out.candidates.Size() == 71 && out.meshRows.Size() == 1);
    CHECK(out.meshRows[0] == 2 && out.bins.Size() == 1);
    CHECK(out.candidates[0].row == bench.gpu.GpuRowOf(0));
    for (uint32 slot = 0; slot < 70; ++slot) {
        CHECK(out.candidates[1 + slot].row == bench.SlotRow(1, slot));
    }

    VisibleInstances only(bench.allocator);
    REQUIRE(only.SetOnly(1, 66).IsOk());
    REQUIRE(Split(bench, DrawRows(Span<const uint32>(&rows[1], 1), &only), out));
    REQUIRE(out.candidates.Size() == 1 && out.meshRows.IsEmpty());
    CHECK(out.candidates[0].row == bench.SlotRow(1, 66));

    renderer_test::GroupUpdate emptied(bench.allocator, InstanceId(1),
                                       renderer_test::GroupValues(70));
    REQUIRE(emptied.emptied.TryPushBack(3));
    REQUIRE(bench.Apply(renderer_test::GroupChanges(emptied.View())));
    REQUIRE(Split(bench, Span<const uint32>(&rows[1], 1), out));
    REQUIRE(out.candidates.Size() == 69);
    CHECK(out.candidates[3].row == bench.SlotRow(1, 4));
}

// 묶음의 모든 자리는 같은 메시 행과 같은 섹션 구간을 가리킨다.
TEST(PolyteSectionTable_GroupsShareTheSections) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, PolyteSceneBench::TwoSidedId));
    REQUIRE(bench.AddGroup(1, PolyteSceneBench::MaskedId, 70, 100.0));
    const PolyteSectionTable& sections = *bench.Sections();
    REQUIRE(sections.StartOf(1) != 0 && sections.StartOf(1) != sections.StartOf(0));
    CHECK(sections.IsDrawable(1));
    uint32 checked = 0;
    for (const GpuSceneUploadRange& range : bench.gpu.UploadRanges()) {
        for (uint32 index = 0; index < range.rowCount; ++index) {
            const uint32 gpuRow = range.firstRow + index;
            if (gpuRow < bench.SlotRow(1, 0) || gpuRow >= bench.SlotRow(1, 70)) {
                continue;
            }

            const shader::ShaderFloat4* entry =
                &bench.gpu
                     .UploadData()[range.firstFloat4 + usize{index} * GpuSceneInstanceFloat4Count];
            const shader::ShaderFloat4& offset = entry[GpuSceneWorldOffsetFloat4];
            CHECK(offset.z == static_cast<float>(bench.PolyteRow() + 1));
            CHECK(offset.w == static_cast<float>(sections.StartOf(1)));
            const uint32 flags = static_cast<uint32>(entry[GpuSceneCurrentPositionFloat4].w);
            CHECK((flags & GpuSceneInstanceFlagPolyteMasked) != 0);
            ++checked;
        }
    }

    CHECK(checked == 70);
}

// 놓인 묶음의 머티리얼이나 표시가 바뀌면 모든 자리를 다시 올린다.
TEST(PolyteSectionTable_GroupChangesReachEverySlot) {
    constexpr uint32 Slots = 70;
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.AddGroup(0, DrawMaterialId, Slots, 100.0));
    const uint32 polyteRow1 = bench.PolyteRow() + 1;
    CHECK(UploadedSlots(bench, 0, Slots, polyteRow1, false));
    REQUIRE(bench.Apply() && bench.Apply());
    REQUIRE(bench.Assign(0, PolyteSceneBench::MaskedId));
    CHECK(UploadedSlots(bench, 0, Slots, polyteRow1, true));
    // Polyte가 지원하지 않는 머티리얼과, 다시 지원하는 머티리얼이다.
    REQUIRE(bench.Assign(0, PolyteSceneBench::TranslucentId));
    CHECK(UploadedSlots(bench, 0, Slots, 0, false));
    REQUIRE(bench.Assign(0, DrawMaterialId));
    CHECK(UploadedSlots(bench, 0, Slots, polyteRow1, false));
    REQUIRE(SetFlags(bench, 0, PlainInstanceFlags | RenderInstanceNoPolyte));
    CHECK(UploadedSlots(bench, 0, Slots, 0, false));
}

// 묶음이 커져 GPU 행의 구간이 옮겨지면 후보도 새 구간을 가리킨다.
TEST(PolyteViewRows_GrownGroupsUseTheirNewRows) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.AddGroup(0, DrawMaterialId, 3, 100.0));
    // 뒤를 막아 제자리에서 늘지 못하게 한다.
    REQUIRE(bench.AddGroup(1, DrawMaterialId, 3, 100.0));
    const uint32 before = bench.SlotRow(0, 0);
    constexpr uint32 Slots = 200;
    const RenderInstanceGroupUpdate grown =
        renderer_test::AllSlots(InstanceId(0), renderer_test::GroupValues(Slots),
                                renderer_test::MakeLinePayload(bench.allocator, Slots, 100.0));
    REQUIRE(bench.Apply(renderer_test::GroupChanges(grown)));
    REQUIRE(bench.SlotRow(0, 0) != before);
    CHECK(UploadedSlots(bench, 0, Slots, bench.PolyteRow() + 1, false));
    const uint32 rows[] = {0};
    PolyteViewRows out(bench.allocator);
    REQUIRE(Split(bench, Span<const uint32>(rows), out) && out.candidates.Size() == Slots);
    for (uint32 slot = 0; slot < Slots; ++slot) {
        CHECK(out.candidates[slot].row == bench.SlotRow(0, slot));
    }
}

// 묶음은 움직인 인스턴스만 velocity를 쓴다. 묶음 전체가 움직이면 모두다.
TEST(PolyteViewRows_FlagsTheMovingInstances) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.AddGroup(0, DrawMaterialId, 70, 100.0) && bench.Apply());
    const uint32 rows[] = {0};
    PolyteViewRows out(bench.allocator);
    const auto writers = [&]() noexcept {
        uint32 count = 0;
        for (const PolyteCullCandidate& candidate : out.candidates) {
            count += (candidate.row & polyte_layout::PolyteWritesVelocity) != 0 ? 1u : 0u;
        }

        return count;
    };
    REQUIRE(Split(bench, Span<const uint32>(rows), out));
    CHECK(writers() == 0 && !out.writesVelocity);

    renderer_test::GroupUpdate moved(bench.allocator, InstanceId(0),
                                     renderer_test::GroupValues(70));
    moved.Place(67, renderer_test::GroupLocalAt(6700.0, 5.0, 0.0));
    REQUIRE(bench.Apply(renderer_test::GroupChanges(moved.View())));
    REQUIRE(Split(bench, Span<const uint32>(rows), out) && out.candidates.Size() == 70);
    CHECK(writers() == 1 && out.writesVelocity);
    CHECK(out.candidates[67].row == (bench.SlotRow(0, 67) | polyte_layout::PolyteWritesVelocity));

    RenderInstanceTransform shifted;
    shifted.id = InstanceId(0);
    shifted.localToWorld = TranslationOf(0.0, 30.0);
    shifted.actorWorldPosition = shifted.localToWorld.GetTranslation();
    SceneChangeList changes;
    changes.transforms = Span<const RenderInstanceTransform>(&shifted, 1);
    REQUIRE(bench.Apply(changes) && Split(bench, Span<const uint32>(rows), out));
    CHECK(writers() == 70);
}

// velocity 표시는 보통 메시의 velocity 묶음과 같은 판정이다.
TEST(PolyteViewRows_FlagsVelocityWriters) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId) && bench.Add(1, DrawMaterialId));
    REQUIRE(bench.Add(2, PolyteSceneBench::AnimatedId) && bench.Apply());
    RenderInstanceTransform moved;
    moved.id = InstanceId(1);
    moved.localToWorld = TranslationOf(200.0, 30.0);
    moved.actorWorldPosition = moved.localToWorld.GetTranslation();
    SceneChangeList changes;
    changes.transforms = Span<const RenderInstanceTransform>(&moved, 1);
    REQUIRE(bench.Apply(changes));
    const uint32 rows[] = {0, 1, 2};
    PolyteViewRows out(bench.allocator);
    REQUIRE(Split(bench, Span<const uint32>(rows), out) && out.candidates.Size() == 3);
    const auto writes = [&out](usize index) {
        return (out.candidates[index].row & polyte_layout::PolyteWritesVelocity) != 0;
    };
    CHECK(!writes(0) && writes(1) && writes(2) && out.writesVelocity);

    // 이전 화면이 없는 view와, 한도보다 작은 물체는 쓰지 않는다.
    REQUIRE(Split(bench, Span<const uint32>(rows), out, false));
    CHECK(!writes(1) && !writes(2) && !out.writesVelocity);
    InstanceScreenSizeLimit limit;
    limit.viewOrigin = Vec3d(1.0e7, 0.0, 0.0);
    limit.viewToClip.At(2, 3) = 1.0;
    limit.viewToClip.At(3, 3) = 0.0;
    limit.minScreenRadiusSquared = 0.01f;
    REQUIRE(Split(bench, Span<const uint32>(rows), out, true, &limit));
    CHECK(!writes(1) && !writes(2) && !out.writesVelocity);
}
} // namespace polyte_section_table_tests_file
