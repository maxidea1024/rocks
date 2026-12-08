#pragma once

#include <Base/Types.h>

// SoundGraph 컴파일·연결 판정의 진단 코드다(Docs/Design/AudioSystem 3.57.17절). NodeGraph
// GraphDiagnostic::code에 넣는다. 공통 불변식 위반(GI 번호 1–16)과 겹치지 않게 1000부터다.
namespace rocks::soundgraph {

enum class SoundGraphDiagnosticCode : uint32 {
    // 문서 도메인이 `Sound`가 아니다.
    WrongDomain = 1000,
    // 접힌 노드가 비활성이다.
    CollapsedDisabled = 1001,
    // 하위 그래프 경계 입력 하나에 간선이 둘 이상이다.
    CollapsedMultipleEdges = 1002,
    // 하위 그래프 중첩이 문서 그래프 수를 넘는다(손상 문서).
    CollapsedTooDeep = 1003,
    // 모르는 노드 종류다(남은 Graph.Collapsed·Graph.Input·Graph.Output 포함).
    UnknownNodeType = 1004,
    // 노드 서술 버전이 이 빌드와 다르다(migration 전 문서).
    NodeVersionMismatch = 1005,
    // 출력 노드가 없다.
    MissingOutput = 1006,
    // 출력 노드가 둘 이상이다.
    DuplicateOutput = 1007,
    // 노드 속성 Record를 읽을 수 없다.
    InvalidProperties = 1008,
    // 입력 기본값 Record를 읽을 수 없거나 그 핀이 값을 갖지 않는다(Audio·Trigger).
    InvalidPinValue = 1009,
    // 핀 타입이 다르고 자동 변환이 없다.
    TypeMismatch = 1010,
    // 고아 핀(서술에서 사라진 핀)에 간선이 닿는다.
    RetainedPinConnected = 1011,
    // Clip 값의 에셋이 clip 표(에셋 `clips`)에 없다.
    UnresolvedClip = 1012,
    // 그래프 입력·출력과 닿지 않아 지운 노드다(Warning — UE NodePruned).
    NodePruned = 1013,
    // 순환이 있다(되먹임은 지연 변수로만).
    Cycle = 1014,
    // 그래프 입력 이름이 비었다.
    EmptyInputName = 1015,
    // 그래프 입력 이름이 예약어다(OnPlay·OnFinished·StartTime).
    ReservedInputName = 1016,
    // 그래프 입력 이름이 겹친다.
    DuplicateInputName = 1017,
    // 노드 수 한도(MaxSoundGraphNodes)를 넘는다.
    TooManyNodes = 1018,
    // 그래프 입력 수 한도(MaxSoundGraphInputs)를 넘는다.
    TooManyInputs = 1019,
    // 런타임 노드 설정이 잘못됐다(빌드 결함 — 종류 표).
    InvalidSettings = 1020,
    // 출력 노드에 이 출처를 이을 수 없다(그래프 입력 → 출력 등).
    UnsupportedSource = 1021,
    // 변수 이름이 비었다.
    VariableEmptyName = 1022,
    // 같은 이름 변수 노드의 타입이나 처음 값이 다르다.
    VariableMismatch = 1023,
    // 변수 하나에 Set이 둘 이상이다(UE와 같다).
    VariableMultipleSet = 1024,
    // 그래프 값 출력 이름이 비었다(3.57.44절 f7a1).
    EmptyOutputName = 1025,
    // 그래프 값 출력 이름이 겹친다.
    DuplicateOutputName = 1026,
    // 그래프 값 출력 수 한도(MaxSoundGraphValueOutputs)를 넘는다.
    TooManyOutputs = 1027,
    // 그래프 값 출력에 출처가 없다.
    UnconnectedValueOutput = 1028,
    // Send·Receive 주소 이름이 비었다(3.57.44절 f7b).
    EmptyAddress = 1029,
    // Send·Receive 주소 수 한도(MaxSoundGraphAddresses)를 넘는다.
    TooManyAddresses = 1030,
    // 모듈레이션 노드의 에셋이 모듈레이터·매개변수 표에 없다(3.57.44절 f7c).
    UnresolvedModulator = 1031,
    // 모듈레이터·매개변수 표가 칸 한도(MaxSoundGraphModulators)를 넘는다.
    TooManyModulators = 1032,
    // 신호 버스 노드의 에셋이 신호 버스 표에 없다(3.57.44절 f7d).
    UnresolvedSignalBus = 1033,
    // 신호 버스 표가 칸 한도(MaxSoundGraphSignalBuses)를 넘는다.
    TooManySignalBuses = 1034,
    // BeatClock 시계 이름이 한도(MaxSoundGraphBeatClocks)를 넘는다(3.57.44절 f7e).
    TooManyBeatClocks = 1035,
    // Patch 노드의 Patch 에셋이 없다(id 0·공급자 없음·찾지 못함 — 3.57.46절).
    MissingPatch = 1036,
    // Patch 호출 경로에 같은 Patch가 다시 나온다.
    RecursivePatch = 1037,
    // Patch 중첩이 MaxSoundPatchDepth를 넘는다.
    PatchTooDeep = 1038,
    // 펼친 노드 수가 MaxExpandedSoundGraphNodes를 넘는다.
    PatchTooLarge = 1039,
    // Patch 문서가 잘못됐다(도메인·불변식·하위 그래프 — 원래 진단은 Patch 자산 위치에 따로 낸다).
    PatchDocumentInvalid = 1040,
    // Patch 노드의 간선·기본값 키가 Patch의 실제 interface에 없다(노드 사본 갱신 필요).
    PatchPinMissing = 1041,
    // Patch interface 이름이 입력·출력 사이에서 겹친다.
    PatchPinNameClash = 1042,
    // 원본(Source) 전용 노드가 Patch 안에 있다(OnPlay·StartTime·출력 On Finished 연결).
    SourceOnlyNode = 1043,
    // Patch 전용 노드가 Source 문서에 있다(Audio 입력·입력 형식·Audio·Clip·배열·WaveTable·bank 값
    // 출력).
    PatchOnlyNode = 1044,
    // Patch 문서에 입력 형식 노드가 둘 이상이다.
    DuplicateInputFormat = 1045,
    // WaveTableBank 값의 에셋이 bank 표(에셋 `waveTableBanks`)에 없다(3.57.47절 f10d2).
    UnresolvedWaveTableBank = 1046,
    // bank 표가 칸 한도(MaxSoundGraphWaveTableBanks)를 넘는다.
    TooManyWaveTableBanks = 1047
};

} // namespace rocks::soundgraph
