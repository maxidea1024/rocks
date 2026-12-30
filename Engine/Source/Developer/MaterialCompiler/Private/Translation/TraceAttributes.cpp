#include <Core/Memory/SystemAllocator.h>

#include "Translator.h"

// 입력에 이어진 출력이 속성 집합인지 노드를 lowering하지 않고 판정한다(Docs/Design/Terrain 14.6.1절
// — UE UMaterialExpression::IsResultMaterialAttributes).
namespace rocks::material::detail {

Result<bool> Translator::InputIsAttributes(const nodegraph::GraphNode& consumer,
                                           Name pin) const noexcept {
    // 살필 출력 핀이다. 순환과 갈래 합류에서 같은 출력을 다시 보지 않는다.
    SystemAllocator scratch;
    HashMap<PinKey, bool, PinKeyHash> seen(scratch);
    Array<PinKey> pending(scratch);
    const auto follow = [&](Guid node, Name input) noexcept -> Result<void> {
        const usize* edgeIndex = edges_.Find(PinKey{node, input});
        if (edgeIndex == nullptr) {
            return Result<void>::Success();
        }

        const nodegraph::GraphEdge& edge = graph_->edges[*edgeIndex];
        const PinKey output{edge.fromNode, edge.fromPin};
        if (seen.Contains(output)) {
            return Result<void>::Success();
        }

        if (auto added = seen.Insert(output, true); !added) {
            return Result<void>::Failure(added.Error());
        }

        return pending.TryPushBack(output);
    };
    const auto followKey = [&](Guid node, StringView key) noexcept -> Result<void> {
        auto name = input_.names.TryFind(key);
        if (!name) {
            return name.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                       : Result<void>::Failure(name.Error());
        }

        return follow(node, name.Value());
    };

    if (auto started = follow(consumer.id, pin); !started) {
        return Result<bool>::Failure(started.Error());
    }

    while (!pending.IsEmpty()) {
        const PinKey output = pending[pending.Size() - 1];
        // 원소가 있으므로 실패하지 않는다.
        (void)pending.TryPopBack();
        const nodegraph::GraphNode* node = FindNode(output.node);
        if (node == nullptr) {
            continue;
        }

        const MaterialNodeDefinition* definition = input_.catalog.Find(node->type);
        if (node->enableState == nodegraph::NodeEnableState::Disabled) {
            // 비활성 노드는 통과 쌍의 입력을 넘긴다.
            for (usize index = 0; definition != nullptr && index < definition->passThrough.Size();
                 ++index) {
                const MaterialPassThrough& pair = definition->passThrough[index];
                auto name = input_.names.TryFind(pair.output);
                if (name && name.Value() == output.pin) {
                    if (auto followed = followKey(node->id, pair.input); !followed) {
                        return Result<bool>::Failure(followed.Error());
                    }
                }
            }

            continue;
        }

        if (calls_.Contains(node->id)) {
            // 펼친 호출은 그 출력 사본의 입력으로 넘어간다.
            if (const PinKey* target = callOutputs_.Find(output)) {
                if (auto followed = follow(target->node, target->pin); !followed) {
                    return Result<bool>::Failure(followed.Error());
                }
            }

            continue;
        }

        if (!(rerouteType_ == Name()) && node->type == rerouteType_) {
            if (auto followed = follow(node->id, rerouteIn_); !followed) {
                return Result<bool>::Failure(followed.Error());
            }

            continue;
        }

        if (const usize* declaration = NamedRerouteDeclaration(*node)) {
            if (auto followed = followKey(graph_->nodes[*declaration].id, "Input"); !followed) {
                return Result<bool>::Failure(followed.Error());
            }

            continue;
        }

        if (definition == nullptr) {
            continue;
        }

        nodegraph::PinList dynamicPins(scratch);
        if (definition->dynamicPins != nullptr) {
            const nodegraph::DynamicPinsInput input{input_.document, *graph_, *node, input_.names};
            if (auto computed = definition->dynamicPins(input, dynamicPins); !computed) {
                if (computed.Error() == ErrorCode::OutOfMemory) {
                    return Result<bool>::Failure(computed.Error());
                }

                // 읽지 못하는 속성은 그 노드를 lowering할 때 진단한다.
                dynamicPins.Clear();
            }
        }

        nodegraph::PinTypeId type = nodegraph::UnresolvedPinType;
        for (const MaterialPinDefinition& candidate : definition->pins) {
            auto name = input_.names.TryFind(candidate.key);
            if (candidate.direction == nodegraph::PinDirection::Output && name &&
                name.Value() == output.pin) {
                type = ToPinTypeId(candidate.type);
            }
        }

        for (const nodegraph::PinDescriptor& candidate : dynamicPins.View()) {
            if (candidate.direction == nodegraph::PinDirection::Output &&
                candidate.key == output.pin) {
                type = candidate.type;
            }
        }

        if (type == ToPinTypeId(MaterialPinType::MaterialAttributes)) {
            return Result<bool>::Success(true);
        }

        if (type != ToPinTypeId(MaterialPinType::Any)) {
            continue;
        }

        for (const MaterialPinDefinition& candidate : definition->pins) {
            if (candidate.direction == nodegraph::PinDirection::Input &&
                candidate.type == MaterialPinType::Any) {
                if (auto followed = followKey(node->id, candidate.key); !followed) {
                    return Result<bool>::Failure(followed.Error());
                }
            }
        }

        for (const nodegraph::PinDescriptor& candidate : dynamicPins.View()) {
            if (candidate.direction == nodegraph::PinDirection::Input &&
                candidate.type == ToPinTypeId(MaterialPinType::Any)) {
                if (auto followed = follow(node->id, candidate.key); !followed) {
                    return Result<bool>::Failure(followed.Error());
                }
            }
        }
    }

    return Result<bool>::Success(false);
}

} // namespace rocks::material::detail
