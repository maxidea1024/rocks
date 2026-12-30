#include <StateTreeDebug/StateTreeRecording.h>

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <StateTree/Debugger/StateTreeTraceLayout.h>
#include <TraceAnalysis/TraceStreamDecoder.h>
#include <TraceCapture/TraceFormat.h>

// trace의 StateTree 기록을 읽는다(Docs/Design/StateTree 14.6절). 파일의 byte는 믿지 않는다:
// 고정부의 크기와 가변 필드 수는 스키마에서, 번호와 배열 길이는 기록마다 본다.
namespace rocks {

namespace {

using RecordLayout = StateTreeTraceLayout;

// 우리 기록의 가변 필드 수의 최대다.
constexpr usize MaxRecordVariables = 3;

// 스레드 기록에서 남긴 것이다. DecodedRecord는 모든 형의 필드 수만큼 자리를 가져 크다.
struct StoredRecord {
    uint16 typeId = 0;
    Span<const uint8> fixed;
    Span<const uint8> variable[MaxRecordVariables];
};

// 우리가 아는 배치를 담고 있는 형의 id다. 고정부가 짧거나 가변 필드가 적으면 없는 형으로 본다.
uint16 RecordedTypeId(const TraceStreamDecoder& decoder, const char* name, usize fixedBytes,
                      usize variables) noexcept {
    const DecodedSchema* const schema = decoder.FindSchema(StringView(name));
    if (schema == nullptr || schema->fixedBytes < fixedBytes) {
        return TraceFormat::InvalidTypeId;
    }

    usize count = 0;
    for (usize index = 0; index < schema->fieldCount; ++index) {
        count += IsVariableTraceField(schema->fields[index].type) ? 1 : 0;
    }

    return count >= variables ? schema->typeId : TraceFormat::InvalidTypeId;
}

Guid RecordGuid(const DecodedRecord& record, usize high, usize low) noexcept {
    return Guid{ReadFixed<uint64>(record, high), ReadFixed<uint64>(record, low)};
}

// 배열이 index를 담게 늘린다.
template <class T, class Make>
Result<void> GrowTo(Array<T>& values, usize index, Make&& make) noexcept {
    while (values.Size() <= index) {
        if (auto added = values.TryPushBack(make()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

// 이 trace에서 우리 기록의 형 id다. 없는 형은 InvalidTypeId다.
struct StateTreeRecording::Types {
    explicit Types(const TraceStreamDecoder& decoder) noexcept
        : asset(RecordedTypeId(decoder, RecordLayout::AssetType, RecordLayout::AssetFixedBytes, 1)),
          state(RecordedTypeId(decoder, RecordLayout::StateType, RecordLayout::StateFixedBytes, 1)),
          node(RecordedTypeId(decoder, RecordLayout::NodeType, RecordLayout::NodeFixedBytes, 2)),
          transition(RecordedTypeId(decoder, RecordLayout::TransitionType,
                                    RecordLayout::TransitionFixedBytes, 0)),
          instance(RecordedTypeId(decoder, RecordLayout::InstanceType,
                                  RecordLayout::InstanceFixedBytes, 2)),
          event(RecordedTypeId(decoder, RecordLayout::EventType, RecordLayout::EventFixedBytes, 0)),
          path(RecordedTypeId(decoder, RecordLayout::PathType, RecordLayout::PathFixedBytes, 2)),
          message(RecordedTypeId(decoder, RecordLayout::MessageType,
                                 RecordLayout::MessageFixedBytes, 3)),
          data(RecordedTypeId(decoder, RecordLayout::NodeDataType, RecordLayout::NodeDataFixedBytes,
                              1)) {
        if (const DecodedSchema* const schema = decoder.FindSchema(event)) {
            channel = schema->channelId;
        }

        if (const DecodedSchema* const schema = decoder.FindSchema(data)) {
            dataChannel = schema->channelId;
        }
    }

    bool IsDetail(uint16 type) const noexcept {
        return type == instance || type == path || type == message || type == data;
    }

    bool IsRecord(uint16 type) const noexcept {
        return type != TraceFormat::InvalidTypeId && (type == event || IsDetail(type));
    }

    uint16 asset;
    uint16 state;
    uint16 node;
    uint16 transition;
    uint16 instance;
    uint16 event;
    uint16 path;
    uint16 message;
    uint16 data;
    uint16 channel = TraceFormat::NoChannelId;
    uint16 dataChannel = TraceFormat::NoChannelId;
};

StateTreeRecording::StateTreeRecording(Allocator& allocator) noexcept
    : allocator_(&allocator), assets_(allocator), instances_(allocator), assetIndex_(allocator),
      instanceIndex_(allocator) {
}

StateTreeRecording::~StateTreeRecording() noexcept = default;

void StateTreeRecording::Clear() noexcept {
    assets_.Clear();
    instances_.Clear();
    assetIndex_.Clear();
    instanceIndex_.Clear();
    lastWorldTime_ = 0.0;
    lostRecords_ = 0;
    missingDefinitions_ = 0;
    truncated_ = false;
}

Result<void> StateTreeRecording::Read(const TraceStreamDecoder& decoder) noexcept {
    Clear();
    auto read = ReadAll(decoder);
    if (!read) {
        Clear();
    }

    return read;
}

Result<void> StateTreeRecording::ReadAll(const TraceStreamDecoder& decoder) noexcept {
    const Types types(decoder);
    truncated_ = decoder.Truncated();
    if (types.event == TraceFormat::InvalidTypeId) {
        return Result<void>::Success();
    }

    const auto decode = [&](uint16 stream, Array<DecodedRecord>& records) noexcept {
        const TraceDecodeStatus status = decoder.DecodeRecordsPartial(stream, records);
        truncated_ = truncated_ || status != TraceDecodeStatus::Complete;
        return status != TraceDecodeStatus::OutOfMemory;
    };
    {
        Array<DecodedRecord> definitions(*allocator_);
        if (!decode(TraceFormat::DefinitionStreamId, definitions)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const DecodedRecord& record : definitions) {
            if (auto read = ReadDefinition(types, record); !read) {
                return read;
            }
        }
    }

    // tree는 스레드를 옮길 수 있다. 모든 스레드의 기록을 tick 순으로 합친다. 다른 기록이 훨씬 많을
    // 수 있어 스레드마다 우리 것만 남긴다.
    struct Entry {
        uint64 tick = 0;
        uint32 record = 0;
    };

    Array<StoredRecord> stored(*allocator_);
    Array<Entry> order(*allocator_);
    for (const DecodedStream& stream : decoder.Streams()) {
        if (stream.id < TraceFormat::FirstThreadStreamId) {
            continue;
        }

        Array<DecodedRecord> records(*allocator_);
        if (!decode(stream.id, records)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const DecodedRecord& record : records) {
            CountLoss(types, record);
            if (!types.IsRecord(record.typeId)) {
                continue;
            }

            // 스레드에 쓰는 우리 기록은 모두 tick으로 시작한다.
            const Entry entry{ReadFixed<uint64>(record, RecordLayout::EventTickOffset),
                              static_cast<uint32>(stored.Size())};
            StoredRecord kept;
            kept.typeId = record.typeId;
            kept.fixed = record.fixed;
            for (usize index = 0; index < math::Min(record.variableCount, MaxRecordVariables);
                 ++index) {
                kept.variable[index] = record.variable[index];
            }

            if (auto added = stored.TryPushBack(kept); !added) {
                return added;
            }

            if (auto added = order.TryPushBack(entry); !added) {
                return added;
            }
        }
    }

    // 같은 tick은 스레드 안의 순서를 지킨다.
    order.Sort([](const Entry& left, const Entry& right) noexcept {
        return left.tick != right.tick ? left.tick < right.tick : left.record < right.record;
    });
    for (const Entry& entry : order) {
        const StoredRecord& kept = stored[entry.record];
        DecodedRecord record;
        record.typeId = kept.typeId;
        record.fixed = kept.fixed;
        record.variableCount = MaxRecordVariables;
        for (usize index = 0; index < MaxRecordVariables; ++index) {
            record.variable[index] = kept.variable[index];
        }

        auto read = record.typeId == types.event ? ReadEvent(record) : ReadDetail(types, record);
        if (!read) {
            return read;
        }
    }

    CountMissing();
    return Result<void>::Success();
}

StringView StateTreeRecording::ReadText(Span<const uint8> bytes) noexcept {
    const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    if (text.IsValidUtf8()) {
        return text;
    }

    ++lostRecords_;
    return StringView();
}

Result<void> StateTreeRecording::ReadDefinition(const Types& types,
                                                const DecodedRecord& record) noexcept {
    if (record.typeId == TraceFormat::InvalidTypeId) {
        return Result<void>::Success();
    }

    if (record.typeId == types.asset) {
        auto found = AssetOf(ReadFixed<uint32>(record, RecordLayout::AssetNumberOffset));
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        StateTreeRecordedAsset& asset = *found.Value();
        asset.stateCount = ReadFixed<uint16>(record, RecordLayout::AssetStatesOffset);
        asset.nodeCount = ReadFixed<uint16>(record, RecordLayout::AssetNodesOffset);
        asset.transitionCount = ReadFixed<uint16>(record, RecordLayout::AssetTransitionsOffset);
        asset.defined = true;
        return asset.name.TryAssign(ReadText(record.variable[0]));
    }

    if (record.typeId != types.state && record.typeId != types.node &&
        record.typeId != types.transition) {
        return Result<void>::Success();
    }

    // 셋은 에셋 번호와 자기 번호로 시작한다. 기록기는 에셋을 먼저 쓰므로, 에셋이 없거나 번호가 그
    // 수를 넘으면 깨진 기록이다.
    const uint32* const known =
        assetIndex_.Find(ReadFixed<uint32>(record, RecordLayout::StateAssetOffset));
    const usize item = ReadFixed<uint16>(record, RecordLayout::StateIndexOffset);
    if (known == nullptr) {
        ++lostRecords_;
        return Result<void>::Success();
    }

    StateTreeRecordedAsset& asset = assets_[*known];
    const uint32 count = record.typeId == types.state  ? asset.stateCount
                         : record.typeId == types.node ? asset.nodeCount
                                                       : asset.transitionCount;
    if (item >= count) {
        ++lostRecords_;
        return Result<void>::Success();
    }

    if (record.typeId == types.state) {
        auto grown = GrowTo(asset.states, item, [this]() noexcept {
            return StateTreeRecordedAsset::State(*allocator_);
        });
        if (!grown) {
            return grown;
        }

        StateTreeRecordedAsset::State& state = asset.states[item];
        state.parent.index = ReadFixed<uint16>(record, RecordLayout::StateParentOffset);
        state.id =
            RecordGuid(record, RecordLayout::StateIdHighOffset, RecordLayout::StateIdLowOffset);
        state.defined = true;
        return state.name.TryAssign(ReadText(record.variable[0]));
    }

    if (record.typeId == types.node) {
        auto grown = GrowTo(asset.nodes, item, [this]() noexcept {
            return StateTreeRecordedAsset::Node(*allocator_);
        });
        if (!grown) {
            return grown;
        }

        StateTreeRecordedAsset::Node& node = asset.nodes[item];
        node.state.index = ReadFixed<uint16>(record, RecordLayout::NodeStateOffset);
        node.id = RecordGuid(record, RecordLayout::NodeIdHighOffset, RecordLayout::NodeIdLowOffset);
        node.kind =
            static_cast<StateTreeNodeKind>(ReadFixedByte(record, RecordLayout::NodeKindOffset));
        node.defined = true;
        if (auto named = node.name.TryAssign(ReadText(record.variable[0])); !named) {
            return named;
        }

        return node.instanceType.TryAssign(ReadText(record.variable[1]));
    }

    auto grown = GrowTo(asset.transitions, item,
                        []() noexcept { return StateTreeRecordedAsset::Transition(); });
    if (!grown) {
        return grown;
    }

    StateTreeRecordedAsset::Transition& transition = asset.transitions[item];
    transition.state.index = ReadFixed<uint16>(record, RecordLayout::TransitionStateOffset);
    transition.id = RecordGuid(record, RecordLayout::TransitionIdHighOffset,
                               RecordLayout::TransitionIdLowOffset);
    transition.trigger = static_cast<StateTreeTransitionTrigger>(
        ReadFixedByte(record, RecordLayout::TransitionTriggerOffset));
    transition.priority = static_cast<StateTreeTransitionPriority>(
        ReadFixedByte(record, RecordLayout::TransitionPriorityOffset));
    transition.defined = true;
    return Result<void>::Success();
}

Result<void> StateTreeRecording::ReadRun(const DecodedRecord& record,
                                         StateTreeTimeline& timeline) noexcept {
    timeline.host_ = ReadFixed<uint64>(record, RecordLayout::InstanceHostOffset);
    timeline.owner_.registry = ReadFixed<uint64>(record, RecordLayout::InstanceOwnerRegistryOffset);
    timeline.owner_.slot = ReadFixed<uint32>(record, RecordLayout::InstanceOwnerSlotOffset);
    timeline.owner_.generation =
        ReadFixed<uint32>(record, RecordLayout::InstanceOwnerGenerationOffset);
    timeline.asset_ = ReadFixed<uint32>(record, RecordLayout::InstanceAssetOffset);
    if (auto named = timeline.ownerName_.TryAssign(ReadText(record.variable[0])); !named) {
        return named;
    }

    return timeline.ownerType_.TryAssign(ReadText(record.variable[1]));
}

Result<void> StateTreeRecording::ReadEvent(const DecodedRecord& record) noexcept {
    const uint64 instance = ReadFixed<uint64>(record, RecordLayout::EventInstanceOffset);
    const double worldTime =
        platform::BitCast<double>(ReadFixed<uint64>(record, RecordLayout::EventWorldTimeOffset));
    if (!TakesTime(instance, worldTime)) {
        return Result<void>::Success();
    }

    auto found = TimelineOf(instance);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    const auto index = [&record](usize offset) noexcept {
        return ReadFixed<uint16>(record, offset);
    };
    const auto byte = [&record](usize offset) noexcept { return ReadFixedByte(record, offset); };
    StateTreeRecordedEvent event;
    event.tick = ReadFixed<uint64>(record, RecordLayout::EventTickOffset);
    event.worldTime = worldTime;
    event.asset = ReadFixed<uint32>(record, RecordLayout::EventAssetOffset);
    event.score =
        platform::BitCast<float>(ReadFixed<uint32>(record, RecordLayout::EventScoreOffset));
    event.state.index = index(RecordLayout::EventStateOffset);
    event.target.index = index(RecordLayout::EventTargetOffset);
    event.node.value = index(RecordLayout::EventNodeOffset);
    event.transition.value = index(RecordLayout::EventTransitionOffset);
    event.kind = static_cast<StateTreeDebugEventKind>(byte(RecordLayout::EventKindOffset));
    event.type = static_cast<StateTreeDebugEventType>(byte(RecordLayout::EventTypeOffset));
    event.phase = static_cast<StateTreeDebugPhase>(byte(RecordLayout::EventPhaseOffset));
    event.status = static_cast<StateTreeRunStatus>(byte(RecordLayout::EventStatusOffset));
    event.priority =
        static_cast<StateTreeTransitionPriority>(byte(RecordLayout::EventPriorityOffset));
    // 정의를 잃은 에셋도 이름 없이 남긴다.
    if (auto asset = AssetOf(event.asset); !asset) {
        return Result<void>::Failure(asset.Error());
    }

    return AddEvent(*found.Value(), event);
}

bool StateTreeRecording::TakesTime(uint64 instance, double worldTime) noexcept {
    const StateTreeTimeline* const timeline = FindInstance(instance);
    // 프레임은 시각 순이라 시각으로 찾는다(StateTreeTimeline::FrameAt).
    if (math::IsFinite(worldTime) &&
        (timeline == nullptr || timeline->frames_.IsEmpty() ||
         worldTime >= timeline->frames_[timeline->frames_.Size() - 1].worldTime)) {
        return true;
    }

    ++lostRecords_;
    return false;
}

Result<void> StateTreeRecording::AddEvent(StateTreeTimeline& timeline,
                                          const StateTreeRecordedEvent& event) noexcept {
    auto added = timeline.AddEvent(event);
    if (added) {
        lastWorldTime_ = math::Max(lastWorldTime_, event.worldTime);
    }

    return added;
}

Result<void> StateTreeRecording::ReadDetail(const Types& types,
                                            const DecodedRecord& record) noexcept {
    const uint32* const known =
        instanceIndex_.Find(ReadFixed<uint64>(record, RecordLayout::DetailInstanceOffset));
    if (known == nullptr || instances_[*known].events_.IsEmpty()) {
        ++lostRecords_;
        return Result<void>::Success();
    }

    StateTreeTimeline& timeline = instances_[*known];
    StateTreeRecordedEvent* const event = &timeline.events_[timeline.events_.Size() - 1];
    if (event->tick != ReadFixed<uint64>(record, RecordLayout::DetailTickOffset)) {
        ++lostRecords_;
        return Result<void>::Success();
    }

    if (record.typeId == types.instance) {
        return ReadRun(record, timeline);
    }

    if (record.typeId == types.path) {
        const Span<const uint8> assets = record.variable[0];
        const Span<const uint8> states = record.variable[1];
        const usize count = states.Size() / sizeof(uint16);
        if (assets.Size() / sizeof(uint32) != count || event->pathCount != 0 ||
            event->kind != StateTreeDebugEventKind::ActiveStates) {
            ++lostRecords_;
            return Result<void>::Success();
        }

        const uint32 begin = static_cast<uint32>(timeline.paths_.Size());
        for (usize index = 0; index < count; ++index) {
            StateTreeRecordedState state;
            state.asset = LoadLittleEndian<uint32>(assets.Data() + index * sizeof(uint32));
            state.state.index = LoadLittleEndian<uint16>(states.Data() + index * sizeof(uint16));
            if (auto added = timeline.paths_.TryPushBack(state); !added) {
                return added;
            }
        }

        event->pathBegin = begin;
        event->pathCount = static_cast<uint32>(count);
        timeline.AddPathChange();
        return Result<void>::Success();
    }

    auto text = timeline.AddText(ReadText(record.variable[0]));
    if (!text) {
        return Result<void>::Failure(text.Error());
    }

    event->text = text.Value();
    if (record.typeId == types.data) {
        event->value = static_cast<StateTreeTraceValueResult>(
            ReadFixedByte(record, RecordLayout::NodeDataResultOffset));
        return Result<void>::Success();
    }

    auto origin = timeline.AddText(ReadText(record.variable[1]));
    if (!origin) {
        return Result<void>::Failure(origin.Error());
    }

    auto payload = timeline.AddText(ReadText(record.variable[2]));
    if (!payload) {
        return Result<void>::Failure(payload.Error());
    }

    event->origin = origin.Value();
    event->payloadType = payload.Value();
    return Result<void>::Success();
}

void StateTreeRecording::CountLoss(const Types& types, const DecodedRecord& record) noexcept {
    if (record.typeId != TraceFormat::LossTypeId || record.variableCount != 2) {
        return;
    }

    const Span<const uint8> channels = record.variable[0];
    const Span<const uint8> counts = record.variable[1];
    for (usize index = 0; (index + 1) * sizeof(uint16) <= channels.Size() &&
                          (index + 1) * sizeof(uint64) <= counts.Size();
         ++index) {
        const uint16 channel = LoadLittleEndian<uint16>(channels.Data() + index * sizeof(uint16));
        if (channel == types.channel || channel == types.dataChannel) {
            lostRecords_ += LoadLittleEndian<uint64>(counts.Data() + index * sizeof(uint64));
        }
    }
}

void StateTreeRecording::CountMissing() noexcept {
    const auto missing = [](const auto& values, uint32 expected) noexcept {
        uint64 count = expected - math::Min(static_cast<uint32>(values.Size()), expected);
        for (const auto& value : values) {
            count += value.defined ? 0 : 1;
        }

        return count;
    };
    for (const StateTreeRecordedAsset& asset : assets_) {
        missingDefinitions_ += (asset.defined ? 0 : 1) + missing(asset.states, asset.stateCount) +
                               missing(asset.nodes, asset.nodeCount) +
                               missing(asset.transitions, asset.transitionCount);
    }

    for (const StateTreeTimeline& timeline : instances_) {
        missingDefinitions_ += timeline.asset_ == 0 ? 1 : 0;
    }
}

Result<StateTreeRecordedAsset*> StateTreeRecording::AssetOf(uint32 number) noexcept {
    using Found = Result<StateTreeRecordedAsset*>;
    if (const uint32* const index = assetIndex_.Find(number)) {
        return Found::Success(&assets_[*index]);
    }

    auto added = assets_.TryEmplaceBack(*allocator_);
    if (!added) {
        return added;
    }

    added.Value()->number = number;
    const usize index = assets_.Size() - 1;
    if (auto indexed = assetIndex_.Insert(number, static_cast<uint32>(index)); !indexed) {
        static_cast<void>(assets_.TryRemoveAt(index));
        return Found::Failure(indexed.Error());
    }

    return added;
}

Result<StateTreeTimeline*> StateTreeRecording::TimelineOf(uint64 instance) noexcept {
    using Found = Result<StateTreeTimeline*>;
    if (const uint32* const index = instanceIndex_.Find(instance)) {
        return Found::Success(&instances_[*index]);
    }

    auto added = instances_.TryEmplaceBack(instance, *allocator_);
    if (!added) {
        return added;
    }

    const usize index = instances_.Size() - 1;
    if (auto indexed = instanceIndex_.Insert(instance, static_cast<uint32>(index)); !indexed) {
        static_cast<void>(instances_.TryRemoveAt(index));
        return Found::Failure(indexed.Error());
    }

    return added;
}

const StateTreeRecordedAsset* StateTreeRecording::FindAsset(uint32 number) const noexcept {
    const uint32* const index = assetIndex_.Find(number);
    return index != nullptr ? &assets_[*index] : nullptr;
}

const StateTreeTimeline* StateTreeRecording::FindInstance(uint64 instance) const noexcept {
    const uint32* const index = instanceIndex_.Find(instance);
    return index != nullptr ? &instances_[*index] : nullptr;
}

StringView StateTreeRecording::StateName(uint32 asset, StateTreeStateHandle state) const noexcept {
    const StateTreeRecordedAsset* const found = FindAsset(asset);
    return found != nullptr && state.index < found->states.Size()
               ? found->states[state.index].name.View()
               : StringView();
}

StringView StateTreeRecording::NodeName(uint32 asset, StateTreeIndex16 node) const noexcept {
    const StateTreeRecordedAsset* const found = FindAsset(asset);
    return found != nullptr && node.value < found->nodes.Size()
               ? found->nodes[node.value].name.View()
               : StringView();
}

} // namespace rocks
