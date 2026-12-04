#pragma once

#include <Audio/AudioFormat.h>
#include <AudioAssets/SoundPcm.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Assert.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// SoundGraph 값 타입과 노드 종류 표다(Docs/Design/AudioSystem 3.57.3·3.57.9절 — UE MetaSound
// 데이터 타입·FTrigger·노드 등록 대응).
// - 핀은 모두 값이다(Trigger도 값 타입 — 노드 그래프 Data 핀). Audio는 그래프 블록(B frame) mono
//   버퍼, Trigger는 블록 안 frame 목록, 나머지는 블록마다 값 하나다.
// - 노드 종류는 함수 표(설명·상태 크기·초기화·실행)다. 상태는 인스턴스 arena 안의 byte이고
//   초기화(=재시작)·실행은 AudioRT에서 무할당·무잠금이다.
namespace rocks::soundgraph {

// 그래프 블록 frame 수다(3.57.5절 — 믹서 블록과 독립, 프로그램 상수).
inline constexpr uint32 SoundGraphBlockFrames = 256;

// 노드 하나의 핀 상한, 노드 설정 칸 수, 그래프 노드·입력 상한, 배열 길이 상한이다.
inline constexpr uint32 MaxSoundNodePins = 64;
inline constexpr uint32 SoundNodeSettingCount = 4;
inline constexpr uint32 MaxSoundGraphNodes = 4096;
inline constexpr uint32 MaxSoundGraphInputs = 256;
inline constexpr uint32 MaxSoundGraphArray = 256;
// Clip 값의 "clip 없음" 번호다(SoundValue::intValue — 빌더 clip 표 번호, 3.57.17절). 연결도
// 기본값도 없는 Clip 입력은 clip 없음이다.
inline constexpr int32 NoSoundClip = -1;

// 핀 타입이다(3.57.3절).
enum class SoundPinType : uint8 {
    Audio,
    Trigger,
    Float,
    Int,
    Bool,
    Time,
    Clip,
    String,
    FloatArray,
    IntArray,
    BoolArray,
    ClipArray,
    StringArray
};

inline constexpr uint32 SoundPinTypeCount = 13;

// 블록 안 trigger frame 목록이다(오름차순·중복 없음 — 용량은 블록 frame 수라 넘치지 않는다).
struct TriggerBuffer {
    uint32 count = 0;
    uint16 frames[SoundGraphBlockFrames] = {};

    void Clear() noexcept {
        count = 0;
    }

    // frame에 trigger를 더한다(정렬 삽입 — UE FTrigger::TriggerFrame처럼 어느 순서로 더해도
    // 오름차순). 이미 있는 frame이면 무시한다(같은 frame 중복 없음 — 3.57.3절, UE는 중복을 둔다:
    // 07장). frame은 블록 안이어야 한다.
    void Add(uint32 frame) noexcept {
        ROCKS_ASSERT(frame < SoundGraphBlockFrames);
        uint32 at = count;
        while (at != 0 && frames[at - 1] > frame) {
            --at;
        }

        if (at != 0 && frames[at - 1] == frame) {
            return;
        }

        for (uint32 index = count; index > at; --index) {
            frames[index] = frames[index - 1];
        }

        frames[at] = static_cast<uint16>(frame);
        ++count;
    }

    // 블록을 trigger로 나눠 처리한다(UE FTrigger::ExecuteBlock): pre(0, 첫 trigger)를 한 번(첫
    // trigger가 0이면 부르지 않는다), trigger마다 on(trigger frame, 다음 trigger 또는 블록 끝)이다.
    template <class Pre, class On>
    void ExecuteBlock(uint32 blockFrames, Pre&& pre, On&& on) const noexcept {
        const uint32 first = count != 0 ? frames[0] : blockFrames;
        if (first > 0) {
            pre(0u, first);
        }

        for (uint32 index = 0; index < count; ++index) {
            const uint32 end = index + 1 < count ? frames[index + 1] : blockFrames;
            on(static_cast<uint32>(frames[index]), end);
        }
    }

    bool IsTriggered() const noexcept {
        return count != 0;
    }

    // frame보다 뒤 trigger를 지운다(UE FTrigger::RemoveAfter — frame 0이면 모두).
    void RemoveAfter(uint32 frame) noexcept {
        if (frame == 0) {
            count = 0;
            return;
        }

        while (count != 0 && frames[count - 1] > frame) {
            --count;
        }
    }
};

// 그래프가 읽는 clip이다(제어 쪽이 쥐는 스냅숏 — AudioRT는 원시 포인터만 본다, 3.57.5절).
struct SoundGraphClip {
    SharedPtr<const SoundPcm> pcm;
};

// 핀 기본값·상수·파라미터 값이다(값 타입만 — Audio·Trigger는 없다). Clip은 SoundGraphClip 포인터
// (제어 쪽 소유)다.
struct SoundValue {
    SoundPinType type = SoundPinType::Float;
    float floatValue = 0.0f;
    int32 intValue = 0;
    bool boolValue = false;
    double timeValue = 0.0;
    const SoundGraphClip* clipValue = nullptr;

    static SoundValue Float(float value) noexcept {
        SoundValue result;
        result.type = SoundPinType::Float;
        result.floatValue = value;
        return result;
    }

    static SoundValue Int(int32 value) noexcept {
        SoundValue result;
        result.type = SoundPinType::Int;
        result.intValue = value;
        return result;
    }

    static SoundValue Bool(bool value) noexcept {
        SoundValue result;
        result.type = SoundPinType::Bool;
        result.boolValue = value;
        return result;
    }

    static SoundValue Time(double seconds) noexcept {
        SoundValue result;
        result.type = SoundPinType::Time;
        result.timeValue = seconds;
        return result;
    }

    // type의 빈 값이다(Clip은 clip 없음).
    static SoundValue Of(SoundPinType type) noexcept {
        SoundValue result;
        result.type = type;
        result.intValue = type == SoundPinType::Clip ? NoSoundClip : 0;
        return result;
    }
};

// 노드 고정 설정이다(UE constructor 핀 — 노드마다 뜻이 다르다, 프로그램 상수).
struct SoundNodeSettings {
    int32 ints[SoundNodeSettingCount] = {};
    float floats[SoundNodeSettingCount] = {};
};

// 핀 설명이다(이름은 노드 안에서 유일 — 정적 수명 문자열).
struct SoundPinDesc {
    StringView name;
    SoundPinType type = SoundPinType::Float;
    // 입력 핀의 기본값(이어지지 않으면 이 값 — Audio는 무음, Trigger는 없음)이다.
    SoundValue defaultValue;
};

// 설정으로 정해진 노드의 핀 목록이다.
struct SoundNodeLayout {
    uint32 inputCount = 0;
    uint32 outputCount = 0;
    SoundPinDesc inputs[MaxSoundNodePins];
    SoundPinDesc outputs[MaxSoundNodePins];

    void AddInput(StringView name, SoundPinType type, SoundValue value = {}) noexcept {
        ROCKS_ASSERT(inputCount < MaxSoundNodePins);
        // Clip 입력의 기본값은 늘 clip 없음이다(literal clip 기본값은 없다).
        value = type == SoundPinType::Clip ? SoundValue::Of(type) : value;
        value.type = type;
        inputs[inputCount++] = SoundPinDesc{name, type, value};
    }

    void AddOutput(StringView name, SoundPinType type) noexcept {
        ROCKS_ASSERT(outputCount < MaxSoundNodePins);
        outputs[outputCount++] = SoundPinDesc{name, type, SoundValue::Of(type)};
    }
};

// 노드 생성 문맥이다(3.57.3절 — UE 환경값).
struct SoundNodeEnvironment {
    uint32 mixRate = audio::DefaultMixSampleRate;
    uint32 blockFrames = SoundGraphBlockFrames;
    uint64 playbackId = 0;
    uint64 seed = 0;
    bool preview = false;
    // 노드 init에서만 의미가 있다: 프로그램 안 노드 번호(빌더 순서 — 난수 노드의 seed −1
    // stream, 3.57.5절).
    uint32 node = 0;
};

// 노드 실행 문맥이다(AudioRT). 입력·출력은 칸 포인터 배열이고 타입은 노드 설명과 같다.
struct SoundNodeContext {
    void* const* inputs = nullptr;
    void* const* outputs = nullptr;
    const SoundNodeSettings* settings = nullptr;
    const SoundNodeEnvironment* environment = nullptr;
    uint32 frames = SoundGraphBlockFrames;

    const float* AudioIn(uint32 pin) const noexcept {
        return static_cast<const float*>(inputs[pin]);
    }

    float* AudioOut(uint32 pin) const noexcept {
        return static_cast<float*>(outputs[pin]);
    }

    const TriggerBuffer& TriggerIn(uint32 pin) const noexcept {
        return *static_cast<const TriggerBuffer*>(inputs[pin]);
    }

    TriggerBuffer& TriggerOut(uint32 pin) const noexcept {
        return *static_cast<TriggerBuffer*>(outputs[pin]);
    }

    float FloatIn(uint32 pin) const noexcept {
        return *static_cast<const float*>(inputs[pin]);
    }

    float& FloatOut(uint32 pin) const noexcept {
        return *static_cast<float*>(outputs[pin]);
    }

    int32 IntIn(uint32 pin) const noexcept {
        return *static_cast<const int32*>(inputs[pin]);
    }

    int32& IntOut(uint32 pin) const noexcept {
        return *static_cast<int32*>(outputs[pin]);
    }

    bool BoolIn(uint32 pin) const noexcept {
        return *static_cast<const bool*>(inputs[pin]);
    }

    bool& BoolOut(uint32 pin) const noexcept {
        return *static_cast<bool*>(outputs[pin]);
    }

    double TimeIn(uint32 pin) const noexcept {
        return *static_cast<const double*>(inputs[pin]);
    }

    double& TimeOut(uint32 pin) const noexcept {
        return *static_cast<double*>(outputs[pin]);
    }

    const SoundGraphClip* ClipIn(uint32 pin) const noexcept {
        return *static_cast<const SoundGraphClip* const*>(inputs[pin]);
    }
};

// 노드 종류다(3.57.9절). id는 안정 이름(`Sound.ClipPlayer`), version은 노드 등록 버전이다.
// - describe: 설정 → 핀 목록(설정이 범위 밖이면 InvalidArgument).
// - stateBytes: 상태 byte 수(16 byte 정렬로 배치된다 — 0 가능).
// - init: 상태 초기화(생성·재시작 — AudioRT에서도 부른다, 무할당).
// - execute: 블록 하나(AudioRT — 출력 칸을 모두 쓴다).
struct SoundNodeType {
    StringView id;
    uint32 version = 1;
    Result<void> (*describe)(const SoundNodeSettings& settings,
                             SoundNodeLayout& layout) noexcept = nullptr;
    usize (*stateBytes)(const SoundNodeSettings& settings,
                        const SoundNodeEnvironment& environment) noexcept = nullptr;
    void (*init)(void* state, const SoundNodeSettings& settings,
                 const SoundNodeEnvironment& environment) noexcept = nullptr;
    void (*execute)(void* state, const SoundNodeContext& context) noexcept = nullptr;
};

// 등록된 노드 종류 표다(이 빌드의 노드 — 대응표 3.57.A의 단계별).
ROCKS_SOUNDGRAPH_API Span<const SoundNodeType* const> SoundNodeTypes() noexcept;

// id로 찾는다(없으면 null).
ROCKS_SOUNDGRAPH_API const SoundNodeType* FindSoundNodeType(StringView id) noexcept;

// 칸 하나의 byte 수(타입별 — Audio는 블록 float, Trigger는 TriggerBuffer, 나머지 8)다.
ROCKS_SOUNDGRAPH_API usize SoundSlotBytes(SoundPinType type) noexcept;

} // namespace rocks::soundgraph
