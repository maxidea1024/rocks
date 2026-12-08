#pragma once

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <SoundGraph/SoundGraphTypes.h>

// 노드 하나를 그래프 없이 블록 단위로 돌리는 시험 도구다(Docs/Design/AudioSystem 3.57.24절 — 노드
// 단위 시험). 설명(describe)대로 입력·출력 칸을 잡고, 시험이 입력 칸을 채운 뒤 Run으로 한 블록을
// 실행한다.
namespace sound_node_harness {

using namespace rocks;
using namespace rocks::soundgraph;

// 칸 하나의 저장소다(가장 큰 칸 = Audio 블록·TriggerBuffer).
struct alignas(16) HarnessSlot {
    uint8 bytes[sizeof(TriggerBuffer) > sizeof(float) * SoundGraphBlockFrames
                    ? sizeof(TriggerBuffer)
                    : sizeof(float) * SoundGraphBlockFrames] = {};
};

class NodeHarness {
public:
    // withResource면 노드 자원(있으면)을 인스턴스처럼 만든다. 기본은 자원 없이(자원을 null로 받는
    // 노드의 자원 없는 경로 — limiter 없이 DSP만 볼 때). waveTableBanks는 인스턴스 bank 표다(자원
    // 크기 — 3.57.47절 f10e1).
    NodeHarness(StringView id, const SoundNodeSettings& settings, uint64 seed = 0, uint32 node = 0,
                bool withResource = false,
                const SoundGeneratorWaveTableBanks* waveTableBanks = nullptr) noexcept
        : allocator_(), slots_(allocator_), state_(allocator_), resource_(allocator_),
          settings_(settings) {
        type_ = FindSoundNodeType(id);
        if (type_ == nullptr || !type_->describe(settings_, layout_)) {
            platform::Fatal("Sound node harness could not describe the node");
        }

        environment_.seed = seed;
        environment_.node = node;
        environment_.waveTableBanks = waveTableBanks;
        if (!slots_.TryResize(layout_.inputCount + layout_.outputCount) ||
            !state_.TryResize(type_->stateBytes(settings_, environment_) / sizeof(HarnessSlot) +
                              1)) {
            platform::Fatal("Sound node harness could not allocate");
        }

        for (uint32 pin = 0; pin < layout_.inputCount + layout_.outputCount; ++pin) {
            pointers_[pin] = slots_[pin].bytes;
        }

        // 입력 기본값을 칸에 쓴다.
        for (uint32 pin = 0; pin < layout_.inputCount; ++pin) {
            const SoundValue& value = layout_.inputs[pin].defaultValue;
            switch (layout_.inputs[pin].type) {
            case SoundPinType::Float:
                SetFloat(pin, value.floatValue);
                break;
            case SoundPinType::Int:
                SetInt(pin, value.intValue);
                break;
            case SoundPinType::Bool:
                SetBool(pin, value.boolValue);
                break;
            case SoundPinType::Time:
                SetTime(pin, value.timeValue);
                break;
            default:
                break;
            }
        }

        // 노드 자원(3.57.38절)은 인스턴스처럼 init 전에 만든다.
        if (withResource && type_->resourceBytes != nullptr) {
            if (!resource_.TryResize(
                    type_->resourceBytes(settings_, environment_) / sizeof(HarnessSlot) + 1) ||
                !type_->createResource(resource_.Data()->bytes, settings_, environment_,
                                       allocator_)) {
                platform::Fatal("Sound node harness could not create the node resource");
            }

            hasResource_ = true;
            environment_.resource = resource_.Data()->bytes;
        }

        type_->init(state_.Data()->bytes, settings_, environment_);
    }

    ~NodeHarness() noexcept {
        if (hasResource_) {
            type_->destroyResource(resource_.Data()->bytes);
        }
    }

    NodeHarness(const NodeHarness&) = delete;
    NodeHarness& operator=(const NodeHarness&) = delete;

    TriggerBuffer& TriggerIn(uint32 pin) noexcept {
        return *reinterpret_cast<TriggerBuffer*>(slots_[pin].bytes);
    }

    float* AudioIn(uint32 pin) noexcept {
        return reinterpret_cast<float*>(slots_[pin].bytes);
    }

    void SetFloat(uint32 pin, float value) noexcept {
        platform::MemoryCopy(slots_[pin].bytes, &value, sizeof(value));
    }

    void SetInt(uint32 pin, int32 value) noexcept {
        platform::MemoryCopy(slots_[pin].bytes, &value, sizeof(value));
    }

    void SetBool(uint32 pin, bool value) noexcept {
        platform::MemoryCopy(slots_[pin].bytes, &value, sizeof(value));
    }

    void SetTime(uint32 pin, double seconds) noexcept {
        platform::MemoryCopy(slots_[pin].bytes, &seconds, sizeof(seconds));
    }

    // 입력 trigger를 비운다.
    // 배열 입력 view다(원소 저장소는 호출자 소유 — Run 동안 살아 있어야 한다).
    void SetArray(uint32 pin, const SoundArrayView& view) noexcept {
        *reinterpret_cast<SoundArrayView*>(slots_[pin].bytes) = view;
    }

    void SetClip(uint32 pin, const SoundGraphClip* clip) noexcept {
        *reinterpret_cast<const SoundGraphClip**>(slots_[pin].bytes) = clip;
    }

    void SetString(uint32 pin, const SoundGraphString* text) noexcept {
        *reinterpret_cast<const SoundGraphString**>(slots_[pin].bytes) = text;
    }

    // WaveTable 칸이다(표는 호출자 소유 — Run 동안 살아 있어야 한다).
    void SetWaveTable(uint32 pin, const SoundWaveTableView& view) noexcept {
        *reinterpret_cast<SoundWaveTableView*>(slots_[pin].bytes) = view;
    }

    void SetWaveTableBank(uint32 pin, const SoundGraphWaveTableBank* bank) noexcept {
        *reinterpret_cast<const SoundGraphWaveTableBank**>(slots_[pin].bytes) = bank;
    }

    SoundWaveTableView WaveTableOut(uint32 pin) noexcept {
        return *reinterpret_cast<const SoundWaveTableView*>(slots_[layout_.inputCount + pin].bytes);
    }

    // 노드 실행 서비스 칸이다(Run 전에 — 계수·로그를 보는 시험).
    void SetServices(SoundGraphServices* services) noexcept {
        environment_.services = services;
    }

    SoundArrayView ArrayOut(uint32 pin) noexcept {
        return *reinterpret_cast<const SoundArrayView*>(slots_[layout_.inputCount + pin].bytes);
    }

    const SoundGraphString* StringOut(uint32 pin) noexcept {
        return *reinterpret_cast<const SoundGraphString* const*>(
            slots_[layout_.inputCount + pin].bytes);
    }

    void ClearTriggers() noexcept {
        for (uint32 pin = 0; pin < layout_.inputCount; ++pin) {
            if (layout_.inputs[pin].type == SoundPinType::Trigger) {
                TriggerIn(pin).Clear();
            }
        }
    }

    // 노드를 다시 초기화한다(인스턴스 Reset처럼 — 같은 자원으로 init만 다시 부른다).
    void Reinit() noexcept {
        type_->init(state_.Data()->bytes, settings_, environment_);
    }

    // 한 블록을 실행한다(뒤에 입력 trigger를 비운다).
    void Run() noexcept {
        SoundNodeContext context;
        context.inputs = pointers_;
        context.outputs = pointers_ + layout_.inputCount;
        context.settings = &settings_;
        context.environment = &environment_;
        context.frames = SoundGraphBlockFrames;
        type_->execute(state_.Data()->bytes, context);
        ClearTriggers();
    }

    const TriggerBuffer& TriggerOut(uint32 pin) noexcept {
        return *reinterpret_cast<const TriggerBuffer*>(slots_[layout_.inputCount + pin].bytes);
    }

    const float* AudioOut(uint32 pin) noexcept {
        return reinterpret_cast<const float*>(slots_[layout_.inputCount + pin].bytes);
    }

    float FloatOut(uint32 pin) noexcept {
        float value = 0.0f;
        platform::MemoryCopy(&value, slots_[layout_.inputCount + pin].bytes, sizeof(value));
        return value;
    }

    int32 IntOut(uint32 pin) noexcept {
        int32 value = 0;
        platform::MemoryCopy(&value, slots_[layout_.inputCount + pin].bytes, sizeof(value));
        return value;
    }

    bool BoolOut(uint32 pin) noexcept {
        bool value = false;
        platform::MemoryCopy(&value, slots_[layout_.inputCount + pin].bytes, sizeof(value));
        return value;
    }

    double TimeOut(uint32 pin) noexcept {
        double value = 0.0;
        platform::MemoryCopy(&value, slots_[layout_.inputCount + pin].bytes, sizeof(value));
        return value;
    }

    const SoundNodeLayout& Layout() const noexcept {
        return layout_;
    }

private:
    SystemAllocator allocator_;
    Array<HarnessSlot> slots_;
    Array<HarnessSlot> state_;
    Array<HarnessSlot> resource_;
    bool hasResource_ = false;
    SoundNodeSettings settings_;
    SoundNodeEnvironment environment_;
    SoundNodeLayout layout_;
    const SoundNodeType* type_ = nullptr;
    void* pointers_[MaxSoundNodePins * 2] = {};
};

// 출력 trigger frame이 expected와 같은가.
inline bool SameFrames(const TriggerBuffer& buffer,
                       std::initializer_list<uint32> expected) noexcept {
    if (buffer.count != expected.size()) {
        return false;
    }

    uint32 index = 0;
    for (const uint32 frame : expected) {
        if (buffer.frames[index++] != frame) {
            return false;
        }
    }

    return true;
}

// settings ints[0]·ints[1]이다.
inline SoundNodeSettings Ints(int32 first, int32 second = 0) noexcept {
    SoundNodeSettings settings;
    settings.ints[0] = first;
    settings.ints[1] = second;
    return settings;
}

} // namespace sound_node_harness
