#pragma once

#include <Audio/AudioFormat.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <SoundGraph/SoundGraphTypes.h>

// SoundGraph 문서(노드 그래프 도메인 `Sound`)의 노드 종류 표다(Docs/Design/AudioSystem 3.57.17절).
//
// 설정이 핀을 바꾸는 런타임 노드는 UE처럼 변형 종류로 등록한다(Mono·Stereo Mixer 2–8, Clip Player
// 다섯 형식). 종류마다 핀이 고정이고 핀 키는 런타임 노드 설명의 핀 이름 그대로다. 컴파일러는 종류 →
// (런타임 id, 고정 설정)을 이 표에서 읽는다.
//
// 사용 예:
//   for (const SoundDocumentNodeType& type : SoundDocumentNodeTypes()) {
//       if (type.role == SoundDocumentRole::Runtime) { ... type.runtimeId, type.settings ... }
//   }
namespace rocks::soundgraph {

// 문서 도메인 이름이다.
inline constexpr StringView SoundGraphDomainName = "Sound";
// 문서 노드 종류의 서술 버전이다(f3 — 모두 1).
inline constexpr uint32 SoundDocumentNodeVersion = 1;
// 자동 변환 런타임 노드 id다(설정 ints[0] = 원래 타입, ints[1] = 바꿀 타입 — SoundPinType 값).
inline constexpr StringView SoundConvertRuntimeId = "Sound.Convert";

// 지연 변수 런타임 노드 id다(설정 ints[0] = 값 타입 — 3.57.28절).
inline constexpr StringView SoundVariableStoreRuntimeId = "Sound.VariableStore";
inline constexpr StringView SoundVariableDelayedRuntimeId = "Sound.VariableDelayed";

// 변수 노드의 값 핀 이름이다(Get·Get Delayed 출력, Set 입력).
inline constexpr StringView SoundVariableValuePinName = "Value";

// 상수 노드의 출력 핀 이름이다.
inline constexpr StringView SoundConstantValuePinName = "Value";

// 그래프 인터페이스 노드의 핀 이름이다.
inline constexpr StringView SoundOnPlayPinName = "On Play";
inline constexpr StringView SoundStartTimePinName = "Start Time";
inline constexpr StringView SoundInputValuePinName = "Value";
inline constexpr StringView SoundOutputFinishedPinName = "On Finished";
// 그래프 값 출력 노드의 입력 핀 이름이다(3.57.44절 f7a1).
inline constexpr StringView SoundValueOutputPinName = "Value";
// 출력 노드의 채널 입력 핀 이름이다(채널 번호 순).
inline constexpr StringView SoundOutputChannelPinNames[audio::MaxOutputChannels] = {
    "Out 0", "Out 1", "Out 2", "Out 3", "Out 4", "Out 5", "Out 6", "Out 7"};
// Patch 입력 형식 노드의 채널 출력 핀 이름이다(채널 번호 순 — 3.57.46절).
inline constexpr StringView SoundInputChannelPinNames[audio::MaxOutputChannels] = {
    "In 0", "In 1", "In 2", "In 3", "In 4", "In 5", "In 6", "In 7"};
// Patch 호출 노드 종류 이름이다(3.57.46절).
inline constexpr StringView SoundPatchNodeTypeName = "Sound.Patch";

// 문서 노드 종류의 역할이다.
enum class SoundDocumentRole : uint8 {
    // 런타임 노드 하나(runtimeId·settings).
    Runtime,
    // 상수 노드(속성 SoundConstantProperties, valueType — 런타임 노드 없이 받는 핀 기본값).
    Constant,
    // 그래프 입력 OnPlay(Trigger).
    OnPlay,
    // 그래프 입력 StartTime(Time).
    StartTime,
    // 사용자 파라미터(속성 SoundGraphInputProperties, valueType).
    Input,
    // 그래프 출력(format — 문서에 하나).
    Output,
    // 이름 붙은 그래프 값 출력(속성 SoundGraphOutputProperties, valueType — 3.57.44절 f7a1).
    ValueOutput,
    // 변수 읽기 Get(속성 SoundVariableProperties, valueType — 같은 블록의 Set 값, 컴파일러 별칭).
    VariableGet,
    // 변수 쓰기 Set(변수마다 하나 — Value 입력).
    VariableSet,
    // 변수 지연 읽기 Get Delayed(직전 블록의 Set 값 — 되먹임, 런타임 store·delayed 짝).
    VariableGetDelayed,
    // Patch 호출(속성 SoundPatchProperties — 핀은 interface 사본의 동적 핀, 컴파일이 펼친다,
    // 3.57.46절).
    Patch,
    // Patch 입력 형식(format — Patch 문서에 하나, 출력 In 0…).
    InputFormat
};

// Runtime 종류의 속성 struct다(속성 → 설정 — 3.57.27절).
enum class SoundDocumentProperties : uint8 {
    None,
    // SoundDelayProperties.maxDelayTime → settings.floats[0].
    Delay,
    // SoundArrayRandomProperties.sharedStateBehavior → settings.ints[1](3.57.32절).
    ArrayRandom,
    // SoundSuperOscillatorProperties voices·waveshape → settings.ints[0]·ints[1](3.57.38절).
    SuperOscillator,
    // SoundStereoDelayProperties.maxDelayTime → settings.floats[0](3.57.40절).
    StereoDelay,
    // SoundGrainDelayProperties.maxDelayTime → settings.floats[0](3.57.40절).
    GrainDelay,
    // SoundTransmitProperties.address → 프로그램 주소 번호 settings.ints[1](3.57.44절 f7b).
    Transmit,
    // SoundModulatorProperties → 모듈레이터 칸 번호 ints[0](3.57.44절 f7c).
    Modulator,
    // SoundMixModulatorsProperties → 모듈레이터 칸 ints[0]·ints[1], 매개변수 칸 ints[2](f7c).
    MixModulators,
    // SoundSignalBusProperties → 신호 버스 칸 ints[1](3.57.44절 f7d).
    SignalBus,
    // SoundBeatClockProperties → 프로그램 시계 이름 번호 ints[0](3.57.44절 f7e).
    BeatClock,
    // SoundClipPlayerProperties.maintainAudioSync → settings.ints[1](3.65.2절).
    ClipPlayer
};

// 문서 노드 종류 하나다. 문자열은 정적 data다.
struct SoundDocumentNodeType {
    StringView type;
    SoundDocumentRole role = SoundDocumentRole::Runtime;
    // Runtime의 런타임 노드 id다.
    StringView runtimeId;
    // Runtime의 고정 설정이다.
    SoundNodeSettings settings;
    // Constant·Input·변수의 값 타입이다.
    SoundPinType valueType = SoundPinType::Float;
    // Output·InputFormat의 채널 형식이다.
    audio::ChannelLayout format = audio::ChannelLayout::Mono;
    // Runtime 종류의 속성 struct다(없으면 None).
    SoundDocumentProperties properties = SoundDocumentProperties::None;
    // 영어 메뉴 이름·분류다.
    StringView displayName;
    StringView category;
    // 에디터 전용 노드다(Debug Log — 쿠킹 컴파일 stripEditorOnly가 지운다, 3.57.44절 f7a2).
    bool editorOnly = false;
    // 출력 없이 효과만 있는 노드다(Send·Debug Log — 가지치기가 출력처럼 뒤로 가는 시작점으로 둔다,
    // 3.57.44절 f7b).
    bool sink = false;
    // Patch 문서에서만 쓰는 노드다(Audio 입력·입력 형식·Audio·Clip·배열 값 출력 — Source 문서에서는
    // 오류 PatchOnlyNode, 3.57.46절).
    bool patchOnly = false;
};

// 이 빌드의 문서 노드 종류 전체다(정적 표).
ROCKS_SOUNDGRAPHTOOLS_API Span<const SoundDocumentNodeType> SoundDocumentNodeTypes() noexcept;

// 이름이 type인 문서 노드 종류다(없으면 nullptr). 정적 표를 차례로 본다. 이름 토큰이 있으면
// SoundGraphCatalog::Find가 빠르다.
ROCKS_SOUNDGRAPHTOOLS_API const SoundDocumentNodeType*
FindSoundDocumentNodeType(StringView type) noexcept;

// from 값을 to 입력에 잇는 자동 변환이 있는가(Float·Int·Bool·Time 사이, 다른 타입).
ROCKS_SOUNDGRAPHTOOLS_API bool IsSoundConvertible(SoundPinType from, SoundPinType to) noexcept;

// from → to 자동 변환 문서 종류 이름이다(`Sound.Convert.<From>To<To>`). 변환이 없으면 빈
// 문자열이다.
ROCKS_SOUNDGRAPHTOOLS_API StringView SoundConvertNodeType(SoundPinType from,
                                                          SoundPinType to) noexcept;

} // namespace rocks::soundgraph
