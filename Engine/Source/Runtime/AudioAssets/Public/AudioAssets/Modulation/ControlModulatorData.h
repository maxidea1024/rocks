#pragma once

#include <Audio/ControlModulationMath.h>
#include <AudioAssets/Modulation/ControlModulationLimits.h>
#include <AudioAssets/SignalBus/SignalBusData.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Curves/TangentCurve.h>

// 모듈레이터 스냅숏이다(Docs/Design/AudioSystem 3.53.2절). 게임 스레드의
// ControlModulator::MakeRef가 만들고 재생·믹스·엔진 API가 공유 참조로 싣는다. 제어 쪽이 Registry
// 없이 읽는다(키마다 칸 하나 — 3.53.5절).
namespace rocks {

// 모듈레이터 종류다(UE USoundControlBus·LFO·ADEnvelope·USoundModulationPatch).
enum class ControlModulatorKind : uint8 {
    Bus,
    Lfo,
    AdEnvelope,
    Patch,
    // 신호 버스 envelope follower(3.54.2절 AU10c).
    EnvelopeFollower
};

// envelope follower 값이다(UE USoundModulationGeneratorEnvelopeFollower — peak 모드 고정).
struct ControlEnvelopeFollowerValue {
    SignalBusTarget bus;
    float gain = 1.0f;
    float attackSeconds = 0.010f;
    float releaseSeconds = 0.100f;
    bool invert = false;
};

struct ControlModulatorData;

// 불변 공유 모듈레이터 스냅숏이다.
using ControlModulatorRef = SharedPtr<const ControlModulatorData>;

// patch 입력 하나의 값이다(UE FSoundControlModulationInput — sample-and-hold는 없다, 07장).
struct ControlPatchInputValue {
    // 입력 버스다(Bus 종류).
    ControlModulatorRef bus;
    audio::ControlCurveKind curve = audio::ControlCurveKind::Linear;
    float scalar = audio::ControlCurveDefaultScalar;
    // Custom 곡선의 평탄화 사본이다(Custom일 때만).
    SharedPtr<const TangentCurve> custom;
};

struct ControlModulatorData {
    // 모듈레이터 객체의 AudioObjectKey다(0이 아니다).
    uint64 key = 0;
    // 모듈레이터 에셋이다(진단이 에셋을 연다. 실행 중에 만든 것이면 null).
    AssetId asset;
    // 만든 때의 생성 번호다(NextControlModulationSerial — 같은 키면 큰 쪽이 새 설정, 3.53.5절).
    uint64 serial = 0;
    ControlModulatorKind kind = ControlModulatorKind::Bus;
    bool bypass = false;
    // 진단용 이름(앞 MaxControlNameBytes byte)이다.
    uint32 nameBytes = 0;
    char name[MaxControlNameBytes] = {};
    // Bus의 매개변수, Patch의 출력 매개변수다(참조가 없으면 기본 매개변수 — 곱, 기본 1).
    audio::ControlParameterValues parameter;
    // 매개변수 객체의 AudioObjectKey다(0 = 기본 매개변수 — 필터 API가 쓴다).
    uint64 parameterKey = 0;
    // Bus의 address다(필터 API — 3.53.6절).
    uint32 addressBytes = 0;
    char address[MaxControlAddressBytes] = {};
    // Bus의 생성기다(Lfo·AdEnvelope 종류).
    uint32 generatorCount = 0;
    ControlModulatorRef generators[MaxControlBusGenerators];
    audio::ControlLfoSettings lfo;
    audio::ControlAdSettings ad;
    ControlEnvelopeFollowerValue follower;
    // Patch의 입력이다.
    uint32 inputCount = 0;
    ControlPatchInputValue inputs[MaxControlPatchInputs];

    StringView Name() const noexcept {
        return StringView(name, nameBytes);
    }

    StringView Address() const noexcept {
        return StringView(address, addressBytes);
    }
};

// 대상 하나의 모듈레이터 목록이다(키가 겹치지 않는다 — UE TSet).
struct ROCKS_AUDIOASSETS_API ControlModulatorList {
    uint32 count = 0;
    ControlModulatorRef items[MaxDestinationModulators];

    // 같은 키가 없으면 붙인다. 이미 있으면 true(바꾸지 않음), 가득이면 false다.
    bool AddUnique(const ControlModulatorRef& modulator) noexcept;
    bool Contains(uint64 key) const noexcept;
};

// 버스 address로 쓸 수 있는지다(최대 MaxControlAddressBytes, `/`·공백·`#`·패턴 문자 `*?[]{},` 금지
// — 빈 문자열은 된다).
ROCKS_AUDIOASSETS_API bool IsValidControlAddress(StringView address) noexcept;

// 다음 모듈레이션 스냅숏 생성 번호다(스레드 안전 — 1부터, 모듈레이터·믹스가 함께 쓴다).
ROCKS_AUDIOASSETS_API uint64 NextControlModulationSerial() noexcept;

// 값 검사다: 키 0, 종류 밖, 매개변수·LFO·AD 값 범위 밖(ValidateControl*), 생성기가 Lfo·AdEnvelope가
// 아니거나 null, patch 입력 버스가 Bus가 아니거나 null, 곡선 종류 밖·scalar 범위 밖, Custom인데
// 곡선 없음(InvalidArgument — 개수 초과는 CapacityExceeded).
ROCKS_AUDIOASSETS_API Result<void>
ValidateControlModulatorData(const ControlModulatorData& data) noexcept;

} // namespace rocks
