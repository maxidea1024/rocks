#pragma once

#include "AnimationGraphLogTestSupport.h"
#include "AnimationGraphStateRig.h"

#include <AnimationGraph/Nodes/AnimationCallGraphProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationCallGraphProperties.h>
#include <AnimationGraph/Nodes/AnimationCallParameter.generated.h>
#include <AnimationGraph/Nodes/AnimationCallParameter.h>
#include <AnimationGraph/Nodes/AnimationLayerProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationLayerProperties.h>
#include <WorldIntegration/Components/AnimationLayerChoice.h>

// 컴포넌트의 애니메이션 레이어 시험이 함께 쓰는 장면이다(Docs/Design/AnimationGraph 19.8절).
// World에 에셋 loader가 없으므로 고른 그래프의 자료는 ApplyLoadedAnimationLayer로 넣는다.
namespace rocks::test::graph_component_fixture {

// 레이어에 넣는 그래프의 에셋이다.
inline constexpr AssetId IdleAsset{Guid{0x4752415048000000ull, 11}};
inline constexpr AssetId RifleAsset{Guid{0x4752415048000000ull, 12}};
inline constexpr AssetId SwordAsset{Guid{0x4752415048000000ull, 13}};
inline constexpr AssetId NestAsset{Guid{0x4752415048000000ull, 14}};

inline constexpr StringView Upper = "Upper";
inline constexpr StringView Lower = "Lower";
inline constexpr StringView Inner = "In";
inline constexpr StringView UpperInner = "Upper/In";
inline constexpr float IdleArm = 20.0f;
inline constexpr float RifleArm = 40.0f;
inline constexpr float SwordArm = 60.0f;

// 부르는 노드 하나다.
struct CallNode {
    StringView name;
    MutableGraph graph;
    bool isLayer = true;
    float blendDuration = 0.0f;
    // 안쪽의 Speed를 1로 정한다.
    bool givesSpeed = false;
    // 안쪽의 Style을 빈 이름으로 정한다.
    bool givesStyle = false;
};

struct LayerRig : StateRig {
    explicit LayerRig(WorldKind kind = WorldKind::Game) noexcept : StateRig(kind) {
    }

    // arm을 내내 arm에 두는 그래프다.
    MutableGraph NewArm(float arm, AssetId asset) noexcept {
        MutableGraph graph = NewEmpty(asset);
        if (!graph) {
            return graph;
        }

        TableBuilder t(fixture.allocator);
        CHECK(graph->clips.TryPushBack(NewClip(arm)) &&
              t.tables.references.TryPushBack(
                  AnimationReference{AnimationReferenceKind::Clip, ReferenceId(0)}));
        (void)t.Pose(AnimationOutputNodeKey, {1});
        AddClipNode(t, 0);
        return Link(Move(graph), t);
    }

    // GraphRig::NewGraph에 에셋 id를 준 것이다.
    MutableGraph NewNamed(const GraphSpec& spec, AssetId asset) noexcept {
        MutableGraph graph = NewGraph(spec);
        if (graph) {
            graph->asset = asset;
        }

        return graph;
    }

    // 부르는 노드 하나의 결과를 그대로 내거나, 둘의 결과를 반씩 섞는 그래프다.
    MutableGraph NewCaller(Span<const CallNode> calls, AssetId asset = GraphAsset) noexcept {
        MutableGraph graph = NewEmpty(asset);
        if (!graph || calls.IsEmpty() || calls.Size() > 2) {
            CHECK(false);
            return {};
        }

        TableBuilder t(fixture.allocator);
        (void)t.Pose(AnimationOutputNodeKey, {1});
        if (calls.Size() == 2) {
            (void)t.Pose(AnimationTwoWayBlendNodeKey, {2, 3}, {t.Constant(0.5f)});
        }

        for (const CallNode& call : calls) {
            CHECK(call.graph && AddCalled(*graph, t, call.graph));
            if (call.isLayer) {
                AddCall<AnimationLayerProperties>(
                    t, AnimationLayerNodeKey, call, [&](NodePropertyWriter& writer) noexcept {
                        return writer.WriteFloat("blendDuration", call.blendDuration) &&
                               writer.WriteText("blendProfile", {});
                    });
            } else {
                AddCall<AnimationCallGraphProperties>(
                    t, AnimationCallGraphNodeKey, call,
                    [](NodePropertyWriter&) noexcept { return true; });
            }
        }

        return Link(Move(graph), t);
    }

    MutableGraph NewCaller(const CallNode& call, AssetId asset = GraphAsset) noexcept {
        return NewCaller(Span<const CallNode>(&call, 1), asset);
    }

    // 기본 그래프가 IdleArm인 레이어 Upper 하나인 그래프를 재생한다.
    bool UseUpper(float blendDuration = 0.0f) noexcept {
        return UseGraph(
            NewCaller(CallNode{Upper, NewArm(IdleArm, IdleAsset), true, blendDuration}));
    }

    // --- 고르기 ---

    // asset이 null이면 되돌린다.
    ErrorCode ChooseLayer(StringView layer, AssetId asset) noexcept {
        const auto reference = GraphReference(asset);
        const Name path = layer.IsEmpty() ? Name{} : N(layer);
        ErrorCode error = ErrorCode::OutOfMemory;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(asset.IsNull() ? c.ResetAnimationLayer(path)
                                           : c.SetAnimationLayer(path, reference));
            return true;
        });
        return error;
    }

    ErrorCode ApplyLayer(StringView layer, const GraphData& graph) noexcept {
        const Name path = N(layer);
        ErrorCode error = ErrorCode::OutOfMemory;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.ApplyLoadedAnimationLayer(path, graph->asset, graph));
            return true;
        });
        return error;
    }

    // 고르고 로드한 자료까지 넣는다.
    bool UseLayer(StringView layer, const GraphData& graph) noexcept {
        return graph && ChooseLayer(layer, graph->asset) == ErrorCode::None &&
               ApplyLayer(layer, graph) == ErrorCode::None;
    }

    bool ResetLayer(StringView layer) noexcept {
        return ChooseLayer(layer, AssetId{}) == ErrorCode::None;
    }

    AssetId Chosen(StringView layer) noexcept {
        const Name path = N(layer);
        AssetId chosen;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            chosen = c.AnimationLayer(path);
            return true;
        });
        return chosen;
    }

private:
    MutableGraph NewEmpty(AssetId asset) noexcept {
        auto made = MutableGraph::TryMake(fixture.allocator, fixture.allocator);
        CHECK(made);
        if (!made) {
            return {};
        }

        made.Value()->asset = asset;
        made.Value()->skeleton = SkeletonAsset;
        return Move(made.Value());
    }

    MutableGraph Link(MutableGraph graph, TableBuilder& t) noexcept {
        auto program =
            LinkAnimationProgram(t.tables, EngineAnimationNodes(), assets.names, fixture.allocator);
        CHECK(program);
        if (!program) {
            return {};
        }

        graph->program = Move(program.Value());
        return graph;
    }

    // 같은 에셋을 두 번 부르면 참조는 하나다. 첫 자료를 함께 쓴다.
    static bool AddCalled(AnimationGraphShared& graph, TableBuilder& t,
                          const MutableGraph& called) noexcept {
        for (const SharedPtr<const AnimationGraphData>& added : graph.graphs) {
            if (added->asset == called->asset) {
                return true;
            }
        }

        return graph.graphs.TryPushBack(SharedPtr<const AnimationGraphData>(called, called.Get()))
                   .IsOk() &&
               t.tables.references
                   .TryPushBack(
                       AnimationReference{AnimationReferenceKind::Graph, called->asset.value})
                   .IsOk();
    }

    template <typename T, typename WriteOptions>
    static void AddCall(TableBuilder& t, StringView key, const CallNode& call,
                        WriteOptions writeOptions) noexcept {
        (void)t.Pose(key, {});
        Array<Array<uint8>> records(t.memory);
        const auto give = [&](StringView name, AnimationValueType type,
                              AnimationValueRef value) noexcept {
            CHECK(t.tables.valueInputs.TryPushBack(value));
            ++t.tables.poses.Last().inputs.count;
            CHECK(records.TryPushBack(
                t.Record<AnimationCallParameter>([&](NodePropertyWriter& writer) noexcept {
                    return writer.WriteText("name", name) && writer.WriteEnum("type", type);
                })));
        };
        if (call.givesSpeed) {
            give("Speed", AnimationValueType::Float, t.Constant(1.0f));
        }

        if (call.givesStyle) {
            AnimationProgramConstant style;
            style.type = AnimationValueType::Name;
            CHECK(t.tables.constants.TryPushBack(style));
            give("Style", AnimationValueType::Name,
                 AnimationValueRef::Make(AnimationValueTable::Constant,
                                         static_cast<uint32>(t.tables.constants.Size() - 1)));
        }

        t.Properties<T>([&](NodePropertyWriter& writer) noexcept {
            return writeOptions(writer) && writer.WriteText("name", call.name) &&
                   writer.WriteGuid("graph", call.graph->asset.value) &&
                   writer.WriteTextArray("inputs", {}) &&
                   writer.WriteRecordArray("parameters",
                                           GeneratedType<AnimationCallParameter>::Schema(),
                                           records.View());
        });
    }
};

} // namespace rocks::test::graph_component_fixture
