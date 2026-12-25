// 원 패치의 병합 시험이다(Docs/Design/Terrain 15.5절, 15.6절 — 에디터 데이터 빌드): 식, 두 칸에
// 걸친 결과, 순서와 layer alpha, 유효하지 않은 패치, 구멍, 합성 읽기, Collapse All, 키.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/Transform.h>
#include <Terrain/EditLayers/TerrainPatchLayer.generated.h>
#include <Terrain/Patches/TerrainCircleHeightPatch.generated.h>
#include <TerrainTools/Merge/TerrainMerge.h>
#include <TerrainTools/Patch/TerrainCirclePatchShape.h>
#include <TerrainTools/Patch/TerrainPatchSet.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>

#include "TerrainEditLayerOpsTestSupport.h"

namespace rocks::test::terrain_edit_layer_ops::patch_merge_tests_file {

namespace {

constexpr uint16 PatchLow = 33000;
constexpr uint16 PatchHigh = 36000;
// 두 칸(주인, region)의 정점 전체다.
constexpr int32 PatchWidth = OpsQuads * 2 + 1;
constexpr TerrainVertexRect PatchBoth{IntVec2{0, 0}, IntVec2{OpsQuads * 2, OpsQuads}};
constexpr usize PatchBothCount = static_cast<usize>(PatchWidth) * OpsSide;

// 놓을 원 패치다. 자리와 길이는 지형 정점 공간의 값이다.
struct PatchPlan {
    Vec2d center{20.0, 20.0};
    uint16 height = PatchHigh;
    double radius = 6.0;
    double falloff = 5.0;
    double priority = TerrainPatchComponent::DefaultPriority;
    bool exclusive = true;
    bool visibility = false;
    bool transient = false;
};

struct PatchScene {
    explicit PatchScene(bool painted = false) noexcept : scene(OpsLayerCount, painted, true) {
        if (!scene.ready) {
            return;
        }

        layer = CreateLayer();
        auto placed = scene.Subsystem().TerrainToWorld(OpsTerrainGuid());
        ready = layer != Guid{} && placed.HasValue();
        if (ready) {
            frame = *placed;
        }
    }

    Guid CreateLayer() noexcept {
        TerrainDiscardChangeSink sink;
        TerrainSettings settings(TerrainAllocator());
        auto made = CreateTerrainEditLayer(
            GetWorld(), scene.owner, ObjectTypeIdOf<TerrainPatchLayer>(), Name{}, settings, sink);
        CHECK(made);
        return made ? made.Value() : Guid{};
    }

    World& GetWorld() noexcept {
        return scene.GetWorld();
    }

    // 원 패치를 놓고 이 지형의 패치 layer에 붙인다. 실패하면 null handle과 시험 실패다.
    ObjectHandle Add(const PatchPlan& plan) noexcept {
        World& world = GetWorld();
        SpawnParams params;
        params.transient = plan.transient;
        auto actor = world.SpawnActor<Actor>(params);
        CHECK(actor);
        if (!actor) {
            return {};
        }

        auto added = world.AddComponent<TerrainCircleHeightPatch>(actor.Value());
        CHECK(added);
        if (!added) {
            return {};
        }

        auto owner = world.MakeEntityRef(TerrainAllocator(), scene.owner);
        CHECK(owner);
        if (!owner) {
            return {};
        }

        const Vec3d location = frame.TransformPoint(
            Vec3d(plan.center.x, plan.center.y, TerrainHeightCodec::ToLocalHeight(plan.height)));
        CHECK(world.With<TerrainCircleHeightPatch>(
            added.Value(), [&](TerrainCircleHeightPatch& patch) noexcept {
                CHECK(patch.SetRelativeLocation(location));
                CHECK(patch.SetRadius(static_cast<float>(plan.radius * frame.scale.x)));
                CHECK(patch.SetFalloff(static_cast<float>(plan.falloff * frame.scale.x)));
                CHECK(patch.SetPriority(plan.priority));
                CHECK(patch.SetRadiusExclusive(plan.exclusive));
                CHECK(patch.SetEditsVisibility(plan.visibility));
                CHECK(patch.SetTerrain(owner.Value()));
                CHECK(patch.SetEditLayer(layer));
            }));
        return added.Value();
    }

    template <class Change>
    void ChangePatchLayer(Change&& change) noexcept {
        CHECK(GetWorld().With<TerrainEditLayer>(OpsFindLayer(GetWorld(), scene.owner, layer),
                                                change));
    }

    // 지형 전체를 병합하고 두 칸의 높이와 구멍 weight를 읽는다.
    void Merge(Array<uint16>& heights, Array<uint8>& holes) noexcept {
        World& world = GetWorld();
        OpsPaintTable paintLayers;
        REQUIRE(scene.Subsystem().RequestFullMerge(
            OpsTerrainGuid(), TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap));
        REQUIRE(TerrainWorldMerge::Process(world, OpsTerrainGuid(), paintLayers,
                                           TerrainTestCollision(), world.Access()));
        REQUIRE(heights.TryResize(PatchBothCount) && holes.TryResize(PatchBothCount));
        TerrainDiscardChangeSink sink;
        auto edit = TerrainWorldEdit::Open(world, OpsTerrainGuid(), sink);
        REQUIRE(edit);
        REQUIRE(edit.Value().Data().ReadMergedHeights(PatchBoth, heights.View()));
        REQUIRE(edit.Value().Data().ReadMergedWeights(EngineTerrainHoleLayerId, PatchBoth,
                                                      holes.View()));
    }

    usize Collected() noexcept {
        const TerrainInfo* const info = scene.Subsystem().FindInfo(OpsTerrainGuid());
        if (info == nullptr) {
            CHECK(info != nullptr);
            return 0;
        }

        auto patches = TerrainPatchSet::Collect(GetWorld(), *info);
        CHECK(patches);
        return patches ? patches.Value().PatchCount() : 0;
    }

    OpsScene scene;
    Guid layer;
    Transform frame;
    bool ready = false;
};

// plan을 앞 높이 하나에 섞은 기대값이다(UE의 식을 시험 쪽에서 다시 쓴다).
uint16 PatchExpected(const PatchPlan& plan, uint16 previous, int32 x, int32 y,
                     float layerAlpha) noexcept {
    const double expand = plan.exclusive ? 0.0 : 1.0;
    const double distance = (Vec2d(x, y) - plan.center).Length();
    const double beyond = distance - (plan.radius + expand);
    const double alpha =
        beyond <= 0.0 ? 1.0 : 1.0 - math::Min(beyond / (plan.falloff + expand), 1.0);
    return TerrainMerge::BlendHeight(
        previous, plan.height,
        TerrainAlphaCodec::Pack(static_cast<float>(alpha), TerrainAlphaCodec::FlagAlphaBlend),
        TerrainHeightBlendMode::AlphaBlend, layerAlpha);
}

// 두 높이가 양자화 한 칸 안에서 같은지다. world 좌표를 거친 길이와 자리의 반올림이 들어간다.
bool PatchNear(uint16 left, uint16 right) noexcept {
    return math::Abs(static_cast<int32>(left) - static_cast<int32>(right)) <= 1;
}

// 병합 결과가 plans를 차례로 섞은 값인지다. 다른 정점의 수를 센다.
usize PatchMismatches(const Array<uint16>& base, const Array<uint16>& merged,
                      Span<const PatchPlan> plans, float layerAlpha) noexcept {
    usize count = 0;
    for (usize index = 0; index < merged.Size(); ++index) {
        const int32 x = static_cast<int32>(index % PatchWidth);
        const int32 y = static_cast<int32>(index / PatchWidth);
        uint16 expected = base[index];
        for (const PatchPlan& plan : plans) {
            expected = PatchExpected(plan, expected, x, y, layerAlpha);
        }

        count += PatchNear(expected, merged[index]) ? 0 : 1;
    }

    return count;
}

} // namespace

// 원 안은 1, falloff에서 고르게 줄고 그 밖은 0이다. falloff가 0이면 가장자리에서 끊긴다.
TEST(TerrainTools_CirclePatchShape) {
    const TerrainCirclePatchShape soft{Vec2d(10.0, 10.0), 4.0, 4.0};
    CHECK(soft.AlphaAt(10, 10) == 1.0f);
    CHECK(soft.AlphaAt(14, 10) == 1.0f);
    CHECK(soft.AlphaAt(15, 10) == 0.75f);
    CHECK(soft.AlphaAt(10, 4) == 0.5f);
    CHECK(soft.AlphaAt(18, 10) == 0.0f);
    CHECK(soft.AlphaAt(100, 10) == 0.0f);
    CHECK(soft.Contains(14, 10));
    CHECK(!soft.Contains(15, 10));

    const TerrainCirclePatchShape hard{Vec2d(0.5, 0.0), 1.0, 0.0};
    CHECK(hard.AlphaAt(1, 0) == 1.0f);
    CHECK(hard.AlphaAt(2, 0) == 0.0f);
    CHECK(hard.AlphaAt(-1, 0) == 0.0f);
}

// 두 칸의 경계에 놓은 패치가 식대로 섞이고, 두 component가 같은 경계 값을 갖는다.
TEST(TerrainTools_CirclePatchMergesAcrossComponents) {
    for (const bool exclusive : {true, false}) {
        PatchScene patches;
        REQUIRE(patches.ready);
        Array<uint16> base(TerrainAllocator());
        Array<uint16> merged(TerrainAllocator());
        Array<uint8> holes(TerrainAllocator());
        patches.Merge(base, holes);
        PatchPlan plan;
        plan.center = Vec2d(OpsQuads + 0.25, 20.5);
        plan.exclusive = exclusive;
        REQUIRE(!patches.Add(plan).IsNull());
        patches.Merge(merged, holes);
        CHECK(PatchMismatches(base, merged, Span<const PatchPlan>(&plan, 1), 1.0f) == 0);
        const usize center = static_cast<usize>(20) * PatchWidth + OpsQuads;
        CHECK(PatchNear(merged[center], PatchHigh));
        CHECK(merged[0] == base[0]);

        World& world = patches.GetWorld();
        TerrainDiscardChangeSink sink;
        auto edit = TerrainWorldEdit::Open(world, OpsTerrainGuid(), sink);
        REQUIRE(edit && edit.Value().ComponentCount() == 2);
        const Array<uint16>& left = edit.Value().EditData(0).merged.heights;
        const Array<uint16>& right = edit.Value().EditData(1).merged.heights;
        for (usize row = 0; row < static_cast<usize>(OpsSide); ++row) {
            REQUIRE(left[row * OpsSide + OpsQuads] == right[row * OpsSide]);
        }

        CHECK(patches.scene.logs.ToolErrors() == 0);
    }
}

// 우선순위가 높은 패치가 위에 놓인다. 놓은 차례는 상관없다.
TEST(TerrainTools_CirclePatchPriority) {
    PatchPlan low;
    low.height = PatchLow;
    low.priority = 1.0;
    PatchPlan high;
    high.center = Vec2d(24.0, 20.0);
    high.priority = 2.0;
    const PatchPlan ordered[] = {low, high};
    for (const bool lowFirst : {true, false}) {
        PatchScene patches;
        REQUIRE(patches.ready);
        Array<uint16> base(TerrainAllocator());
        Array<uint16> merged(TerrainAllocator());
        Array<uint8> holes(TerrainAllocator());
        patches.Merge(base, holes);
        REQUIRE(!patches.Add(lowFirst ? low : high).IsNull());
        REQUIRE(!patches.Add(lowFirst ? high : low).IsNull());
        patches.Merge(merged, holes);
        CHECK(PatchMismatches(base, merged, Span<const PatchPlan>(ordered), 1.0f) == 0);
    }
}

// layer의 높이 alpha는 앞 값과 섞는 비율이다. 음수면 반대로 밀고, 0이면 패치가 없는 것과 같다.
TEST(TerrainTools_CirclePatchLayerAlpha) {
    PatchScene patches;
    REQUIRE(patches.ready);
    Array<uint16> base(TerrainAllocator());
    Array<uint16> merged(TerrainAllocator());
    Array<uint8> holes(TerrainAllocator());
    patches.Merge(base, holes);
    PatchPlan plan;
    plan.height = PatchLow;
    REQUIRE(!patches.Add(plan).IsNull());
    for (const float alpha : {0.5f, -0.5f, 0.0f}) {
        patches.ChangePatchLayer(
            [&](TerrainEditLayer& layer) noexcept { layer.heightAlpha = alpha; });
        patches.Merge(merged, holes);
        CHECK(PatchMismatches(base, merged, Span<const PatchPlan>(&plan, 1), alpha) == 0);
        const int32 middle = merged[static_cast<usize>(20) * PatchWidth + 20];
        const int32 before = base[static_cast<usize>(20) * PatchWidth + 20];
        const int32 step = static_cast<int32>(alpha * static_cast<float>(PatchLow - before));
        CHECK(math::Abs(middle - before - step) <= 1);
    }
}

// 꺼진 패치, 다른 layer나 지형에 붙은 패치, 붙지 않은 패치, 저장하지 않는 Actor의 패치는 섞지
// 않는다. 보이지 않는 layer의 패치도 그렇다. 나머지 병합은 그대로다.
TEST(TerrainTools_CirclePatchIgnored) {
    PatchScene patches;
    REQUIRE(patches.ready);
    World& world = patches.GetWorld();
    Array<uint16> base(TerrainAllocator());
    Array<uint16> merged(TerrainAllocator());
    Array<uint8> holes(TerrainAllocator());
    patches.Merge(base, holes);
    const ObjectHandle patch = patches.Add(PatchPlan{});
    REQUIRE(!patch.IsNull());
    CHECK(patches.Collected() == 1);

    const auto change = [&](auto&& write) noexcept {
        CHECK(world.With<TerrainCircleHeightPatch>(patch, write));
    };
    const auto isIgnored = [&]() noexcept {
        patches.Merge(merged, holes);
        return OpsSameHeights(base, merged);
    };
    change([](TerrainCircleHeightPatch& value) noexcept { CHECK(value.SetPatchEnabled(false)); });
    CHECK(patches.Collected() == 0);
    CHECK(isIgnored());
    change([](TerrainCircleHeightPatch& value) noexcept { CHECK(value.SetPatchEnabled(true)); });
    CHECK(!isIgnored());

    // 데이터를 저장하는 layer와 지형에 없는 layer다.
    for (const Guid& other : {OpsLayerGuid(OpsBase), OpsMissingGuid(), Guid{}}) {
        change([&](TerrainCircleHeightPatch& value) noexcept { CHECK(value.SetEditLayer(other)); });
        CHECK(patches.Collected() == 0);
        CHECK(isIgnored());
    }

    change([&](TerrainCircleHeightPatch& value) noexcept {
        CHECK(value.SetEditLayer(patches.layer));
        CHECK(value.SetTerrain(EntityRef(TerrainAllocator())));
    });
    CHECK(patches.Collected() == 0);
    auto region = world.MakeEntityRef(TerrainAllocator(), patches.scene.region);
    auto owner = world.MakeEntityRef(TerrainAllocator(), patches.scene.owner);
    REQUIRE(region && owner);
    change(
        [&](TerrainCircleHeightPatch& value) noexcept { CHECK(value.SetTerrain(region.Value())); });
    CHECK(patches.Collected() == 0);
    change(
        [&](TerrainCircleHeightPatch& value) noexcept { CHECK(value.SetTerrain(owner.Value())); });
    CHECK(patches.Collected() == 1);

    patches.ChangePatchLayer([](TerrainEditLayer& layer) noexcept { layer.visible = false; });
    CHECK(isIgnored());
    patches.ChangePatchLayer([](TerrainEditLayer& layer) noexcept { layer.visible = true; });
    CHECK(!isIgnored());

    PatchPlan preview;
    preview.transient = true;
    REQUIRE(!patches.Add(preview).IsNull());
    CHECK(patches.Collected() == 1);
    REQUIRE(world.DestroyActor(world.GetOwningActor(patch)));
    CHECK(world.Settle());
    CHECK(patches.Collected() == 0);
    CHECK(isIgnored());
}

// editVisibility면 원 안에만 구멍을 내고 높이와 다른 칠 layer는 그대로다. 구멍의 세기는 layer의
// weight alpha를 따른다.
TEST(TerrainTools_CirclePatchVisibility) {
    PatchScene patches;
    REQUIRE(patches.ready);
    Array<uint16> base(TerrainAllocator());
    Array<uint16> merged(TerrainAllocator());
    Array<uint8> holes(TerrainAllocator());
    patches.Merge(base, holes);
    PatchPlan plan;
    plan.visibility = true;
    REQUIRE(!patches.Add(plan).IsNull());
    constexpr uint8 Full = 255;
    // 14 bit alpha 0.49997의 8 bit 값이다.
    constexpr uint8 Half = 127;
    for (const float alpha : {1.0f, 0.5f, 0.0f}) {
        patches.ChangePatchLayer(
            [&](TerrainEditLayer& layer) noexcept { layer.weightAlpha = alpha; });
        patches.Merge(merged, holes);
        CHECK(OpsSameHeights(base, merged));
        const uint8 inside = alpha == 1.0f ? Full : alpha == 0.5f ? Half : uint8{0};
        usize wrong = 0;
        for (usize index = 0; index < holes.Size(); ++index) {
            const Vec2d vertex(static_cast<double>(index % PatchWidth),
                               static_cast<double>(index / PatchWidth));
            // 원의 가장자리에 놓인 정점은 자리의 반올림에 달렸으니 보지 않는다.
            const double distance = (vertex - plan.center).Length();
            if (math::Abs(distance - plan.radius) > 0.01) {
                wrong += holes[index] == (distance < plan.radius ? inside : 0) ? 0 : 1;
            }
        }

        CHECK(wrong == 0);
    }
}

// 칠한 지형에서도 구멍 패치는 다른 칠 layer의 weight를 바꾸지 않는다.
TEST(TerrainTools_CirclePatchKeepsPaint) {
    PatchScene patches(true);
    REQUIRE(patches.ready);
    Array<uint16> heights(TerrainAllocator());
    Array<uint8> holes(TerrainAllocator());
    patches.Merge(heights, holes);
    const int32 grass = OpsMergedWeight(patches.GetWorld(), OpsGrass);
    const int32 rock = OpsMergedWeight(patches.GetWorld(), OpsRock);
    PatchPlan plan;
    plan.visibility = true;
    REQUIRE(!patches.Add(plan).IsNull());
    patches.Merge(heights, holes);
    CHECK(grass > 0 && OpsMergedWeight(patches.GetWorld(), OpsGrass) == grass);
    CHECK(rock > 0 && OpsMergedWeight(patches.GetWorld(), OpsRock) == rock);
}

// 합성 읽기는 고른 layer까지의 패치를 넣는다. 아래 layer를 고르면 넣지 않는다.
TEST(TerrainTools_CirclePatchCombinedRead) {
    PatchScene patches;
    REQUIRE(patches.ready);
    Array<uint16> base(TerrainAllocator());
    Array<uint16> merged(TerrainAllocator());
    Array<uint8> holes(TerrainAllocator());
    patches.Merge(base, holes);
    REQUIRE(!patches.Add(PatchPlan{}).IsNull());
    patches.Merge(merged, holes);
    TerrainDiscardChangeSink sink;
    auto edit = TerrainWorldEdit::Open(patches.GetWorld(), OpsTerrainGuid(), sink);
    REQUIRE(edit);
    Array<uint16> read(TerrainAllocator());
    REQUIRE(read.TryResize(PatchBothCount));
    REQUIRE(edit.Value().ReadCombinedHeights(patches.layer, PatchBoth, read.View()));
    CHECK(OpsSameHeights(read, merged));
    REQUIRE(edit.Value().ReadCombinedHeights(OpsLayerGuid(OpsUpper), PatchBoth, read.View()));
    CHECK(OpsSameHeights(read, base));
}

// Collapse All은 패치의 결과를 남는 layer에 굽는다. 패치 layer가 없어졌으니 패치는 더 섞이지 않고
// 모양은 그대로다.
TEST(TerrainTools_CirclePatchCollapseAll) {
    PatchScene patches;
    REQUIRE(patches.ready);
    PatchPlan hole;
    hole.center = Vec2d(OpsQuads - 2.0, 40.0);
    hole.visibility = true;
    REQUIRE(!patches.Add(PatchPlan{}).IsNull());
    REQUIRE(!patches.Add(hole).IsNull());
    Array<uint16> before(TerrainAllocator());
    Array<uint16> after(TerrainAllocator());
    Array<uint8> holesBefore(TerrainAllocator());
    Array<uint8> holesAfter(TerrainAllocator());
    patches.Merge(before, holesBefore);
    OpsPaintTable paintLayers;
    TerrainDiscardChangeSink sink;
    REQUIRE(
        CollapseAllTerrainEditLayers(patches.GetWorld(), patches.scene.owner, paintLayers, sink));
    CHECK(patches.Collected() == 0);
    patches.Merge(after, holesAfter);
    CHECK(OpsSameHeights(before, after));
    usize holeCount = 0;
    for (usize index = 0; index < holesBefore.Size(); ++index) {
        REQUIRE(holesBefore[index] == holesAfter[index]);
        holeCount += holesAfter[index] != 0 ? 1 : 0;
    }

    CHECK(holeCount > 0);
}

// 아주 큰 반지름도 넘치지 않고 모든 정점을 덮는다.
TEST(TerrainTools_CirclePatchHugeRadius) {
    PatchScene patches;
    REQUIRE(patches.ready);
    const ObjectHandle patch = patches.Add(PatchPlan{});
    REQUIRE(!patch.IsNull());
    CHECK(patches.GetWorld().With<TerrainCircleHeightPatch>(
        patch, [](TerrainCircleHeightPatch& value) noexcept {
            CHECK(value.SetRadius(NumericLimits<float>::Max()));
            CHECK(!value.SetRadius(-1.0f));
        }));
    Array<uint16> merged(TerrainAllocator());
    Array<uint8> holes(TerrainAllocator());
    patches.Merge(merged, holes);
    for (const uint16 height : merged) {
        REQUIRE(PatchNear(height, PatchHigh));
    }
}

// 키는 Actor와 컴포넌트마다 다르고 다시 물어도 같다. 우선순위가 같으면 키 순서로 섞는다.
TEST(TerrainTools_CirclePatchKeys) {
    PatchScene patches;
    REQUIRE(patches.ready);
    World& world = patches.GetWorld();
    const ObjectHandle first = patches.Add(PatchPlan{});
    REQUIRE(!patches.Add(PatchPlan{}).IsNull());
    auto sibling = world.AddComponent<TerrainCircleHeightPatch>(world.GetOwningActor(first));
    REQUIRE(sibling);
    const auto keyOf = [&](ObjectHandle patch) noexcept {
        Guid key;
        CHECK(world.With<TerrainCircleHeightPatch>(patch,
                                                   [&](TerrainCircleHeightPatch& value) noexcept {
                                                       auto made = value.PatchKey();
                                                       REQUIRE(made);
                                                       key = made.Value();
                                                   }));
        return key;
    };
    CHECK(keyOf(first) != Guid{});
    CHECK(keyOf(first) == keyOf(first));
    CHECK(keyOf(first) != keyOf(sibling.Value()));

    const TerrainInfo* const info = patches.scene.Subsystem().FindInfo(OpsTerrainGuid());
    REQUIRE(info != nullptr);
    auto set = TerrainPatchSet::Collect(world, *info);
    REQUIRE(set && set.Value().PatchCount() == 2);
    CHECK(GuidLess(set.Value().PatchAt(0).key, set.Value().PatchAt(1).key));
    // 칸마다 닿는 패치만 준다. 두 원은 첫 칸에만 있다.
    Array<uint32> touching(TerrainAllocator());
    REQUIRE(set.Value().Touching(patches.layer, IntVec2(0, 0), touching));
    REQUIRE(touching.Size() == 2);
    CHECK(touching[0] == 0 && touching[1] == 1);
    REQUIRE(set.Value().Touching(patches.layer, IntVec2(1, 0), touching));
    CHECK(touching.IsEmpty());
    REQUIRE(set.Value().Touching(OpsLayerGuid(OpsBase), IntVec2(0, 0), touching));
    CHECK(touching.IsEmpty());
}

} // namespace rocks::test::terrain_edit_layer_ops::patch_merge_tests_file
#endif // ROCKS_WITH_EDITOR_DATA
