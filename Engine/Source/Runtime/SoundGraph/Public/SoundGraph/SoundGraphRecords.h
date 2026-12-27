#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>

// SoundGraph 문서(노드 그래프 domain `Sound`)의 속성·핀 값 Record struct다(Docs/Design/AudioSystem
// 3.57.4절 — 노드 그래프 GD23). 노드 속성과 입력 기본값은 이 struct의 독립 Record 바이트로 문서에
// 들어가고, 컴파일러(SoundGraphTools)가 읽는다.
namespace rocks::soundgraph {

// 배열 값의 원소 하나다(원소 타입이 쓰는 칸만 의미 — 3.57.29절).
ROCKS_STRUCT()
struct SoundArrayElementValue {
    ROCKS_GENERATED_BODY()

    explicit SoundArrayElementValue(Allocator& allocator) noexcept : stringValue(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Value", DisplayName = "Value") float floatValue = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Value", DisplayName = "Value") int32 intValue = 0;
    ROCKS_PROPERTY(Edit, Category = "Value", DisplayName = "Value") bool boolValue = false;
    ROCKS_PROPERTY(Edit, Category = "Value", DisplayName = "Value", Units = "Seconds")
    double timeValue = 0.0;
    ROCKS_PROPERTY(Edit, Category = "Value", DisplayName = "Value",
                   AllowedTypes = "rocks::SoundClip")
    AssetId clipAsset{};
    ROCKS_PROPERTY(Edit, Category = "Value", DisplayName = "Value",
                   AllowedTypes = "rocks::WaveTableBank")
    AssetId waveTableBankAsset{};
    ROCKS_PROPERTY(Edit, Category = "Value", DisplayName = "Value") String stringValue;
};

// 입력 핀 하나의 값이다(핀 타입이 쓰는 칸만 의미 — Clip은 SoundClip 에셋 id, WaveTableBank는
// WaveTableBank 에셋 id, 배열·WaveTable(Float 표본)은 arrayValue — 3.57.47절).
ROCKS_STRUCT()
struct SoundPinValue {
    ROCKS_GENERATED_BODY()

    explicit SoundPinValue(Allocator& allocator) noexcept
        : stringValue(allocator), arrayValue(allocator) {
    }

    ROCKS_PROPERTY() float floatValue = 0.0f;
    ROCKS_PROPERTY() int32 intValue = 0;
    ROCKS_PROPERTY() bool boolValue = false;
    ROCKS_PROPERTY() double timeValue = 0.0;
    ROCKS_PROPERTY() AssetId clipAsset {};
    ROCKS_PROPERTY() AssetId waveTableBankAsset {};
    ROCKS_PROPERTY() String stringValue;
    ROCKS_PROPERTY() Array<SoundArrayElementValue> arrayValue;
};

// 상수 노드(Sound.Constant.*)의 속성이다(값 칸은 SoundPinValue와 같다 — 컴파일러는 받는 핀
// 기본값으로 쓴다).
ROCKS_STRUCT()
struct SoundConstantProperties {
    ROCKS_GENERATED_BODY()

    explicit SoundConstantProperties(Allocator& allocator) noexcept
        : stringValue(allocator), arrayValue(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Constant", DisplayName = "Value") float floatValue = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Constant", DisplayName = "Value") int32 intValue = 0;
    ROCKS_PROPERTY(Edit, Category = "Constant", DisplayName = "Value") bool boolValue = false;
    ROCKS_PROPERTY(Edit, Category = "Constant", DisplayName = "Value", Units = "Seconds")
    double timeValue = 0.0;
    ROCKS_PROPERTY(Edit, Category = "Constant", DisplayName = "Value",
                   AllowedTypes = "rocks::SoundClip")
    AssetId clipAsset{};
    ROCKS_PROPERTY(Edit, Category = "Constant", DisplayName = "Value",
                   AllowedTypes = "rocks::WaveTableBank")
    AssetId waveTableBankAsset{};
    ROCKS_PROPERTY(Edit, Category = "Constant", DisplayName = "Value") String stringValue;
    ROCKS_PROPERTY(Edit, Category = "Constant", DisplayName = "Value")
    Array<SoundArrayElementValue> arrayValue;
};

// Send·Receive 노드(Sound.Send.*·Sound.Receive.*)의 속성이다(주소 이름 — 형식과 함께 주소다,
// 3.57.44절 f7b).
ROCKS_STRUCT()
struct SoundTransmitProperties {
    ROCKS_GENERATED_BODY()

    explicit SoundTransmitProperties(Allocator& allocator) noexcept : address(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Transmit") String address;
};

// 그래프 값 출력 노드(Sound.ValueOutput.*)의 속성이다(이름 — 출력 감시가 이 이름으로 찾는다,
// 3.57.44절 f7a1).
ROCKS_STRUCT()
struct SoundGraphOutputProperties {
    ROCKS_GENERATED_BODY()

    explicit SoundGraphOutputProperties(Allocator& allocator) noexcept : name(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "General") String name;
};

// 그래프 입력 노드(Sound.Input.*)의 속성이다(파라미터 이름과 기본값 — 3.57.6절).
ROCKS_STRUCT()
struct SoundGraphInputProperties {
    ROCKS_GENERATED_BODY()

    explicit SoundGraphInputProperties(Allocator& allocator) noexcept
        : name(allocator), stringValue(allocator), arrayValue(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "General") String name;
    ROCKS_PROPERTY(Edit, Category = "Default Value", DisplayName = "Default Value")
    float floatValue = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Default Value", DisplayName = "Default Value")
    int32 intValue = 0;
    ROCKS_PROPERTY(Edit, Category = "Default Value", DisplayName = "Default Value")
    bool boolValue = false;
    ROCKS_PROPERTY(Edit, Category = "Default Value", DisplayName = "Default Value",
                   Units = "Seconds")
    double timeValue = 0.0;
    ROCKS_PROPERTY(Edit, Category = "Default Value", DisplayName = "Default Value",
                   AllowedTypes = "rocks::SoundClip")
    AssetId clipAsset{};
    ROCKS_PROPERTY(Edit, Category = "Default Value", DisplayName = "Default Value",
                   AllowedTypes = "rocks::WaveTableBank")
    AssetId waveTableBankAsset{};
    ROCKS_PROPERTY(Edit, Category = "Default Value", DisplayName = "Default Value")
    String stringValue;
    ROCKS_PROPERTY(Edit, Category = "Default Value", DisplayName = "Default Value")
    Array<SoundArrayElementValue> arrayValue;
};

// 변수 노드(Sound.VariableGet·VariableSet·VariableGetDelayed.*)의 속성이다(3.57.28절 — UE 그래프
// 변수). 같은 이름의 노드는 한 변수이고 타입·처음 값이 같아야 한다. 처음 값은 노드 타입이 쓰는
// 칸만 의미다(Audio·Trigger는 없음 — 무음·trigger 없음).
ROCKS_STRUCT()
struct SoundVariableProperties {
    ROCKS_GENERATED_BODY()

    explicit SoundVariableProperties(Allocator& allocator) noexcept
        : name(allocator), stringValue(allocator), arrayValue(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "General") String name;
    ROCKS_PROPERTY(Edit, Category = "Default Value", DisplayName = "Default Value")
    float floatValue = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Default Value", DisplayName = "Default Value")
    int32 intValue = 0;
    ROCKS_PROPERTY(Edit, Category = "Default Value", DisplayName = "Default Value")
    bool boolValue = false;
    ROCKS_PROPERTY(Edit, Category = "Default Value", DisplayName = "Default Value",
                   Units = "Seconds")
    double timeValue = 0.0;
    ROCKS_PROPERTY(Edit, Category = "Default Value", DisplayName = "Default Value",
                   AllowedTypes = "rocks::SoundClip")
    AssetId clipAsset{};
    ROCKS_PROPERTY(Edit, Category = "Default Value", DisplayName = "Default Value",
                   AllowedTypes = "rocks::WaveTableBank")
    AssetId waveTableBankAsset{};
    ROCKS_PROPERTY(Edit, Category = "Default Value", DisplayName = "Default Value")
    String stringValue;
    ROCKS_PROPERTY(Edit, Category = "Default Value", DisplayName = "Default Value")
    Array<SoundArrayElementValue> arrayValue;
};

// Random Get 노드(Sound.ArrayRandomGet.*)의 속성이다(공유 범위 — 0 SameNode, 1
// SameNodeInComposition(기본), 2 SameData, UE Shared State Behavior 생성자 핀, 3.57.32절).
ROCKS_STRUCT()
struct SoundArrayRandomProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(
        Edit, Category = "Random Get", Min = 0, Max = 2,
        Help = "Which nodes share the no-repeat history: 0 this node only, 1 this node across "
               "graph instances (default), 2 every node reading the same array data.")
    int32 sharedStateBehavior = 1;
};

// Super Oscillator 노드(Sound.SuperOscillator.*)의 속성이다(UE 생성자 핀 — voice 수 [1, 16], 모양
// 0 Sine·1 Saw·2 Triangle·3 Square, 3.57.38절).
ROCKS_STRUCT()
struct SoundSuperOscillatorProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Super Oscillator", Min = 1, Max = 16) int32 voices = 3;
    ROCKS_PROPERTY(Edit, Category = "Super Oscillator", DisplayName = "Type", Min = 0, Max = 3,
                   Help = "0 Sine, 1 Saw, 2 Triangle, 3 Square.")
    int32 waveshape = 0;
};

// Clip Player 노드(Sound.ClipPlayer.*)의 속성이다(UE 생성자 핀 Maintain Audio Sync — 3.65.2절).
ROCKS_STRUCT()
struct SoundClipPlayerProperties {
    ROCKS_GENERATED_BODY()

    // 스트리밍이 늦어 소리가 끊기면 늦은 만큼 건너뛰어 다른 소리와 어긋나지 않게 한다. 끄면 끊긴
    // 자리에서 이어 낸다. 메모리에 다 있는 clip은 늦지 않으므로 상관없다.
    ROCKS_PROPERTY(Edit, Category = "Clip Player",
                   Help = "Skip ahead when streamed audio arrives late, so the sound stays in time "
                          "with others. When off, playback waits and continues where it stopped.")
    bool maintainAudioSync = false;
};

// Delay 노드(Sound.Delay·Sound.Delay.Audio)의 속성이다(최대 지연 초 — 생성 때만, UE Max Delay Time,
// [0.001, 1000]으로 자른다).
ROCKS_STRUCT()
struct SoundDelayProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Delay", Min = 0.001, Max = 1000, Units = "Seconds")
    float maxDelayTime = 5.0f;
};

// Stereo Delay 노드의 속성이다(최대 지연 초 — 생성 때만, UE Max Delay Time 기본 2.5, [0.001,
// 1000]으로 자른다 — 3.57.40절).
ROCKS_STRUCT()
struct SoundStereoDelayProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Stereo Delay", Min = 0.001, Max = 1000, Units = "Seconds")
    float maxDelayTime = 2.5f;
};

// Grain Delay 노드의 속성이다(최대 지연 초 — 생성 때만, UE Max Delay Time 기본 2, [0.001, 1000]으로
// 자른다 — 3.57.40절).
ROCKS_STRUCT()
struct SoundGrainDelayProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Grain Delay", Min = 0.001, Max = 1000, Units = "Seconds")
    float maxDelayTime = 2.0f;
};

// Modulator Value 노드(Sound.ModulatorValue)의 속성이다(ControlModulator 에셋 id — 0이면 없음,
// 값 1, 3.57.44절 f7c).
ROCKS_STRUCT()
struct SoundModulatorProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Modulator", DisplayName = "Modulator",
                   AllowedTypes = "rocks::ControlModulator")
    AssetId modulatorAsset{};
};

// Mix Modulators 노드(Sound.MixModulators)의 속성이다(두 ControlModulator와 섞기 ControlParameter
// 에셋 id — 0이면 없음, 매개변수가 없으면 곱, 3.57.44절 f7c).
ROCKS_STRUCT()
struct SoundMixModulatorsProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Mix Modulators", DisplayName = "First Modulator",
                   AllowedTypes = "rocks::ControlModulator")
    AssetId firstAsset{};
    ROCKS_PROPERTY(Edit, Category = "Mix Modulators", DisplayName = "Second Modulator",
                   AllowedTypes = "rocks::ControlModulator")
    AssetId secondAsset{};
    ROCKS_PROPERTY(Edit, Category = "Mix Modulators", DisplayName = "Mix Parameter",
                   AllowedTypes = "rocks::ControlParameter",
                   Help = "How the two modulators are combined. Empty multiplies them.")
    AssetId parameterAsset{};
};

// BeatClock 노드(Sound.BeatClock)의 속성이다(재생 scene의 시계 이름 — 비면 없음, 출력 0,
// 3.57.44절 f7e).
ROCKS_STRUCT()
struct SoundBeatClockProperties {
    ROCKS_GENERATED_BODY()

    explicit SoundBeatClockProperties(Allocator& allocator) noexcept : clock(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Beat Clock",
                   Help = "Name of the beat clock in the playing scene. Empty outputs nothing.")
    String clock;
};

// 신호 버스 Read·Write 노드(Sound.SignalBusRead.*·Sound.SignalBusWrite.*)의 속성이다(SignalBus
// 에셋 id — 0이면 없음, Read 무음·Write 버림, 3.57.44절 f7d).
ROCKS_STRUCT()
struct SoundSignalBusProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Signal Bus", DisplayName = "Signal Bus",
                   AllowedTypes = "rocks::SignalBus")
    AssetId busAsset{};
};

// Patch 호출 노드(Sound.Patch)가 저장한 interface 핀 사본 하나다(3.57.46절). name이 핀 키이고
// type은 SoundPinType 값이다. 사본은 편집 화면 핀과 문서 검사만 정한다 — 컴파일은 Patch 문서의
// 실제 interface를 쓴다. 입력은 Patch의 기본값도 옮겨 적는다(defaultValue —
// SoundPinValue Record, 타입의 0이면 비었다. 편집 화면이 이어지지 않은 핀에 보인다, 3.60a.6절).
ROCKS_STRUCT()
struct SoundPatchPin {
    ROCKS_GENERATED_BODY()

    explicit SoundPatchPin(Allocator& allocator) noexcept
        : name(allocator), defaultValue(allocator) {
    }

    ROCKS_PROPERTY() String name;
    ROCKS_PROPERTY() int32 type = 0;
    ROCKS_PROPERTY(MaxElements = 1048576) Array<uint8> defaultValue;
};

// Patch 호출 노드(Sound.Patch)의 속성이다(3.57.46절): 부르는 SoundGraphPatch 에셋 id(0이면 없음 —
// 컴파일 오류 MissingPatch)와 그 interface 사본(입력·출력, Patch interface 순서). Build 의존 hook과
// 컴파일러가 patch를 읽는다.
ROCKS_STRUCT()
struct SoundPatchProperties {
    ROCKS_GENERATED_BODY()

    explicit SoundPatchProperties(Allocator& allocator) noexcept
        : inputs(allocator), outputs(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Patch", AllowedTypes = "rocks::SoundGraphPatch")
    AssetId patch{};
    ROCKS_PROPERTY() Array<SoundPatchPin> inputs;
    ROCKS_PROPERTY() Array<SoundPatchPin> outputs;
};

} // namespace rocks::soundgraph
