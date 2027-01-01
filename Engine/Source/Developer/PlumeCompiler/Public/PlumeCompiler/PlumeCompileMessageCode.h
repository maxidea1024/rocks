#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <PlumeSchema/PlumeCompileSeverity.h>

// 그래프 앞단 컴파일 메시지 종류다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절).
// 문구는 PlumeCompileMessageText(code)의 영어 틀이고 {Name} 자리에 메시지 subject가 들어간다(UE
// 문구를 따른다). 화면 문구는 FormatPlumeCompileMessage(Loc 키 Plume.Compile.<code>)로 만든다.
//
// 사용 예:
//   const StringView text = PlumeCompileMessageText(PlumeCompileMessageCode::AttributeNotWritten);
//   // "Variable {Name} is read but no script writes it"
namespace rocks {

enum class PlumeCompileMessageCode : uint16 {
    // 요청: 역할·대상·출력 노드.
    UnsupportedRole,
    UnsupportedTarget,
    OutputNodeMissing,
    // 그래프 구조.
    GraphCycle,
    DisabledNodeUsed,
    UnsupportedNode,
    UnsupportedType,
    UnsupportedFeature,
    InvalidNodeProperties,
    InvalidPinValue,
    // 매개변수 맵 읽기·쓰기.
    InvalidReadNamespace,
    ConstantTypeMismatch,
    AttributeNotWritten,
    ExternalConstantWrite,
    InvalidWriteNamespace,
    EngineManagedWrite,
    TypeMismatch,
    // 노드 낮추기.
    IncompatiblePinType,
    UnresolvedConversion,
    InvalidComponent,
    UnresolvedNumeric,
    IncompatibleOperandTypes,
    StaticNotResolved,
    // 연산이 받지 않는 수치 입력(UE bNumericsCanBeFloats·bNumericsCanBeIntegers).
    FloatNumericInput,
    IntegerNumericInput,
    // 호출(6.12.7절): 부른 스크립트를 찾지 못함, 부르는 중인 스크립트를 다시 부름(자기 호출과
    // A→B→A 같은 상호 재귀), 호출 핀이 부른 스크립트와
    // 맞지 않음(낡은 interface 사본), override MapSet이 static 입력을 바로 씀.
    ScriptNotFound,
    CallCycle,
    CallInterfaceMismatch,
    StaticSwitchSetDirectly,
    // 즉시 상수 Input(6.12.7절 RapidIterationParameter usage): 즉시 상수 타입이 아님(bool·enum·
    // parameterMap·객체·포트), 호출 틀 안에서 씀.
    RapidIterationType,
    RapidIterationFunctionParameter,
    // 경고(컴파일은 이어진다 — UE InputTypeValidationFunction·StaticSwitch clamp).
    StaticSwitchOutOfRange,
    PositionOperand,
    AddPositions,
    SubtractPositions,
    MultiplyAddPositions,
    LerpPositions,
    ClampPositions,
    MinPositions,
    MaxPositions,
    ComparePositions,
    // 결과 크기(VM 레지스터·상수·명령 한도를 넘었다).
    ScriptTooLarge,
    // 컴파일러 결함(IR 조립기·VM 백엔드 거부 — 그 로그가 함께 남는다).
    InternalError,
    // Plume 코드 구문(06.12.9절 PU4d3): 문법 결함, 받지 않는 꼴·낱말, 대입이 아닌 식 문장, 중첩
    // 깊이 초과.
    CodeSyntax,
    CodeUnsupported,
    CodeExpressionStatement,
    CodeTooDeep,
    // Plume 코드 의미(06.12.9절 PU4d4): 이름·함수·인자·타입·대입·선언·루프·맵 결함, GPU 전용,
    // 식 꼴 신호(UE 문구), 벡터 줄임 Warning.
    CodeUnknownName,
    CodeUnknownFunction,
    CodeArgumentMismatch,
    CodeTypeMismatch,
    CodeNotAssignable,
    CodeDuplicateName,
    CodeLoopNotConstant,
    CodeLoopLimit,
    CodeUnknownParameterType,
    CodeMapWriteWithoutOutput,
    CodeGpuOnly,
    CustomHlslDynamicInputMissingOutputs,
    CustomHlslDynamicInputMissingInputs,
    CodeImplicitTruncation,
    // 시스템·이미터 단계(06.12.11 PU4e1).
    InvalidEmitterName,
    DuplicateEmitter,
    EmitterNotFound,
    DuplicateEmitterRef,
    EmitterRefMissing,
    DuplicateOutputNode,
    StaticSwitchConstantUnresolved,
    PersistentIdsRequired,
    // 시스템 합성 결합(06.12.11 PU4e2c).
    ParameterNotProvided,
    EmitterStateNotWritten,
    SystemStateNotWritten,
    LiveConstantTypeMismatch,
    // 같은 이름 매개변수가 요청에 둘 이상(PU4e4 리뷰 반영 — 입력 순서가 결과를 바꾸지 않게).
    DuplicateParameter,
    // 스크립트 변수 기본값 Binding의 이름을 읽지 못함(06.12.16 PU4f2c1 — subject는 binding 이름).
    CannotFindBinding,
    // 기본값 핀 연결(06.12.17 PU4f2d1a — subject는 변수 이름): 사슬의 맵 근원이 Begin Defaults가
    // 아님, 기본값 핀 순회 밖 Begin Defaults, Custom이 아닌 모드의 연결, 기본값을 보지 않는 읽기의
    // 연결(Warning), 단계 틀에서 맵 머리가 다른 두 MapGet 자리가 함께 쓰는 Begin Defaults(24.44
    // 리뷰 반영).
    InvalidDefaultPinMapSource,
    BeginDefaultsOutsideDefault,
    DefaultPinLinkNotCustom,
    DefaultPinLinkIgnored,
    BeginDefaultsShared,
    // Plume.OutputTag 입력이 컴파일 상수도 uniform 그대로도 아님(06.12.20절 PUD118 — subject는 핀
    // 이름, 수준은 노드의 failureSeverity — 표 수준은 노드 기본값 Display).
    OutputTagNotConstant,
    // 이벤트(08.21절 PU5g — subject는 처리기 id·이벤트 이름·이미터 이름): 비활성 원천(Warning),
    // 원천 생성기에 없는 이벤트, 한 스크립트의 같은 이벤트 두 번 쓰기, 쓸 수 없는 역할의 이벤트
    // 노드, 처리기의 둘째 ReadEvent, 쓰는 곳·읽는 곳 payload 불일치, 이미터 실행 순서
    // 순환(Warning).
    EventSourceDisabled,
    EventNotFound,
    DuplicateEventWrite,
    InvalidEventUse,
    DuplicateEventRead,
    EventLayoutMismatch,
    EmitterOrderCycle,
    // static 변수 기록(10.17.2절 — subject는 변수 이름): 한 스크립트에서 같은 static 변수에 다른
    // 값, 시스템 생성·갱신이 같은 static 변수에 다른 값(Warning — 갱신 값을 쓴다, PUD239).
    StaticVariableInconsistent,
    StaticVariableScriptsDiffer,
    // 데이터 포트(Docs/Design/Plume/09-DataPorts/09.8-Pu8bPortCompile.ko.md 9.8.5·9.8.8절 —
    // subject는 포트 타입·함수·specifier key·핀·변수 이름): 등록 안 된 포트 타입, 서술에 없는 함수,
    // 노드 판이 서술보다 낮음·높음(PUD249·PUD255), 대상·단계 역할이 맞지 않음, 모르는·겹친
    // specifier, 멤버 핀 연결 없음, 값을 찾지 못한 포트(PUD252), 시스템이 선언하지 않은 User. 포트
    // 매개변수(PUD258).
    PortTypeUnknown,
    PortFunctionUnknown,
    PortFunctionVersionMismatch,
    PortFunctionVersionNewer,
    PortFunctionTargetUnsupported,
    PortFunctionRoleUnsupported,
    PortSpecifierInvalid,
    PortCallUnbound,
    PortValueMissing,
    PortParameterUnbound,
    // 포트 근원 풀이(Docs/Design/Plume/09-DataPorts/09.9-Pu8cPortCook.ko.md 9.9.2절 — subject는
    // 포트 매개변수 이름): 읽는데 쓰는 곳이 없음, 한 이름에 다른 근원 둘, 묶음 고리(PUD261).
    PortParameterUnwritten,
    PortParameterAssignedTwice,
    PortParameterBindingCycle,
    // 포트 class 선언
    // 제한(Docs/Design/Plume/09-DataPorts/09.14-Pu8f3RendererInfoPorts.ko.md 9.14.4절 — subject는
    // 선언·매개변수 이름, PUD298): User 선언을 받지 않는 class의 User 선언, System 이름공간을 받지
    // 않는 class 값의 System. 쓰기나 입자 스크립트의 System. 읽기.
    PortUserParameterNotAllowed,
    PortNamespaceNotAllowed,
    // 태그 생성 포트 함수(Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md 9.19.3절 —
    // subject는 함수 이름): 접두 specifier 값이 비었음(UE "unable to resolve prefix").
    PortCompileTagPrefixMissing,
    // 폐기된 스크립트 판을 부르는 켜진 호출(Docs/Design/Plume/09-DataPorts/
    // 09.21.14-Pu8g4fEngineSourceLibrary.ko.md PUD393 — UE NiagaraNodeFunctionCall Compile의
    // Warning): subject는 호출 이름, detail은 폐기 이유, suggestion은 추천 스크립트 경로다(문구는
    // 둘의 유무에 따라 UE 넷 중 하나).
    ScriptDeprecated,
    // GPU 이미터는 kernel까지 컴파일되지만 GPU 실행(PU9c) 전이라 런타임이 Disabled로 둔다
    // (Docs/Design/Plume/08-Simulation/08.27-Pu9b1GpuCompileFormat.ko.md 8.27.1절 8항 — subject는
    // 이미터 이름, Warning). PU9c가 GPU 실행을 열 때 이 code를 내지 않는다.
    GpuSimulationNotAvailable,
    // CPU 이미터에 켜진 시뮬레이션 단계가 있음(Docs/Design/Plume/08-Simulation/
    // 08.32-Pu10aSimulationStages.ko.md 8.32.4절 1항, PUD501 — UE 스택 Error "Simulation stages are
    // not supported on CPU"): subject는 단계 이름(비면 id 글).
    SimulationStagesNotSupportedOnCpu,
    // 켜진 시뮬레이션 단계가 100을 넘음(8.32.4절 3항 — UE SimulationStageBodyMax): subject는
    // 이미터 이름.
    TooManySimulationStages,
    // DataPort 원천 단계에 반복 포트 이름이 없음(8.32.4절 5항 — UE "An data interface must be bound
    // to a data interface iteration stage"): subject는 단계 이름(비면 id 글).
    IterationPortMissing,
    // DataPort 원천 단계의 포트가 반복을 서술하지 않거나 없음(8.32.4절 5항, PUD503): subject는
    // 포트 매개변수 이름, detail은 없을 때 "not found".
    IterationPortUnsupported,
    // 단계 묶음 반복이 잘못됨(8.32.5절, PUD502): subject는 묶음 시작 이름, detail은 "not found"·
    // "end before start"·"overlap"·"ambiguous"·"loop count" 가운데 하나.
    InvalidSimStageLoop,
    // DirectSet 단계의 thread 수 override binding이 static 변수를 찾지 못함(8.32.4절 7항 — UE
    // GetStaticVariableValue는 기본값으로 대신함, PUD504): subject는 풀린 binding 이름.
    StageStaticBindingNotFound,
    // 상태 반복 단계가 입자를 쓰되 제자리 부분 쓰기가 아님(Alive를 씀·부분 쓰기 끔·포트가 자기
    // 입자를 읽음 — 8.32.6절, UE "Simulation stage '{0}' is incompatible with particle state
    // iteration…"): subject는 단계 이름(비면 id 글).
    ParticleStateIterationInvalid,
    // 상태 반복 속성이 이미터 입자 layout에 없거나 int가 아님(8.32.4절 8항): subject는 속성 이름.
    ParticleStateAttributeMissing,
    // "NPC." 이름의 매개변수 컬렉션을 쓸 수 없음(Docs/Design/Plume/12-GameplayIntegration/
    // 12.11-Pu11a1CollectionCompile.ko.md 12.11.5절 — PUD525): subject는 읽은 이름, detail은 이유
    // ("the name has no collection namespace"·"no parameter collection has this namespace"·"more
    // than one parameter collection has this namespace"·"the parameter collection is invalid").
    ParameterCollectionNotFound,
    // 찾은 컬렉션에 그 이름·타입의 매개변수가 없음(12.11.5절, UE "Parameter named {0} of type {1}
    // was not found in Parameter Collection {2}"): subject는 읽은 이름, detail은 컬렉션 namespace,
    // suggestion은 읽은 타입 이름.
    ParameterCollectionParameterMissing
};

inline constexpr uint32 PlumeCompileMessageCodeCount = 118;

// code의 영어 문구 틀(Loc 원문 — ICU 서식이라 따옴표로 싼 '{Name}'은 ''{Name}''로 쓰여 있다)이다.
// 표시용이 아니다(화면 문구는 FormatPlumeCompileMessage). 모르는 값이면 빈 문자열이다.
ROCKS_PLUMECOMPILER_API StringView PlumeCompileMessageText(PlumeCompileMessageCode code) noexcept;

// code의 수준이다: StaticSwitchOutOfRange와 위치 검사 code 아홉(PositionOperand부터
// ComparePositions까지), CodeImplicitTruncation·InvalidWriteNamespace·DuplicateOutputNode, 결합
// code 넷(ParameterNotProvided·EmitterStateNotWritten·SystemStateNotWritten·
// LiveConstantTypeMismatch), DefaultPinLinkIgnored, EventSourceDisabled·EmitterOrderCycle·
// StaticVariableScriptsDiffer·ScriptDeprecated·GpuSimulationNotAvailable은 Warning(결과는 성공할 수
// 있다), OutputTagNotConstant는 Display(노드 기본값 — 실제 메시지는 노드 failureSeverity), 나머지는
// Error다.
ROCKS_PLUMECOMPILER_API PlumeCompileSeverity
PlumeCompileMessageSeverity(PlumeCompileMessageCode code) noexcept;

} // namespace rocks
