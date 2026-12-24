#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>
#include <SoundGraph/SoundGraphProbes.h>

// 재생 중인 그래프의 중간 출력 감시다(Docs/Design/AudioSystem 3.60b.4절).
namespace rocks::soundgraph {

namespace {

template <typename T>
uint64 ToBits(T value) noexcept {
    static_assert(sizeof(T) <= sizeof(uint64));
    uint64 bits = 0;
    platform::MemoryCopy(&bits, &value, sizeof(T));
    return bits;
}

template <typename T>
T FromBits(uint64 bits) noexcept {
    T value{};
    platform::MemoryCopy(&value, &bits, sizeof(T));
    return value;
}

} // namespace

SoundGraphProbeReading ReadFixedSoundValue(const SoundGraphProgram& program,
                                           const SoundValue& value) noexcept {
    SoundGraphProbeReading reading;
    reading.type = value.type;
    reading.hasValue = true;
    reading.isNew = true;
    const auto isIn = [&](usize size) noexcept {
        return value.intValue >= 0 && static_cast<usize>(value.intValue) < size;
    };

    switch (value.type) {
    case SoundPinType::Float:
        reading.number = static_cast<double>(value.floatValue);
        break;
    case SoundPinType::Audio:
        reading.number = static_cast<double>(math::Abs(value.floatValue));
        break;
    case SoundPinType::Time:
        reading.number = value.timeValue;
        break;
    case SoundPinType::Int:
        reading.integer = value.intValue;
        break;
    case SoundPinType::Bool:
        reading.integer = value.boolValue ? 1 : 0;
        break;
    case SoundPinType::Trigger:
        break;
    case SoundPinType::Clip:
        reading.integer = isIn(program.Clips().Size()) ? value.intValue : -1;
        break;
    case SoundPinType::WaveTableBank:
        reading.integer = value.intValue;
        break;
    case SoundPinType::String: {
        if (value.intValue == NoSoundString) {
            break;
        }

        if (!isIn(program.Strings().Size())) {
            reading.hasValue = false;
            reading.isNew = false;
            break;
        }

        const StringView text =
            program.Strings()[static_cast<usize>(value.intValue)].text.View().LeftBytesAtCodePoint(
                SoundGraphProbeTextBytes);
        if (!text.IsEmpty()) {
            platform::MemoryCopy(reading.text, text.Data(), text.ByteCount());
        }

        reading.textBytes = static_cast<uint32>(text.ByteCount());
        break;
    }
    default:
        // 배열과 WaveTable이다(원소 수).
        if (value.intValue == NoSoundArray) {
            break;
        }

        reading.hasValue = isIn(program.Arrays().Size());
        reading.isNew = reading.hasValue;
        if (reading.hasValue) {
            reading.integer =
                static_cast<int64>(program.Arrays()[static_cast<usize>(value.intValue)].count);
        }

        break;
    }

    return reading;
}

SoundGraphProbeSet::SoundGraphProbeSet(Allocator& allocator) noexcept
    : cells_(allocator), order_(allocator) {
}

Result<SharedPtr<SoundGraphProbeSet>>
SoundGraphProbeSet::TryCreate(Allocator& allocator, SharedPtr<const SoundGraphProgram> program,
                              Span<const SoundGraphProbe> probes) noexcept {
    using Made = Result<SharedPtr<SoundGraphProbeSet>>;
    if (!program) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    if (probes.Size() > MaxSoundGraphProbes) {
        return Made::Failure(ErrorCode::CapacityExceeded);
    }

    auto made = SharedPtr<SoundGraphProbeSet>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    SoundGraphProbeSet& set = *made.Value();
    Array<uint32> sorted(allocator);
    if (!set.cells_.TryResize(probes.Size()) || !set.order_.TryResize(probes.Size()) ||
        !sorted.TryResize(probes.Size())) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    const Span<const SoundGraphNodeRecord> nodes = program->Nodes();
    for (usize index = 0; index < probes.Size(); ++index) {
        const SoundGraphProbe& probe = probes[index];
        const bool input = probe.kind == SoundGraphProbeKind::GraphInput;
        if (input ? probe.output >= program->Inputs().Size()
                  : probe.node >= nodes.Size() || probe.output >= nodes[probe.node].outputCount) {
            return Made::Failure(ErrorCode::InvalidArgument);
        }

        sorted[index] = static_cast<uint32>(index);
    }

    // 입력이 앞, 노드 출력은 실행 순서다.
    const auto rank = [&](uint32 index) noexcept {
        const SoundGraphProbe& probe = probes[index];
        return probe.kind == SoundGraphProbeKind::GraphInput ? uint64{0} : uint64{probe.node} + 1;
    };
    algo::Sort(sorted.View(), [&](uint32 left, uint32 right) noexcept {
        const uint64 leftRank = rank(left);
        const uint64 rightRank = rank(right);
        return leftRank != rightRank ? leftRank < rightRank : left < right;
    });

    for (usize at = 0; at < sorted.Size(); ++at) {
        const SoundGraphProbe& probe = probes[sorted[at]];
        Cell& cell = set.cells_[at];
        cell.output = probe.output;
        set.order_[sorted[at]] = static_cast<uint32>(at);
        if (probe.kind == SoundGraphProbeKind::GraphInput) {
            cell.node = InputNode;
            cell.type = program->Inputs()[probe.output].type;
            ++set.inputCount_;
            continue;
        }

        const SoundGraphNodeRecord& node = nodes[probe.node];
        SoundNodeLayout layout;
        if (auto described = node.type->describe(node.settings, layout); !described) {
            return Made::Failure(described.Error());
        }

        cell.node = probe.node;
        cell.type = layout.outputs[probe.output].type;
    }

    set.program_ = Move(program);
    return Made::Success(Move(made.Value()));
}

void SoundGraphProbeSet::Write(usize at, const void* slot,
                               const SoundGeneratorWaveTableBanks* banks) noexcept {
    using platform::MemoryOrder;
    Cell& cell = cells_[at];
    const auto store = [&](uint64 bits) noexcept {
        platform::AtomicStore<MemoryOrder::Relaxed>(&cell.bits, bits);
    };

    switch (cell.type) {
    case SoundPinType::Float:
        store(ToBits(*static_cast<const float*>(slot)));
        break;
    case SoundPinType::Int:
        store(ToBits(static_cast<int64>(*static_cast<const int32*>(slot))));
        break;
    case SoundPinType::Bool:
        store(*static_cast<const bool*>(slot) ? 1u : 0u);
        break;
    case SoundPinType::Time:
        store(ToBits(*static_cast<const double*>(slot)));
        break;
    case SoundPinType::Trigger:
        platform::AtomicStore<MemoryOrder::Relaxed>(
            &cell.triggers, cell.triggers + static_cast<const TriggerBuffer*>(slot)->count);
        break;
    case SoundPinType::Audio: {
        const float* samples = static_cast<const float*>(slot);
        float peak = 0.0f;
        for (uint32 frame = 0; frame < SoundGraphBlockFrames; ++frame) {
            const float size = math::Abs(samples[frame]);
            peak = size > peak ? size : peak;
        }

        // 읽는 쪽이 그사이 0으로 되돌리면 이 블록의 값부터 다시 센다.
        uint64 seen = platform::AtomicLoad<MemoryOrder::Relaxed>(&cell.bits);
        while (peak > FromBits<float>(seen) &&
               !platform::AtomicCompareExchangeWeak(&cell.bits, seen, ToBits(peak))) {
        }

        break;
    }
    case SoundPinType::String: {
        const auto* string = *static_cast<const SoundGraphString* const*>(slot);
        const StringView text = (string != nullptr ? string->text.View() : StringView())
                                    .LeftBytesAtCodePoint(SoundGraphProbeTextBytes);
        uint64 words[TextWords] = {};
        if (!text.IsEmpty()) {
            platform::MemoryCopy(words, text.Data(), text.ByteCount());
        }

        // 읽는 쪽은 앞뒤 번호가 같은 짝수일 때만 받는다.
        const uint64 sequence = cell.textSequence;
        platform::AtomicStore<MemoryOrder::Relaxed>(&cell.textSequence, sequence + 1);
        platform::AtomicThreadFence<MemoryOrder::Release>();
        for (usize word = 0; word < TextWords; ++word) {
            platform::AtomicStore<MemoryOrder::Relaxed>(&cell.text[word], words[word]);
        }

        platform::AtomicStore<MemoryOrder::Relaxed>(&cell.textBytes, text.ByteCount());
        platform::AtomicStore<MemoryOrder::Release>(&cell.textSequence, sequence + 2);
        break;
    }
    case SoundPinType::Clip: {
        const auto* clip = *static_cast<const SoundGraphClip* const*>(slot);
        int64 found = -1;
        const Span<const SoundGraphClip> clips = program_->Clips();
        for (usize index = 0; clip != nullptr && index < clips.Size(); ++index) {
            found = &clips[index] == clip ? static_cast<int64>(index) : found;
        }

        store(ToBits(found));
        break;
    }
    case SoundPinType::WaveTableBank: {
        const auto* bank = *static_cast<const SoundGraphWaveTableBank* const*>(slot);
        int64 found = -1;
        for (uint32 index = 0; bank != nullptr && banks != nullptr && index < banks->count;
             ++index) {
            found = banks->banks[index].Get() == bank ? int64{index} : found;
        }

        store(ToBits(found));
        break;
    }
    default:
        if (IsSoundArrayType(cell.type)) {
            store(ToBits(int64{static_cast<const SoundArrayView*>(slot)->count}));
        }

        break;
    }

    platform::AtomicStore<MemoryOrder::Release>(&cell.blocks, cell.blocks + 1);
}

SoundGraphProbeReading SoundGraphProbeSet::Read(usize index) noexcept {
    using platform::MemoryOrder;
    SoundGraphProbeReading reading;
    Cell& cell = cells_[order_[index]];
    reading.type = cell.type;
    const uint64 blocks = platform::AtomicLoad<MemoryOrder::Acquire>(&cell.blocks);
    reading.hasValue = blocks != 0;
    if (!reading.hasValue) {
        return reading;
    }

    reading.isNew = blocks != cell.readBlocks;
    cell.readBlocks = blocks;

    const uint64 bits = platform::AtomicLoad<MemoryOrder::Relaxed>(&cell.bits);
    switch (cell.type) {
    case SoundPinType::Float:
        reading.number = static_cast<double>(FromBits<float>(bits));
        break;
    case SoundPinType::Time:
        reading.number = FromBits<double>(bits);
        break;
    case SoundPinType::Audio:
        reading.number =
            static_cast<double>(FromBits<float>(platform::AtomicExchange(&cell.bits, uint64{0})));
        // blocks를 읽은 뒤에 쓰인 최대도 여기서 꺼낸다. 이번 값으로 보이지 않으면 사라진다.
        reading.isNew = reading.isNew || reading.number > 0.0;
        break;
    case SoundPinType::Trigger: {
        const uint64 total = platform::AtomicLoad<MemoryOrder::Relaxed>(&cell.triggers);
        reading.triggers = total - cell.readTriggers;
        cell.readTriggers = total;
        break;
    }
    case SoundPinType::String: {
        // 쓰는 블록과 겹치면 다시 읽는다. 블록 사이가 복사보다 훨씬 길어 곧 끝난다.
        uint64 words[TextWords] = {};
        uint64 before = 0;
        uint64 after = 0;
        do {
            before = platform::AtomicLoad<MemoryOrder::Acquire>(&cell.textSequence);
            for (usize word = 0; word < TextWords; ++word) {
                words[word] = platform::AtomicLoad<MemoryOrder::Relaxed>(&cell.text[word]);
            }

            reading.textBytes =
                static_cast<uint32>(platform::AtomicLoad<MemoryOrder::Relaxed>(&cell.textBytes));
            platform::AtomicThreadFence<MemoryOrder::Acquire>();
            after = platform::AtomicLoad<MemoryOrder::Relaxed>(&cell.textSequence);
        } while (before != after || (before & 1u) != 0);

        platform::MemoryCopy(reading.text, words, sizeof(reading.text));
        break;
    }
    default:
        reading.integer = FromBits<int64>(bits);
        break;
    }

    return reading;
}

} // namespace rocks::soundgraph
