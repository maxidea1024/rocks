#include <SoundGraphTools/SoundGraphEditTools.h>

#include <Audio/AudioFormat.h>
#include <Core/Optional.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeDescriptor.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/StructRecord.h>
#include <SoundGraph/SoundGraphRecords.generated.h>
#include <SoundGraph/SoundGraphRecords.h>
#include <SoundGraphTools/SoundDocumentNodeType.h>

namespace rocks::soundgraph {

namespace {

// 노드 한쪽의 형식 채널 핀이다(채널 번호 순).
struct FormatSide {
    audio::ChannelLayout layout = audio::ChannelLayout::Mono;
    Name pins[audio::MaxOutputChannels];
};

// 채널 수의 형식이다(1·2·4·6·8 밖은 거짓).
bool LayoutOfCount(uint32 count, audio::ChannelLayout& layout) noexcept {
    constexpr audio::ChannelLayout Layouts[] = {
        audio::ChannelLayout::Mono, audio::ChannelLayout::Stereo, audio::ChannelLayout::Quad,
        audio::ChannelLayout::Surround51, audio::ChannelLayout::Surround71};
    for (const audio::ChannelLayout candidate : Layouts) {
        if (audio::ChannelCount(candidate) == count) {
            layout = candidate;
            return true;
        }
    }

    return false;
}

// 결합의 스피커 위치다(UE 결합 표 — Mono 채널은 Front Left에 묶인다).
audio::AudioChannel BindingSpeaker(audio::ChannelLayout layout, uint32 index) noexcept {
    return layout == audio::ChannelLayout::Mono ? audio::AudioChannel::FrontLeft
                                                : audio::ChannelAt(layout, index);
}

// node의 형식 쪽(output이면 보내는 쪽)을 side에 채운다. 형식이 없으면 성공 거짓이다.
Result<bool> ReadFormatSide(const nodegraph::GraphReadView& view, const nodegraph::Graph& graph,
                            const nodegraph::GraphNode& node, const SoundGraphCatalog& catalog,
                            NamePool& names, Allocator& allocator, bool output,
                            FormatSide& side) noexcept {
    const SoundDocumentNodeType* type = catalog.Find(node.type);
    if (type == nullptr) {
        return Result<bool>::Success(false);
    }

    const bool fixed = output ? type->role == SoundDocumentRole::InputFormat
                              : type->role == SoundDocumentRole::Output;
    const StringView* names_ = output ? SoundInputChannelPinNames : SoundOutputChannelPinNames;
    if (fixed) {
        side.layout = type->format;
        for (uint32 channel = 0; channel < audio::ChannelCount(side.layout); ++channel) {
            auto key = names.TryIntern(names_[channel]);
            if (!key) {
                return Result<bool>::Failure(key.Error());
            }

            side.pins[channel] = key.Value();
        }

        return Result<bool>::Success(true);
    }

    if (type->role != SoundDocumentRole::Patch) {
        return Result<bool>::Success(false);
    }

    // Patch 호출 노드: 출력 형식은 `Out i`, 입력 형식은 `In i` Audio 핀이다(interface 사본).
    const StringView* callNames = output ? SoundOutputChannelPinNames : SoundInputChannelPinNames;
    const nodegraph::PinDirection direction =
        output ? nodegraph::PinDirection::Output : nodegraph::PinDirection::Input;
    nodegraph::PinList pins(allocator);
    if (auto collected = view.CollectPins(graph, node, pins); !collected) {
        return Result<bool>::Failure(collected.Error());
    }

    uint32 count = 0;
    for (; count < audio::MaxOutputChannels; ++count) {
        auto key = names.TryIntern(callNames[count]);
        if (!key) {
            return Result<bool>::Failure(key.Error());
        }

        const nodegraph::PinDescriptor* pin = pins.Find(key.Value());
        if (pin == nullptr || pin->direction != direction ||
            pin->type != static_cast<nodegraph::PinTypeId>(SoundPinType::Audio)) {
            break;
        }

        side.pins[count] = key.Value();
    }

    return Result<bool>::Success(LayoutOfCount(count, side.layout));
}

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

// interface 핀 목록에서 사본 속성(patch, inputs·outputs — interface 순서)을 채운다.
Result<void> FillPatchProperties(Span<const SoundPatchInterfacePin> pins, Allocator& objects,
                                 SoundPatchProperties& properties) noexcept {
    for (const SoundPatchInterfacePin& pin : pins) {
        SoundPatchPin copy(objects);
        copy.type = static_cast<int32>(pin.type);
        if (auto assigned = copy.name.TryAssign(pin.name); !assigned) {
            return assigned;
        }

        Array<SoundPatchPin>& out = pin.output ? properties.outputs : properties.inputs;
        if (auto pushed = out.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<uint32> ConnectSoundGraphFormats(const nodegraph::GraphReadView& view, Guid graph, Guid from,
                                        Guid to, const SoundGraphCatalog& catalog, NamePool& names,
                                        Allocator& allocator,
                                        nodegraph::GraphCommandList& list) noexcept {
    const nodegraph::Graph* found = view.FindGraph(graph);
    const nodegraph::GraphNode* fromNode = found != nullptr ? view.FindNode(*found, from) : nullptr;
    const nodegraph::GraphNode* toNode = found != nullptr ? view.FindNode(*found, to) : nullptr;
    if (fromNode == nullptr || toNode == nullptr) {
        return Result<uint32>::Failure(ErrorCode::NotFound);
    }

    FormatSide sender;
    FormatSide receiver;
    auto sent = ReadFormatSide(view, *found, *fromNode, catalog, names, allocator, true, sender);
    if (!sent) {
        return Result<uint32>::Failure(sent.Error());
    }

    auto received =
        ReadFormatSide(view, *found, *toNode, catalog, names, allocator, false, receiver);
    if (!received) {
        return Result<uint32>::Failure(received.Error());
    }

    if (!sent.Value() || !received.Value()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    const Span<const nodegraph::GraphEdge> existing = view.EdgesInto(*found, to);
    uint32 added = 0;
    for (uint32 channel = 0; channel < audio::ChannelCount(receiver.layout); ++channel) {
        const audio::AudioChannel speaker = BindingSpeaker(receiver.layout, channel);
        uint32 source = audio::MaxOutputChannels;
        for (uint32 at = 0;
             at < audio::ChannelCount(sender.layout) && source == audio::MaxOutputChannels; ++at) {
            source = BindingSpeaker(sender.layout, at) == speaker ? at : source;
        }

        if (source == audio::MaxOutputChannels) {
            continue;
        }

        nodegraph::GraphEdge edge;
        edge.fromNode = from;
        edge.fromPin = sender.pins[source];
        edge.toNode = to;
        edge.toPin = receiver.pins[channel];
        bool present = false;
        for (const nodegraph::GraphEdge& current : existing) {
            present = present || (current.toPin == edge.toPin && current.fromNode == from &&
                                  current.fromPin == edge.fromPin);
        }

        if (present) {
            continue;
        }

        if (auto connected = list.Connect(graph, edge); !connected) {
            return Result<uint32>::Failure(connected.Error());
        }

        ++added;
    }

    return Result<uint32>::Success(added);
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

    Optional<TypeLease> lease;
    Array<SoundPatchInterfacePin> pins(allocator);
    Array<SoundPatchInterfaceProblem> problems(allocator);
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

            auto collected = CollectSoundGraphPatchInterface(*source->document, catalog, names,
                                                             allocator, pins, problems);
            if (!collected && collected.Error() != ErrorCode::InvalidArgument) {
                return collected;
            }

            if (!collected || !problems.IsEmpty()) {
                ++result.skipped;
                continue;
            }

            if (!lease.HasValue()) {
                auto acquired = registry.Types().AcquireValueType(
                    GeneratedType<SoundPatchProperties>::Id(), TypeKind::Struct);
                if (!acquired) {
                    return Result<void>::Failure(acquired.Error());
                }

                lease.Emplace(Move(acquired.Value()));
            }

            SoundPatchProperties properties(registry.ObjectAllocator());
            properties.patch = patch.Value();
            if (auto filled =
                    FillPatchProperties(pins.View(), registry.ObjectAllocator(), properties);
                !filled) {
                return filled;
            }

            auto saved = SaveStructRecord(allocator, registry, access, *lease, &properties);
            if (!saved) {
                return Result<void>::Failure(saved.Error());
            }

            const Span<const uint8> current = node.properties.bytes.View();
            const Span<const uint8> next = saved.Value().View();
            bool same = current.Size() == next.Size();
            for (usize index = 0; same && index < next.Size(); ++index) {
                same = current[index] == next[index];
            }

            if (same) {
                ++result.unchanged;
                continue;
            }

            if (auto set = list.SetNodeProperties(graph.id, node.id, next); !set) {
                return set;
            }

            ++result.updated;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::soundgraph
