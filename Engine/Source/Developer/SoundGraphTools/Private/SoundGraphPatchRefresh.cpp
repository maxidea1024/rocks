#include "SoundPatchPinDefault.h"
#include "SoundValueRecord.h"

#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <SoundGraph/SoundGraphRecords.generated.h>
#include <SoundGraphTools/SoundGraphEditTools.h>
#include <SoundGraphTools/SoundGraphNodeEdits.h>

// Patch 호출 노드의 핀 사본을 Patch의 실제 interface로 맞춘다(Docs/Design/AudioSystem 3.57.46절
// f9b3·3.60a.9절).
namespace rocks::soundgraph {

namespace {

// 호출 노드가 부르는 Patch id다(속성을 읽을 수 없으면 0 — OOM은 오류).
Result<Guid> ReadPatchId(const nodegraph::GraphNode& node, Allocator& allocator) noexcept {
    auto reader = nodegraph::NodePropertyReader::Open(
        allocator, node.properties.bytes.View(), GeneratedType<SoundPatchProperties>::Schema());
    auto patch =
        reader ? reader.Value().ReadGuid("patch", Guid{}) : Result<Guid>::Failure(reader.Error());
    if (!patch) {
        return patch.Error() == ErrorCode::OutOfMemory ? Result<Guid>::Failure(patch.Error())
                                                       : Result<Guid>::Success(Guid{});
    }

    return patch;
}

// interface 핀의 호출 노드 핀 방향이다.
nodegraph::PinDirection PatchPinDirection(const SoundPatchInterfacePin& pin) noexcept {
    return pin.output ? nodegraph::PinDirection::Output : nodegraph::PinDirection::Input;
}

// 지금 핀 목록(사본 순서)이 interface와 키·방향·타입이 차례로 같은가.
bool SamePatchPins(const nodegraph::PinList& current,
                   Span<const SoundPatchInterfacePin> pins) noexcept {
    if (current.Size() != pins.Size()) {
        return false;
    }

    for (usize index = 0; index < pins.Size(); ++index) {
        const nodegraph::PinDescriptor& pin = current.View()[index];
        if (!(pin.key == pins[index].key) || pin.direction != PatchPinDirection(pins[index]) ||
            pin.type != static_cast<nodegraph::PinTypeId>(pins[index].type)) {
            return false;
        }
    }

    return true;
}

// 사본 입력의 기본값이 defaults(interface 순서)와 같은가(핀은 이미 같다 — SamePatchPins). 읽을 수
// 없는 사본은 다르다. 오류: 할당 실패.
Result<bool> SamePatchDefaults(const nodegraph::GraphNode& node, Span<const Array<uint8>> defaults,
                               Allocator& allocator) noexcept {
    const auto differs = [](ErrorCode error) noexcept {
        return error == ErrorCode::OutOfMemory ? Result<bool>::Failure(error)
                                               : Result<bool>::Success(false);
    };
    auto reader = nodegraph::NodePropertyReader::Open(
        allocator, node.properties.bytes.View(), GeneratedType<SoundPatchProperties>::Schema());
    if (!reader) {
        return differs(reader.Error());
    }

    auto copies = reader.Value().OpenStructArray("inputs", GeneratedType<SoundPatchPin>::Schema());
    if (!copies) {
        return differs(copies.Error());
    }

    // interface 순서는 입력이 먼저다.
    for (usize at = 0; at < copies.Value().Count() && at < defaults.Size(); ++at) {
        auto copy = copies.Value().Element(at);
        if (!copy) {
            return differs(copy.Error());
        }

        auto bytes = copy.Value().ReadBytes("defaultValue");
        if (!bytes) {
            return differs(bytes.Error());
        }

        if (!SameSoundRecord(bytes.Value(), defaults[at].View())) {
            return Result<bool>::Success(false);
        }
    }

    return Result<bool>::Success(true);
}

// Refresh 정리 명령(개정 155): 키는 같고 방향·타입이 바뀐 지금 핀의 간선(입력이면 기본값도)과, 새
// 핀과 방향·마지막 타입이 다른 같은 키 고아 핀을 뺀다 — Reconcile이 list를 거부하거나 다른 타입
// 기본값이 남지 않게.
Result<void> AddRefreshCleanup(const nodegraph::GraphReadView& view, const nodegraph::Graph& graph,
                               const nodegraph::GraphNode& node, const nodegraph::PinList& current,
                               Span<const SoundPatchInterfacePin> pins, Allocator& allocator,
                               nodegraph::GraphCommandList& list) noexcept {
    Array<nodegraph::GraphEdge> outgoing(allocator);
    for (const SoundPatchInterfacePin& next : pins) {
        const nodegraph::PinDirection direction = PatchPinDirection(next);
        const auto type = static_cast<nodegraph::PinTypeId>(next.type);
        const nodegraph::PinDescriptor* pin = current.Find(next.key);
        if (pin != nullptr && (pin->direction != direction || pin->type != type)) {
            if (pin->direction == nodegraph::PinDirection::Input) {
                for (const nodegraph::GraphEdge& edge : view.EdgesInto(graph, node.id)) {
                    if (edge.toPin == next.key) {
                        if (auto cut = list.Disconnect(graph.id, edge); !cut) {
                            return cut;
                        }
                    }
                }

                for (const nodegraph::PinValueEntry& entry : node.inputDefaults) {
                    if (entry.pin == next.key) {
                        if (auto reset = list.ResetInputDefault(graph.id, node.id, next.key);
                            !reset) {
                            return reset;
                        }
                    }
                }
            } else {
                if (auto collected = view.CollectEdgesFrom(graph, node.id, next.key, outgoing);
                    !collected) {
                    return collected;
                }

                for (const nodegraph::GraphEdge& edge : outgoing) {
                    if (auto cut = list.Disconnect(graph.id, edge); !cut) {
                        return cut;
                    }
                }
            }
        }

        for (const nodegraph::RetainedPin& retained : node.retainedPins) {
            if (retained.key == next.key &&
                (retained.direction != direction || retained.lastType != type)) {
                if (auto removed = list.RemoveRetainedPin(graph.id, node.id, next.key); !removed) {
                    return removed;
                }
            }
        }
    }

    return Result<void>::Success();
}

// Patch 노드 하나의 사본을 다시 쓴다. 임시 배열을 노드마다 다시 쓴다.
class PatchNodeRewriter {
public:
    struct Sources {
        const nodegraph::GraphReadView& view;
        const SoundGraphCatalog& catalog;
        NamePool& names;
        ObjectRegistry& registry;
        const ObjectAccessContext& access;
        Allocator& allocator;
    };

    explicit PatchNodeRewriter(const Sources& sources) noexcept
        : sources_(sources), pins_(sources.allocator), problems_(sources.allocator),
          defaults_(sources.allocator), current_(sources.allocator) {
    }

    // source의 interface를 읽는다. 문제가 있어 쓸 수 없으면 거짓이다. 오류: 모으기, Record 저장,
    // 할당 실패.
    Result<bool> ReadInterface(const nodegraph::GraphDocument& source) noexcept {
        auto collected = CollectSoundGraphPatchInterface(source, sources_.catalog, sources_.names,
                                                         sources_.allocator, pins_, problems_);
        if (!collected && collected.Error() != ErrorCode::InvalidArgument) {
            return Result<bool>::Failure(collected.Error());
        }

        if (!collected || !problems_.IsEmpty()) {
            return Result<bool>::Success(false);
        }

        auto copied = CollectPatchPinDefaults(pins_.View(), sources_.registry, sources_.access,
                                              sources_.allocator, defaults_);
        return copied ? Result<bool>::Success(true) : Result<bool>::Failure(copied.Error());
    }

    // node의 사본이 읽은 interface와 같은지다. Rewrite보다 먼저 부른다. 같음은 뜻으로 본다: 지금
    // 핀(사본 순서)이 interface와 같으면 그대로다(다른 writer의 byte 차이로 갱신·undo 항목을 만들지
    // 않는다). 핀을 만들 수 없는 사본은 다르다. 오류: 할당 실패.
    Result<bool> IsCurrent(const nodegraph::Graph& graph,
                           const nodegraph::GraphNode& node) noexcept {
        current_.Clear();
        auto listed = sources_.view.CollectPins(graph, node, current_);
        if (!listed) {
            current_.Clear();
            return listed.Error() == ErrorCode::OutOfMemory ? Result<bool>::Failure(listed.Error())
                                                            : Result<bool>::Success(false);
        }

        return SamePatchPins(current_, pins_.View())
                   ? SamePatchDefaults(node, defaults_.View(), sources_.allocator)
                   : Result<bool>::Success(false);
    }

    // 정리 명령을 list에 더하고 patch를 부르는 새 속성을 돌려준다.
    Result<Array<uint8>> Rewrite(const nodegraph::Graph& graph, const nodegraph::GraphNode& node,
                                 Guid patch, nodegraph::GraphCommandList& list) noexcept {
        if (auto cleaned = AddRefreshCleanup(sources_.view, graph, node, current_, pins_.View(),
                                             sources_.allocator, list);
            !cleaned) {
            return Result<Array<uint8>>::Failure(cleaned.Error());
        }

        return SavePatchCallProperties(patch, pins_.View(), defaults_.View(), sources_.registry,
                                       sources_.access, sources_.allocator);
    }

private:
    Sources sources_;
    Array<SoundPatchInterfacePin> pins_;
    Array<SoundPatchInterfaceProblem> problems_;
    Array<Array<uint8>> defaults_;
    nodegraph::PinList current_;
};

} // namespace

Result<bool> ReadSoundPatchNode(const nodegraph::GraphNode& node, const SoundGraphCatalog& catalog,
                                Allocator& allocator, Guid& patch) noexcept {
    patch = Guid{};
    const SoundDocumentNodeType* type = catalog.Find(node.type);
    if (type == nullptr || type->role != SoundDocumentRole::Patch) {
        return Result<bool>::Success(false);
    }

    auto called = ReadPatchId(node, allocator);
    if (!called) {
        return Result<bool>::Failure(called.Error());
    }

    patch = called.Value();
    return Result<bool>::Success(true);
}

Result<void> RefreshSoundGraphPatchNodes(const nodegraph::GraphReadView& view,
                                         const SoundGraphPatchProvider& provider,
                                         const SoundGraphCatalog& catalog, NamePool& names,
                                         ObjectRegistry& registry,
                                         const ObjectAccessContext& access, Allocator& allocator,
                                         nodegraph::GraphCommandList& list,
                                         SoundPatchRefreshResult& result) noexcept {
    result = SoundPatchRefreshResult{};
    auto patchName = names.TryIntern(SoundPatchNodeTypeName);
    if (!patchName) {
        return Result<void>::Failure(patchName.Error());
    }

    PatchNodeRewriter rewriter({.view = view,
                                .catalog = catalog,
                                .names = names,
                                .registry = registry,
                                .access = access,
                                .allocator = allocator});
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.type != patchName.Value()) {
                continue;
            }

            auto patch = ReadPatchId(node, allocator);
            if (!patch) {
                return Result<void>::Failure(patch.Error());
            }

            const SoundGraphPatchSource* source =
                patch.Value() != Guid{} ? provider.Find(patch.Value()) : nullptr;
            if (source == nullptr || source->document == nullptr) {
                ++result.missing;
                continue;
            }

            auto usable = rewriter.ReadInterface(*source->document);
            if (!usable) {
                return Result<void>::Failure(usable.Error());
            }

            if (!usable.Value()) {
                ++result.skipped;
                continue;
            }

            auto same = rewriter.IsCurrent(graph, node);
            if (!same) {
                return Result<void>::Failure(same.Error());
            }

            if (same.Value()) {
                ++result.unchanged;
                continue;
            }

            auto properties = rewriter.Rewrite(graph, node, patch.Value(), list);
            if (!properties) {
                return Result<void>::Failure(properties.Error());
            }

            if (auto set = list.SetNodeProperties(graph.id, node.id, properties.Value().View());
                !set) {
                return set;
            }

            ++result.updated;
        }
    }

    return Result<void>::Success();
}

Result<Array<uint8>> ChangeSoundGraphPatch(const SoundGraphMemberEditContext& context, Guid graph,
                                           Guid node, Guid patch,
                                           const SoundGraphPatchProvider& provider,
                                           nodegraph::GraphCommandList& list) noexcept {
    using Changed = Result<Array<uint8>>;
    const nodegraph::Graph* owner = context.view.FindGraph(graph);
    const nodegraph::GraphNode* call =
        owner != nullptr ? context.view.FindNode(*owner, node) : nullptr;
    const SoundDocumentNodeType* type =
        call != nullptr ? context.catalog.Find(call->type) : nullptr;
    if (type == nullptr || type->role != SoundDocumentRole::Patch) {
        return Changed::Failure(ErrorCode::NotFound);
    }

    PatchNodeRewriter rewriter({.view = context.view,
                                .catalog = context.catalog,
                                .names = context.view.Registry().Names(),
                                .registry = context.registry,
                                .access = context.access,
                                .allocator = context.allocator});
    if (patch != Guid{}) {
        const SoundGraphPatchSource* source = provider.Find(patch);
        if (source == nullptr || source->document == nullptr) {
            return Changed::Failure(ErrorCode::NotFound);
        }

        auto usable = rewriter.ReadInterface(*source->document);
        if (!usable || !usable.Value()) {
            return Changed::Failure(usable ? ErrorCode::InvalidArgument : usable.Error());
        }
    }

    // 지금 핀을 읽는다(정리 명령이 쓴다).
    if (auto same = rewriter.IsCurrent(*owner, *call); !same) {
        return Changed::Failure(same.Error());
    }

    return rewriter.Rewrite(*owner, *call, patch, list);
}

} // namespace rocks::soundgraph
