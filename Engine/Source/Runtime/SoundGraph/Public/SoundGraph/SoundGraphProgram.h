#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <SoundGraph/SoundGraphTypes.h>

// SoundGraph 프로그램과 빌더다(Docs/Design/AudioSystem 3.57.4절). 프로그램은 불변이고 재생들이
// 공유한다. 빌더가 노드·간선·그래프 입출력을 받아 순환·타입을 검사하고 실행 순서(위상 정렬 — 같은
// 깊이는 노드 번호 순, 결정적)와 칸(Audio 칸은 생존 구간으로 재사용)을 정한다. 컴파일러
// (SoundGraphTools)는 문서를 빌더 호출로 옮긴다.
//
// 사용 예:
//   SoundGraphBuilder builder(allocator);
//   auto player = builder.AddNode("Sound.ClipPlayer", settings);
//   (void)builder.ConnectInput(SoundGraphOnPlayInput, player.Value(), 0);
//   (void)builder.SetOutputFormat(audio::ChannelLayout::Mono);
//   (void)builder.ConnectOutput(0, player.Value(), outputPin);
//   auto program = builder.Build(allocator, error);
namespace rocks::soundgraph {

// 칸이 없다·노드가 없다는 마커다.
inline constexpr uint32 NoSoundSlot = NumericLimits<uint32>::Max();

// 기본 그래프 입력 번호다(OnPlay — Trigger, StartTime — Time, 3.57.3절). 사용자 입력은 그 뒤다.
inline constexpr uint32 SoundGraphOnPlayInput = 0;
inline constexpr uint32 SoundGraphStartTimeInput = 1;
inline constexpr uint32 SoundGraphBuiltinInputs = 2;

// 빌드 오류 코드다(3.57.4절 SoundGraphDiagnostic — 컴파일러가 문서 위치로 바꾼다).
enum class SoundGraphBuildCode : uint8 {
    None,
    UnknownNodeType,
    InvalidSettings,
    PinOutOfRange,
    TypeMismatch,
    InputAlreadyConnected,
    Cycle,
    DuplicateInputName,
    ReservedInputName,
    MissingOutput,
    TooManyNodes,
    TooManyInputs,
    // 값 출력(3.57.44절 f7a1): 이름 중복·상한·연결 누락이다.
    DuplicateOutputName,
    TooManyOutputs,
    MissingValueOutput,
    // Send·Receive 주소(3.57.44절 f7b): 상한이다.
    TooManyAddresses,
    // 모듈레이터·매개변수 칸(3.57.44절 f7c): 상한이다.
    TooManyModulators,
    // 신호 버스 칸(3.57.44절 f7d): 상한이다.
    TooManySignalBuses,
    // BeatClock 시계 이름(3.57.44절 f7e): 상한이다.
    TooManyBeatClocks,
    // 공유 묶음 키(3.57.46절 f9b1): 공유 칸 없는 종류에 키, 같은 키의 종류·설정이 다름이다.
    SharedKeyMismatch,
    // WaveTable bank 칸(3.57.47절 f10d1): 상한이다.
    TooManyWaveTableBanks,
    // 노드 키(3.60b절): 두 노드의 키가 같다.
    DuplicateNodeKey
};

// 빌드 오류 위치다(노드·핀은 해당 없으면 NoSoundSlot).
struct SoundGraphBuildError {
    SoundGraphBuildCode code = SoundGraphBuildCode::None;
    uint32 node = NoSoundSlot;
    uint32 pin = NoSoundSlot;
};

// 칸 하나다(인스턴스 arena 안 byte offset).
struct SoundGraphSlot {
    SoundPinType type = SoundPinType::Float;
    uint32 offset = 0;
};

// 실행 순서의 노드 하나다.
struct SoundGraphNodeRecord {
    const SoundNodeType* type = nullptr;
    SoundNodeSettings settings;
    // 입력·출력 칸 번호는 pinSlots[firstPin ..)이다(입력 먼저, 다음 출력).
    uint32 firstPin = 0;
    uint32 inputCount = 0;
    uint32 outputCount = 0;
    uint32 stateOffset = 0;
    uint32 stateBytes = 0;
    // 빌더에 넣은 노드 번호다(진단 — 문서 노드로 되돌릴 때).
    uint32 sourceNode = 0;
    // 공유 묶음 번호다(3.57.46절 f9b1 — 같은 번호의 노드는 공유 칸 하나를 나눈다, 공유 칸 없는
    // 종류는 NoSoundSlot).
    uint32 sharedGroup = NoSoundSlot;
};

// 칸 초기값이다(연결 안 된 입력의 기본값·그래프 입력 기본값).
struct SoundGraphConstant {
    uint32 slot = 0;
    SoundValue value;
};

// 그래프 입력이다(파라미터 — 3.57.6절).
struct SoundGraphInput {
    explicit SoundGraphInput(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    SoundPinType type = SoundPinType::Float;
    SoundValue defaultValue;
    uint32 slot = NoSoundSlot;
};

// 이름 붙은 값 출력이다(3.57.44절 f7a1 — UE 그래프 출력, Audio 아닌 형식). 출력 감시가 이름으로
// 찾는다.
struct SoundGraphValueOutput {
    explicit SoundGraphValueOutput(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    SoundPinType type = SoundPinType::Float;
    uint32 slot = NoSoundSlot;
};

// Send·Receive 주소다(3.57.44절 f7b — 이름과 형식이 주소, 같은 (이름, 형식)은 테이블에 하나).
struct SoundGraphAddress {
    explicit SoundGraphAddress(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    SoundPinType type = SoundPinType::Float;
};

class ROCKS_SOUNDGRAPH_API SoundGraphProgram {
public:
    explicit SoundGraphProgram(Allocator& allocator) noexcept;

    Span<const SoundGraphNodeRecord> Nodes() const noexcept {
        return Span<const SoundGraphNodeRecord>(nodes_.Data(), nodes_.Size());
    }

    Span<const uint32> PinSlots() const noexcept {
        return Span<const uint32>(pinSlots_.Data(), pinSlots_.Size());
    }

    Span<const SoundGraphSlot> Slots() const noexcept {
        return Span<const SoundGraphSlot>(slots_.Data(), slots_.Size());
    }

    Span<const SoundGraphConstant> Constants() const noexcept {
        return Span<const SoundGraphConstant>(constants_.Data(), constants_.Size());
    }

    Span<const SoundGraphInput> Inputs() const noexcept {
        return Span<const SoundGraphInput>(inputs_.Data(), inputs_.Size());
    }

    // 이름의 입력 번호다(없으면 NoSoundSlot).
    uint32 FindInput(StringView name) const noexcept;

    Span<const SoundGraphValueOutput> ValueOutputs() const noexcept {
        return Span<const SoundGraphValueOutput>(valueOutputs_.Data(), valueOutputs_.Size());
    }

    // 이름의 값 출력 번호다(없으면 NoSoundSlot).
    uint32 FindValueOutput(StringView name) const noexcept;

    // Send·Receive 주소 테이블이다(노드 설정 ints[1]이 이 번호 — 3.57.44절 f7b).
    Span<const SoundGraphAddress> Addresses() const noexcept {
        return Span<const SoundGraphAddress>(addresses_.Data(), addresses_.Size());
    }

    // 모듈레이터 칸 수·모듈레이션 매개변수 칸 수다(에셋 테이블 순서 — 3.57.44절 f7c).
    uint32 ModulatorSlots() const noexcept {
        return modulatorSlots_;
    }

    uint32 ModulationParameterSlots() const noexcept {
        return modulationParameterSlots_;
    }

    // 신호 버스 칸 수다(에셋 테이블 순서 — 3.57.44절 f7d).
    uint32 SignalBusSlots() const noexcept {
        return signalBusSlots_;
    }

    // WaveTable bank 칸 수다(에셋 테이블 순서 — 3.57.47절 f10d1). WaveTableBank 값(intValue)과 bank
    // 배열 원소는 이 안 번호이고, 인스턴스가 같은 수의 bank 테이블로 푼다.
    uint32 WaveTableBankSlots() const noexcept {
        return waveTableBankSlots_;
    }

    // BeatClock 시계 이름 테이블이다(노드 설정 ints[0]이 이 번호 — 3.57.44절 f7e).
    Span<const String> BeatClocks() const noexcept {
        return Span<const String>(beatClocks_.Data(), beatClocks_.Size());
    }

    // 공유 묶음 수다(3.57.46절 f9b1 — 노드 sharedGroup은 이 안 번호).
    uint32 SharedGroupCount() const noexcept {
        return sharedGroupCount_;
    }

    // 노드 키 테이블이다(3.60b절 — Nodes()와 같은 순서, 편집용 컴파일만 채우고 쿠킹한 프로그램은
    // 비었다). 재생 중 교체가 같은 키의 노드 상태를 잇는다. 키 0은 짝이 없는 노드다.
    Span<const Guid> NodeKeys() const noexcept {
        return Span<const Guid>(nodeKeys_.Data(), nodeKeys_.Size());
    }

    // 상태를 이을 수 있는 프로그램인가(노드가 없으면 이을 것도 없어 참이다).
    bool CanKeepState() const noexcept {
        return !nodeKeys_.IsEmpty() || nodes_.IsEmpty();
    }

    audio::ChannelLayout OutputFormat() const noexcept {
        return outputFormat_;
    }

    uint32 OutputChannels() const noexcept {
        return audio::ChannelCount(outputFormat_);
    }

    // 출력 채널 칸(Audio)과 OnFinished 칸(없으면 NoSoundSlot)이다.
    uint32 OutputSlot(uint32 channel) const noexcept {
        return outputSlots_[channel];
    }

    uint32 FinishedSlot() const noexcept {
        return finishedSlot_;
    }

    // 인스턴스 arena byte 수(칸 + 노드 상태)다.
    usize ArenaBytes() const noexcept {
        return arenaBytes_;
    }

    // 프로그램이 쥔 clip 상수다(제어 쪽 소유 — 칸 값은 이 테이블의 원소 주소다).
    Span<const SoundGraphClip> Clips() const noexcept {
        return Span<const SoundGraphClip>(clips_.Data(), clips_.Size());
    }

    // 프로그램이 쥔 String·배열 상수다(칸 값은 이 테이블의 원소 주소다 — 3.57.29절).
    // WaveTableBankArray 상수는 원소마다 bank 칸 번호를 담는다(인스턴스가 주소 사본을 만든다 —
    // 3.57.47절 f10d1).
    Span<const SoundGraphString> Strings() const noexcept {
        return Span<const SoundGraphString>(strings_.Data(), strings_.Size());
    }

    Span<const SoundGraphArray> Arrays() const noexcept {
        return Span<const SoundGraphArray>(arrays_.Data(), arrays_.Size());
    }

private:
    friend class SoundGraphBuilder;
    friend struct SoundGraphProgramAccess;

    Array<SoundGraphNodeRecord> nodes_;
    Array<Guid> nodeKeys_;
    Array<uint32> pinSlots_;
    Array<SoundGraphSlot> slots_;
    Array<SoundGraphConstant> constants_;
    Array<SoundGraphInput> inputs_;
    Array<SoundGraphValueOutput> valueOutputs_;
    Array<SoundGraphAddress> addresses_;
    uint32 modulatorSlots_ = 0;
    uint32 modulationParameterSlots_ = 0;
    uint32 signalBusSlots_ = 0;
    uint32 waveTableBankSlots_ = 0;
    Array<String> beatClocks_;
    uint32 sharedGroupCount_ = 0;
    Array<SoundGraphClip> clips_;
    Array<SoundGraphString> strings_;
    Array<SoundGraphArray> arrays_;
    audio::ChannelLayout outputFormat_ = audio::ChannelLayout::Mono;
    uint32 outputSlots_[audio::MaxOutputChannels] = {};
    uint32 finishedSlot_ = NoSoundSlot;
    usize arenaBytes_ = 0;
};

class ROCKS_SOUNDGRAPH_API SoundGraphBuilder {
public:
    explicit SoundGraphBuilder(Allocator& allocator) noexcept;

    // 노드를 더한다(노드 번호). 오류: 모르는 종류 NotFound, 설정 범위 밖 InvalidArgument, 노드 수
    // 초과 CapacityExceeded.
    Result<uint32> AddNode(StringView typeId, const SoundNodeSettings& settings) noexcept;

    // 사용자 그래프 입력을 더한다(입력 번호 — SoundGraphBuiltinInputs부터). 이름 중복·예약 이름
    // (OnPlay·OnFinished·StartTime)·Audio·Trigger 아닌 타입 규칙 위반·Clip 기본값 번호가 clip
    // 테이블 밖(NoSoundClip 제외)은 InvalidArgument다(Trigger 파라미터는 받는다).
    Result<uint32> AddInput(StringView name, SoundPinType type,
                            const SoundValue& defaultValue) noexcept;

    // 노드 출력 → 노드 입력. 입력 하나는 한 번만 이을 수 있다.
    Result<void> Connect(uint32 fromNode, uint32 fromPin, uint32 toNode, uint32 toPin) noexcept;

    // 지연 연결이다(3.57.28절 — 지연 변수): 받는 노드가 소스 노드보다 먼저 돌아(순서가 거꾸로) 칸에
    // 남은 직전 블록 값을 읽는다. 소스 칸은 다른 출력이 다시 쓰지 않는다(지속 칸). 같은 노드끼리는
    // 순서 제약이 없다. 이 간선은 순환 검사에서 거꾸로 센다 — 받는 노드가 일반 간선으로 소스에
    // 닿으면 Cycle이다. 오류는 Connect와 같다.
    Result<void> ConnectDelayed(uint32 fromNode, uint32 fromPin, uint32 toNode,
                                uint32 toPin) noexcept;

    // 그래프 입력 → 노드 입력.
    Result<void> ConnectInput(uint32 input, uint32 toNode, uint32 toPin) noexcept;

    // 이어지지 않은 노드 입력의 값이다(설명 기본값을 덮는다 — 값 타입만). Clip 값은 AddClip 번호를
    // intValue에 둔다(clipValue는 쓰지 않는다, NoSoundClip은 clip 없음). WaveTable 값은 FloatArray
    // 배열(AddArray) 번호, WaveTableBank 값은 bank 칸(AddWaveTableBankSlot) 번호다. 번호가 테이블
    // 밖이거나 WaveTable 배열이 FloatArray가 아니면 InvalidArgument다.
    Result<void> SetDefault(uint32 node, uint32 pin, const SoundValue& value) noexcept;

    // 프로그램이 쥘 clip 상수를 더한다(번호). null pcm은 InvalidArgument다.
    Result<uint32> AddClip(SharedPtr<const SoundPcm> pcm) noexcept;

    // 프로그램이 쥘 String 상수를 더한다(번호 — SoundValue intValue에 둔다, 3.57.29절).
    Result<uint32> AddString(StringView text) noexcept;

    // 프로그램이 쥘 배열 상수를 더한다(번호). elements는 원소 타입 값이고 Clip·String 원소는 빌더
    // 테이블 번호(intValue — No* 허용)다. 배열 타입이 아니거나 원소 타입·번호가 틀리면
    // InvalidArgument, 원소가 MaxSoundGraphArray를 넘으면 CapacityExceeded다.
    Result<uint32> AddArray(SoundPinType arrayType, Span<const SoundValue> elements) noexcept;

    // PCM 없는 clip 칸을 더한다(번호 — 직렬화 전용, 3.57.18절). 쿠킹·편집 도구가 에셋 clip 테이블
    // 번호만 적은 프로그램을 쓸 때 쓴다. 이런 칸이 있는 프로그램은 인스턴스를 만들 수 없다(byte로
    // 쓴 뒤 ReadSoundGraphProgram에 PCM을 준다).
    Result<uint32> AddClipSlot() noexcept;

    // 출력 형식과 채널 연결, OnFinished 연결이다. 연결하지 않은 채널은 무음이다. 형식을 정하지
    // 않으면 Build가 MissingOutput이다.
    Result<void> SetOutputFormat(audio::ChannelLayout format) noexcept;
    Result<void> ConnectOutput(uint32 channel, uint32 fromNode, uint32 fromPin) noexcept;
    Result<void> ConnectFinished(uint32 fromNode, uint32 fromPin) noexcept;

    // 이름 붙은 값 출력을 더한다(번호 — 3.57.44절 f7a1). Audio·빈 이름은 TypeMismatch, 이름 중복은
    // DuplicateOutputName, MaxSoundGraphValueOutputs를 넘으면 TooManyOutputs(CapacityExceeded)다.
    // 모든 값 출력은 Build 전에 연결해야 한다(MissingValueOutput).
    Result<uint32> AddValueOutput(StringView name, SoundPinType type) noexcept;
    Result<void> ConnectValueOutput(uint32 output, uint32 fromNode, uint32 fromPin) noexcept;

    // Send·Receive 주소의 테이블 번호다(3.57.44절 f7b — 같은 (이름, 형식)이면 있는 번호). 빈 이름·
    // 보낼 수 없는 형식(Bool·Int·Float·Time·Trigger 밖)은 TypeMismatch, MaxSoundGraphAddresses를
    // 넘으면 TooManyAddresses(CapacityExceeded)다.
    Result<uint32> AddAddress(StringView name, SoundPinType type) noexcept;

    // 모듈레이터 칸·모듈레이션 매개변수 칸을 더한다(번호 — 3.57.44절 f7c, 에셋 테이블 순서).
    // MaxSoundGraphModulators·MaxSoundGraphModulationParameters를 넘으면
    // TooManyModulators(CapacityExceeded)다.
    Result<uint32> AddModulatorSlot() noexcept;
    Result<uint32> AddModulationParameterSlot() noexcept;

    // 신호 버스 칸을 더한다(번호 — 3.57.44절 f7d, 에셋 테이블 순서). MaxSoundGraphSignalBuses를
    // 넘으면 TooManySignalBuses(CapacityExceeded)다.
    Result<uint32> AddSignalBusSlot() noexcept;

    // WaveTable bank 칸을 더한다(번호 — 3.57.47절 f10d1, 에셋 테이블 순서).
    // MaxSoundGraphWaveTableBanks를 넘으면 TooManyWaveTableBanks(CapacityExceeded)다.
    Result<uint32> AddWaveTableBankSlot() noexcept;

    // BeatClock 시계 이름을 더한다(번호 — 3.57.44절 f7e, 같은 이름은 같은 번호). 빈 이름은
    // InvalidArgument, MaxSoundGraphBeatClocks를 넘으면 TooManyBeatClocks(CapacityExceeded)다.
    Result<uint32> AddBeatClock(StringView name) noexcept;

    // 공유 칸을 쓰는 노드의 공유 묶음 키다(3.57.46절 f9b1 — 같은 키의 노드는 프로그램에서 공유 칸
    // 하나를 나눈다, 0이면 키 없음 — 노드마다 칸). 예: 같은 Patch 두 호출의 Random Get 사본에 같은
    // 키. 오류: 범위 밖 노드 PinOutOfRange, 공유 칸 없는 종류에 키 SharedKeyMismatch(둘 다
    // InvalidArgument). 같은 키 노드의 종류·설정이 다르면 Build가 SharedKeyMismatch로 실패한다.
    Result<void> SetSharedKey(uint32 node, const Guid& key) noexcept;

    // 노드 키다(3.60b절 — 교체 때 상태를 이을 짝, 문서 노드마다 안정적이고 프로그램 안에서
    // 하나뿐이어야 한다). 하나라도 정하면 프로그램이 키 테이블을 갖는다. 오류: 범위 밖 노드
    // PinOutOfRange(InvalidArgument). 0이 아닌 같은 키가 둘이면 Build가 DuplicateNodeKey로
    // 실패한다.
    Result<void> SetNodeKey(uint32 node, const Guid& key) noexcept;

    // 프로그램을 만든다. 오류(error에 위치): 순환·출력 채널 누락 InvalidArgument, 할당 실패. 앞
    // 함수들의 오류도 첫 오류로 남아 Build가 그 오류로 실패한다.
    Result<SharedPtr<const SoundGraphProgram>> Build(Allocator& allocator,
                                                     SoundGraphBuildError& error) noexcept;

    // 프로그램을 만들지 않고 검사만 한다(Patch 검사 — Docs/Design/AudioSystem 3.57.46절): 앞
    // 함수들의 첫 오류와 위상 정렬(순환)을 Build와 같은 정렬 함수로 본다. 출력 형식·출력 채널·값
    // 출력 연결은 요구하지 않는다(칸 배정은 할당 밖에서 실패하지 않는다). 오류: 첫 오류·순환
    // InvalidArgument(error에 위치), 할당 실패.
    Result<void> Check(SoundGraphBuildError& error) const noexcept;

    // 처음 생긴 오류다(없으면 None).
    const SoundGraphBuildError& FirstError() const noexcept {
        return firstError_;
    }

    // 바로 앞에 실패한 호출의 오류다(없으면 None). 실패한 뒤에도 이어서 부르며 오류를 모두 모으는
    // 쪽(문서 컴파일러)이 호출마다 읽는다.
    const SoundGraphBuildError& LastError() const noexcept {
        return lastError_;
    }

private:
    struct PendingNode {
        const SoundNodeType* type = nullptr;
        SoundNodeSettings settings;
        uint32 firstInput = 0;
        uint32 inputCount = 0;
        uint32 firstOutput = 0;
        uint32 outputCount = 0;
        Guid sharedKey{};
        Guid nodeKey{};
    };

    // 실행 순서 order로 노드마다 공유 묶음 번호를 매긴다(groups[노드], 묶음 수). 오류: 같은 키의
    // 종류·설정 다름 SharedKeyMismatch(error에 위치), 할당 실패.
    Result<uint32> AssignSharedGroups(Span<const uint32> order, Array<uint32>& groups,
                                      SoundGraphBuildError& error) const noexcept;

    Result<void> SortNodes(Array<uint32>& order, Array<uint32>& position,
                           SoundGraphBuildError& error) const noexcept;

    // 입력 핀 하나의 소스다(노드 출력·그래프 입력·기본값).
    struct InputSource {
        SoundPinType type = SoundPinType::Float;
        uint32 fromNode = NoSoundSlot;
        uint32 fromPin = NoSoundSlot;
        uint32 fromInput = NoSoundSlot;
        SoundValue value;
        bool hasValue = false;
        // 지연 연결이다(ConnectDelayed).
        bool delayed = false;
    };

    // 빌더 배열 상수다(원소는 SoundValue — Clip·String은 테이블 번호).
    struct PendingArray {
        explicit PendingArray(Allocator& allocator) noexcept : elements(allocator) {
        }

        SoundPinType type = SoundPinType::FloatArray;
        Array<SoundValue> elements;
    };

    Result<void> ConnectNode(uint32 fromNode, uint32 fromPin, uint32 toNode, uint32 toPin,
                             bool delayed) noexcept;
    // 값의 테이블 번호(Clip·String·배열)가 이 빌더 테이블 안인가(No* 허용).
    bool ValidTableValue(const SoundValue& value) const noexcept;
    Result<void> Fail(SoundGraphBuildCode code, ErrorCode error, uint32 node, uint32 pin) noexcept;
    Result<SoundPinType> OutputType(uint32 node, uint32 pin) noexcept;

    Allocator& allocator_;
    Array<PendingNode> nodes_;
    Array<InputSource> sources_;
    Array<SoundPinType> outputTypes_;
    Array<SoundGraphInput> inputs_;
    // 값 출력과 그 소스(노드·핀 — 연결 안 됐으면 NoSoundSlot)이다.
    Array<SoundGraphValueOutput> valueOutputs_;
    Array<uint32> valueOutputNodes_;
    Array<uint32> valueOutputPins_;
    Array<SoundGraphAddress> addresses_;
    uint32 modulatorSlots_ = 0;
    uint32 modulationParameterSlots_ = 0;
    uint32 signalBusSlots_ = 0;
    uint32 waveTableBankSlots_ = 0;
    Array<String> beatClocks_;
    Array<SoundGraphClip> clips_;
    Array<String> strings_;
    Array<PendingArray> arrays_;
    audio::ChannelLayout outputFormat_ = audio::ChannelLayout::Mono;
    bool formatSet_ = false;
    bool hasNodeKeys_ = false;
    uint32 outputNodes_[audio::MaxOutputChannels] = {};
    uint32 outputPins_[audio::MaxOutputChannels] = {};
    bool outputConnected_[audio::MaxOutputChannels] = {};
    uint32 finishedNode_ = NoSoundSlot;
    uint32 finishedPin_ = NoSoundSlot;
    SoundGraphBuildError firstError_;
    SoundGraphBuildError lastError_;
};

} // namespace rocks::soundgraph
