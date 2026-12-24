#include <SoundGraph/SoundGraphInstance.h>

#include "SoundGraphBankSlots.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <SoundGraph/SoundGraphServices.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/Memory.h>

// SoundGraph 인스턴스와 생성기다(Docs/Design/AudioSystem 3.57.5·3.57.6·3.57.8절).
namespace rocks::soundgraph {

namespace {

inline constexpr LogCategory LogSoundGraphInstance{"SoundGraph"};

// arena 정렬(byte)과 노드 상태 정렬이다.
constexpr usize InstanceArenaAlignment = 64;
constexpr usize NodeStateAlignment = 16;

usize AlignInstanceBytes(usize value, usize alignment) noexcept {
    return (value + alignment - 1) / alignment * alignment;
}

// 값을 64비트 칸 표현으로 바꾼다(Float·Int·Bool·Time·Clip).
uint64 EncodeSoundValue(const SoundValue& value) noexcept {
    uint64 bits = 0;
    switch (value.type) {
    case SoundPinType::Float:
        platform::MemoryCopy(&bits, &value.floatValue, sizeof(float));
        break;
    case SoundPinType::Int:
        platform::MemoryCopy(&bits, &value.intValue, sizeof(int32));
        break;
    case SoundPinType::Bool:
        bits = value.boolValue ? 1u : 0u;
        break;
    case SoundPinType::Time:
        platform::MemoryCopy(&bits, &value.timeValue, sizeof(double));
        break;
    case SoundPinType::Clip:
        static_assert(sizeof(value.clipValue) <= sizeof(bits),
                      "Clip pointers must fit a 64-bit slot");
        platform::MemoryCopy(&bits, &value.clipValue, sizeof(value.clipValue));
        break;
    case SoundPinType::String:
        platform::MemoryCopy(&bits, &value.stringValue, sizeof(value.stringValue));
        break;
    case SoundPinType::WaveTable:
        // Float 배열 주소다(칸에 쓸 때 테이블 view로 푼다).
        platform::MemoryCopy(&bits, &value.arrayValue, sizeof(value.arrayValue));
        break;
    case SoundPinType::WaveTableBank:
        platform::MemoryCopy(&bits, &value.waveTableBankValue, sizeof(value.waveTableBankValue));
        break;
    default:
        // 배열은 SoundGraphArray 주소다(칸에 쓸 때 view로 푼다).
        if (IsSoundArrayType(value.type)) {
            platform::MemoryCopy(&bits, &value.arrayValue, sizeof(value.arrayValue));
        }

        break;
    }

    return bits;
}

// 64비트 칸 표현을 그 타입 칸에 쓴다.
void StoreSoundBits(void* slot, SoundPinType type, uint64 bits) noexcept {
    switch (type) {
    case SoundPinType::Float:
        platform::MemoryCopy(slot, &bits, sizeof(float));
        break;
    case SoundPinType::Int:
        platform::MemoryCopy(slot, &bits, sizeof(int32));
        break;
    case SoundPinType::Bool:
        *static_cast<bool*>(slot) = bits != 0;
        break;
    case SoundPinType::Time:
        platform::MemoryCopy(slot, &bits, sizeof(double));
        break;
    case SoundPinType::Clip:
        platform::MemoryCopy(slot, &bits, sizeof(const SoundGraphClip*));
        break;
    case SoundPinType::String:
        platform::MemoryCopy(slot, &bits, sizeof(const SoundGraphString*));
        break;
    case SoundPinType::WaveTable: {
        // Float 배열을 Float 테이블(finalValue 0)로 본다. FloatArray가 아니면 빈 테이블이다.
        const SoundGraphArray* array = nullptr;
        platform::MemoryCopy(&array, &bits, sizeof(array));
        SoundWaveTableView view;
        if (array != nullptr && array->type == SoundPinType::FloatArray) {
            view.data = array->storage.Data();
            view.countAndDepth = array->count;
        }

        *static_cast<SoundWaveTableView*>(slot) = view;
        break;
    }
    case SoundPinType::WaveTableBank:
        platform::MemoryCopy(slot, &bits, sizeof(const SoundGraphWaveTableBank*));
        break;
    default:
        if (IsSoundArrayType(type)) {
            const SoundGraphArray* array = nullptr;
            platform::MemoryCopy(&array, &bits, sizeof(array));
            *static_cast<SoundArrayView*>(slot) =
                array != nullptr ? array->View() : SoundArrayView{};
        }

        break;
    }
}

// 값 칸(Float·Int·Bool·Time)을 64비트 표현으로 읽는다(감시 칸 — StoreSoundBits의 반대).
uint64 LoadWatchBits(const void* slot, SoundPinType type) noexcept {
    uint64 bits = 0;
    switch (type) {
    case SoundPinType::Float:
        platform::MemoryCopy(&bits, slot, sizeof(float));
        break;
    case SoundPinType::Int:
        platform::MemoryCopy(&bits, slot, sizeof(int32));
        break;
    case SoundPinType::Bool:
        bits = *static_cast<const bool*>(slot) ? 1u : 0u;
        break;
    case SoundPinType::Time:
        platform::MemoryCopy(&bits, slot, sizeof(double));
        break;
    default:
        break;
    }

    return bits;
}

bool IsSoundValueType(SoundPinType type) noexcept {
    return type != SoundPinType::Audio && type != SoundPinType::Trigger;
}

} // namespace

SoundGraphInstance::SoundGraphInstance(Allocator& allocator,
                                       SharedPtr<const SoundGraphProgram> program,
                                       const SoundNodeEnvironment& environment) noexcept
    : allocator_(allocator), program_(Move(program)), environment_(environment),
      clipPlayers_(allocator), bankArrays_(allocator), bankArrayIndex_(allocator),
      pinAddresses_(allocator), nodeStates_(allocator), nodeResources_(allocator),
      values_(allocator), triggers_(allocator), triggersSeen_(allocator), channels_(allocator),
      beatClockRefs_(allocator), carryPairs_(allocator), carrySlots_(allocator),
      carryInputs_(allocator), previousOwners_(allocator), ownerViews_(allocator),
      takenStreams_(allocator) {
}

SoundGraphInstance::~SoundGraphInstance() noexcept {
    for (SoundGraphTransmitChannel* channel : channels_) {
        if (channel != nullptr) {
            transmitter_->Release(channel);
        }
    }

    const Span<const SoundGraphNodeRecord> nodes = program_->Nodes();
    for (usize index = 0; index < nodeResources_.Size(); ++index) {
        if (nodeResources_[index] != nullptr && nodes[index].type->destroyResource != nullptr) {
            nodes[index].type->destroyResource(nodeResources_[index]);
        }
    }

    if (resources_ != nullptr) {
        (void)allocator_.Deallocate(resources_);
    }

    if (arena_ != nullptr) {
        (void)allocator_.Deallocate(arena_);
    }
}

Result<UniquePtr<SoundGraphInstance>> SoundGraphInstance::TryCreate(
    SharedPtr<const SoundGraphProgram> program, const SoundNodeEnvironment& environment,
    Allocator& allocator, SharedPtr<SoundGraphSharedStates> shared,
    SharedPtr<const SoundGeneratorWaveTableBanks> waveTableBanks) noexcept {
    using Made = Result<UniquePtr<SoundGraphInstance>>;
    if (!program || environment.blockFrames != SoundGraphBlockFrames) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    // 원본 없는 clip 칸(직렬화 전용 프로그램 — 3.57.18절)은 실행할 수 없다.
    for (const SoundGraphClip& clip : program->Clips()) {
        if (!clip.HasSource()) {
            return Made::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto made =
        UniquePtr<SoundGraphInstance>::TryMake(allocator, allocator, Move(program), environment);
    if (!made) {
        return Made::Failure(made.Error());
    }

    SoundGraphInstance& instance = *made.Value();
    // 미리 듣기는 공유하지 않는다(UE).
    instance.shared_ = environment.preview ? SharedPtr<SoundGraphSharedStates>() : Move(shared);
    const SoundGraphProgram& graph = *instance.program_;
    // bank 테이블(3.57.47절 f10d1): 칸 수와 같은 테이블을 쥐고 bank 배열 상수의 주소 사본을 만든다.
    if (graph.WaveTableBankSlots() != 0) {
        if (!waveTableBanks || waveTableBanks->count != graph.WaveTableBankSlots()) {
            return Made::Failure(ErrorCode::InvalidArgument);
        }

        instance.waveTableBanks_ = Move(waveTableBanks);
        instance.environment_.waveTableBanks = instance.waveTableBanks_.Get();
    }

    const Span<const SoundGraphArray> programArrays = graph.Arrays();
    if (!instance.bankArrayIndex_.TryResize(programArrays.Size())) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    usize bankArrayCount = 0;
    for (const SoundGraphArray& array : programArrays) {
        bankArrayCount += array.type == SoundPinType::WaveTableBankArray ? 1 : 0;
    }

    // 사본 주소가 칸 값이 되므로 먼저 크기를 정한다.
    Array<SoundValue> bankElements(allocator);
    if (!instance.bankArrays_.TryReserve(bankArrayCount) ||
        !bankElements.TryReserve(MaxSoundGraphArray)) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < programArrays.Size(); ++index) {
        const SoundGraphArray& source = programArrays[index];
        instance.bankArrayIndex_[index] = NoSoundSlot;
        if (source.type != SoundPinType::WaveTableBankArray) {
            continue;
        }

        bankElements.Clear();
        for (uint32 element = 0; element < source.count; ++element) {
            SoundValue value = SoundValue::Of(SoundPinType::WaveTableBank);
            value.waveTableBankValue = instance.BankAt(ProgramBankSlot(source, element));
            (void)bankElements.TryPushBack(value);
        }

        SoundGraphArray resolved(allocator);
        resolved.type = SoundPinType::WaveTableBankArray;
        if (auto filled = FillSoundGraphArray(resolved, bankElements.View()); !filled) {
            return Made::Failure(filled.Error());
        }

        instance.bankArrayIndex_[index] = static_cast<uint32>(instance.bankArrays_.Size());
        (void)instance.bankArrays_.TryPushBack(Move(resolved));
    }

    // Clip Player가 있으면 압축 clip 디코더 테이블을 둔다(3.57.34절).
    for (const SoundGraphNodeRecord& node : graph.Nodes()) {
        if (node.type->id == SoundClipPlayerNodeId &&
            !instance.clipPlayers_.TryPushBack(node.sourceNode)) {
            return Made::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (!instance.clipPlayers_.IsEmpty()) {
        auto streams = UniquePtr<SoundGraphClipStreams>::TryMake(allocator, allocator);
        if (!streams) {
            return Made::Failure(streams.Error());
        }

        instance.clipStreams_ = Move(streams.Value());
        instance.environment_.clipStreams = instance.clipStreams_.Get();
    }
    const Span<const SoundGraphNodeRecord> nodes = graph.Nodes();
    // 노드 상태 크기는 환경(mix rate)에 따르므로 인스턴스가 정한다.
    usize bytes = graph.ArenaBytes();
    if (!instance.nodeStates_.TryResize(nodes.Size()) ||
        !instance.pinAddresses_.TryResize(graph.PinSlots().Size()) ||
        !instance.values_.TryResize(graph.Inputs().Size()) ||
        !instance.triggers_.TryResize(graph.Inputs().Size()) ||
        !instance.triggersSeen_.TryResize(graph.Inputs().Size())) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < nodes.Size(); ++index) {
        bytes = AlignInstanceBytes(bytes, NodeStateAlignment);
        bytes += nodes[index].type->stateBytes(nodes[index].settings, environment);
    }

    instance.arenaBytes_ = AlignInstanceBytes(bytes == 0 ? 1 : bytes, NodeStateAlignment);
    auto arena = allocator.Allocate(instance.arenaBytes_, InstanceArenaAlignment);
    if (!arena) {
        return Made::Failure(arena.Error());
    }

    instance.arena_ = static_cast<uint8*>(arena.Value());
    usize stateOffset = graph.ArenaBytes();
    for (usize index = 0; index < nodes.Size(); ++index) {
        stateOffset = AlignInstanceBytes(stateOffset, NodeStateAlignment);
        instance.nodeStates_[index] = instance.arena_ + stateOffset;
        stateOffset += nodes[index].type->stateBytes(nodes[index].settings, environment);
    }

    // 노드 자원(3.57.38절): 제어 쪽에서 한 번 만든다(Reset은 다시 만들지 않는다).
    if (!instance.nodeResources_.TryResize(nodes.Size())) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    usize resourceBytes = 0;
    for (usize index = 0; index < nodes.Size(); ++index) {
        instance.nodeResources_[index] = nullptr;
        if (nodes[index].type->resourceBytes != nullptr) {
            resourceBytes = AlignInstanceBytes(resourceBytes, NodeStateAlignment);
            resourceBytes += nodes[index].type->resourceBytes(nodes[index].settings, environment);
        }
    }

    // 신호 버스 patch 공급자를 자원보다 먼저 쥔다(3.57.44절 f7d — 노드 자원이 생성 때 링을 받고
    // 소멸 때 놓는다).
    if (environment.services != nullptr) {
        instance.patcher_ = environment.services->patcher;
        instance.waveWriters_ = environment.services->waveWriters;
    }

    if (resourceBytes != 0) {
        auto storage = allocator.Allocate(AlignInstanceBytes(resourceBytes, NodeStateAlignment),
                                          InstanceArenaAlignment);
        if (!storage) {
            return Made::Failure(storage.Error());
        }

        instance.resources_ = static_cast<uint8*>(storage.Value());
        usize resourceOffset = 0;
        for (usize index = 0; index < nodes.Size(); ++index) {
            const SoundNodeType& type = *nodes[index].type;
            if (type.resourceBytes == nullptr) {
                continue;
            }

            resourceOffset = AlignInstanceBytes(resourceOffset, NodeStateAlignment);
            void* resource = instance.resources_ + resourceOffset;
            resourceOffset += type.resourceBytes(nodes[index].settings, environment);
            if (type.createResource != nullptr) {
                SoundNodeEnvironment nodeEnvironment = environment;
                nodeEnvironment.node = nodes[index].sourceNode;
                nodeEnvironment.waveTableBanks = instance.environment_.waveTableBanks;
                if (auto created = type.createResource(resource, nodes[index].settings,
                                                       nodeEnvironment, allocator);
                    !created) {
                    return Made::Failure(created.Error());
                }
            }

            instance.nodeResources_[index] = resource;
        }
    }

    const Span<const uint32> pinSlots = graph.PinSlots();
    for (usize index = 0; index < pinSlots.Size(); ++index) {
        instance.pinAddresses_[index] = instance.SlotAddress(pinSlots[index]);
    }

    const Span<const SoundGraphInput> inputs = graph.Inputs();
    for (usize index = 0; index < inputs.Size(); ++index) {
        instance.values_[index] =
            EncodeSoundValue(instance.ResolveTableValue(inputs[index].defaultValue));
        instance.triggers_[index] = 0;
        instance.triggersSeen_[index] = 0;
    }

    // Send·Receive 채널을 주소마다 잡는다(3.57.44절 f7b — 노드 init 전에). 못 잡은 주소는 Warning
    // 뒤 null이다(그 Send는 보내지 않고 Receive는 Default).
    const Span<const SoundGraphAddress> addresses = graph.Addresses();
    if (!addresses.IsEmpty() && environment.services != nullptr &&
        environment.services->transmitter) {
        instance.transmitter_ = environment.services->transmitter;
        if (!instance.channels_.TryResize(addresses.Size())) {
            return Made::Failure(ErrorCode::OutOfMemory);
        }

        for (usize index = 0; index < addresses.Size(); ++index) {
            auto channel =
                instance.transmitter_->Acquire(addresses[index].name.View(), addresses[index].type);
            instance.channels_[index] = channel ? channel.Value() : nullptr;
            if (!channel) {
                if (channel.Error() == ErrorCode::OutOfMemory) {
                    return Made::Failure(ErrorCode::OutOfMemory);
                }

                Log::Warning(LogSoundGraphInstance,
                             "Sound graph send/receive address '{Address}' has no channel "
                             "({Error}); its sends are dropped and its receives keep the default",
                             addresses[index].name.View(), ErrorCodeName(channel.Error()));
            }
        }

        instance.environment_.channels = instance.channels_.Data();
        instance.environment_.channelCount = static_cast<uint32>(instance.channels_.Size());
    }

    // 모듈레이터 칸을 쥔다(3.57.44절 f7c — 노드 init 전에). 칸 수가 프로그램 테이블과 다르면 계약
    // 위반이라 Warning이고 범위 밖 칸은 값 1이다.
    if (environment.services != nullptr && environment.services->modulation) {
        instance.modulation_ = environment.services->modulation;
        const SoundGraphModulation& modulation = *instance.modulation_;
        if (modulation.modulatorCount != graph.ModulatorSlots() ||
            modulation.parameterCount != graph.ModulationParameterSlots()) {
            Log::Warning(LogSoundGraphInstance,
                         "Sound graph modulation table has {Modulators} modulators and "
                         "{Parameters} parameters but the program has {ProgramModulators} and "
                         "{ProgramParameters}; missing slots read 1",
                         modulation.modulatorCount, modulation.parameterCount,
                         graph.ModulatorSlots(), graph.ModulationParameterSlots());
        }

        instance.environment_.modulation = instance.modulation_.Get();
    }

    // BeatClock 시계 이름을 재생 scene에서 푼다(3.57.44절 f7e — 노드 init 전에). 없는 이름은 무효
    // ref(출력 0)다.
    const Span<const String> beatClocks = graph.BeatClocks();
    if (!beatClocks.IsEmpty() && environment.services != nullptr &&
        environment.services->beatClocks) {
        instance.beatClocks_ = environment.services->beatClocks;
        if (!instance.beatClockRefs_.TryResize(beatClocks.Size())) {
            return Made::Failure(ErrorCode::OutOfMemory);
        }

        for (usize index = 0; index < beatClocks.Size(); ++index) {
            instance.beatClockRefs_[index] = instance.beatClocks_->Find(
                environment.services->beatScene, environment.services->beatSceneEpoch,
                beatClocks[index].View());
            if (!instance.beatClockRefs_[index].IsValid()) {
                Log::Warning(LogSoundGraphInstance,
                             "Sound graph beat clock '{Clock}' was not found in the playback "
                             "scene; its BeatClock nodes stay silent",
                             beatClocks[index].View());
            }
        }

        instance.environment_.beatClocks = instance.beatClocks_.Get();
        instance.environment_.beatClockRefs = instance.beatClockRefs_.Data();
        instance.environment_.beatClockCount = static_cast<uint32>(instance.beatClockRefs_.Size());
    }

    instance.Reset();
    return Made::Success(Move(made.Value()));
}

void* SoundGraphInstance::SlotAddress(uint32 slot) const noexcept {
    return arena_ + program_->Slots()[slot].offset;
}

const SoundGraphWaveTableBank* SoundGraphInstance::BankAt(int32 slot) const noexcept {
    if (slot < 0 || !waveTableBanks_ || static_cast<uint32>(slot) >= waveTableBanks_->count) {
        return nullptr;
    }

    return waveTableBanks_->banks[slot].Get();
}

SoundValue SoundGraphInstance::ResolveTableValue(SoundValue value) const noexcept {
    if (value.type == SoundPinType::WaveTableBank) {
        value.waveTableBankValue = BankAt(value.intValue);
    } else if (value.type == SoundPinType::WaveTableBankArray && value.arrayValue != nullptr) {
        // 상수는 프로그램 배열 테이블 안을 가리킨다 — 그 위치로 사본을 찾는다.
        const Span<const SoundGraphArray> arrays = program_->Arrays();
        const auto first = reinterpret_cast<uptr>(arrays.Data());
        const auto at = reinterpret_cast<uptr>(value.arrayValue);
        const usize index = (at - first) / sizeof(SoundGraphArray);
        if (at >= first && index < arrays.Size() && &arrays[index] == value.arrayValue) {
            value.arrayValue = bankArrayIndex_[index] != NoSoundSlot
                                   ? &bankArrays_[bankArrayIndex_[index]]
                                   : nullptr;
        }
    }

    return value;
}

Result<void> SoundGraphInstance::SetValue(uint32 input, const SoundValue& value) noexcept {
    const Span<const SoundGraphInput> inputs = program_->Inputs();
    if (input >= inputs.Size() || inputs[input].type != value.type ||
        !IsSoundValueType(value.type) ||
        (value.type == SoundPinType::WaveTable && value.arrayValue != nullptr &&
         !IsFiniteFloatArray(*value.arrayValue))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    platform::AtomicStore<platform::MemoryOrder::Release>(&values_[input], EncodeSoundValue(value));
    return Result<void>::Success();
}

Result<void> SoundGraphInstance::PrepareClipStream(const SoundGraphClip& clip,
                                                   const audio::AudioDecoderTable& decoders,
                                                   SoundGraphClipStreamingHost* host) noexcept {
    if (!clipStreams_ || !clip.stream) {
        return Result<void>::Success();
    }

    return clipStreams_->Prepare(clip, clipPlayers_.View(), decoders, host);
}

Result<void> SoundGraphInstance::Trigger(uint32 input) noexcept {
    const Span<const SoundGraphInput> inputs = program_->Inputs();
    if (input >= inputs.Size() || inputs[input].type != SoundPinType::Trigger) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 count = platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&triggers_[input]);
    platform::AtomicStore<platform::MemoryOrder::Release>(&triggers_[input], count + 1);
    return Result<void>::Success();
}

void SoundGraphInstance::ApplyConstants() noexcept {
    for (const SoundGraphConstant& constant : program_->Constants()) {
        StoreSoundBits(SlotAddress(constant.slot), constant.value.type,
                       EncodeSoundValue(ResolveTableValue(constant.value)));
    }
}

void SoundGraphInstance::InitializeNodes() noexcept {
    const Span<const SoundGraphNodeRecord> nodes = program_->Nodes();
    for (usize index = 0; index < nodes.Size(); ++index) {
        // 노드마다 자기 번호를 받는다(seed −1 난수 노드가 노드마다 다른 stream을 쓴다 — 3.57.5절).
        nodes[index].type->init(nodeStates_[index], nodes[index].settings, NodeEnvironment(index));
    }
}

SoundNodeEnvironment SoundGraphInstance::NodeEnvironment(usize index) const noexcept {
    SoundNodeEnvironment environment = environment_;
    environment.node = program_->Nodes()[index].sourceNode;
    environment.shared = shared_ ? shared_->Block(static_cast<uint32>(index)) : nullptr;
    environment.resource = nodeResources_[index];
    return environment;
}

void SoundGraphInstance::ApplyParameters() noexcept {
    // 값은 지금 값을 칸에 쓰고, trigger는 계수 차이를 frame 0, 1, …로 낸다(블록에 최대 B개 — 남은
    // 수는 다음 블록, 3.57.6절). OnPlay는 첫 블록 frame 0이다.
    const Span<const SoundGraphInput> inputs = program_->Inputs();
    for (usize index = 0; index < inputs.Size(); ++index) {
        const SoundGraphInput& input = inputs[index];
        void* slot = SlotAddress(input.slot);
        if (input.type != SoundPinType::Trigger) {
            StoreSoundBits(slot, input.type,
                           platform::AtomicLoad<platform::MemoryOrder::Acquire>(&values_[index]));
            continue;
        }

        TriggerBuffer& buffer = *static_cast<TriggerBuffer*>(slot);
        buffer.Clear();
        const uint64 total =
            platform::AtomicLoad<platform::MemoryOrder::Acquire>(&triggers_[index]);
        uint64 pending = total - triggersSeen_[index];
        if (index == SoundGraphOnPlayInput && playPending_) {
            buffer.Add(0);
        }

        if (pending > SoundGraphBlockFrames - buffer.count) {
            ++triggerCarries_;
            pending = SoundGraphBlockFrames - buffer.count;
        }

        const uint32 first = buffer.count;
        for (uint64 at = 0; at < pending; ++at) {
            buffer.Add(first + static_cast<uint32>(at));
        }

        triggersSeen_[index] += pending;
    }

    playPending_ = false;
}

Result<void> SoundGraphInstance::SetProbes(SharedPtr<SoundGraphProbeSet> probes) noexcept {
    if (probes && probes->Program() != program_.Get()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    waitingProbes_ = Move(probes);
    probesWaiting_ = true;
    CollectProbes();
    return Result<void>::Success();
}

void SoundGraphInstance::CollectProbes() noexcept {
    // AudioRT가 받은 주소는 그 묶음이 살아 있는 동안만 견준다(앞 묶음은 받은 뒤에 놓는다).
    if (platform::AtomicLoad<platform::MemoryOrder::Acquire>(&probeSeen_) != offeredProbes_.Get()) {
        return;
    }

    retiredProbes_.Reset();
    if (!probesWaiting_) {
        return;
    }

    retiredProbes_ = Move(offeredProbes_);
    offeredProbes_ = Move(waitingProbes_);
    probesWaiting_ = false;
    platform::AtomicStore<platform::MemoryOrder::Release>(&probeOffer_, offeredProbes_.Get());
}

SoundGraphProbeSet* SoundGraphInstance::AcceptProbes() noexcept {
    SoundGraphProbeSet* probes = platform::AtomicLoad<platform::MemoryOrder::Acquire>(&probeOffer_);
    platform::AtomicStore<platform::MemoryOrder::Release>(&probeSeen_, probes);
    return blockFade_.IsRetiring() ? nullptr : probes;
}

void SoundGraphInstance::RenderBlock() noexcept {
    SoundGraphProbeSet* probes = AcceptProbes();
    const SoundGeneratorWaveTableBanks* banks = waveTableBanks_.Get();
    ApplyParameters();
    usize probe = 0;
    for (; probes != nullptr && probe < probes->InputCount(); ++probe) {
        probes->Write(probe, SlotAddress(program_->Inputs()[probes->OutputAt(probe)].slot), banks);
    }

    const Span<const SoundGraphNodeRecord> nodes = program_->Nodes();
    for (usize index = 0; index < nodes.Size(); ++index) {
        const SoundGraphNodeRecord& node = nodes[index];
        SoundNodeContext context;
        context.inputs = pinAddresses_.Data() + node.firstPin;
        context.outputs = pinAddresses_.Data() + node.firstPin + node.inputCount;
        context.settings = &node.settings;
        context.environment = &environment_;
        context.frames = SoundGraphBlockFrames;
        context.mixFrame = blockMixFrame_;
        context.fade = blockFade_;
        node.type->execute(nodeStates_[index], context);
        // 칸은 뒤의 노드가 다시 쓸 수 있어 바로 읽는다(3.60b.4절).
        for (; probes != nullptr && probes->IsNodeAt(probe, static_cast<uint32>(index)); ++probe) {
            probes->Write(probe, context.outputs[probes->OutputAt(probe)], banks);
        }
    }

    if (environment_.services != nullptr) {
        PublishWatches();
    }
}

// 칸 program이 이 프로그램인 값 출력만 감시 칸에 쓴다(3.57.44절 f7a1b). 값은 release 저장,
// Trigger는 이 블록 trigger 수를 더하고 String은 쓰지 않는다. 블록 수는 마지막에 올린다(값을 본 뒤
// 읽는 제어 쪽이 acquire로 짝짓는다).
void SoundGraphInstance::PublishWatches() noexcept {
    const Span<const SoundGraphValueOutput> outputs = program_->ValueOutputs();
    for (usize index = 0; index < outputs.Size(); ++index) {
        SoundGraphWatchCell& cell = environment_.services->watches[index];
        if (platform::AtomicLoad<platform::MemoryOrder::Acquire>(&cell.program) != program_.Get()) {
            continue;
        }

        const SoundGraphValueOutput& output = outputs[index];
        const void* slot = SlotAddress(output.slot);
        if (output.type == SoundPinType::Trigger) {
            const uint32 count = static_cast<const TriggerBuffer*>(slot)->count;
            if (count != 0) {
                (void)platform::AtomicFetchAdd<platform::MemoryOrder::Release>(&cell.triggers,
                                                                               count);
            }
        } else if (output.type != SoundPinType::String) {
            platform::AtomicStore<platform::MemoryOrder::Release>(&cell.bits,
                                                                  LoadWatchBits(slot, output.type));
        }

        (void)platform::AtomicFetchAdd<platform::MemoryOrder::Release>(&cell.blocks, 1);
    }
}

const float* SoundGraphInstance::Output(uint32 channel) const noexcept {
    return static_cast<const float*>(SlotAddress(program_->OutputSlot(channel)));
}

const void* SoundGraphInstance::ValueOutput(uint32 index) const noexcept {
    return SlotAddress(program_->ValueOutputs()[index].slot);
}

uint32 SoundGraphInstance::FinishedFrame() const noexcept {
    const uint32 slot = program_->FinishedSlot();
    if (slot == NoSoundSlot) {
        return NoSoundSlot;
    }

    const TriggerBuffer& buffer = *static_cast<const TriggerBuffer*>(SlotAddress(slot));
    return buffer.count != 0 ? buffer.frames[0] : NoSoundSlot;
}

void SoundGraphInstance::Reset() noexcept {
    // 칸·노드 상태를 처음으로(무할당), 상수를 다시 쓰고 다음 블록에 OnPlay를 낸다. 그동안 온
    // trigger는 버린다(가상화 중 trigger 폐기 — 3.57.8절). 값 파라미터는 지금 값을 유지한다.
    // Clip Player가 쓰던 청크는 그 상태를 지우기 전에 놓는다(3.60.4a절).
    if (clipStreams_) {
        clipStreams_->ReleaseChunks();
    }

    // 교체로 넘겨받은 디코더는 앞 소유자의 테이블에 있다(3.60b절).
    for (SoundGraphClipStreams* streams : takenStreams_) {
        streams->ReleaseChunks();
    }

    platform::MemoryZero(arena_, arenaBytes_);
    ApplyConstants();
    InitializeNodes();
    for (usize index = 0; index < triggers_.Size(); ++index) {
        triggersSeen_[index] =
            platform::AtomicLoad<platform::MemoryOrder::Acquire>(&triggers_[index]);
    }

    playPending_ = true;
}

SoundGraphGenerator::SoundGraphGenerator(UniquePtr<SoundGraphInstance> instance) noexcept
    : instance_(Move(instance)), channels_(instance_->Program().OutputChannels()),
      sampleRate_(instance_->Environment().mixRate) {
}

uint32 SoundGraphGenerator::Channels() const noexcept {
    return channels_;
}

uint32 SoundGraphGenerator::SampleRate() const noexcept {
    return sampleRate_;
}

void SoundGraphGenerator::Generate(const audio::PlanarView& out) noexcept {
    const uint32 channels = out.channelCount;
    uint32 written = 0;
    while (written < out.frameCount) {
        if (blockRead_ >= blockValid_) {
            // 끝 뒤는 0이다(그래프를 더 돌리지 않는다).
            if (end_ != audio::NoGeneratorEndFrame) {
                for (uint32 channel = 0; channel < channels; ++channel) {
                    platform::MemoryZero(out.channels[channel] + written,
                                         static_cast<usize>(out.frameCount - written) *
                                             sizeof(float));
                }

                generated_ += out.frameCount - written;
                return;
            }

            // 상태를 잇는 시간도 이 블록의 시간이다(3.60b절).
            const uint64 begin = platform::MonotonicNanoseconds();
            // 교체(3.57.10절): 제어 쪽이 내놓은 새 인스턴스를 블록 경계에서 받는다.
            if (platform::AtomicLoad<platform::MemoryOrder::Acquire>(&replaceState_) ==
                ReplaceOffered) {
                previous_ = Move(instance_);
                instance_ = Move(incoming_);
                if (carryState_) {
                    instance_->CarryFrom(*previous_);
                }

                fadeDone_ = 0;
                platform::AtomicStore<platform::MemoryOrder::Release>(
                    &replaceState_, fadeFrames_ == 0 ? ReplaceRetired : ReplaceFading);
            }

            const bool fading = platform::AtomicLoad<platform::MemoryOrder::Relaxed>(
                                    &replaceState_) == ReplaceFading;
            // 이 블록 시작의 믹스 frame이다(3.57.44절 f7e — 시작 전 생성 frame·모름은 없음).
            const uint64 mixFrame = started_ && generated_ >= startSource_
                                        ? startMix_ + (generated_ - startSource_)
                                        : NoSoundMixFrame;
            // 새 인스턴스를 먼저 돌린다(밖과 이어진 노드가 이 순서를 쓴다 — 3.60b절).
            SoundBlockFade fade;
            fade.frames = fading ? fadeFrames_ : 0;
            fade.done = fadeDone_;
            instance_->SetBlockMixFrame(mixFrame);
            instance_->SetBlockFade(fade);
            instance_->RenderBlock();
            if (fading) {
                fade.retiring = true;
                previous_->SetBlockFade(fade);
                // 옛 인스턴스의 끝(OnFinished)은 보지 않는다 — 새 인스턴스가 끝을 정한다.
                previous_->SetBlockMixFrame(mixFrame);
                previous_->RenderBlock();
            }

            const uint64 spent = platform::MonotonicNanoseconds() - begin;
            const uint64 rendered =
                platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&renderedBlocks_);
            const uint64 total =
                platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&blockNanoseconds_);
            const uint64 peak =
                platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&maxBlockNanoseconds_);
            platform::AtomicStore<platform::MemoryOrder::Relaxed>(&renderedBlocks_, rendered + 1);
            platform::AtomicStore<platform::MemoryOrder::Relaxed>(&blockNanoseconds_,
                                                                  total + spent);
            platform::AtomicStore<platform::MemoryOrder::Relaxed>(&maxBlockNanoseconds_,
                                                                  spent > peak ? spent : peak);
            const uint32 finished = instance_->FinishedFrame();
            blockRead_ = 0;
            blockValid_ = finished == NoSoundSlot ? SoundGraphBlockFrames : finished;
            if (finished != NoSoundSlot) {
                // OnFinished frame f: [0, f)를 내고 f부터 끝이다(3.57.5절).
                end_ = generated_ + finished;
            }

            // 블록 예산: 연속 budgetBlocks_ 블록이 넘으면 이 블록을 내지 않고 끝낸다(3.57.8절).
            overBudget_ = budgetBlocks_ != 0 && spent >= budgetNanoseconds_ ? overBudget_ + 1 : 0;
            if (budgetBlocks_ != 0 && overBudget_ >= budgetBlocks_ &&
                end_ == audio::NoGeneratorEndFrame) {
                end_ = generated_;
                blockValid_ = 0;
                platform::AtomicStore<platform::MemoryOrder::Release>(&budgetStopped_, 1u);
            }

            continue;
        }

        const uint32 available = blockValid_ - blockRead_;
        const uint32 rest = out.frameCount - written;
        const uint32 count = available < rest ? available : rest;
        if (platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&replaceState_) == ReplaceFading) {
            // 선형 교차 페이드다(frame마다 새 이득 (k + 1) / fade, 옛 이득 1 − 새 이득).
            const double fade = static_cast<double>(fadeFrames_);
            for (uint32 channel = 0; channel < channels; ++channel) {
                const float* fresh = instance_->Output(channel) + blockRead_;
                const float* old = previous_->Output(channel) + blockRead_;
                float* target = out.channels[channel] + written;
                for (uint32 frame = 0; frame < count; ++frame) {
                    const double step = static_cast<double>(fadeDone_ + frame + 1) / fade;
                    const float gain = step >= 1.0 ? 1.0f : static_cast<float>(step);
                    target[frame] = fresh[frame] * gain + old[frame] * (1.0f - gain);
                }
            }

            fadeDone_ += count;
            if (fadeDone_ >= fadeFrames_) {
                platform::AtomicStore<platform::MemoryOrder::Release>(&replaceState_,
                                                                      ReplaceRetired);
            }
        } else {
            for (uint32 channel = 0; channel < channels; ++channel) {
                platform::MemoryCopy(out.channels[channel] + written,
                                     instance_->Output(channel) + blockRead_,
                                     static_cast<usize>(count) * sizeof(float));
            }
        }

        blockRead_ += count;
        written += count;
        generated_ += count;
    }
}

Result<void> SoundGraphGenerator::OfferReplacement(UniquePtr<SoundGraphInstance> next,
                                                   uint32 fadeFrames,
                                                   SoundGraphReplaceMode mode) noexcept {
    if (!next || next->Program().OutputChannels() != channels_ ||
        next->Environment().mixRate != sampleRate_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    CollectRetired();
    if (platform::AtomicLoad<platform::MemoryOrder::Acquire>(&replaceState_) != ReplaceIdle) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    carryState_ = mode == SoundGraphReplaceMode::KeepState;
    if (carryState_) {
        if (auto prepared = next->PrepareCarry(*instance_); !prepared) {
            return prepared;
        }
    }

    incoming_ = Move(next);
    fadeFrames_ = fadeFrames;
    platform::AtomicStore<platform::MemoryOrder::Release>(&replaceState_, ReplaceOffered);
    return Result<void>::Success();
}

void SoundGraphGenerator::CollectRetired() noexcept {
    if (platform::AtomicLoad<platform::MemoryOrder::Acquire>(&replaceState_) == ReplaceRetired) {
        instance_->AdoptPrevious(*previous_);
        previous_.Reset();
        platform::AtomicStore<platform::MemoryOrder::Release>(&replaceState_, ReplaceIdle);
    }
}

uint32 SoundGraphGenerator::LiveInstances() const noexcept {
    const uint32 state = platform::AtomicLoad<platform::MemoryOrder::Acquire>(&replaceState_);
    return state == ReplaceIdle ? 1u : 2u;
}

void SoundGraphGenerator::SetBudget(uint64 blockNanoseconds, uint32 blocks) noexcept {
    budgetNanoseconds_ = blockNanoseconds;
    budgetBlocks_ = blocks;
    overBudget_ = 0;
}

uint64 SoundGraphGenerator::RenderedBlocks() const noexcept {
    return platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&renderedBlocks_);
}

uint64 SoundGraphGenerator::BlockNanoseconds() const noexcept {
    return platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&blockNanoseconds_);
}

uint64 SoundGraphGenerator::MaxBlockNanoseconds() const noexcept {
    return platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&maxBlockNanoseconds_);
}

bool SoundGraphGenerator::BudgetStopped() const noexcept {
    return platform::AtomicLoad<platform::MemoryOrder::Acquire>(&budgetStopped_) != 0;
}

uint64 SoundGraphGenerator::EndFrame() const noexcept {
    return end_;
}

void SoundGraphGenerator::Reset() noexcept {
    // 페이드 중이면 끝낸다. 옛 인스턴스가 이은 노드의 짝(3.60b절)이 처음 상태로 돌아간다.
    if (platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&replaceState_) == ReplaceFading) {
        platform::AtomicStore<platform::MemoryOrder::Release>(&replaceState_, ReplaceRetired);
    }

    instance_->Reset();
    blockRead_ = SoundGraphBlockFrames;
    blockValid_ = SoundGraphBlockFrames;
    generated_ = 0;
    end_ = audio::NoGeneratorEndFrame;
    overBudget_ = 0;
    started_ = false;
}

void SoundGraphGenerator::Started(uint64 mixFrame, uint64 sourceFrame) noexcept {
    started_ = true;
    startMix_ = mixFrame;
    startSource_ = sourceFrame;
}

} // namespace rocks::soundgraph
