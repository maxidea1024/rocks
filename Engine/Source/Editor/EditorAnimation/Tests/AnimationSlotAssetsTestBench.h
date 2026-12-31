#pragma once

#include "AnimationCompositionEditsTestBench.h"

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraph/AnimationGraphModule.h>
#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/Nodes/AnimationSlotNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSlotNodeProperties.h>
#include <AnimationGraphTools/AnimationGraphTypeHooks.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodePropertyWriter.h>

// 슬롯을 쓰는 컴포지션과 애니메이션 그래프를 만드는 장면이다. 쓰는 곳 찾기와 Slot Manager의 시험이
// 함께 쓴다(Docs/Design/AnimationComposition 13.17절).
namespace rocks::editor::animation_slot_assets_test_support {

using namespace animation_composition_edits_test_support;

// 컴포지션 Attack(DefaultSlot과 UpperBody)이 열려 있다. 스켈레톤에는 FaceGroup의 Face도 있다.
struct SlotAssetsBench : CompositionBench {
    SlotAssetsBench() noexcept {
        ready = ready && RegisterAnimationGraphTypes(env.modules).IsOk() &&
                RegisterAnimationGraphTypeHooks(nullptr, assets.hooks, hooks).IsOk();
    }

    // 트랙마다 슬롯 하나인 컴포지션을 만든다.
    bool MakeComposition(StringView path, uint64 id, uint64 skeleton,
                         Span<const StringView> slots) noexcept {
        return Create<AnimationComposition>(path, id) &&
               Change<AnimationComposition>(Asset(id), [&](AnimationComposition& target) noexcept {
                   for (const StringView slot : slots) {
                       AnimationCompositionSlotTrack track(target.slotTracks.GetAllocator());
                       track.slot = N(slot);
                       if (!target.slotTracks.TryPushBack(Move(track))) {
                           return false;
                       }
                   }

                   return Packages()
                       .Registry()
                       .SetReference(Packages().Access(), Asset(id), target.skeleton,
                                     Asset(skeleton))
                       .IsOk();
               });
    }

    bool SaveAndClose(uint64 id) noexcept {
        return Save(id) && Packages().Close(FixedId(id)).IsOk();
    }

    // 슬롯 노드 하나가 하위 그래프에 있는 그래프다. slot이 비면 읽을 수 없는 속성이다.
    bool MakeGraph(StringView path, uint64 id, StringView slot) noexcept {
        Array<uint8> bytes(env.allocator);
        if (slot.IsEmpty()) {
            if (!bytes.TryPushBack(uint8{0xff})) {
                return false;
            }
        } else {
            nodegraph::NodePropertyWriter writer(
                env.allocator, GeneratedType<AnimationSlotNodeProperties>::Schema());
            if (!writer.WriteText("slot", slot)) {
                return false;
            }

            auto written = writer.Finish();
            if (!written) {
                return false;
            }

            bytes = Move(written.Value());
        }

        return Create<AnimationGraph>(path, id) &&
               Change<AnimationGraph>(Asset(id), [&](AnimationGraph& graph) noexcept {
                   Allocator& allocator = graph.document.graphs.GetAllocator();
                   nodegraph::Graph main(allocator);
                   main.id = Guid{1, 1};
                   graph.document.mainGraph = main.id;
                   nodegraph::Graph inner(allocator);
                   inner.id = Guid{1, 2};
                   inner.role = nodegraph::GraphRole::Collapsed;
                   nodegraph::GraphNode node(allocator);
                   node.id = Guid{1, 3};
                   node.type = N(AnimationSlotNodeKey);
                   return node.properties.bytes.TryAppend(bytes.View()) &&
                          inner.nodes.TryPushBack(Move(node)) &&
                          graph.document.graphs.TryPushBack(Move(main)) &&
                          graph.document.graphs.TryPushBack(Move(inner)) &&
                          Packages()
                              .Registry()
                              .SetReference(Packages().Access(), Asset(id), graph.skeleton,
                                            Asset(SkeletonId))
                              .IsOk();
               });
    }
};

} // namespace rocks::editor::animation_slot_assets_test_support
