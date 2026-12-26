#pragma once

#include <Audio/AudioFormat.h>
#include <Audio/WaveTable.h>
#include <AudioAssets/SoundClipData.h>
#include <AudioAssets/SoundPcm.h>
#include <AudioAssets/SoundStreamData.h>
#include <AudioAssets/WaveTableBankData.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Platform/Memory.h>

// SoundGraph 값 타입과 노드 종류 표다(Docs/Design/AudioSystem 3.57.3·3.57.9절 — UE MetaSound
// 데이터 타입·FTrigger·노드 등록 대응).
// - 핀은 모두 값이다(Trigger도 값 타입 — 노드 그래프 Data 핀). Audio는 그래프 블록(B frame) mono
//   버퍼, Trigger는 블록 안 frame 목록, 나머지는 블록마다 값 하나다.
// - 노드 종류는 함수 표(설명·상태 크기·초기화·실행)다. 상태는 인스턴스 arena 안의 byte이고
//   초기화(=재시작)·실행은 AudioRT에서 무할당·무잠금이다.
namespace rocks {

struct SoundGeneratorWaveTableBanks;

} // namespace rocks

namespace rocks::soundgraph {

class SoundGraphClipStreams;
struct SoundGraphServices;
struct SoundGraphTransmitChannel;
struct SoundGraphModulation;
class SoundGraphBeatClocks;
struct SoundGraphBeatClockRef;

// Clip Player 런타임 노드 id다(3.57.9절).
inline constexpr StringView SoundClipPlayerNodeId = "Sound.ClipPlayer";

// 그래프 블록 frame 수다(3.57.5절 — 믹서 블록과 독립, 프로그램 상수).
inline constexpr uint32 SoundGraphBlockFrames = 256;

// 노드 하나의 핀 상한, 노드 설정 칸 수, 그래프 노드·입력 상한, 배열 길이 상한이다.
inline constexpr uint32 MaxSoundNodePins = 64;
inline constexpr uint32 SoundNodeSettingCount = 4;
inline constexpr uint32 MaxSoundGraphNodes = 4096;
inline constexpr uint32 MaxSoundGraphInputs = 256;
// 이름 붙은 값 출력 상한이다(3.57.44절 f7a1 — 출력 감시·Patch 출력).
inline constexpr uint32 MaxSoundGraphValueOutputs = 64;
// 프로그램 하나의 Send·Receive 주소 수 상한이다(3.57.44절 f7b).
inline constexpr uint32 MaxSoundGraphAddresses = 64;
// 프로그램 하나의 모듈레이터 칸·모듈레이션 매개변수 칸 수 상한이다(3.57.44절 f7c — 에셋 표).
inline constexpr uint32 MaxSoundGraphModulators = 16;
inline constexpr uint32 MaxSoundGraphModulationParameters = 16;
// 프로그램 하나의 신호 버스 칸 수 상한이다(3.57.44절 f7d — 에셋 표).
inline constexpr uint32 MaxSoundGraphSignalBuses = 16;
// 프로그램 하나의 BeatClock 시계 이름 수 상한이다(3.57.44절 f7e).
inline constexpr uint32 MaxSoundGraphBeatClocks = 16;
// 프로그램 하나의 WaveTable bank 칸 수 상한이다(3.57.47절 f10d — 에셋 표).
inline constexpr uint32 MaxSoundGraphWaveTableBanks = 16;
// 블록 시작의 믹스 frame을 모른다(생성기가 voice 시작을 받지 않았다 — 미리 듣기·하네스, f7e).
inline constexpr uint64 NoSoundMixFrame = NumericLimits<uint64>::Max();
inline constexpr uint32 MaxSoundGraphArray = 256;
// Clip 값의 "clip 없음" 번호다(SoundValue::intValue — 빌더 clip 표 번호, 3.57.17절). 연결도
// 기본값도 없는 Clip 입력은 clip 없음이다.
inline constexpr int32 NoSoundClip = -1;
// String·배열 값의 "없음" 번호다(빌더 String·배열 표 번호 — 빈 String·빈 배열, 3.57.29절).
inline constexpr int32 NoSoundString = -1;
inline constexpr int32 NoSoundArray = -1;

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
    StringArray,
    TimeArray,
    // WaveTable(3.57.47절 f10d): 표 view, bank 주소, bank 배열이다.
    WaveTable,
    WaveTableBank,
    WaveTableBankArray
};

inline constexpr uint32 SoundPinTypeCount = 17;

// 배열 핀 타입인가.
inline constexpr bool IsSoundArrayType(SoundPinType type) noexcept {
    return type == SoundPinType::FloatArray || type == SoundPinType::IntArray ||
           type == SoundPinType::BoolArray || type == SoundPinType::ClipArray ||
           type == SoundPinType::StringArray || type == SoundPinType::TimeArray ||
           type == SoundPinType::WaveTableBankArray;
}

// 값이 표 번호·주소인 타입인가(Clip·String·배열·WaveTable·WaveTableBank — 빈 값은 번호 −1, 노드
// 설명에 literal 기본값이 없다).
inline constexpr bool IsSoundTableValueType(SoundPinType type) noexcept {
    return type == SoundPinType::Clip || type == SoundPinType::String || IsSoundArrayType(type) ||
           type == SoundPinType::WaveTable || type == SoundPinType::WaveTableBank;
}

// 배열 핀 타입의 원소 타입이다(배열이 아니면 그대로).
inline constexpr SoundPinType SoundArrayElementType(SoundPinType type) noexcept {
    switch (type) {
    case SoundPinType::FloatArray:
        return SoundPinType::Float;
    case SoundPinType::IntArray:
        return SoundPinType::Int;
    case SoundPinType::BoolArray:
        return SoundPinType::Bool;
    case SoundPinType::ClipArray:
        return SoundPinType::Clip;
    case SoundPinType::StringArray:
        return SoundPinType::String;
    case SoundPinType::TimeArray:
        return SoundPinType::Time;
    case SoundPinType::WaveTableBankArray:
        return SoundPinType::WaveTableBank;
    default:
        return type;
    }
}

// 원소 타입의 배열 핀 타입이다(배열 원소가 될 수 없으면 Audio).
inline constexpr SoundPinType SoundArrayTypeOf(SoundPinType element) noexcept {
    switch (element) {
    case SoundPinType::Float:
        return SoundPinType::FloatArray;
    case SoundPinType::Int:
        return SoundPinType::IntArray;
    case SoundPinType::Bool:
        return SoundPinType::BoolArray;
    case SoundPinType::Clip:
        return SoundPinType::ClipArray;
    case SoundPinType::String:
        return SoundPinType::StringArray;
    case SoundPinType::Time:
        return SoundPinType::TimeArray;
    case SoundPinType::WaveTableBank:
        return SoundPinType::WaveTableBankArray;
    default:
        return SoundPinType::Audio;
    }
}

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

// Send·Receive로 보낼 수 있는 형식인가(Bool·Int·Float·Time·Trigger — 3.57.44절 f7b).
constexpr bool IsTransmitType(SoundPinType type) noexcept {
    return type == SoundPinType::Bool || type == SoundPinType::Int || type == SoundPinType::Float ||
           type == SoundPinType::Time || type == SoundPinType::Trigger;
}

// 그래프 String 값이다(불변 — 프로그램 상수 표나 제어 쪽 파라미터 저장소가 쥐고 AudioRT는 주소만
// 본다, 3.57.29절). String 칸은 이 주소다(null은 빈 String).
struct SoundGraphString {
    explicit SoundGraphString(Allocator& allocator) noexcept : text(allocator) {
    }

    String text;
};

// clip cue 하나다(원본 frame·id·label — 3.57.33절).
struct SoundGraphClipCue {
    uint32 frame = 0;
    int32 id = 0;
    const SoundGraphString* label = nullptr;
};

// clip의 불변 정보다(cue — frame 순 안정 정렬, 같은 frame은 id 순). 게임·제어 쪽이 만든다.
struct SoundGraphClipInfo {
    explicit SoundGraphClipInfo(Allocator& allocator) noexcept
        : cues(allocator), labels(allocator) {
    }

    Array<SoundGraphClipCue> cues;
    Array<SoundGraphString> labels;
};

// 그래프가 읽는 clip이다(제어 쪽이 쥐는 스냅숏 — AudioRT는 원시 포인터만 본다, 3.57.5절). 원본은
// 상주 PCM(pcm) 또는 상주 압축(stream — 3.57.34절) 하나다. info는 cue 등 정보다(null이면 없음).
struct SoundGraphClip {
    SharedPtr<const SoundPcm> pcm;
    SharedPtr<const SoundGraphClipInfo> info;
    SharedPtr<const SoundStreamData> stream;

    // 원본이 있는가.
    bool HasSource() const noexcept {
        return static_cast<bool>(pcm) || static_cast<bool>(stream);
    }
};

// 두 clip이 같은 소스인지 비교하는 주소다(PCM 또는 stream — null clip이나 소스 없음은 null).
inline const void* SoundGraphClipSource(const SoundGraphClip* clip) noexcept {
    if (clip == nullptr) {
        return nullptr;
    }

    return clip->pcm ? static_cast<const void*>(clip->pcm.Get())
                     : static_cast<const void*>(clip->stream.Get());
}

// clip 원본의 모양이다(PCM이면 SoundPcm, stream이면 플랫폼 데이터 머리 — 원본 없음은 0).
struct SoundGraphClipShape {
    uint32 channels = 0;
    uint32 sampleRate = 0;
    uint32 frames = 0;
};

inline SoundGraphClipShape SoundGraphClipShapeOf(const SoundGraphClip* clip) noexcept {
    SoundGraphClipShape shape;
    if (clip == nullptr) {
        return shape;
    }

    if (clip->pcm) {
        shape.channels = clip->pcm->ChannelCount();
        shape.sampleRate = clip->pcm->SampleRate();
        shape.frames = clip->pcm->FrameCount();
    } else if (clip->stream) {
        const audio::AudioPlatformDataHeader& header = clip->stream->View().Header();
        shape.channels = header.channels;
        shape.sampleRate = header.sampleRate;
        shape.frames = static_cast<uint32>(header.frames);
    }

    return shape;
}

// WaveTable bank 값이다(AudioAssets 불변 데이터 — 재생 스냅숏이 쥐고 AudioRT는 주소만 본다,
// 3.57.47절 f10d1). 칸·배열 원소는 이 주소(null = bank 없음)다.
using SoundGraphWaveTableBank = WaveTableBankData;

// WaveTable 칸이다(16 byte — 3.57.47절 f10d1): 표 주소, 표본 수(위 1비트가 Pcm16), finalValue.
// 표는 상수·파라미터·bank·노드 버퍼가 쥔다(칸은 빌린 view).
struct SoundWaveTableView {
    static constexpr uint32 Pcm16Flag = 1u << 31;

    const void* data = nullptr;
    uint32 countAndDepth = 0;
    float finalValue = 0.0f;

    static SoundWaveTableView From(const audio::WaveTableView& view) noexcept {
        SoundWaveTableView result;
        result.data = view.data;
        result.countAndDepth =
            view.count | (view.bitDepth == audio::WaveTableBitDepth::Pcm16 ? Pcm16Flag : 0u);
        result.finalValue = view.finalValue;
        return result;
    }

    audio::WaveTableView View() const noexcept {
        audio::WaveTableView view;
        view.data = data;
        view.count = countAndDepth & ~Pcm16Flag;
        view.bitDepth = (countAndDepth & Pcm16Flag) != 0 ? audio::WaveTableBitDepth::Pcm16
                                                         : audio::WaveTableBitDepth::Float;
        view.finalValue = finalValue;
        return view;
    }
};

static_assert(sizeof(SoundWaveTableView) == 16, "WaveTable slots are 16 bytes");
static_assert(audio::MaxWaveTableEntrySamples < SoundWaveTableView::Pcm16Flag,
              "WaveTable sample counts must leave the Pcm16 flag bit free");

// 배열 칸이다(원소 view — 3.57.29절). 상수·파라미터는 SoundGraphArray를, 배열을 만드는 노드는 자기
// 상태 버퍼를 가리킨다. 원소 표현은 SoundArrayElementBytes와 같다(Float float, Int int32, Time
// double, Bool bool, Clip SoundGraphClip 주소, String SoundGraphString 주소, WaveTableBank
// SoundGraphWaveTableBank 주소 — null은 clip 없음·빈 String·bank 없음).
struct SoundArrayView {
    const void* data = nullptr;
    uint32 count = 0;

    template <class T>
    const T* Elements() const noexcept {
        return static_cast<const T*>(data);
    }
};

// 원소 하나의 byte 수다(배열 원소 타입 — 그 밖은 0).
inline constexpr usize SoundArrayElementBytes(SoundPinType element) noexcept {
    switch (element) {
    case SoundPinType::Float:
        return sizeof(float);
    case SoundPinType::Int:
        return sizeof(int32);
    case SoundPinType::Bool:
        return sizeof(bool);
    case SoundPinType::Time:
        return sizeof(double);
    case SoundPinType::Clip:
        return sizeof(const SoundGraphClip*);
    case SoundPinType::String:
        return sizeof(const SoundGraphString*);
    case SoundPinType::WaveTableBank:
        return sizeof(const SoundGraphWaveTableBank*);
    default:
        return 0;
    }
}

// 그래프 배열 값이다(불변 — 프로그램 상수 표나 제어 쪽 파라미터 저장소가 쥔다). 원소는 storage
// 앞에서부터 SoundArrayElementBytes 간격이다(8 byte 정렬 — Clip·String 주소).
struct SoundGraphArray {
    explicit SoundGraphArray(Allocator& allocator) noexcept : storage(allocator) {
    }

    SoundPinType type = SoundPinType::FloatArray;
    uint32 count = 0;
    Array<uint64> storage;

    SoundArrayView View() const noexcept {
        return SoundArrayView{storage.Data(), count};
    }
};

// 핀 기본값·상수·파라미터 값이다(값 타입만 — Audio·Trigger는 없다). Clip·String·배열은 주소(제어
// 쪽·프로그램 소유)다. 빌더에 넘길 때는 주소 대신 intValue에 빌더 표 번호를 둔다(No* = 없음).
struct SoundValue {
    SoundPinType type = SoundPinType::Float;
    float floatValue = 0.0f;
    int32 intValue = 0;
    bool boolValue = false;
    double timeValue = 0.0;
    const SoundGraphClip* clipValue = nullptr;
    const SoundGraphString* stringValue = nullptr;
    const SoundGraphArray* arrayValue = nullptr;
    // WaveTableBank 주소다(3.57.47절 f10d1 — 프로그램 값은 intValue에 bank 칸 번호를 두고
    // 인스턴스가 자기 bank 표로 푼다). WaveTable 값은 arrayValue(FloatArray)다.
    const SoundGraphWaveTableBank* waveTableBankValue = nullptr;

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

    // type의 빈 값이다(Clip은 clip 없음, String은 빈 String, 배열·WaveTable은 빈 배열·표,
    // WaveTableBank는 bank 없음).
    static SoundValue Of(SoundPinType type) noexcept {
        SoundValue result;
        result.type = type;
        result.intValue = IsSoundTableValueType(type) ? NoSoundClip : 0;
        return result;
    }
};

// 노드 고정 설정이다(UE constructor 핀 — 노드마다 뜻이 다르다, 프로그램 상수).
struct SoundNodeSettings {
    int32 ints[SoundNodeSettingCount] = {};
    float floats[SoundNodeSettingCount] = {};
};

// 두 설정이 같은가(float는 bit 비교 — 공유 묶음·형식 읽기 검사, 3.57.46절 f9b1).
inline bool SameSoundNodeSettings(const SoundNodeSettings& left,
                                  const SoundNodeSettings& right) noexcept {
    bool same = true;
    for (uint32 index = 0; index < SoundNodeSettingCount; ++index) {
        same = same && left.ints[index] == right.ints[index] &&
               platform::BitCast<uint32>(left.floats[index]) ==
                   platform::BitCast<uint32>(right.floats[index]);
    }

    return same;
}

// 핀 설명이다(이름은 노드 안에서 유일 — 정적 수명 문자열).
struct SoundPinDesc {
    StringView name;
    SoundPinType type = SoundPinType::Float;
    // 입력 핀의 기본값(이어지지 않으면 이 값 — Audio는 무음, Trigger는 없음)이다.
    SoundValue defaultValue;
    // 편집기가 접어 두는 고급 핀이다(UE bIsAdvancedDisplay).
    bool advanced = false;
};

// 설정으로 정해진 노드의 핀 목록이다.
struct SoundNodeLayout {
    uint32 inputCount = 0;
    uint32 outputCount = 0;
    SoundPinDesc inputs[MaxSoundNodePins];
    SoundPinDesc outputs[MaxSoundNodePins];

    void AddInput(StringView name, SoundPinType type, SoundValue value = {}) noexcept {
        ROCKS_ASSERT(inputCount < MaxSoundNodePins);
        // Clip·String·배열·WaveTable·bank 입력의 기본값은 늘 비었다(노드 설명에 literal 표가
        // 없다).
        value = IsSoundTableValueType(type) ? SoundValue::Of(type) : value;
        value.type = type;
        inputs[inputCount++] = SoundPinDesc{name, type, value};
    }

    void AddAdvancedInput(StringView name, SoundPinType type, SoundValue value = {}) noexcept {
        AddInput(name, type, value);
        inputs[inputCount - 1].advanced = true;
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
    // 노드 init에서만 의미가 있다: 그 노드의 공유 칸(SoundGraphSharedStates — 없으면 null,
    // 3.57.32절). 노드가 상태에 주소를 두고 AudioRT에서 쓴다.
    void* shared = nullptr;
    // 노드 init에서만 의미가 있다: 그 노드의 자원(createResource로 만든 것 — 없으면 null,
    // 3.57.38절). init은 할당 없이 자원을 Reset한다.
    void* resource = nullptr;
    // 인스턴스의 상주 압축 clip 디코더 표다(3.57.34절 — Clip Player가 init 때 쥔다, 없으면 null).
    const SoundGraphClipStreams* clipStreams = nullptr;
    // 엔진이 소유한 그래프 밖 칸 묶음이다(3.57.44절 f7a1b — 출력 감시 칸, 없으면 null). 인스턴스가
    // RenderBlock 끝에 쓴다.
    SoundGraphServices* services = nullptr;
    // 프로그램 주소 번호마다 Send·Receive 채널이다(3.57.44절 f7b — 인스턴스가 생성 때 잡는다, 못
    // 잡은 주소는 null). channelCount는 프로그램 주소 수다(채널이 없으면 0).
    SoundGraphTransmitChannel* const* channels = nullptr;
    uint32 channelCount = 0;
    // 모듈레이터·매개변수 칸이다(3.57.44절 f7c — 인스턴스가 생성 때 서비스에서 쥔다, 없으면 null).
    const SoundGraphModulation* modulation = nullptr;
    // 장치 시계 표와 프로그램 시계 이름 번호마다 푼 시계다(3.57.44절 f7e — 인스턴스가 생성 때 푼다,
    // 못 푼 이름은 무효 ref, 표가 없으면 null·0).
    const SoundGraphBeatClocks* beatClocks = nullptr;
    const SoundGraphBeatClockRef* beatClockRefs = nullptr;
    uint32 beatClockCount = 0;
    // 인스턴스의 WaveTable bank 표다(3.57.47절 f10e1 — 프로그램 bank 칸이 없으면 null). 노드
    // 자원이 생성 때 크기를 정하는 데 쓴다(Get 버퍼).
    const SoundGeneratorWaveTableBanks* waveTableBanks = nullptr;

    // 주소 번호의 채널이다(없거나 범위 밖이면 null).
    SoundGraphTransmitChannel* Channel(int32 address) const noexcept {
        return address >= 0 && static_cast<uint32>(address) < channelCount ? channels[address]
                                                                           : nullptr;
    }
};

struct SoundNodeCarry;

// 재생 중 교체 방식이다(3.60b절).
enum class SoundGraphReplaceMode : uint8 {
    // 새 그래프를 처음 상태로 시작한다(On Play를 낸다).
    Restart,
    // 바뀌지 않은 노드의 상태를 잇는다(On Play를 다시 내지 않는다). 두 프로그램에 노드 키가 있어야
    // 한다(편집용 컴파일 — SoundGraphCompileInput::keepNodeKeys).
    KeepState
};

// 재생 중 교체의 교차 페이드에서 이 블록이 놓인 자리다(3.60b절). 바깥(신호 버스·파일·다른 그래프)에
// 닿는 노드가 두 인스턴스가 함께 도는 동안 한 번만 내보내는 데 쓴다.
struct SoundBlockFade {
    // 페이드 길이(frame — 0이면 페이드 중이 아니다)와 블록 앞까지 지난 frame 수다.
    uint32 frames = 0;
    uint64 done = 0;
    // 이 인스턴스가 빠지는 쪽(옛 인스턴스)인가.
    bool retiring = false;

    bool IsActive() const noexcept {
        return frames != 0;
    }

    bool IsRetiring() const noexcept {
        return frames != 0 && retiring;
    }

    // 블록 frame에서 새 인스턴스의 이득이다(옛 인스턴스는 1 − 이 값 — 생성기의 교차 페이드와 같다).
    float IncomingGain(uint32 frame) const noexcept {
        const double step = static_cast<double>(done + frame + 1) / static_cast<double>(frames);
        return frames == 0 || step >= 1.0 ? 1.0f : static_cast<float>(step);
    }
};

// 노드 실행 문맥이다(AudioRT). 입력·출력은 칸 포인터 배열이고 타입은 노드 설명과 같다.
struct SoundNodeContext {
    void* const* inputs = nullptr;
    void* const* outputs = nullptr;
    const SoundNodeSettings* settings = nullptr;
    const SoundNodeEnvironment* environment = nullptr;
    uint32 frames = SoundGraphBlockFrames;
    // 이 블록 시작의 믹스 frame이다(3.57.44절 f7e — 모르면 NoSoundMixFrame).
    uint64 mixFrame = NoSoundMixFrame;
    // 재생 중 교체의 페이드 자리다(3.60b절).
    SoundBlockFade fade;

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

    const SoundGraphClip*& ClipOut(uint32 pin) const noexcept {
        return *static_cast<const SoundGraphClip**>(outputs[pin]);
    }

    // String 칸(null은 빈 String)이다.
    const SoundGraphString* StringIn(uint32 pin) const noexcept {
        return *static_cast<const SoundGraphString* const*>(inputs[pin]);
    }

    const SoundGraphString*& StringOut(uint32 pin) const noexcept {
        return *static_cast<const SoundGraphString**>(outputs[pin]);
    }

    // WaveTable 칸(표 view — 표는 칸 주인이 쥔다, 3.57.47절 f10d1)이다.
    const SoundWaveTableView& WaveTableIn(uint32 pin) const noexcept {
        return *static_cast<const SoundWaveTableView*>(inputs[pin]);
    }

    SoundWaveTableView& WaveTableOut(uint32 pin) const noexcept {
        return *static_cast<SoundWaveTableView*>(outputs[pin]);
    }

    // WaveTableBank 칸(null은 bank 없음)이다.
    const SoundGraphWaveTableBank* WaveTableBankIn(uint32 pin) const noexcept {
        return *static_cast<const SoundGraphWaveTableBank* const*>(inputs[pin]);
    }

    const SoundArrayView& ArrayIn(uint32 pin) const noexcept {
        return *static_cast<const SoundArrayView*>(inputs[pin]);
    }

    SoundArrayView& ArrayOut(uint32 pin) const noexcept {
        return *static_cast<SoundArrayView*>(outputs[pin]);
    }
};

// 노드 종류다(3.57.9절). id는 안정 이름(`Sound.ClipPlayer`), version은 노드 등록 버전이다.
// - describe: 설정 → 핀 목록(설정이 범위 밖이면 InvalidArgument).
// - stateBytes: 상태 byte 수(16 byte 정렬로 배치된다 — 0 가능).
// - init: 상태 초기화(생성·재시작 — AudioRT에서도 부른다, 무할당).
// - execute: 블록 하나(AudioRT — 출력 칸을 모두 쓴다).
// - carry: 재생 중 교체 때 옛 상태를 잇는다(AudioRT, 무할당 — SoundGraphCarry.h). 모든 종류에
//   있어야 한다. 상태에 포인터가 없으면 &CopySoundNodeState다.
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
    void (*carry)(SoundNodeCarry& carry) noexcept = nullptr;
    // 같은 프로그램 인스턴스가 나누는 공유 칸(3.57.32절 — 없으면 null): 크기와 초기화(제어 쪽).
    usize (*sharedBytes)(const SoundNodeSettings& settings) noexcept = nullptr;
    void (*sharedInit)(void* shared, const SoundNodeSettings& settings) noexcept = nullptr;
    // 노드 자원(3.57.38절 — 없으면 null): 인스턴스 생성 때 제어 쪽에서 한 번 만들고(할당 가능)
    // 인스턴스가 놓일 때 없앤다. 크기·만들기(실패면 인스턴스 생성 실패)·없애기다.
    usize (*resourceBytes)(const SoundNodeSettings& settings,
                           const SoundNodeEnvironment& environment) noexcept = nullptr;
    Result<void> (*createResource)(void* resource, const SoundNodeSettings& settings,
                                   const SoundNodeEnvironment& environment,
                                   Allocator& allocator) noexcept = nullptr;
    void (*destroyResource)(void* resource) noexcept = nullptr;
};

// 등록된 노드 종류 표다(이 빌드의 노드 — 대응표 3.57.A의 단계별).
ROCKS_SOUNDGRAPH_API Span<const SoundNodeType* const> SoundNodeTypes() noexcept;

// id로 찾는다(없으면 null).
ROCKS_SOUNDGRAPH_API const SoundNodeType* FindSoundNodeType(StringView id) noexcept;

// clip 에셋 cue(SoundClip::cues)로 clip 정보를 만든다(cue가 없으면 null — 3.57.33절). 오류: 할당
// 실패.
ROCKS_SOUNDGRAPH_API Result<SharedPtr<const SoundGraphClipInfo>>
MakeSoundGraphClipInfo(Allocator& allocator, Span<const SoundCuePoint> cues) noexcept;

// 원소 값(Clip·String은 주소 — clipValue·stringValue)으로 배열 값을 채운다(out.type은 미리
// 정한다, 원소는 앞에서부터 덮는다). 오류: 배열 타입이 아니거나 원소 타입이 다르면 InvalidArgument,
// 원소가 MaxSoundGraphArray를 넘으면 CapacityExceeded, 할당 실패.
ROCKS_SOUNDGRAPH_API Result<void> FillSoundGraphArray(SoundGraphArray& out,
                                                      Span<const SoundValue> elements) noexcept;

// 배열 원소 하나다(Clip·String은 주소 — 번호 밖이면 원소 타입의 빈 값).
ROCKS_SOUNDGRAPH_API SoundValue SoundArrayElement(SoundPinType arrayType,
                                                  const SoundArrayView& view,
                                                  uint32 index) noexcept;

// 칸 하나의 byte 수(타입별 — Audio는 블록 float, Trigger는 TriggerBuffer, 배열은 SoundArrayView,
// 나머지 8)다.
ROCKS_SOUNDGRAPH_API usize SoundSlotBytes(SoundPinType type) noexcept;

} // namespace rocks::soundgraph
