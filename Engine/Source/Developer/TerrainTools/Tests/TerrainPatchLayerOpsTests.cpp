// 데이터를 저장하지 않는 edit layer(TerrainPatchLayer)의 조작 시험이다(Docs/Design/Terrain 15.3절
// TN15a1 — 에디터 데이터 빌드): 만들기와 지우기, 병합 결과, 데이터 접근 거절, Clear와 Collapse,
// 가운데에 있을 때의 Collapse All과 되돌리기, component 더하기, 내보내기, 남은 항목의 거절.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Terrain/EditLayers/TerrainPatchLayer.generated.h>
#include <TerrainTools/World/TerrainComponentOps.h>
#include <TerrainTools/World/TerrainImageReader.h>
#include <TestSupport/Test.h>

#include "TerrainEditLayerOpsTestSupport.h"

namespace rocks::test::terrain_edit_layer_ops::patch_layer_ops_tests_file {

namespace {

// 위에 얹는 표준 layer의 높이다(32768 + 100).
constexpr uint16 PatchTopHeight = 32868;
constexpr usize PatchPaintCount = 3;

// 맨 위에 kind의 layer를 그 종류의 기본 이름으로 만든다(실패하면 빈 Guid와 시험 실패).
Guid PatchCreate(OpsScene& scene, TypeId kind, TerrainChangeSink& sink) noexcept {
    TerrainSettings settings(TerrainAllocator());
    auto made =
        CreateTerrainEditLayer(scene.GetWorld(), scene.owner, kind, NullOpt, settings, sink);
    CHECK(made);
    return made ? made.Value() : Guid{};
}

Guid PatchCreateLayer(OpsScene& scene) noexcept {
    TerrainDiscardChangeSink discard;
    const Guid made = PatchCreate(scene, ObjectTypeIdOf<TerrainPatchLayer>(), discard);
    (void)scene.TakeMergeKinds();
    return made;
}

// 맨 위에 높이가 고른 표준 layer를 만든다.
Guid PatchCreateTop(OpsScene& scene, Span<const ObjectHandle> components) noexcept {
    TerrainDiscardChangeSink discard;
    const Guid made = PatchCreate(scene, ObjectTypeIdOf<TerrainStandardLayer>(), discard);
    for (const ObjectHandle component : components) {
        CHECK(scene.GetWorld().With<TerrainComponent>(
            component, [&](TerrainComponent& value) noexcept {
                REQUIRE(value.EditData() != nullptr);
                auto position = value.EditData()->FindLayerIndex(made);
                REQUIRE(position);
                for (uint16& height : value.EditData()->layers[position.Value()].heights) {
                    height = PatchTopHeight;
                }
            }));
    }

    (void)scene.TakeMergeKinds();
    return made;
}

// 지형 전체를 병합하고 주인 component의 높이와 칠 layer weight를 읽는다.
struct PatchMerged {
    Array<uint16> heights{TerrainAllocator()};
    int32 weights[PatchPaintCount] = {};
};

void PatchMerge(OpsScene& scene, PatchMerged& out) noexcept {
    World& world = scene.GetWorld();
    OpsPaintTable paintLayers;
    REQUIRE(scene.Subsystem().RequestFullMerge(OpsTerrainGuid(), TerrainMergeKind::Heightmap |
                                                                     TerrainMergeKind::Weightmap));
    REQUIRE(TerrainWorldMerge::Process(world, OpsTerrainGuid(), paintLayers, TerrainTestCollision(),
                                       world.Access()));
    TerrainDiscardChangeSink sink;
    auto edit = TerrainWorldEdit::Open(world, OpsTerrainGuid(), sink);
    REQUIRE(edit);
    REQUIRE(out.heights.TryResize(OpsVertices));
    const TerrainVertexRect whole{IntVec2{0, 0}, IntVec2{OpsQuads, OpsQuads}};
    REQUIRE(edit.Value().Data().ReadMergedHeights(whole, out.heights.View()));
    const AssetId paints[] = {OpsGrass, OpsRock, EngineTerrainHoleLayerId};
    for (usize paint = 0; paint < PatchPaintCount; ++paint) {
        out.weights[paint] = OpsMergedWeight(world, paints[paint]);
        CHECK(out.weights[paint] != OpsMergedWeightFailed);
    }
}

bool PatchSame(const PatchMerged& left, const PatchMerged& right) noexcept {
    for (usize paint = 0; paint < PatchPaintCount; ++paint) {
        if (left.weights[paint] != right.weights[paint]) {
            return false;
        }
    }

    return OpsSameHeights(left.heights, right.heights);
}

} // namespace

// 만들면 layer 객체만 생기고 component에는 항목도 기록도 없다. 여럿 만들 수 있고, 지우면 항목 기록
// 없이 객체만 없앤다. 병합 결과는 그대로다.
TEST(TerrainTools_PatchLayerCreateAndDelete) {
    OpsScene scene(OpsLayerCount, true, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    PatchMerged before;
    PatchMerge(scene, before);

    OpsRecordingSink sink;
    const TypeId kind = ObjectTypeIdOf<TerrainPatchLayer>();
    const Guid first = PatchCreate(scene, kind, sink);
    const Guid second = PatchCreate(scene, kind, sink);
    REQUIRE(first != Guid{} && second != Guid{} && first != second);
    CHECK(sink.creates == 2);
    CHECK(sink.entries.IsEmpty());
    CHECK(OpsLayerNameText(world, OpsFindLayer(world, scene.owner, first), "Patches"));
    CHECK(OpsLayerNameText(world, OpsFindLayer(world, scene.owner, second), "Patches1"));
    CHECK(OpsEntryCount(world, scene.component) == OpsLayerCount);
    CHECK(OpsEntryCount(world, scene.regionComponent) == OpsLayerCount);
    CHECK(!OpsEntryOf(world, scene.component, first).found);

    PatchMerged with;
    PatchMerge(scene, with);
    CHECK(PatchSame(before, with));

    REQUIRE(DeleteTerrainEditLayer(world, scene.owner, first, sink));
    CHECK(sink.destroys == 1);
    CHECK(sink.entries.IsEmpty());
    CHECK(OpsEntryCount(world, scene.component) == OpsLayerCount);
    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    REQUIRE(order.Size() == OpsLayerCount + 1);
    CHECK(order[OpsLayerCount] == second);
    // 적용된 패치가 없으니 다시 병합할 곳도 없다.
    CHECK(!scene.HasMerge());
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// 그 layer의 데이터를 읽거나 쓰면 Unsupported다. 위 layer까지의 합성 높이는 아래 layer들만의
// 값이다. 편집 소스에 남은 항목은 손상으로 거절한다.
TEST(TerrainTools_PatchLayerDataAccess) {
    OpsScene scene(OpsLayerCount, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid patches = PatchCreateLayer(scene);
    const Guid top = PatchCreateTop(scene, Span<const ObjectHandle>(&scene.component, 1));
    REQUIRE(patches != Guid{} && top != Guid{});
    const TerrainVertexRect whole{IntVec2{0, 0}, IntVec2{OpsQuads, OpsQuads}};
    Array<uint16> heights(TerrainAllocator());
    Array<uint8> weights(TerrainAllocator());
    REQUIRE(heights.TryResize(OpsVertices) && weights.TryResize(OpsVertices));
    {
        TerrainDiscardChangeSink sink;
        auto edit = TerrainWorldEdit::Open(world, OpsTerrainGuid(), sink);
        REQUIRE(edit);
        TerrainEditData& data = edit.Value().Data();
        const auto refused = [](const Result<TerrainEditAccess>& result) noexcept {
            return !result && result.Error() == ErrorCode::Unsupported;
        };
        CHECK(refused(data.ReadHeights(patches, whole, heights.View())));
        CHECK(refused(data.ReadHeightAlpha(patches, whole, heights.View())));
        CHECK(refused(data.ReadWeights(patches, OpsGrass, whole, weights.View())));
        CHECK(refused(data.WriteHeights(patches, whole, heights.View())));
        CHECK(refused(data.WriteHeightAlpha(patches, whole, heights.View())));
        CHECK(refused(data.WriteWeights(patches, OpsGrass, whole, weights.View())));

        Array<uint16> below(TerrainAllocator());
        REQUIRE(below.TryResize(OpsVertices));
        REQUIRE(edit.Value().ReadCombinedHeights(OpsLayerGuid(OpsUpper), whole, below.View()));
        // 패치를 넘기지 않은 읽기는 거절한다.
        auto without = data.ReadCombinedHeights(patches, whole, heights.View());
        REQUIRE(!without);
        CHECK(without.Error() == ErrorCode::InvalidArgument);
        REQUIRE(edit.Value().ReadCombinedHeights(patches, whole, heights.View()));
        CHECK(OpsSameHeights(heights, below));
        REQUIRE(edit.Value().ReadCombinedHeights(top, whole, heights.View()));
        const int32 raised = static_cast<int32>(PatchTopHeight) -
                             static_cast<int32>(TerrainHeightCodec::DefaultHeight);
        for (usize vertex = 0; vertex < OpsVertices; ++vertex) {
            REQUIRE(static_cast<int32>(heights[vertex]) == below[vertex] + raised);
        }
    }

    auto reader = TerrainImageReader::Open(world, OpsTerrainGuid(), &patches);
    REQUIRE(!reader);
    CHECK(reader.Error() == ErrorCode::Unsupported);

    CHECK(world.With<TerrainComponent>(scene.component, [&](TerrainComponent& value) noexcept {
        REQUIRE(value.EditData() != nullptr);
        TerrainEditLayerData leftover = OpsCloneEntry(value.EditData()->layers[OpsBase]);
        leftover.layerGuid = patches;
        REQUIRE(value.EditData()->layers.TryPushBack(Move(leftover)));
    }));
    TerrainDiscardChangeSink sink;
    auto broken = TerrainWorldEdit::Open(world, OpsTerrainGuid(), sink);
    REQUIRE(!broken);
    CHECK(broken.Error() == ErrorCode::InvalidArgument);
}

// Clear는 도구로 고칠 수 없는 layer의 거절이고, Collapse는 합쳐지지도 받지도 않는다.
TEST(TerrainTools_PatchLayerRefusals) {
    OpsScene scene(OpsLayerCount, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid patches = PatchCreateLayer(scene);
    const Guid top = PatchCreateTop(scene, Span<const ObjectHandle>(&scene.component, 1));
    REQUIRE(patches != Guid{} && top != Guid{});
    const auto collapse = [&](const Guid& layer) noexcept {
        return OpsRefusal([&] { return CanCollapseTerrainEditLayer(world, scene.owner, layer); });
    };
    CHECK(collapse(patches) == TerrainEditLayerRefusal::CannotCollapseTo);
    CHECK(collapse(top) == TerrainEditLayerRefusal::CannotBeCollapsedAway);
    CHECK(OpsRefusal([&] { return CanClearTerrainEditLayer(world, scene.owner, patches); }) ==
          TerrainEditLayerRefusal::EditingUnsupported);

    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    OpsRecordingSink sink;
    auto cleared = ClearTerrainEditLayer(world, scene.owner, patches,
                                         TerrainEditLayerClearTargets::Heightmap, sink);
    REQUIRE(!cleared);
    CHECK(cleared.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.logs.ToolWarnings() == 1);
    CHECK(sink.entries.IsEmpty());
    OpsCheckUnchanged(scene, order, OpsLayerCount + 1, 0);
}

// 가운데에 패치 layer가 있어도 Collapse All은 된다. 저장하는 layer의 항목만 기록하고 되돌리기와
// 다시 적용이 맞으며, 합친 결과는 합치기 전의 병합 결과다.
TEST(TerrainTools_PatchLayerCollapseAll) {
    OpsScene scene(OpsLayerCount, true, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle components[] = {scene.component, scene.regionComponent};
    const Guid patches = PatchCreateLayer(scene);
    const Guid top = PatchCreateTop(scene, components);
    REQUIRE(patches != Guid{} && top != Guid{});
    const Guid stored[] = {OpsLayerGuid(OpsBase), OpsLayerGuid(OpsSplines), OpsLayerGuid(OpsUpper),
                           top};
    constexpr usize StoredCount = OpsLayerCount + 1;
    PatchMerged before;
    PatchMerge(scene, before);
    TerrainEditLayerData entries[OpsClearComponents][StoredCount];
    for (usize index = 0; index < OpsClearComponents; ++index) {
        for (usize layer = 0; layer < StoredCount; ++layer) {
            const OpsFoundEntry found = OpsEntryOf(world, components[index], stored[layer]);
            REQUIRE(found.found);
            entries[index][layer] = OpsCloneEntry(found.data);
        }
    }

    OpsPaintTable paintLayers;
    OpsRecordingSink sink;
    REQUIRE(CollapseAllTerrainEditLayers(world, scene.owner, paintLayers, sink));
    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    REQUIRE(order.Size() == 1);
    CHECK(order[0] == stored[0]);
    // 객체는 패치 layer까지 넷을 없애고, 항목 기록에는 패치 layer가 없다.
    CHECK(sink.destroys == StoredCount);
    CHECK(sink.entries.Size() == OpsClearComponents * (OpsRecordsPerComponent + StoredCount - 1));
    for (const OpsRecordedEntry& entry : sink.entries) {
        CHECK(entry.layerGuid != patches);
    }

    for (const ObjectHandle component : components) {
        CHECK(OpsEntryCount(world, component) == 1);
    }

    CHECK(scene.TakeFullMerge());
    OpsApplyEntries(world, sink, true);
    for (usize index = 0; index < OpsClearComponents; ++index) {
        CHECK(OpsEntryCount(world, components[index]) == StoredCount);
        for (usize layer = 0; layer < StoredCount; ++layer) {
            const OpsFoundEntry restored = OpsEntryOf(world, components[index], stored[layer]);
            REQUIRE(restored.found);
            CHECK(restored.position == layer);
            CHECK(OpsSameEntry(restored.data, entries[index][layer]));
        }
    }

    OpsApplyEntries(world, sink, false);
    PatchMerged after;
    PatchMerge(scene, after);
    CHECK(PatchSame(before, after));
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// 새 component에는 패치 layer의 항목을 만들지 않는다. 그 뒤에도 편집 소스가 열린다.
TEST(TerrainTools_PatchLayerAddComponent) {
    OpsScene scene(OpsLayerCount, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid patches = PatchCreateLayer(scene);
    REQUIRE(patches != Guid{});
    const IntVec2 keys[] = {{1, 0}};
    TerrainDiscardChangeSink sink;
    Array<ObjectHandle> added(TerrainAllocator());
    REQUIRE(AddTerrainComponents(world, OpsTerrainGuid(), keys, sink, added));
    REQUIRE(added.Size() == 1);
    CHECK(OpsEntryCount(world, added[0]) == OpsLayerCount);
    CHECK(!OpsEntryOf(world, added[0], patches).found);
    CHECK(TerrainWorldEdit::Open(world, OpsTerrainGuid(), sink));
}

} // namespace rocks::test::terrain_edit_layer_ops::patch_layer_ops_tests_file
#endif // ROCKS_WITH_EDITOR_DATA
