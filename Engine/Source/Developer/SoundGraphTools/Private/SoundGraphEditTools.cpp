#include "SoundPatchPinDefault.h"
#include "SoundValueRecord.h"

#include <SoundGraphTools/SoundGraphEditTools.h>

#include <Audio/AudioFormat.h>
#include <Core/Optional.h>
#include <Core/Math/MathUtility.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeDescriptor.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/StructRecord.h>
#include <Platform/Memory.h>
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

// Randomizer 배치(UE MetaSoundRandomizerTemplate.cpp 234–244)와 출력 노드 자리다.
constexpr float RandomizerOnPlayX = -500.0f;
constexpr float RandomizerSoundsX = -500.0f;
constexpr float RandomizerSoundsY = 250.0f;
constexpr float RandomizerPitchX = 250.0f;
constexpr float RandomizerPitchY = 400.0f;
constexpr float RandomizerPlayerX = 500.0f;
constexpr float RandomizerOutputX = 1000.0f;

// Randomizer 명령을 쓰는 도우미다(속성 Record·노드 id·schema 버전).
class RandomizerWriter {
public:
    RandomizerWriter(const nodegraph::GraphReadView& view, Guid graph, NamePool& names,
                     ObjectRegistry& registry, const ObjectAccessContext& access,
                     nodegraph::GraphIdSource& ids, Allocator& allocator,
                     nodegraph::GraphCommandList& list) noexcept
        : view_(view), graph_(graph), names_(names), registry_(registry), access_(access),
          ids_(ids), allocator_(allocator), list_(list) {
    }

    template <class S>
    Result<Array<uint8>> Save(const S& value) noexcept {
        auto lease = registry_.Types().AcquireValueType(GeneratedType<S>::Id(), TypeKind::Struct);
        if (!lease) {
            return Result<Array<uint8>>::Failure(lease.Error());
        }

        return SaveStructRecord(allocator_, registry_, access_, lease.Value(), &value);
    }

    // type 노드를 (x, y)에 더하고 id를 돌려준다(properties는 Record byte — 속성 없는 종류는 빈다).
    Result<Guid> Add(StringView type, Span<const uint8> properties, float x, float y) noexcept {
        auto key = names_.TryIntern(type);
        if (!key) {
            return Result<Guid>::Failure(key.Error());
        }

        const nodegraph::RegisteredNodeType* registered =
            view_.Registry().FindNodeType(view_.Document().domain, key.Value());
        if (registered == nullptr) {
            return Result<Guid>::Failure(ErrorCode::NotFound);
        }

        auto id = ids_.Next();
        if (!id) {
            return id;
        }

        nodegraph::GraphNode node(allocator_);
        node.id = id.Value();
        node.type = key.Value();
        node.typeSchemaVersion = registered->descriptor.schemaVersion;
        if (auto copied = node.properties.bytes.TryAppend(properties); !copied) {
            return Result<Guid>::Failure(copied.Error());
        }

        nodegraph::NodeLayout layout(allocator_);
        layout.node = node.id;
        layout.position = Vec2(x, y);
        if (auto added = list_.AddNode(graph_, node, layout); !added) {
            return Result<Guid>::Failure(added.Error());
        }

        return id;
    }

    Result<void> Connect(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        auto fromKey = names_.TryIntern(fromPin);
        auto toKey = names_.TryIntern(toPin);
        if (!fromKey || !toKey) {
            return Result<void>::Failure(!fromKey ? fromKey.Error() : toKey.Error());
        }

        nodegraph::GraphEdge edge;
        edge.fromNode = from;
        edge.fromPin = fromKey.Value();
        edge.toNode = to;
        edge.toPin = toKey.Value();
        return list_.Connect(graph_, edge);
    }

    Result<void> SetDefault(Guid node, StringView pin, const SoundPinValue& value) noexcept {
        auto key = names_.TryIntern(pin);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        auto saved = Save(value);
        if (!saved) {
            return Result<void>::Failure(saved.Error());
        }

        return list_.SetInputDefault(graph_, node, key.Value(), saved.Value().View());
    }

    Allocator& ObjectAllocator() const noexcept {
        return registry_.ObjectAllocator();
    }

private:
    const nodegraph::GraphReadView& view_;
    Guid graph_;
    NamePool& names_;
    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    nodegraph::GraphIdSource& ids_;
    Allocator& allocator_;
    nodegraph::GraphCommandList& list_;
};

// 채널 수의 Clip Player·출력 노드 종류 접미다.
StringView LayoutSuffix(audio::ChannelLayout layout) noexcept {
    switch (layout) {
    case audio::ChannelLayout::Stereo:
        return "Stereo";
    case audio::ChannelLayout::Quad:
        return "Quad";
    case audio::ChannelLayout::Surround51:
        return "Surround51";
    case audio::ChannelLayout::Surround71:
        return "Surround71";
    default:
        return "Mono";
    }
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

    Array<SoundPatchInterfacePin> pins(allocator);
    Array<SoundPatchInterfaceProblem> problems(allocator);
    Array<Array<uint8>> defaults(allocator);
    nodegraph::PinList current(allocator);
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

            if (auto copied =
                    CollectPatchPinDefaults(pins.View(), registry, access, allocator, defaults);
                !copied) {
                return copied;
            }

            // 같음은 뜻으로 본다: 지금 핀(사본 순서)이 interface와 같으면 그대로다(다른 writer의
            // byte 차이로 갱신·undo 항목을 만들지 않는다). 핀을 만들 수 없는 사본은 다르다.
            current.Clear();
            auto listed = view.CollectPins(graph, node, current);
            if (!listed && listed.Error() == ErrorCode::OutOfMemory) {
                return listed;
            }

            if (!listed) {
                current.Clear();
            } else if (SamePatchPins(current, pins.View())) {
                auto same = SamePatchDefaults(node, defaults.View(), allocator);
                if (!same) {
                    return Result<void>::Failure(same.Error());
                }

                if (same.Value()) {
                    ++result.unchanged;
                    continue;
                }
            }

            if (auto cleaned =
                    AddRefreshCleanup(view, graph, node, current, pins.View(), allocator, list);
                !cleaned) {
                return cleaned;
            }

            auto saved = SavePatchCallProperties(patch.Value(), pins.View(), defaults.View(),
                                                 registry, access, allocator);
            if (!saved) {
                return Result<void>::Failure(saved.Error());
            }

            if (auto set = list.SetNodeProperties(graph.id, node.id, saved.Value().View()); !set) {
                return set;
            }

            ++result.updated;
        }
    }

    return Result<void>::Success();
}

Result<void> ConfigureSoundGraphRandomizer(const nodegraph::GraphReadView& view, Guid graph,
                                           const SoundRandomizerOptions& options, NamePool& names,
                                           ObjectRegistry& registry,
                                           const ObjectAccessContext& access,
                                           nodegraph::GraphIdSource& ids, Allocator& allocator,
                                           nodegraph::GraphCommandList& list,
                                           SoundRandomizerResult& result) noexcept {
    result = SoundRandomizerResult{};
    const nodegraph::Graph* found = view.FindGraph(graph);
    if (found == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (found->role != nodegraph::GraphRole::Main) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 지금 노드를 모두 뺀다(template은 문서 전체를 만든다 — 접힌 하위 그래프는 주인 노드와 함께
    // 연쇄로 빠진다).
    if (!found->nodes.IsEmpty()) {
        Array<Guid> existing(allocator);
        for (const nodegraph::GraphNode& node : found->nodes) {
            if (auto pushed = existing.TryPushBack(node.id); !pushed) {
                return pushed;
            }
        }

        if (auto removed = list.RemoveNodes(graph, existing.View()); !removed) {
            return removed;
        }
    }

    // 주인 노드가 없는 다른 그래프(DomainDefined·주인 없는 Collapsed)는 따로 뺀다.
    for (const nodegraph::Graph& other : view.Document().graphs) {
        if (other.id == graph) {
            continue;
        }

        bool owned = false;
        for (const nodegraph::Graph& candidate : view.Document().graphs) {
            owned = owned || (other.ownerNode != Guid{} &&
                              view.FindNode(candidate, other.ownerNode) != nullptr);
        }

        if (!owned) {
            if (auto removed = list.RemoveGraph(other.id); !removed) {
                return removed;
            }
        }
    }

    // 출력 형식은 clip 최대 채널 수다(형식이 아니면 Mono + Warning — UE GetPlayerClassName).
    uint32 maxChannels = 0;
    for (const SoundRandomizerClip& clip : options.clips) {
        maxChannels = clip.channels > maxChannels ? clip.channels : maxChannels;
    }

    audio::ChannelLayout layout = audio::ChannelLayout::Mono;
    if (maxChannels > 0 && !LayoutOfCount(maxChannels, layout)) {
        layout = audio::ChannelLayout::Mono;
        result.unknownChannels = true;
    }

    result.channels = audio::ChannelCount(layout);
    char typeBuffer[64] = {};
    const auto typeName = [&](StringView prefix) noexcept {
        const StringView suffix = LayoutSuffix(layout);
        const usize length = prefix.ByteCount() + suffix.ByteCount();
        platform::MemoryCopy(typeBuffer, prefix.Data(), prefix.ByteCount());
        platform::MemoryCopy(typeBuffer + prefix.ByteCount(), suffix.Data(), suffix.ByteCount());
        return StringView(typeBuffer, length);
    };

    RandomizerWriter writer(view, graph, names, registry, access, ids, allocator, list);
    auto onPlay = writer.Add("Sound.OnPlay", {}, RandomizerOnPlayX, 0.0f);
    if (!onPlay) {
        return Result<void>::Failure(onPlay.Error());
    }

    auto output = writer.Add(typeName("Sound.Output."), {}, RandomizerOutputX, 0.0f);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    // clip이 없거나 채널 수를 알 수 없으면(모두 0 — 로드되지 않은 clip) interface만 둔다(UE
    // MaxNumChannels <= 0).
    if (options.clips.IsEmpty() || maxChannels == 0) {
        return Result<void>::Success();
    }

    // 입력 Sounds(ClipArray — 기본값 clips).
    SoundGraphInputProperties sounds(writer.ObjectAllocator());
    if (auto named = sounds.name.TryAssign("Sounds"); !named) {
        return named;
    }

    for (const SoundRandomizerClip& clip : options.clips) {
        SoundArrayElementValue element(writer.ObjectAllocator());
        element.clipAsset = clip.clip;
        if (auto pushed = sounds.arrayValue.TryPushBack(Move(element)); !pushed) {
            return pushed;
        }
    }

    auto soundsRecord = writer.Save(sounds);
    auto randomRecord = writer.Save(SoundArrayRandomProperties{});
    if (!soundsRecord || !randomRecord) {
        return Result<void>::Failure(!soundsRecord ? soundsRecord.Error() : randomRecord.Error());
    }

    auto input = writer.Add("Sound.Input.ClipArray", soundsRecord.Value().View(), RandomizerSoundsX,
                            RandomizerSoundsY);
    auto random =
        input ? writer.Add("Sound.ArrayRandomGet.Clip", randomRecord.Value().View(), 0.0f, 0.0f)
              : Result<Guid>::Failure(input.Error());
    auto pitch = random ? writer.Add("Sound.Random.Float", {}, RandomizerPitchX, RandomizerPitchY)
                        : Result<Guid>::Failure(random.Error());
    auto player = pitch ? writer.Add(typeName("Sound.ClipPlayer."), {}, RandomizerPlayerX, 0.0f)
                        : Result<Guid>::Failure(pitch.Error());
    if (!player) {
        return Result<void>::Failure(player.Error());
    }

    // pitch 범위(UE 속성 한도로 자르고 순서를 바로잡는다 — FMath::Min·Max).
    const float low =
        math::Clamp(options.pitchMin, MinSoundRandomizerPitch, MaxSoundRandomizerPitch);
    const float high =
        math::Clamp(options.pitchMax, MinSoundRandomizerPitch, MaxSoundRandomizerPitch);
    SoundPinValue minimum(writer.ObjectAllocator());
    SoundPinValue maximum(writer.ObjectAllocator());
    minimum.floatValue = low < high ? low : high;
    maximum.floatValue = low < high ? high : low;
    if (auto set = writer.SetDefault(pitch.Value(), "Min", minimum); !set) {
        return set;
    }

    if (auto set = writer.SetDefault(pitch.Value(), "Max", maximum); !set) {
        return set;
    }

    struct Link {
        Guid from;
        StringView fromPin;
        Guid to;
        StringView toPin;
    };

    const Link links[] = {
        {input.Value(), SoundInputValuePinName, random.Value(), "In Array"},
        {onPlay.Value(), SoundOnPlayPinName, random.Value(), "Next"},
        {random.Value(), "On Next", player.Value(), "Play"},
        {random.Value(), "Value", player.Value(), "Clip"},
        {pitch.Value(), "Value", player.Value(), "Pitch Shift"},
    };
    for (const Link& link : links) {
        if (auto connected = writer.Connect(link.from, link.fromPin, link.to, link.toPin);
            !connected) {
            return connected;
        }
    }

    for (uint32 channel = 0; channel < result.channels; ++channel) {
        if (auto connected = writer.Connect(player.Value(), SoundOutputChannelPinNames[channel],
                                            output.Value(), SoundOutputChannelPinNames[channel]);
            !connected) {
            return connected;
        }
    }

    if (options.oneShot) {
        return writer.Connect(player.Value(), SoundOutputFinishedPinName, output.Value(),
                              SoundOutputFinishedPinName);
    }

    SoundPinValue loop(writer.ObjectAllocator());
    loop.boolValue = true;
    return writer.SetDefault(player.Value(), "Loop", loop);
}

} // namespace rocks::soundgraph
