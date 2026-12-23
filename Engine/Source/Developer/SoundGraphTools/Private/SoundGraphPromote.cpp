#include "SoundGraphMemberNames.h"
#include "SoundGraphNodePlacement.h"
#include "SoundPatchPinDefault.h"
#include "SoundValueRecord.h"

#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphPinValue.h>
#include <NodeGraph/GraphSchema.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <NodeGraph/UniqueNodeName.h>
#include <NodeGraphTools/GraphActions.h>
#include <SoundGraph/SoundGraphRecords.generated.h>
#include <SoundGraphTools/SoundGraphPromote.h>

// 핀 올리기다(Docs/Design/AudioSystem 3.60a.8절).
namespace rocks::soundgraph {

namespace {

// 원래 노드에서 새 노드까지의 거리다(UE DisplayStyle::NodeLayout DefaultOffsetX 300 — 출력은 두
// 배, 여럿이면 DefaultOffsetY 120의 절반씩 아래로).
constexpr float InputOffsetX = -300.0f;
constexpr float OutputOffsetX = 600.0f;
constexpr float NextOffsetY = 60.0f;

SoundDocumentRole RoleOf(SoundGraphPromotion promotion,
                         nodegraph::PinDirection direction) noexcept {
    switch (promotion) {
    case SoundGraphPromotion::Input:
        return SoundDocumentRole::Input;
    case SoundGraphPromotion::Output:
        return SoundDocumentRole::ValueOutput;
    case SoundGraphPromotion::DeferredVariable:
        return SoundDocumentRole::VariableGetDelayed;
    default:
        return direction == nodegraph::PinDirection::Input ? SoundDocumentRole::VariableGet
                                                           : SoundDocumentRole::VariableSet;
    }
}

bool TakesDirection(SoundGraphPromotion promotion, nodegraph::PinDirection direction) noexcept {
    const bool input = direction == nodegraph::PinDirection::Input;
    return promotion == SoundGraphPromotion::Variable ||
           (promotion == SoundGraphPromotion::Output ? !input : input);
}

// pin을 promotion으로 올려 만들 노드 종류다. 올릴 수 없으면 null이다.
const SoundDocumentNodeType* FindPromotedType(const SoundGraphMemberEditContext& context,
                                              const SoundGraphPin& pin,
                                              nodegraph::PinDirection direction,
                                              SoundGraphPromotion promotion) noexcept {
    return TakesDirection(promotion, direction) &&
                   !IsSourceOnlySoundPin(context, *pin.node, pin.name)
               ? FindSoundRoleType(RoleOf(promotion, direction), pin.value, context.patch)
               : nullptr;
}

// 저장 값이 없는 핀이 쓰는 값을 value에 채운다. 런타임 노드는 설명의 기본값, Patch 노드는 Patch
// 기본값의 사본이다.
Result<void> ReadUnsetValue(const SoundGraphMemberEditContext& context, Guid graph,
                            const SoundGraphPin& pin, SoundPinValue& value) noexcept {
    const SoundDocumentNodeType* type = context.catalog.Find(pin.node->type);
    if (type != nullptr && type->role == SoundDocumentRole::Patch) {
        auto record = FindPatchPinDefault(*pin.node, pin.name, context.allocator);
        if (!record || record.Value().IsEmpty()) {
            return record ? Result<void>::Success() : Result<void>::Failure(record.Error());
        }

        return LoadSoundRecord(context.registry, context.access, context.allocator, record.Value(),
                               value);
    }

    const nodegraph::GraphSchema* schema =
        context.view.Registry().FindSchema(context.view.Document().domain);
    if (schema == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const nodegraph::PinDescriptor descriptor =
        nodegraph::InputPin(pin.key, static_cast<nodegraph::PinTypeId>(pin.value), pin.name);
    nodegraph::GraphPinValueQuery query;
    query.view = &context.view;
    query.graph = graph;
    query.node = pin.node;
    query.pin = pin.key;
    query.descriptor = &descriptor;
    query.type = descriptor.type;
    query.allocator = &context.allocator;
    nodegraph::GraphPinValueInfo info;
    if (auto described = schema->DescribePinValue(query, info); !described) {
        return described;
    }

    // 핀에 직접 넣을 때와 같은 변환이다.
    Array<uint8> record(context.allocator);
    nodegraph::GraphPinValueReject reject;
    if (info.kind == nodegraph::GraphPinValueKind::None) {
        // 배열의 설명 기본값은 늘 비었다.
        return Result<void>::Success();
    }

    if (auto encoded = schema->EncodePinValue(query, info.defaultValue, record, reject); !encoded) {
        return encoded;
    }

    return LoadSoundRecord(context.registry, context.access, context.allocator, record.View(),
                           value);
}

// 입력 핀이 이어지지 않았을 때 쓰는 값이다(출력 핀은 부르지 않는다).
Result<void> ReadPinValue(const SoundGraphMemberEditContext& context, Guid graph,
                          const SoundGraphPin& pin, SoundPinValue& value) noexcept {
    const nodegraph::PinValueEntry* stored = nodegraph::FindInputDefault(*pin.node, pin.key);
    return stored != nullptr ? LoadSoundRecord(context.registry, context.access, context.allocator,
                                               stored->value.bytes.View(), value)
                             : ReadUnsetValue(context, graph, pin, value);
}

// 새 노드의 속성이다. given이 있으면 핀 값 대신 쓴다. 출력 핀을 변수로 올리면 처음 값은 비어 있다.
Result<Array<uint8>> MakeProperties(const SoundGraphMemberEditContext& context, Guid graph,
                                    const SoundGraphPin& pin, nodegraph::PinDirection direction,
                                    SoundDocumentRole role, StringView name,
                                    SoundPinValue* given) noexcept {
    if (role == SoundDocumentRole::ValueOutput) {
        SoundGraphOutputProperties properties(context.registry.ObjectAllocator());
        if (auto named = properties.name.TryAssign(name); !named) {
            return Result<Array<uint8>>::Failure(named.Error());
        }

        return SaveSoundRecord(context.registry, context.access, context.allocator, properties);
    }

    SoundPinValue value(context.registry.ObjectAllocator());
    if (given == nullptr && direction == nodegraph::PinDirection::Input) {
        if (auto read = ReadPinValue(context, graph, pin, value); !read) {
            return Result<Array<uint8>>::Failure(read.Error());
        }
    }

    SoundPinValue& used = given != nullptr ? *given : value;
    return role == SoundDocumentRole::Input
               ? SaveNamedSoundValue<SoundGraphInputProperties>(
                     context.registry, context.access, context.allocator, pin.value, name, used)
               : SaveNamedSoundValue<SoundVariableProperties>(
                     context.registry, context.access, context.allocator, pin.value, name, used);
}

// 한 번의 올리기다. 이름은 문서와 앞에서 만든 노드를 함께 피한다.
class Promoter {
public:
    Promoter(const SoundGraphMemberEditContext& context, Guid graph,
             const nodegraph::GraphDocumentLayout& layout, nodegraph::GraphIdSource& ids,
             nodegraph::GraphCommandList& list) noexcept
        : context_(context), graph_(graph), layout_(layout), ids_(ids), list_(list),
          names_(context.allocator) {
    }

    Result<void> Begin(SoundNameScope scope) noexcept {
        return CollectUnavailableSoundNames(context_.view.Document(), context_.catalog, scope,
                                            context_.patch, context_.allocator, names_);
    }

    // pins(같은 이름·타입)를 새 노드 하나에 잇는다. 기본값과 자리는 첫 핀의 것이다.
    Result<Guid> Add(Span<const SoundGraphPin> pins, nodegraph::PinDirection direction,
                     const SoundDocumentNodeType& type, Vec2 offset,
                     SoundPinValue* value = nullptr) noexcept {
        const SoundGraphPin& first = pins[0];
        const StringView base = first.name.IsEmpty() ? SoundMemberBaseName(type.role) : first.name;
        StringBuilder<> name(context_.allocator);
        if (auto made = nodegraph::MakeUniqueNodeName(names_.View(), base, name); !made) {
            return Result<Guid>::Failure(made.Error());
        }

        auto properties =
            MakeProperties(context_, graph_, first, direction, type.role, name.View(), value);
        if (!properties) {
            return Result<Guid>::Failure(properties.Error());
        }

        auto key = context_.catalog.FindName(type);
        if (!key) {
            return Result<Guid>::Failure(key.Error());
        }

        Array<nodegraph::GraphMenuPin> from(context_.allocator);
        for (const SoundGraphPin& pin : pins) {
            if (auto pushed = from.TryPushBack(
                    nodegraph::GraphMenuPin{nodegraph::PinRef{pin.node->id, pin.key}, direction});
                !pushed) {
                return Result<Guid>::Failure(pushed.Error());
            }
        }

        const nodegraph::NodeLayout* beside =
            nodegraph::FindNodeLayout(layout_, graph_, first.node->id);
        const Vec2 origin = beside != nullptr ? beside->position : Vec2{};
        nodegraph::GraphMenuQuery query;
        query.view = &context_.view;
        query.layout = &layout_;
        query.graph = graph_;
        query.position = {origin.x + offset.x, origin.y + offset.y};
        query.fromPins = from.View();
        auto placed = nodegraph::BuildPlaceNodeCommands(
            query, key.Value(), properties.Value().View(), ids_, context_.allocator, list_);
        if (!placed) {
            return placed;
        }

        if (auto added = AddSoundName(context_.allocator, name.View(), names_); !added) {
            return Result<Guid>::Failure(added.Error());
        }

        return placed;
    }

private:
    const SoundGraphMemberEditContext& context_;
    Guid graph_;
    const nodegraph::GraphDocumentLayout& layout_;
    nodegraph::GraphIdSource& ids_;
    nodegraph::GraphCommandList& list_;
    Array<String> names_;
};

// node의 이어지지 않았고 입력으로 올릴 수 있는 입력 핀을 out 끝에 더한다.
Result<void> CollectPromotable(const SoundGraphMemberEditContext& context,
                               const nodegraph::Graph& graph, const nodegraph::GraphNode& node,
                               Array<SoundGraphPin>& out) noexcept {
    nodegraph::PinList pins(context.allocator);
    if (auto collected = context.view.CollectPins(graph, node, pins); !collected) {
        // 핀을 모르는 노드(없어진 종류)는 올릴 것이 없다.
        return collected.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                        : Result<void>::Failure(collected.Error());
    }

    for (const nodegraph::PinDescriptor& pin : pins.View()) {
        if (pin.direction != nodegraph::PinDirection::Input || pin.type >= SoundPinTypeCount ||
            IsSoundPinConnected(context.view, graph, node, pin.key) ||
            IsSourceOnlySoundPin(context, node, pin.displayName) ||
            FindSoundRoleType(SoundDocumentRole::Input, static_cast<SoundPinType>(pin.type),
                              context.patch) == nullptr) {
            continue;
        }

        if (auto pushed = out.TryPushBack(SoundGraphPin{&graph, &node, pin.key, pin.displayName,
                                                        static_cast<SoundPinType>(pin.type)});
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 목록 앞의 같은 노드 핀 묶음 수다. 새 노드를 그 노드 아래로 차례로 놓는다.
usize CountPlacedBeside(const Array<Guid>& placed, Guid node) noexcept {
    usize count = 0;
    for (const Guid& each : placed) {
        count += each == node ? 1 : 0;
    }

    return count;
}

} // namespace

Result<bool> CanPromoteSoundGraphPin(const SoundGraphMemberEditContext& context,
                                     const SoundGraphPinRef& pin,
                                     SoundGraphPromotion promotion) noexcept {
    SoundGraphPin found;
    auto exists = FindSoundGraphPin(context, pin, found);
    if (!exists || !exists.Value()) {
        return exists;
    }

    return Result<bool>::Success(FindPromotedType(context, found, pin.direction, promotion) !=
                                 nullptr);
}

Result<Guid> PromoteSoundGraphPin(const SoundGraphMemberEditContext& context,
                                  const SoundGraphPinRef& pin, SoundGraphPromotion promotion,
                                  const nodegraph::GraphDocumentLayout& layout,
                                  nodegraph::GraphIdSource& ids, nodegraph::GraphCommandList& list,
                                  SoundPinValue* value) noexcept {
    SoundGraphPin found;
    auto exists = FindSoundGraphPin(context, pin, found);
    if (!exists) {
        return Result<Guid>::Failure(exists.Error());
    }

    const SoundDocumentNodeType* type =
        exists.Value() ? FindPromotedType(context, found, pin.direction, promotion) : nullptr;
    if (type == nullptr) {
        return Result<Guid>::Failure(ErrorCode::InvalidArgument);
    }

    Promoter promoter(context, pin.graph, layout, ids, list);
    if (auto begun = promoter.Begin(SoundNameScopeOf(type->role)); !begun) {
        return Result<Guid>::Failure(begun.Error());
    }

    const bool input = pin.direction == nodegraph::PinDirection::Input;
    return promoter.Add(Span<const SoundGraphPin>(&found, 1), pin.direction, *type,
                        {input ? InputOffsetX : OutputOffsetX, 0.0f}, input ? value : nullptr);
}

Result<uint32> CountPromotableSoundGraphNodes(const SoundGraphMemberEditContext& context,
                                              Guid graph, Span<const Guid> nodes) noexcept {
    const nodegraph::Graph* found = context.view.FindGraph(graph);
    uint32 count = 0;
    for (usize at = 0; found != nullptr && at < nodes.Size(); ++at) {
        const nodegraph::GraphNode* node = context.view.FindNode(*found, nodes[at]);
        Array<SoundGraphPin> pins(context.allocator);
        if (node != nullptr) {
            if (auto collected = CollectPromotable(context, *found, *node, pins); !collected) {
                return Result<uint32>::Failure(collected.Error());
            }
        }

        count += pins.IsEmpty() ? 0 : 1;
    }

    return Result<uint32>::Success(count);
}

Result<void> PromoteSoundGraphInputs(const SoundGraphMemberEditContext& context, Guid graph,
                                     Span<const Guid> nodes, bool shared,
                                     const nodegraph::GraphDocumentLayout& layout,
                                     nodegraph::GraphIdSource& ids,
                                     nodegraph::GraphCommandList& list,
                                     Array<Guid>& created) noexcept {
    const nodegraph::Graph* found = context.view.FindGraph(graph);
    if (found == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<SoundGraphPin> pins(context.allocator);
    for (const Guid& id : nodes) {
        if (const nodegraph::GraphNode* node = context.view.FindNode(*found, id)) {
            if (auto collected = CollectPromotable(context, *found, *node, pins); !collected) {
                return collected;
            }
        }
    }

    Promoter promoter(context, graph, layout, ids, list);
    if (auto begun = promoter.Begin(SoundNameScope::Interface); !begun) {
        return begun;
    }

    // 만든 노드마다 그 옆의 원래 노드다.
    Array<Guid> placed(context.allocator);
    Array<SoundGraphPin> group(context.allocator);
    for (usize at = 0; at < pins.Size(); ++at) {
        const SoundGraphPin& first = pins[at];
        const auto same = [&first](const SoundGraphPin& pin) noexcept {
            return pin.key == first.key && pin.value == first.value;
        };
        bool earlier = false;
        for (usize before = 0; shared && before < at && !earlier; ++before) {
            earlier = same(pins[before]);
        }

        if (earlier) {
            continue;
        }

        group.Clear();
        for (usize later = at; later < pins.Size(); ++later) {
            if (later == at || (shared && same(pins[later]))) {
                if (auto pushed = group.TryPushBack(pins[later]); !pushed) {
                    return pushed;
                }
            }
        }

        const auto row = static_cast<float>(CountPlacedBeside(placed, first.node->id));
        auto made =
            promoter.Add(group.View(), nodegraph::PinDirection::Input,
                         *FindSoundRoleType(SoundDocumentRole::Input, first.value, context.patch),
                         {InputOffsetX, row * NextOffsetY});
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto pushed = placed.TryPushBack(first.node->id); !pushed) {
            return pushed;
        }

        if (auto pushed = created.TryPushBack(made.Value()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::soundgraph
