#include "AnimationGraphComponentRig.h"
#include "AnimationGraphLogTestSupport.h"

#include <AnimationGraph/Nodes/AnimationApplyAdditiveProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationApplyAdditiveProperties.h>
#include <AnimationGraph/Nodes/AnimationPlayRandomProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationPlayRandomProperties.h>
#include <AnimationGraph/Nodes/AnimationRandomEntry.generated.h>
#include <AnimationGraph/Nodes/AnimationRandomEntry.h>

#include <Base/InitializerList.h>

// 컴포넌트가 그래프의 노드에 주는 LOD와 난수의 시드다(Docs/Design/AnimationGraph 17.7, 17.8절).
namespace rocks::test {
namespace skeletal_mesh_animation_graph_node_tests_file {

using namespace graph_component_fixture;

constexpr uint32 RandomClipCount = 4;
constexpr float RandomArmStep = 10.0f;
constexpr uint32 OrderLength = 16;
// 시험 메시의 최소 LOD는 1이다. DetailedLod에서만 자세를 더하고 CoarseLod에서는 더하지 않는다.
constexpr uint32 LodCount = 3;
constexpr int32 DetailedLod = 1;
constexpr int32 CoarseLod = 2;

struct NodeRig : GraphRig {
    // arms마다 클립 하나를 만들고 fill이 채운 표로 그래프를 만든다.
    template <typename Fill>
    MutableGraph NewNodeGraph(Span<const float> arms, Fill fill) noexcept {
        auto made = MutableGraph::TryMake(fixture.allocator, fixture.allocator);
        if (!made) {
            CHECK(false);
            return {};
        }

        AnimationGraphShared& graph = *made.Value();
        graph.skeleton = SkeletonAsset;
        TableBuilder t(fixture.allocator);
        for (uint32 index = 0; index < arms.Size(); ++index) {
            CHECK(graph.clips.TryPushBack(NewClip(arms[index])));
            CHECK(t.tables.references.TryPushBack(
                AnimationReference{AnimationReferenceKind::Clip, ReferenceId(index)}));
        }

        (void)t.Pose(AnimationOutputNodeKey, {1});
        fill(t);
        auto program =
            LinkAnimationProgram(t.tables, EngineAnimationNodes(), assets.names, fixture.allocator);
        CHECK(program);
        if (!program) {
            return {};
        }

        graph.program = Move(program.Value());
        return Move(made.Value());
    }

    // DetailedLod까지만 둘째 클립의 자세까지 더하는 그래프다.
    MutableGraph NewLodGraph() noexcept {
        const float arms[] = {CalmArm, FastestArm};
        return NewNodeGraph(arms, [&](TableBuilder& t) noexcept {
            (void)t.Pose(AnimationApplyAdditiveNodeKey, {2, 3}, {t.Constant(1.0f)});
            t.Properties<AnimationApplyAdditiveProperties>([](NodePropertyWriter& writer) noexcept {
                return writer.WriteInteger("maxLod", DetailedLod);
            });
            AddClipNode(t, 0);
            (void)t.Pose(AnimationMakeAdditiveNodeKey, {4, 5}, {}, {},
                         AnimationPoseSpace::LocalAdditive);
            AddClipNode(t, 0);
            AddClipNode(t, 1);
        });
    }

    // 1초 클립 넷을 섞지 않고 무작위로 재생하는 그래프다.
    MutableGraph NewRandomGraph() noexcept {
        float arms[RandomClipCount];
        for (uint32 index = 0; index < RandomClipCount; ++index) {
            arms[index] = RandomArmStep * static_cast<float>(index + 1);
        }

        return NewNodeGraph(arms, [&](TableBuilder& t) noexcept {
            Array<Array<uint8>> entries(fixture.allocator);
            for (uint32 index = 0; index < RandomClipCount; ++index) {
                CHECK(entries.TryPushBack(
                    t.Record<AnimationRandomEntry>([&](NodePropertyWriter& writer) noexcept {
                        return writer.WriteGuid("clip", ReferenceId(index)) &&
                               writer.WriteFloat("blendDuration", 0.0f);
                    })));
            }

            (void)t.Pose(AnimationPlayRandomNodeKey, {});
            t.Properties<AnimationPlayRandomProperties>([&](NodePropertyWriter& writer) noexcept {
                return writer.WriteRecordArray(
                    "entries", GeneratedType<AnimationRandomEntry>::Schema(), entries.View());
            });
        });
    }

    // 마커의 순서가 같은 두 클립을 한 그룹에서 섞는 그래프다. isMismatched면 둘째의 순서가 다르다.
    MutableGraph NewSyncGraph(bool isMismatched) noexcept {
        const float arms[] = {CalmArm, FastestArm};
        MutableGraph graph = NewNodeGraph(arms, [&](TableBuilder& t) noexcept {
            (void)t.Pose(AnimationTwoWayBlendNodeKey, {2, 3}, {t.Constant(0.25f)});
            for (uint32 clip = 0; clip < 2; ++clip) {
                (void)t.Pose(AnimationClipNodeKey, {}, {t.Constant(1.0f), t.Constant(0.0f)});
                t.Properties<AnimationClipNodeProperties>([&](NodePropertyWriter& writer) noexcept {
                    return writer.WriteGuid("clip", ReferenceId(clip)) &&
                           writer.WriteEnum("syncMethod", AnimationSyncMethod::Group) &&
                           writer.WriteText("syncGroup", "Feet");
                });
            }
        });
        if (graph) {
            AddMarkers(graph->clips[0], {"A", "B", "C"});
            const StringView second = isMismatched ? "C" : "B";
            const StringView third = isMismatched ? "B" : "C";
            AddMarkers(graph->clips[1], {"A", second, third});
        }

        return graph;
    }

    void AddMarkers(const SharedAnimationClip& clip,
                    std::initializer_list<StringView> names) noexcept {
        float seconds = 0.25f;
        for (const StringView name : names) {
            ClipSyncMarker marker;
            marker.name = N(name);
            marker.time = seconds;
            CHECK(EditClip(clip).syncMarkers.TryPushBack(marker));
            seconds += 0.25f;
        }
    }

    bool UseLods() noexcept {
        auto mesh = assets.ReadWithLods(fixture.allocator, LodCount, 0, SkeletonAsset);
        return mesh && With([&](SkeletalMeshComponent& c) noexcept {
                   return c.ApplyLoadedSkinnedMesh(HeroAsset, mesh).IsOk();
               });
    }

    // lod로 정하고 자세에 반영한다.
    bool TickAtLod(int32 lod) noexcept {
        const bool forced = With(
            [&](SkeletalMeshComponent& c) noexcept { return c.SetForcedLodModel(lod + 1).IsOk(); });
        // 첫 Tick이 LOD를 정한 뒤의 갱신부터 쓴다.
        return forced && Tick(0.125) && Tick(0.125) &&
               With([&](SkeletalMeshComponent& c) noexcept { return c.PredictedLod() == lod; });
    }

    bool SetSeed(uint32 seed) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            c.SetAnimationRandomSeed(seed);
            return c.AnimationRandomSeed() == seed;
        });
    }

    // 클립을 하나씩 재생한 순서다.
    void ReadOrder(Span<uint32> order) noexcept {
        for (uint32& entry : order) {
            REQUIRE(Tick(0.5) && Tick(0.5));
            entry = RandomClipCount;
            for (uint32 index = 0; index < RandomClipCount; ++index) {
                if (IsArm(RandomArmStep * static_cast<float>(index + 1))) {
                    entry = index;
                }
            }

            CHECK(entry < RandomClipCount);
        }
    }
};

bool SameClips(Span<const uint32> left, Span<const uint32> right) noexcept {
    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

TEST(SkeletalMeshGraphNode_MaxLodUsesThePredictedLod) {
    NodeRig rig;
    REQUIRE(rig.ready && rig.UseLods() && rig.UseGraph(rig.NewLodGraph()));
    CHECK(rig.TickAtLod(DetailedLod) && rig.IsArm(FastestArm));
    CHECK(rig.TickAtLod(CoarseLod) && rig.IsArm(CalmArm));
    CHECK(rig.TickAtLod(DetailedLod) && rig.IsArm(FastestArm));
}

TEST(SkeletalMeshGraphNode_RandomSeed) {
    uint32 orders[3][OrderLength] = {};
    const uint32 seeds[] = {5, 5, 6};
    for (uint32 index = 0; index < 3; ++index) {
        NodeRig rig;
        REQUIRE(rig.ready && rig.SetSeed(seeds[index]) && rig.UseGraph(rig.NewRandomGraph()));
        rig.ReadOrder(orders[index]);
    }

    CHECK(SameClips(orders[0], orders[1]));
    CHECK(!SameClips(orders[0], orders[2]));
}

// 마커의 순서가 달라 비율로 맞추는 재생은 그룹마다 한 번만 알린다.
TEST(SkeletalMeshGraphNode_SyncMarkerWarning) {
    for (const bool isMismatched : {false, true}) {
        GraphLogCapture capture;
        NodeRig rig;
        REQUIRE(capture.ready && rig.ready && rig.UseGraph(rig.NewSyncGraph(isMismatched)));
        // 시작하는 갱신이 이미 알린다. 그 뒤로는 다시 알리지 않는다.
        CHECK(capture.Pumped().syncMismatch == (isMismatched ? 1u : 0u));
        for (uint32 frame = 0; frame < 4; ++frame) {
            REQUIRE(rig.Tick(0.125));
        }

        CHECK(capture.Pumped().syncMismatch == (isMismatched ? 1u : 0u));
    }
}

// 시드가 0이면 두 컴포넌트가 서로 다른 순서로 재생한다.
TEST(SkeletalMeshGraphNode_ComponentsDifferWithoutASeed) {
    NodeRig rig;
    REQUIRE(rig.ready);
    uint32 orders[2][OrderLength] = {};
    REQUIRE(rig.UseGraph(rig.NewRandomGraph()));
    rig.ReadOrder(orders[0]);
    rig.component = rig.fixture.AddMesh();
    REQUIRE(!rig.component.IsNull() && rig.SetMesh(HeroAsset) && rig.ApplyMesh(HeroAsset) &&
            rig.UseGraph(rig.NewRandomGraph()));
    rig.ReadOrder(orders[1]);
    CHECK(!SameClips(orders[0], orders[1]));
}

// 재생하는 동안 바꾼 시드는 다음에 시작할 때부터 쓴다.
TEST(SkeletalMeshGraphNode_SeedIsReadAtTheStart) {
    uint32 expected[OrderLength] = {};
    uint32 played[OrderLength] = {};
    NodeRig steady;
    REQUIRE(steady.ready && steady.SetSeed(5) && steady.UseGraph(steady.NewRandomGraph()));
    steady.ReadOrder(expected);
    NodeRig changed;
    REQUIRE(changed.ready && changed.SetSeed(5) && changed.UseGraph(changed.NewRandomGraph()) &&
            changed.SetSeed(6));
    changed.ReadOrder(played);
    CHECK(SameClips(expected, played));
    REQUIRE(changed.UseGraph(changed.NewRandomGraph(), OtherGraphAsset));
    changed.ReadOrder(played);
    CHECK(!SameClips(expected, played));
}

} // namespace skeletal_mesh_animation_graph_node_tests_file
} // namespace rocks::test
