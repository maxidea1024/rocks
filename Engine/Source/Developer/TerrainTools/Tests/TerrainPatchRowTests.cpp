// 적용한 패치 행의 시험이다(Docs/Design/Terrain 15.7절 — 에디터 데이터 빌드): 병합이 적는 값,
// 지금의 패치와 다를 때만 다시 병합하기, 로드되지 않은 레벨, 두 번 놓은 레벨, layer 지우기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/Transform.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Terrain/Edit/TerrainAppliedPatch.h>
#include <TerrainTools/Patch/TerrainPatchSet.h>
#include <TestSupport/Test.h>
#include <World/Level.generated.h>
#include <World/WorldCreationPermit.h>

#include "TerrainPatchTestSupport.h"

namespace rocks::test::terrain_edit_layer_ops::patch_row_tests_file {

namespace {

constexpr TerrainMergeKind RowBoth = TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap;
constexpr AssetId RowUnloadedLevel{Guid{71, 1}};
constexpr AssetId RowPlacedLevel{Guid{71, 2}};
constexpr Guid RowInstances[] = {Guid{73, 1}, Guid{73, 2}};

// 두 칸에서 다시 병합할 종류다.
struct RowDifference {
    TerrainMergeKind owner = TerrainMergeKind::None;
    TerrainMergeKind region = TerrainMergeKind::None;
};

RowDifference CompareRows(PatchScene& patches) noexcept {
    World& world = patches.GetWorld();
    RowDifference result;
    const TerrainInfo* const info = patches.scene.Subsystem().FindInfo(OpsTerrainGuid());
    if (info == nullptr) {
        CHECK(info != nullptr);
        return result;
    }

    auto set = TerrainPatchSet::Collect(world, *info);
    CHECK(set);
    if (!set) {
        return result;
    }

    const auto compare = [&](IntVec2 key, ObjectHandle component, ObjectHandle actor) noexcept {
        auto level = world.GetActorLevel(actor);
        CHECK(level);
        return level ? set.Value().CompareRows(key, level.Value(),
                                               PatchRowsOf(patches, component).View())
                     : TerrainMergeKind::None;
    };
    result.owner = compare(IntVec2(0, 0), patches.scene.component, patches.scene.owner);
    result.region = compare(IntVec2(1, 0), patches.scene.regionComponent, patches.scene.region);
    return result;
}

// 원 패치 하나가 든 레벨을 저장한 byte다. 지형은 다른 레벨에 있다.
Result<Array<uint8>> SavePatchLevel(PatchScene& patches) noexcept {
    using Saved = Result<Array<uint8>>;
    World& world = patches.GetWorld();
    auto level = world.CreateLevel("PatchLevel");
    if (!level) {
        return Saved::Failure(level.Error());
    }

    if (patches.Add(PatchPlan{}, level.Value()).IsNull()) {
        return Saved::Failure(ErrorCode::InvalidArgument);
    }

    auto bytes =
        SaveObjectGraph(TerrainAllocator(), world.Objects(), world.Access(), level.Value());
    if (!bytes) {
        return bytes;
    }

    if (auto destroyed = world.DestroyLevel(level.Value()); !destroyed) {
        return Saved::Failure(destroyed.Error());
    }

    auto settled = world.Settle();
    return settled ? Move(bytes) : Saved::Failure(settled.Error());
}

// 저장한 레벨을 인스턴스 instance로 올린다. 실패하면 null handle과 시험 실패다.
ObjectHandle PlacePatchLevel(PatchScene& patches, Span<const uint8> bytes, const Guid& instance,
                             const Transform& place) noexcept {
    World& world = patches.GetWorld();
    auto permit = world.BeginExternalCreation();
    CHECK(permit);
    if (!permit) {
        return {};
    }

    ObjectGraphLoadOptions load;
    load.worldOnlyCreationKey = permit.Value().CreationKey();
    auto root = LoadObjectGraph(TerrainAllocator(), world.Objects(), world.Objects().Types(),
                                world.Access(), bytes, load);
    CHECK(root);
    if (!root) {
        return {};
    }

    LevelAdoptOptions options;
    options.levelAsset = RowPlacedLevel;
    options.levelInstanceGuid = instance;
    options.levelTransform = place;
    auto adopted = world.AdoptLevel(Move(root.Value()), Move(options));
    CHECK(adopted);
    return adopted ? adopted.Value().level : ObjectHandle{};
}

} // namespace

// 병합은 닿는 component에만, 바꾼 종류에만 행을 적는다. 적은 뒤에는 다르지 않다.
TEST(TerrainTools_PatchRowsFollowTheMerge) {
    PatchScene patches;
    REQUIRE(patches.ready);
    patches.Process(RowBoth);
    CHECK(PatchRowsOf(patches, patches.scene.component).IsEmpty());
    REQUIRE(!patches.Add(PatchPlan{}).IsNull());
    PatchPlan hole;
    hole.center = Vec2d(OpsQuads, 40.0);
    hole.visibility = true;
    REQUIRE(!patches.Add(hole).IsNull());
    RowDifference difference = CompareRows(patches);
    CHECK(difference.owner == RowBoth);
    CHECK(difference.region == TerrainMergeKind::Weightmap);

    // 높이만 병합하면 높이의 패치만 적힌다. weight는 여전히 다르다.
    patches.Process(TerrainMergeKind::Heightmap);
    difference = CompareRows(patches);
    CHECK(difference.owner == TerrainMergeKind::Weightmap);
    CHECK(difference.region == TerrainMergeKind::Weightmap);
    REQUIRE(PatchRowsOf(patches, patches.scene.component).Size() == 1);
    CHECK(PatchRowsOf(patches, patches.scene.regionComponent).IsEmpty());

    patches.Process(TerrainMergeKind::Weightmap);
    difference = CompareRows(patches);
    CHECK(difference.owner == TerrainMergeKind::None);
    CHECK(difference.region == TerrainMergeKind::None);
    const Array<TerrainAppliedPatch> rows = PatchRowsOf(patches, patches.scene.component);
    REQUIRE(rows.Size() == 2);
    for (const TerrainAppliedPatch& row : rows) {
        CHECK(row.layer == patches.layer);
        CHECK(row.level.IsNull() && row.levelInstance == Guid{});
        CHECK((row.heightState == ContentHash{}) != (row.weightState == ContentHash{}));
        CHECK(!row.missing);
    }

    CHECK(PatchRowsOf(patches, patches.scene.regionComponent).Size() == 1);
}

// 결과를 바꾸는 값이 바뀌면 그 종류만 다르다. 같은 값을 다시 쓰거나 되돌리면 다르지 않다.
TEST(TerrainTools_PatchRowsDetectChanges) {
    PatchScene patches;
    REQUIRE(patches.ready);
    const ObjectHandle patch = patches.Add(PatchPlan{});
    REQUIRE(!patch.IsNull());
    patches.Process(RowBoth);
    const auto change = [&](auto&& write) noexcept {
        CHECK(patches.GetWorld().With<TerrainCircleHeightPatch>(patch, write));
        return CompareRows(patches);
    };
    float radius = 0.0f;
    CHECK(change([&](TerrainCircleHeightPatch& value) noexcept {
              radius = value.Radius();
              CHECK(value.SetRadius(radius * 0.5f));
          }).owner == TerrainMergeKind::Heightmap);
    CHECK(change([&](TerrainCircleHeightPatch& value) noexcept {
              CHECK(value.SetRadius(radius));
          }).owner == TerrainMergeKind::None);
    CHECK(change([](TerrainCircleHeightPatch& value) noexcept {
              CHECK(value.SetPriority(TerrainPatchComponent::DefaultPriority + 1.0));
          }).owner == TerrainMergeKind::Heightmap);
    CHECK(change([](TerrainCircleHeightPatch& value) noexcept {
              CHECK(value.SetPriority(TerrainPatchComponent::DefaultPriority));
              CHECK(value.SetPatchEnabled(false));
          }).owner == TerrainMergeKind::Heightmap);
    // 높이를 바꾸던 패치가 구멍을 내면 두 종류가 모두 다르다.
    CHECK(change([](TerrainCircleHeightPatch& value) noexcept {
              CHECK(value.SetPatchEnabled(true));
              CHECK(value.SetEditsVisibility(true));
          }).owner == RowBoth);
    CHECK(change([](TerrainCircleHeightPatch& value) noexcept {
              CHECK(value.SetEditsVisibility(false));
          }).owner == TerrainMergeKind::None);

    // 옆 칸으로 옮기면 두 칸이 모두 다르고, 병합하면 앞 칸의 행이 없어진다.
    const RowDifference moved = change([&](TerrainCircleHeightPatch& value) noexcept {
        CHECK(value.SetRelativeLocation(patches.frame.TransformPoint(
            Vec3d(OpsQuads + 20.0, 20.0, TerrainHeightCodec::ToLocalHeight(PatchHigh)))));
    });
    CHECK(moved.owner == TerrainMergeKind::Heightmap);
    CHECK(moved.region == TerrainMergeKind::Heightmap);
    patches.Process(RowBoth);
    CHECK(PatchRowsOf(patches, patches.scene.component).IsEmpty());
    CHECK(PatchRowsOf(patches, patches.scene.regionComponent).Size() == 1);

    // 숨긴 layer의 패치도 적힌다. 보이게 하는 조작이 병합을 예약하므로 행은 그대로 맞는다.
    patches.ChangePatchLayer([](TerrainEditLayer& layer) noexcept { layer.visible = false; });
    patches.Process(RowBoth);
    CHECK(CompareRows(patches).region == TerrainMergeKind::None);
    CHECK(PatchRowsOf(patches, patches.scene.regionComponent).Size() == 1);
}

// 로드되지 않은 레벨의 패치가 없는 것은 다름이 아니다. 다른 까닭으로 병합하면 빠졌다고 적고,
// layer가 없어지면 지운다.
TEST(TerrainTools_PatchRowsOfUnloadedLevels) {
    PatchScene patches;
    REQUIRE(patches.ready);
    patches.Process(RowBoth);
    TerrainAppliedPatch away;
    away.key = Guid{72, 1};
    away.layer = patches.layer;
    away.level = RowUnloadedLevel;
    away.heightState.bytes[0] = 1;
    away.weightState.bytes[0] = 1;
    SetPatchRows(patches, patches.scene.component, Span<const TerrainAppliedPatch>(&away, 1));
    CHECK(CompareRows(patches).owner == TerrainMergeKind::None);

    Array<AssetId> missing(TerrainAllocator());
    TerrainWorldMergeOptions options;
    options.missingPatchLevels = &missing;
    patches.Process(TerrainMergeKind::Heightmap, options);
    REQUIRE(missing.Size() == 1);
    CHECK(missing[0] == RowUnloadedLevel);
    Array<TerrainAppliedPatch> rows = PatchRowsOf(patches, patches.scene.component);
    REQUIRE(rows.Size() == 1);
    CHECK(rows[0].missing && rows[0].heightState == ContentHash{});
    CHECK(rows[0].weightState == away.weightState);
    CHECK(CompareRows(patches).owner == TerrainMergeKind::None);

    // 모으는 곳이 없으면 처리가 알린다. 이미 빠진 종류를 또 병합해도 다시 알리지 않는다.
    const usize warnings = patches.scene.logs.ToolWarnings();
    patches.Process(RowBoth);
    CHECK(patches.scene.logs.ToolWarnings() == warnings + 1);
    patches.Process(RowBoth);
    CHECK(patches.scene.logs.ToolWarnings() == warnings + 1);
    rows = PatchRowsOf(patches, patches.scene.component);
    REQUIRE(rows.Size() == 1);
    CHECK(rows[0].missing && rows[0].weightState == ContentHash{});

    // 붙은 layer가 없어지면 레벨을 로드해도 돌아오지 않는다.
    TerrainDiscardChangeSink sink;
    REQUIRE(DeleteTerrainEditLayer(patches.GetWorld(), patches.scene.owner, patches.layer, sink));
    CHECK(CompareRows(patches).owner == TerrainMergeKind::Heightmap);
    patches.Process(RowBoth);
    CHECK(PatchRowsOf(patches, patches.scene.component).IsEmpty());
    CHECK(CompareRows(patches).owner == TerrainMergeKind::None);
}

// 같은 레벨을 두 번 놓고 하나만 내리면, 내린 쪽의 패치만 로드되지 않은 것이다. 레벨 에셋만 보면
// 남은 쪽 때문에 지운 패치로 보여 땅이 바뀐다. 다시 올리면 빠졌던 땅이 돌아온다.
TEST(TerrainTools_PatchRowsOfTwoLevelInstances) {
    PatchScene patches;
    REQUIRE(patches.ready);
    World& world = patches.GetWorld();
    auto bytes = SavePatchLevel(patches);
    REQUIRE(bytes);
    // 둘째는 region의 component에 닿게 옮긴다. 레벨의 Transform은 world 좌표다.
    Transform moved = Transform::Identity();
    moved.translation = patches.frame.TransformVector(Vec3d(OpsQuads, 0.0, 0.0));
    const ObjectHandle first =
        PlacePatchLevel(patches, bytes.Value().View(), RowInstances[0], Transform::Identity());
    const ObjectHandle second =
        PlacePatchLevel(patches, bytes.Value().View(), RowInstances[1], moved);
    REQUIRE(!first.IsNull() && !second.IsNull());
    CHECK(patches.Collected() == 2);

    Array<uint16> both(TerrainAllocator());
    Array<uint8> holes(TerrainAllocator());
    patches.Merge(both, holes);
    const Array<TerrainAppliedPatch> ownerRows = PatchRowsOf(patches, patches.scene.component);
    const Array<TerrainAppliedPatch> regionRows =
        PatchRowsOf(patches, patches.scene.regionComponent);
    REQUIRE(ownerRows.Size() == 1 && regionRows.Size() == 1);
    CHECK(ownerRows[0].level == RowPlacedLevel && regionRows[0].level == RowPlacedLevel);
    CHECK(ownerRows[0].levelInstance == RowInstances[0]);
    CHECK(regionRows[0].levelInstance == RowInstances[1]);
    // 키는 레벨 안의 것이라 같다. 레벨 인스턴스가 두 패치를 가른다.
    CHECK(ownerRows[0].key == regionRows[0].key && !ownerRows[0].IsSamePatch(regionRows[0]));

    REQUIRE(world.DestroyLevel(second) && world.Settle());
    CHECK(patches.Collected() == 1);
    RowDifference difference = CompareRows(patches);
    CHECK(difference.owner == TerrainMergeKind::None);
    CHECK(difference.region == TerrainMergeKind::None);

    // 다른 까닭으로 병합하면 빠진 땅이 되고, 그 사실이 남는다.
    Array<AssetId> missing(TerrainAllocator());
    TerrainWorldMergeOptions options;
    options.missingPatchLevels = &missing;
    patches.Process(RowBoth, options);
    REQUIRE(missing.Size() == 1);
    CHECK(missing[0] == RowPlacedLevel);
    CHECK(!PatchRowsOf(patches, patches.scene.component)[0].missing);
    const Array<TerrainAppliedPatch> left = PatchRowsOf(patches, patches.scene.regionComponent);
    REQUIRE(left.Size() == 1);
    CHECK(left[0].missing && left[0].IsSamePatch(regionRows[0]));
    Array<uint16> without(TerrainAllocator());
    patches.Read(without, holes);
    CHECK(!(without == both));

    REQUIRE(!PlacePatchLevel(patches, bytes.Value().View(), RowInstances[1], moved).IsNull());
    difference = CompareRows(patches);
    CHECK(difference.owner == TerrainMergeKind::None);
    CHECK(difference.region == TerrainMergeKind::Heightmap);
    patches.Process(difference.region);
    CHECK(CompareRows(patches).region == TerrainMergeKind::None);
    const Array<TerrainAppliedPatch> back = PatchRowsOf(patches, patches.scene.regionComponent);
    REQUIRE(back.Size() == 1);
    CHECK(!back[0].missing && back[0].IsSamePatch(regionRows[0]));
    CHECK(back[0].heightState == regionRows[0].heightState);
    Array<uint16> again(TerrainAllocator());
    patches.Read(again, holes);
    CHECK(again == both);
}

// 병합이 적은 행에 빠졌다는 마커만 더하면, 땅이 맞아도 한 번 병합해 마커를 지운다. 안 지우면
// 쿠킹이 계속 거절된다.
TEST(TerrainTools_PatchRowsClearTheMissingMarker) {
    PatchScene patches;
    REQUIRE(patches.ready);
    REQUIRE(!patches.Add(PatchPlan{}).IsNull());
    patches.Process(RowBoth);
    Array<TerrainAppliedPatch> rows = PatchRowsOf(patches, patches.scene.component);
    REQUIRE(rows.Size() == 1 && !rows[0].missing);
    const TerrainAppliedPatch wanted = rows[0];
    rows[0].missing = true;
    SetPatchRows(patches, patches.scene.component, rows.View());
    const RowDifference difference = CompareRows(patches);
    CHECK(difference.owner == TerrainMergeKind::Heightmap);
    CHECK(difference.region == TerrainMergeKind::None);
    patches.Process(difference.owner);
    rows = PatchRowsOf(patches, patches.scene.component);
    REQUIRE(rows.Size() == 1);
    CHECK(!rows[0].missing && rows[0].IsSamePatch(wanted));
    CHECK(rows[0].heightState == wanted.heightState);
    CHECK(CompareRows(patches).owner == TerrainMergeKind::None);
}

// 로드되지 않은 레벨의 패치가 있는 지형의 Collapse All은 그 레벨을 알린다.
TEST(TerrainTools_CollapseAllWarnsOfUnloadedPatches) {
    PatchScene patches;
    REQUIRE(patches.ready);
    patches.Process(RowBoth);
    TerrainAppliedPatch away;
    away.key = Guid{72, 1};
    away.layer = patches.layer;
    away.level = RowUnloadedLevel;
    away.heightState.bytes[0] = 1;
    for (const ObjectHandle component : {patches.scene.component, patches.scene.regionComponent}) {
        SetPatchRows(patches, component, Span<const TerrainAppliedPatch>(&away, 1));
    }

    const usize warnings = patches.scene.logs.ToolWarnings();
    OpsPaintTable paintLayers;
    TerrainDiscardChangeSink sink;
    REQUIRE(
        CollapseAllTerrainEditLayers(patches.GetWorld(), patches.scene.owner, paintLayers, sink));
    CHECK(patches.scene.logs.ToolWarnings() == warnings + 1);
}

// 패치 layer를 지우면 그 layer가 바꾼 component만 다시 병합하고 앞 모양으로 돌아간다.
TEST(TerrainTools_PatchLayerDeleteMergesTouched) {
    PatchScene patches;
    REQUIRE(patches.ready);
    World& world = patches.GetWorld();
    Array<uint16> base(TerrainAllocator());
    Array<uint16> merged(TerrainAllocator());
    Array<uint8> holes(TerrainAllocator());
    patches.Merge(base, holes);
    REQUIRE(!patches.Add(PatchPlan{}).IsNull());
    patches.Merge(merged, holes);
    CHECK(!OpsSameHeights(base, merged));
    TerrainDiscardChangeSink sink;
    REQUIRE(DeleteTerrainEditLayer(world, patches.scene.owner, patches.layer, sink));
    TerrainMergeBatch batch;
    REQUIRE(patches.scene.Subsystem().TakeMergeRequests(OpsTerrainGuid(), batch));
    CHECK(batch.full == TerrainMergeKind::None);
    REQUIRE(batch.components.Size() == 1);
    CHECK(batch.components[0].component == patches.scene.component);
    CHECK(batch.components[0].kind == RowBoth);
    patches.Merge(merged, holes);
    CHECK(OpsSameHeights(base, merged));
}

} // namespace rocks::test::terrain_edit_layer_ops::patch_row_tests_file
#endif // ROCKS_WITH_EDITOR_DATA
