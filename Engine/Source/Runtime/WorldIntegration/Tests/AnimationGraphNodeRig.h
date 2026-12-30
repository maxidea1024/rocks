#pragma once

#include "AnimationGraphComponentRig.h"

#include <AnimationGraph/Nodes/AnimationApplyAdditiveProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationApplyAdditiveProperties.h>
#include <AnimationGraph/Nodes/AnimationPlayRandomProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationPlayRandomProperties.h>
#include <AnimationGraph/Nodes/AnimationRandomEntry.generated.h>
#include <AnimationGraph/Nodes/AnimationRandomEntry.h>

#include <Base/InitializerList.h>

// 컴포넌트가 재생하는 그래프에 LOD, 무작위 재생, 동기 그룹이 있는 시험이 함께 쓰는
// 장면이다(Docs/Design/AnimationGraph 17.7, 17.8절).
namespace rocks::test::graph_component_fixture {

inline constexpr uint32 RandomClipCount = 4;
inline constexpr float RandomArmStep = 10.0f;
inline constexpr uint32 OrderLength = 16;
// 시험 메시의 최소 LOD는 1이다. DetailedLod에서만 자세를 더하고 CoarseLod에서는 더하지 않는다.
inline constexpr uint32 LodCount = 3;
inline constexpr int32 DetailedLod = 1;
inline constexpr int32 CoarseLod = 2;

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

} // namespace rocks::test::graph_component_fixture
