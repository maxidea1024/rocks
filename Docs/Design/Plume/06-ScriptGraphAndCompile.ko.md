# 6. 스크립트 그래프와 컴파일

## 6.1 그래프 모델

Plume 스크립트 그래프는 NodeGraph 문서다(`PlumeSchema`가 도메인 schema). UE `UNiagaraGraph`는 `UEdGraph`를 직접 상속하지만(NodeGraph 2장 표), Plume은 NodeGraph의 모델 우선 구조를 따른다: 그래프 문서 = 데이터, 편집 = `GraphMutator` 명령, 화면 = GraphView.

한 그래프 문서 안에 여러 출력이 있을 수 있다. 이미터 그래프는 단계 스크립트마다 출력 노드 하나를 가진다(이미터 생성·갱신, 입자 생성·갱신, 이벤트 처리기마다, 시뮬레이션 단계마다). 시스템 그래프도 같다. 모듈·함수·동적 입력 그래프는 출력 하나다. 이 구조는 UE와 같다(`UNiagaraScriptSource`가 이미터 단계 스크립트 전부의 그래프 하나를 공유).

## 6.2 노드 종류

| Plume 노드 | UE | 설명 |
|---|---|---|
| `Plume.Input` | `UNiagaraNodeInput` | 그래프 입력: 매개변수(모듈 입력), 속성, 시스템 상수, 포트. 사용 방식 Parameter·Attribute·SystemConstant·TranslatorConstant |
| `Plume.Output` | `UNiagaraNodeOutput` | 단계 출력(역할·단계 id) |
| `Plume.MapGet` | `UNiagaraNodeParameterMapGet` | 매개변수 맵에서 이름으로 읽기(핀 동적 추가, 기본값 핀) |
| `Plume.MapSet` | `UNiagaraNodeParameterMapSet` | 매개변수 맵에 쓰기 |
| `Plume.MapFor` | `UNiagaraNodeParameterMapFor` | 매개변수 맵 반복(GPU 전용 동작 포함 — UE와 같은 제약) |
| `Plume.Call` | `UNiagaraNodeFunctionCall` | 모듈·함수·동적 입력 스크립트 호출, 또는 포트 함수 호출. 대상 버전 고정, 비활성 표지, 디버그 상태 |
| `Plume.Assignment` | `UNiagaraNodeAssignment` | 스택의 "Set Parameters" 모듈(여러 매개변수 직접 설정) |
| `Plume.Op` | `UNiagaraNodeOp` | 내장 연산(6.3절) |
| `Plume.CustomCode` | `UNiagaraNodeCustomHlsl` | 사용자 코드(6.6절) |
| `Plume.StaticSwitch` | `UNiagaraNodeStaticSwitch` | 컴파일 시 분기(bool·int·enum) |
| `Plume.Select` | `UNiagaraNodeSelect` | 실행 시 선택(조건 값 수만큼 입력) |
| `Plume.If` | `UNiagaraNodeIf` | 실행 시 조건 선택(여러 출력) |
| `Plume.UsageSelect` | `UNiagaraNodeUsageSelector` | 단계 역할로 선택(컴파일 시) |
| `Plume.TargetSelect` | `UNiagaraNodeSimTargetSelector` | CPU·GPU로 선택(컴파일 시) |
| `Plume.Convert` | `UNiagaraNodeConvert` | 만들기·나누기·성분 재배치(swizzle 연결) |
| `Plume.AutoConvert` | `UNiagaraNodeConvert`(`InitAsAutoConvert`) | 연결 판정이 끼우는 자동 변환(연결된 타입으로 성분 순서대로) |
| `Plume.OutputTag` | `UNiagaraNodeOutputTag` | 컴파일러 태그 출력(통계·디버그) |
| `Plume.ReadEvent`·`Plume.WriteEvent` | `UNiagaraNodeReadDataSet`·`WriteDataSet` | 이벤트 payload 읽기·쓰기(8.7절) |
| `Plume.EmitterRef` | `UNiagaraNodeEmitter` | 시스템 그래프 안 이미터 단계 자리 |
| `Graph.Reroute` | `UNiagaraNodeReroute` | 공통 재경유 노드 |
| 주석 | 그래프 주석 | NodeGraph NG6b 공통 주석 |

핀 타입은 5.1절 타입 + 매개변수 맵 + 일반 수치(wildcard)다. 일반 수치 핀은 연결된 타입으로 정해지고, 연산마다 "수치 출력 타입 고르기" 규칙(가장 큰 차원·float 우선 등, UE `ENiagaraNumericOutputTypeSelectionMode`)을 따른다.

## 6.3 내장 연산 목록

UE 연산 등록부 `FNiagaraOpInfo`(`NIE/Private/NiagaraEditorCommon.cpp:142` 이하, 범주 Numeric 74·Int 9·Bool 5·Matrix 9·Vector3 1(Cross — `NiagaraEditorCommon.cpp:1890`)·Util 2 = 100개)와 같은 연산을 같은 이름·범주·설명·검색 별칭으로 둔다. 표시 이름 목록: Add·Subtract·Multiply·Divide·MultiplyAdd·Lerp·Reciprocal Fast·Reciprocal·Reciprocal Sqrt·Sqrt·One Minus·Negate·Abs·Exp·Exp2·Log·Log2·Sine·Cosine·Tangent·ArcSine·ArcCosine·ArcTangent·ArcTangent2(각각 기본·Radians·Degrees 판)·PI·TWO_PI·DegreesToRadians·RadiansToDegrees·Ceil·Floor·Round·Modulo·Modulo Fast·Frac·Trunc·Clamp·Min·Max·Pow·Sign·Step·Noise·Dot·Normalize·Length·Distance·Random·Random Integer·Random Float·Seeded Random·Seeded Integer Random·Seeded Float Random·Hash Integer·Hash Float·Less Than·Less Than Or Equal·Greater Than·Greater Than Or Equal·Equal·Not Equal·Bitwise AND·OR·XOR·NOT·Left Shift·Right Shift·Select Int (Static)·Enum Equal·Enum Not Equal·Logic AND·OR·NOT·Bool Equal·Bool Not Equal·Transpose·Row 0–3·Multiply (Matrix * Matrix)·Multiply (Matrix * Vector4)·Matrix Transform Position·Matrix Transform Vector·Cross·Execution Index·Spawn Interpolation. 연산 정의 표는 `PlumeSchema`의 `PlumeOpTable`이고 각 항목은 이름·범주·짧은 이름(노드 제목 글자 — 예: Add는 `+`)·입출력 핀·키워드·IR 생성 함수를 가진다. Quat·Transform 계열은 연산이 아니라 19장 함수 라이브러리 스크립트다(UE와 같다).

## 6.4 스택과 그래프의 관계

스택(16장)은 그래프의 **보기**다. 단계 출력 노드에서 거꾸로 따라가며 매개변수 맵 선으로 이어진 `Plume.Call`·`Plume.Assignment` 노드 사슬이 그 단계의 모듈 목록이다(UE `FNiagaraStackGraphUtilities`와 같다).
- 모듈 추가 = 사슬에 Call 노드 끼우기, 순서 바꾸기 = 사슬 다시 잇기, 끄기 = 노드 비활성 표지. 모두 `GraphMutator` 명령 하나(undo 한 번)다.
- 모듈 입력 값은 Call 노드 앞에 붙는 **override MapSet 노드**에 들어간다(UE `FNiagaraStackGraphUtilities::GetOrCreateStackFunctionOverrideNode`). 입력 값의 종류: 즉시 상수(5.4절), 다른 매개변수 연결(linked), 동적 입력(Call 노드), 포트 객체, 식(expression — 한 줄 사용자 코드), 기본값.
- 그래서 스택 편집과 그래프 편집은 같은 문서·같은 undo를 공유한다. 이미터 그래프를 직접 열어도 스택이 그대로 보인다.

## 6.5 static 값

- static 입력: `Plume.StaticSwitch`의 선택 값, `static` 표지가 붙은 매개변수(UE static variable)·enum. 값은 스택에서 정하고 **컴파일 입력**이다.
- static 값은 그래프에 전파된다(모듈 출력의 static 값이 다음 모듈 static switch를 고를 수 있다 — UE 5.x static variable 전파와 같다).
- static 값이 바뀌면 재컴파일한다. 즉시 상수와 구분해 편집기에 표시한다(16.4절).

## 6.6 사용자 코드 노드

UE Custom HLSL 노드는 CPU에서도 돈다(HLSL을 VM 백엔드로 컴파일하므로). Plume은 HLSL을 VM으로 컴파일하지 않으므로(6.7절) 다음 규칙을 둔다(PUD6).
- 노드 본문은 **Plume 코드**: HLSL 부분집합이다. 지역 변수 선언, 대입, 산술·비교·논리 식, 내장 함수(6.3절 연산과 HLSL 내장 이름 대응), `if`/`else`, 상수 상한 `for`, 입력·출력 핀 이름, 포트 함수 호출(`Port.Function(args)`), 매개변수 맵 접근(UE와 같은 `Particles.Position` 표기)을 지원한다.
- 컴파일러가 본문을 파싱해 IR로 낮춘다. VM에서 분기는 양쪽 계산 + select로, `for`는 펼친다(상한 상수 `MaxUnrolledLoopIterations` 넘으면 오류). UE VM도 같은 결과다(분기 없는 VM).
- GPU 이미터는 같은 IR에서 HLSL을 만든다. 부분집합 밖 HLSL(텍스처 직접 접근·`groupshared`·wave 연산 등)을 쓰려면 노드를 **GPU 전용**으로 표지한다. 그 노드는 원문을 그대로 넣고(머티리얼 CustomHlsl 금지 단어 규칙 공유 — MaterialSystem 6장 MS2f5), CPU 이미터에서 쓰면 컴파일 오류다.
- 오류는 줄·열 위치와 함께 노드에 붙는다.

## 6.7 컴파일 파이프라인

| 단계 | 내용 | UE 대응 |
|---|---|---|
| 1 사본 | 편집 스레드에서 관련 그래프 전부를 불변 사본으로 뜬다(그래프 의미 바이트 재사용) | `NiagaraGraphDigest` |
| 2 합성 | 시스템 단위로 단계 스크립트를 모은다. 이미터 생성·갱신은 시스템 생성·갱신에 이미터 순서대로 합친다. GPU 이미터는 입자 생성 + 갱신 + 시뮬레이션 단계를 셰이더 하나로 합친다 | `NiagaraSystemCompilingManager`, `ParticleGPUComputeScript` |
| 3 static 해석 | static 값을 정하고 static switch·usage·target 선택을 접는다 | 같음 |
| 4 맵 이력 | 매개변수 맵 흐름을 따라 읽기·쓰기 이름 목록을 만든다. 쓰지 않은 속성 읽기, 이름공간 쓰기 권한 위반, 타입 불일치를 오류로 낸다 | `FNiagaraParameterMapHistory` |
| 5 IR 생성 | typed SSA IR. 값: 상수·매개변수 읽기·속성 읽기·연산·포트 호출·select. 효과: 속성 쓰기·이벤트 쓰기·ID 연산 | `FHlslNiagaraTranslator`(HLSL 문자열 생성) |
| 6 최적화 | 상수 접기(즉시 상수 굽기 포함), 공통식 제거, 죽은 값 제거, **속성 다듬기**(읽는 곳 없는 속성 제거 — `attributesToPreserve`·렌더러 binding·파티클 읽기 포트 대상은 남김), 속성 압축(float → half 허용 속성) | `bTrimAttributes`·`bCompressAttributes` |
| 7 VM 백엔드 | IR → 명령 선택(합친 연산 포함) → register 배정 → 바이트코드 | HLSL → VVM 형식 셰이더 컴파일 → `VectorVMOptimizer` |
| 8 HLSL 백엔드 | IR → compute 셰이더 원문(데이터셋 접근 함수·포트 함수·단계 분기) → ShaderSystem 컴파일 job | `NiagaraShader` 컴파일 |
| 9 결과 | `CompiledSystem`(4.6절), 메시지, 통계, 생성 코드(IR 글·VM 역어셈·HLSL) | `FNiagaraVMExecutableData` |

**왜 HLSL을 거치지 않나(PUD5).** UE는 CPU 바이트코드도 HLSL을 거쳐 셰이더 컴파일러로 만든다. Plume은 이미 typed IR이 있으므로 VM 코드를 직접 만든다. 얻는 것: (1) HLSL 파서·크로스 컴파일러 의존 없음, (2) 컴파일 시간 — 셰이더 컴파일 왕복이 없다(메모리 "Shader compile time priority"), (3) VM 최적화 정보(타입·별칭 없음)가 IR에 그대로 있다. 잃는 것: 사용자 코드 노드가 HLSL 전부를 CPU에서 받지 못한다 → 6.6절 부분집합과 GPU 전용 표지로 대신한다.

**IR을 머티리얼과 공유하지 않는 이유(PUD8).** 머티리얼 IR은 정점·픽셀 문맥과 공급 기능 중심이고, Plume IR은 데이터셋 읽기·쓰기·포트 호출·ID 연산·생성 index가 중심이라 공통 부분이 산술뿐이다. 산술 연산 의미(정밀도·NaN·정수 나눗셈 0·초월 함수 허용 오차)는 머티리얼 컴파일러와 같은 표를 써야 한다. 그런 표가 아직 어느 문서에도 없으므로 ShaderSystem에 공용 표 `ShaderMathSemantics`의 소유를 요청한다(PUR13). 표가 생기기 전 Plume은 7.4절 규칙을 쓰고, 생기면 그 표로 옮긴다. HLSL 원문 조립 도우미는 ShaderCompilerCommon 것을 쓴다(메모리 "No duplicate shared utilities").

## 6.8 컴파일 캐시와 비동기

- 컴파일 키 = 합성 입력의 의미 해시(그래프 의미 바이트, static 값, 참조 스크립트 버전, 이미터 이름, 즉시 상수 방식(uniform·굽기 값), 포트 시그니처, 대상 VM/GPU 형식, 컴파일러 버전). 결과는 에셋 너겟에 둔다.
- 편집기 컴파일은 worker에서 비동기다. 진행은 ProgressReporting으로 보인다. 컴파일 중에도 미리보기는 이전 결과로 계속 돈다(UE와 같다). 실패하면 이전 결과를 유지하고 메시지 패널에 오류를 띄운다(조용한 대체 아님 — 미리보기 위에 "컴파일 오류, 이전 결과 실행 중" 표지).
- 즉시 상수 변경은 컴파일하지 않는다(5.4절). static 값·구조 변경만 컴파일한다.
- 쿠킹은 같은 경로를 동기로 부른다. 쿠킹 처리기는 시스템마다 하나다.

## 6.9 메시지

컴파일러 메시지는 `{severity, text(Text), 원인 노드·핀, 원인 스택 항목 경로, 고침 목록}`이다. 고침(fix)은 그래프 명령으로 표현해 스택·그래프에서 한 번에 적용한다(UE `FNiagaraStackGraphUtilities` fix delegate). 예: "모듈 X는 Solve Forces and Velocity 앞에 있어야 한다 — 고침: 옮기기", "GPU 이미터에 Dynamic 경계 — 고침: Fixed로 바꾸기".

## 6.10 시험 연결

컴파일러는 headless로 돈다(Developer 모듈). 시험은 그래프 문서(텍스트 형식) → 컴파일 → VM 실행 → 속성 값 golden 비교다. GPU 백엔드는 같은 입력을 GPU에서 돌려 CPU 결과와 허용 오차 비교한다(22.2절).

## 6.11 PU3b `PlumeSchema`(구현 세부)

PU3b는 NodeGraph 도메인 `Plume`의 정책 층만 만든다: 핀 타입 표, 노드 종류 20개 등록(`Graph.Reroute`·주석은 NodeGraph 공통), 내장 연산 표 100개, 연결 판정, 기본 노드, 노드 속성 struct. 핀 값 편집기(`DescribePinValue`·`Encode`·`Decode`)와 메뉴 항목은 화면이 쓰는 PU16, 구조 검사(`Validate`)의 맵 이력 규칙은 컴파일러가 하는 PU4다. 모듈은 `PlumeSchema`(Runtime — 편집 데이터, 3.3절 표), 의존 NodeGraph·Plume이다.

### 6.11.1 핀 타입 표

- 핀 타입 id = `PlumeTypeId` 값(5.8절 — 내장 1–26, 사용자 256–4351). 정적(static) 핀은 같은 값에 `PlumeStaticPinTypeOffset`(= 4352)을 더한다. 표 크기는 그 두 배(8704)이고 0은 쓰지 않는 자리(`none`)다. 정적이 될 수 있는 타입은 bool·int·enum뿐이다(UE와 같다 — static float는 없다). 그 밖의 정적 id와 등록되지 않은 사용자 id는 표에 자리만 있고 연결 판정이 거부한다(`UnknownType`).
- 표 이름(진단·dump용, `Register`가 한 번 만든다): 0은 `none`, 내장은 5.1절 이름(`float`·`vec3`·`parameterMap`…), 사용자 자리는 `user#<번호>`(사용자 타입은 schema 등록 뒤에도 늘 수 있으므로 표는 자리만 둔다), 정적 자리는 앞에 `static `(`static bool`·`static int`·`static user#<번호>`), 쓰지 않는 자리(내장 27–255, 정적이 될 수 없는 내장의 정적 자리)는 `unused#<id>`.
- 저장 이름: data에 남는 타입 이름(접은 그래프 경계 핀 `GraphBoundaryPin.type`)은 표 이름이 아니라 schema hook `PinTypeStoredName`·`FindPinTypeByStoredName`(NodeGraph 개정 32)이 정한다. Plume은 `PlumeTypeRegistry` 이름을 쓰고(사용자 타입은 등록 이름 — 등록 순서에 따라 바뀌는 `user#<번호>`는 저장하지 않는다) 정적이면 앞에 `static `(`PlumeStaticPinTypePrefix`)을 붙인다. 찾을 때는 앞머리를 떼고 `PlumeTypeRegistry::Find`로 찾아 표에 있는 타입(`PlumeIsKnownPinType`)만 받는다. 없으면 `Unresolved`다.
- 변환 함수: `PlumePinType(PlumeTypeId, bool isStatic) → PinTypeId`, `PlumePinTypeOf(PinTypeId) → {PlumeTypeId, isStatic}`(범위 밖은 `PlumeTypeId{0}`).

### 6.11.2 연결 판정(UE `UEdGraphSchema_Niagara::CanCreateConnection`·`FNiagaraTypeDefinition::TypesAreAssignable` 엄격 모드 — UE 기본 `bEnforceStrictStackTypes = true`)

순서대로 본다.
1. 같은 노드·핀 종류가 다르면 거부. `Plume.MapGet` 노드의 값 편집 `ReadOnly` 입력(기본값 핀)이면 거부(`NotConnectable` — 노드 종류와 핀 편집 둘 다 본다).
2. 간선이 순환을 만들면 거부(사유 `Cycle`). 순환 검사 자체가 실패하면(메모리) 거부(사유 `CycleCheckFailed` — 조용히 허용하지 않는다).
3. 한쪽이 wildcard(`Graph.Reroute`·`Plume.AutoConvert`)면 공통 규칙.
4. 등록되지 않은 타입이면 거부(`UnknownType`).
5. 한쪽만 `parameterMap`이면 거부(`TypeMismatch`). 둘 다면 연결.
6. 대입 가능(아래)이면 연결. 손실 변환(UE `IsLossyConversion` — int↔float·bool↔float·position↔vec3, 대입 가능한 쌍 가운데는 int↔float뿐)이면 연결하되 사유 `LossyConversion`(경고 문구)을 단다.
7. 대입 불가: 입력이 Object·DataPort 계열이거나 어느 쪽이든 정적이면 거부(`TypeMismatch`). 출력만 객체 계열인 쌍(예: texture → float)은 UE처럼 거부하지 않는다(변환 가능 여부는 PU4 컴파일러가 진단한다). 아니면 `Plume.AutoConvert` 노드를 끼워 잇는다(`MakeWithConversion` — UE `CONNECT_RESPONSE_MAKE_WITH_CONVERSION_NODE`). NodeGraph의 변환 노드는 속성이 없어야 하므로 UE의 한 클래스(`UNiagaraNodeConvert`)를 속성 없는 자동 변환과 속성 있는 `Plume.Convert` 둘로 나눈다. 자동 변환을 손으로 고치려면 편집기가 `Plume.Convert`로 바꾼다(PU17).

입력 핀에 간선이 있으면 연결은 `MakeReplacingInput`이다(UE `BREAK_OTHERS`). 변환을 끼우는 연결(`MakeWithConversion`)은 입력의 기존 간선을 끊지 않는다: 입력 간선 한도가 찼으면 NodeGraph가 `EdgeLimit`로 거부한다(UE는 끊고 끼운다 — PUD52). 대입 가능 규칙(출력 → 입력):
- Object·DataPort 계열(`object`·`material`·`staticMesh`·`texture`·`renderTarget`·`dataPort`): 같은 타입끼리만.
- enum 입력은 같은 enum 출력만. enum 출력은 같은 enum 또는 `int` 입력으로.
- 정적: 정적 → 정적·비정적(같은 타입), 비정적 → 정적은 거부. 기반이 다르면 정적이 낀 쌍은 대입 불가다. 다만 정적 enum 출력 → 비정적 int 입력은 UE처럼 같은 기반(int)이라 대입 가능하다.
- 같은 기반 타입(enum의 기반은 int — UE `GetStruct`)은 대입 가능.
- 비정적 int ↔ float, int ↔ bool, color ↔ vec4는 대입 가능(int ↔ float는 손실 표지). float ↔ bool은 아니다.
- `genericNumeric` ↔ 수치 타입(float·int·vec2·vec3·vec4·color·position·quat — 정적 int 출력, 그리고 `genericNumeric` 출력 → 정적 int 입력 포함: UE `NumericStructs`가 정적 int를 담고 정적 규칙은 같은 타입끼리만 본다)은 대입 가능. bool·half·matrix·id·randInfo는 아니다(UE `NumericStructs`). enum은 앞 enum 규칙이 먼저 막으므로 대입 불가다(UE 마지막 enum 절은 닿지 않는다).
- position ↔ vec3는 대입 불가(엄격 모드 — 변환 노드를 끼운다).

사유 코드와 영어 문구(`ConnectReasonMessage`): `TypeMismatch` "The pin types are not compatible.", `Cycle` "The connection would create a cycle.", `CycleCheckFailed` "The cycle check could not run.", `UnknownType` "A pin type is not registered.", `LossyConversion` "Converting this type may lose precision.", `ConversionInserted` "A Convert node will be inserted between the pins.", `NotConnectable` "This pin does not accept connections.".

### 6.11.3 노드 종류와 속성

종류 이름 `Plume.<이름>`, 모두 `schemaVersion = 1`. 속성은 `ROCKS_STRUCT`(id는 `PlumeSchema.rocksids.json`). 핀 목록이 속성에 있는 노드는 공용 `PlumeGraphPin{name: Name, type: Name(타입 이름), isStatic: bool}` 배열을 쓰고 동적 핀 함수가 키 = 이름으로 핀을 만든다(이름 빈 값·겹침·모르는 타입은 `InvalidArgument` — 노드 자리 진단). 매개변수 맵 핀 키는 고정 이름이다(`Source`·`Dest`). 핀 목록만 가진 종류(MapGet·MapSet·MapFor·If·UsageSelect·TargetSelect)는 공용 속성 `PlumePinListProperties{inputs, outputs}`를 쓰고 표의 목록만 읽는다.

| 종류 | 속성 | 핀(정적 → 동적 순) |
|---|---|---|
| `Plume.Input` | `name: Name`, `type: Name`, `isStatic`, `usage: PlumeInputUsage`(`Parameter`·`Attribute`·`SystemConstant`·`TranslatorConstant`·`RapidIterationParameter`, 기본 `Parameter`), `callSortPriority: int32`, UE `FNiagaraInputExposureOptions` 기본값 `exposed = true`·`required = true`·`canAutoBind = false`·`hidden = false`, `defaultValue: Array<uint8>`(4.11.2절 저장 형식) | (기본값 입력 `Default`, 그 타입 — UE `UNiagaraNodeInput`: 선택 입력(`required` 거짓)·`exposed`·`usage = Parameter`이고 Object·DataPort 계열이 아니며 그래프의 `Plume.Output` 역할이 모듈·함수·동적 입력일 때만), 출력 `Output`(그 타입, 표시 이름 = 매개변수 이름). 이름·타입이 둘 다 비면 핀 없음 |
| `Plume.Output` | `role: PlumeScriptRole`, `stageId: Guid`, `outputs: Array<PlumeGraphPin>` | 함수·동적 입력이면 `outputs` 입력들, 그 밖(모듈·단계 역할 — 빈 속성의 기본 모듈 포함)이면 입력 `Source`(parameterMap) 하나. `SinglePerDocument` 아님(이미터 그래프는 단계마다 하나 — 6.1절), `CanDelete` 없음 |
| `Plume.MapGet` | `outputs: Array<PlumeGraphPin>` | 입력 `Source`, `outputs` 출력, 출력마다 기본값 입력(키 `<이름> Default`, 표시 이름 없음, 값 편집 ReadOnly, 연결 불가 — UE `CreateDefaultPin`의 이름 없는 `bNotConnectable`·`bDefaultValueIsReadOnly` 핀) |
| `Plume.MapSet` | `inputs: Array<PlumeGraphPin>` | 입력 `Source`, `inputs` 입력, 출력 `Dest` |
| `Plume.MapFor` | `inputs` | 입력 `Source`·`Iteration Count`(int), `inputs` 입력, 출력 `Dest` |
| `Plume.Call` | `name: Name`(호출 이름 — UE `FunctionDisplayName`, 그래프 안 고유. 편집기가 정하고 모듈 별칭이 된다 — 6.12.7절), `script: AssetId`(노드 속성 안 자산 참조는 MaterialSchema `MaterialAssetReference`와 같은 AssetId — 푸는 것은 PU4 컴파일러), `scriptVersion: Guid`, `function: Name`(포트 함수면 그 이름, 스크립트 호출이면 None), `portType: Name`, `debugState: PlumeFunctionDebugState`(`NoDebug`·`Basic`), `inputs`·`outputs: Array<PlumeGraphPin>`(대상 interface 사본 — 갱신은 편집기·컴파일러) | `inputs` 입력, `outputs` 출력(모듈은 첫 쌍이 `Source`·`Dest` parameterMap) |
| `Plume.Assignment` | `name: Name`(호출 이름 — UE `SetVariables_` 접두 이름), `targets: Array<PlumeGraphPin>`, `defaults: Array<PlumeAssignmentDefault{value: Array<uint8>, binding: Name}>`(대상과 같은 순서의 기본값 — 6.12.7절, PUD64) | 입력 `Source`, `targets` 입력, 출력 `Dest` |
| `Plume.Op` | `op: Name`(연산 이름 `Numeric::Add` 꼴 — 6.11.4절), `addedInputs: Array<PlumeGraphPin>`(UE `AddedPins` — 이름·타입은 편집기가 정한다, 새 핀 기본 타입은 연산의 `addedInputType`) | 연산 표 입력, 더한 입력(연산이 `supportsAddedInputs`일 때만 — 아니면 `InvalidArgument`), 연산 표 출력. 표 핀 표시 이름은 연산 핀 이름이다. `op`가 비면 핀 없음, 모르는 연산은 `InvalidArgument` |
| `Plume.CustomCode` | `code: String`, `gpuOnly`, `inputs`·`outputs: Array<PlumeGraphPin>` | `inputs` 입력, `outputs` 출력 |
| `Plume.StaticSwitch` | `switchType`(`Bool`·`Integer`·`Enum`), `enumType: Name`, `caseCount: int32`(정수 경우 수 — 기본 2, 2–32), `inputParameter: Name`, `exposeAsPin`, `outputs: Array<PlumeGraphPin>` | 경우마다 출력마다 입력 `<출력> if <경우>`, (`exposeAsPin`이면 정적 입력 `Selector`), `outputs` 출력 — UE 순서(경우 입력 → 선택자 → 출력). 경우 순서와 이름은 UE와 같다: bool `true`·`false`, 정수 `0`…, enum 값 이름 |
| `Plume.Select` | `selectorType: Name`(bool·int·enum 타입 이름, 비면 int), `caseCount`(정수 경우 수 — 2–32), `outputs` | 경우마다 출력마다 `<출력> if <경우>`(bool은 `True`·`False` 순), 입력 `Selector`, `outputs` 출력(UE 순서) |
| `Plume.If` | `outputs` | 입력 `Condition`(bool), 출력마다 `<출력> if True`·`<출력> if False`, `outputs` 출력 |
| `Plume.UsageSelect` | `outputs` | 경우(`Particle`·`Emitter`·`System`)마다 출력마다 `<출력> if <경우>`, `outputs` 출력 |
| `Plume.TargetSelect` | `outputs` | 경우(`CPU VM`·`GPU Shader`)마다 출력마다 `<출력> if <경우>`, `outputs` 출력 |
| `Plume.Convert` | `inputs`·`outputs: Array<PlumeGraphPin>`, `connections: Array<PlumeConvertConnection{fromPin, fromComponent, toPin, toComponent}>` | `inputs` 입력, `outputs` 출력 |
| `Plume.AutoConvert` | 없음 | wildcard 입력 `In`·출력 `Out`(연결된 두 타입으로 성분을 순서대로 옮긴다 — UE 자동 연결, 풀이는 PU4 컴파일러) |
| `Plume.OutputTag` | `editorOnly = false`, `emitMessageOnFailure = true`, `failureSeverity: PlumeCompileSeverity`(`Log`·`Display`·`Warning`·`Error`, 기본 `Display` — UE `FNiagaraCompileEventSeverity`), `inputs` | 입력 `Source`, `inputs` 입력, 출력 `Dest` |
| `Plume.ReadEvent` | `eventType: Name`, `variables: Array<PlumeGraphPin>` | 입력 `Source`, 출력 `Dest`, `variables` 출력(UE도 `Valid` 핀은 주석 처리) |
| `Plume.WriteEvent` | `eventType`, `variables` | 입력 `Source`·`Condition`(bool — UE `__Condition`, 기본 참은 값 편집기 `DescribePinValue`가 PU16에서 준다), `variables` 입력, 출력 `Dest` |
| `Plume.EmitterRef` | `emitterId: Guid`, `role: PlumeScriptRole` | 입력 `InputMap`, 출력 `OutputMap`(UE 이름) |

`Plume.Output`을 뺀 모든 종류는 기본 capability(복제·삭제)에 `AllowDisable`을 더한다(UE 노드 비활성). `Plume.Output`은 capability가 없다(복제·삭제 불가).

핀 세부: 매개변수 맵 핀은 값 편집이 없다(`Hidden` — `Plume.Call`·`Plume.Convert` 같은 목록 핀의 parameterMap도 같다). 목록 핀 타입에 `wildcard`는 쓸 수 없다(`InvalidArgument` — wildcard는 고정 핀만). 핀 키가 겹치면 `InvalidArgument`다: MapGet 출력 `A`와 `A Default`처럼 합친 이름이 다른 핀 이름과 같아도 막는다(UE는 표시 이름만 겹치고 핀 GUID로 구별한다 — 키가 이름인 NodeGraph에서는 거부한다, PUD52). 이름을 합친 핀(분기 경우 `<출력> if <경우>`·MapGet `<이름> Default`)은 표시 이름을 비워 화면이 키 원문을 보인다(NodeGraph 10장 경계 핀과 같은 규칙 — 표시 이름은 핀 목록보다 오래 사는 data만 가리킨다). 목록 핀의 표시 이름은 노드 속성 byte 안 이름이다. 정수 경우 이름 `0`…`31`은 정적 표라 상한이 32다(UE는 상한이 없지만 32개 넘는 분기는 쓰지 않는다 — 넘으면 `InvalidArgument`).

### 6.11.4 연산 표 `PlumeOpTable`

UE `FNiagaraOpInfo::Init`(`NiagaraEditorCommon.cpp`)의 100개를 같은 순서로 둔다. `compactName`은 57개가 UE `CompactName` 글자 그대로다(예: `(A×B)+C`·`2 π`·`<`·`Rcp Fast`). 기본값 문자열은 UE 값에서 공백만 뺐다(행렬 `1.0,0.0,…`). 항목: `name`(UE `Category::Name` 그대로 — 예: `Numeric::Mul`, `Numeric::Rand Integer`), `category`(Numeric·Integer·Boolean·Matrix·Vector3·Util), `displayName`(UE FriendlyName), `compactName`(노드 제목 글자 — `+`·`-`·`×`·`÷`·`1-A`·`Lerp`, 없으면 빈 값), `description`, `keywords`, `alternateSearchName`, 입력·출력 핀(`{name, type, default}` — 기본값은 UE 문자열 그대로이고 PU16 값 편집기가 풀이한다), `supportsAddedInputs`·`addedInputType`, `supportsStaticResolution`, `numericOutputMode`(`None`·`Largest`·`Smallest`·`Scalar`·`Custom` — UE 기본은 `Largest`), `positionRule`(위치 입력 검사 규칙 `PlumeOpPositionRule` — UE `InputTypeValidationFunction`마다 하나, 6.12.5절). 정적 핀(`Select Int (Static)`)은 정적 핀 타입을 쓴다. IR 생성 함수 자리는 PU4가 채운다(표는 이름으로 찾는다). 조회: `FindPlumeOp(name)`, `PlumeOps()`(전체 Span).

### 6.11.5 기본 노드와 등록

- `CreateDefaultNodes(role)`: 그래프 역할 `Main`(스크립트 그래프)에 `Plume.Output` 하나(속성 role = 모듈 — 문서 종류에 맞는 역할은 만드는 쪽이 속성을 바꾼다)와 `Plume.Input` 없이 시작한다. UE 새 모듈 스크립트처럼 `Plume.MapGet`·`Plume.MapSet`을 넣는 것은 편집기 템플릿(PU17)이다.
- `PlumeSchemaCatalog`(SoundGraphCatalog 꼴): `Register(registry, lease)`가 schema와 종류 20개를 등록하고, 실패하면 모두 되돌린다. `Unregister`, `FindKind(type, kind)`(종류 이름 토큰 → 종류), `TypeName(kind)`(종류 → 토큰), `PinTypes()`.

### 6.11.6 PU3b 시험

등록(종류 20개·schema, 두 번 등록 `AlreadyExists`, 해제 뒤 재등록), 연산 표(100개·범주 수 74·9·5·9·1·2·이름 겹침 없음·UE 순서 앞뒤 표본·핀 수 표본), 핀 타입 변환 왕복(정적 포함·범위 밖), 연결 판정 표(6.11.2절 규칙마다 양성·음성 — 같은 타입, enum↔int 방향, 정적 방향, int↔float 손실 표지, color↔vec4, genericNumeric, position↔vec3 변환, parameterMap 한쪽, 객체 타입, 순환, 입력 교체, 등록 안 된 사용자 타입), 동적 핀(종류마다 핀 이름·순서·타입, 잘못된 속성 `InvalidArgument`, 더한 입력 — 허용 안 하는 연산·이름 겹침, 연산 표 100개 모두 핀 수), 기본 노드.

## 6.12 PU4 `PlumeCompiler` CPU 경로(구현 세부)

`PlumeCompiler`는 Developer 모듈이다(`Engine/Source/Developer/PlumeCompiler`, 3.3절 표). 공개 의존은 Core·NodeGraph·PlumeSchema·Plume·PlumeVm이다. 컴파일 키 해시(6.8절)를 위해 ContentHashing을 비공개로 쓴다. 3.3절 표의 나머지 의존 가운데 ShaderCompiler는 HLSL 백엔드(PU9)에서 더하고, NodeGraphTools(그래프 텍스트 읽기)는 PU4b부터 시험·쿠킹 쪽이 쓴다. headless로 돌며 편집기(PU16 뒤)·쿠킹(PlumeCook)·시험이 같은 함수를 부른다. PU4는 일곱 세부 단계로 나눈다. 단계마다 이 절에 세부를 먼저 쓰고, 구현과 리뷰어 하나를 거쳐 push한다.

| 세부 | 내용 | 완료 기준 |
|---|---|---|
| PU4a | IR(6.12.1)과 VM 백엔드(6.12.2): IR 조립기·형 검사·IR 글, 명령 선택·register 배정·죽은 값 제거, 컴파일된 VM 스크립트 | 손으로 만든 IR → 바이트코드 → 검증기·실행 값, 오류 경우마다 시험 |
| PU4b | 그래프 앞단(호출 없는 그래프 하나): 출력 노드에서 거꾸로 순회, static 접기(StaticSwitch·UsageSelect·TargetSelect), 연산 100개 낮추기·수치 출력 타입, Convert·AutoConvert·Select·If, 맵 이력·이름공간 권한, 데이터셋·uniform layout | 그래프 텍스트 → 컴파일 → 실행 golden, 맵 이력 오류 시험 |
| PU4c1 | 호출(6.12.7): `Plume.Call` 인라인(모듈·함수·동적 입력 — 대상은 해석기 interface로 받음), 틀, 이름 별칭(`Module.`·`Local.Module.`·`Output.Module.`·`StackContext.`), override MapSet 읽기, static 값 전파 | 모듈 호출 golden, 중첩 별칭·static 전파·호출 오류 시험 |
| PU4c2 | 즉시 상수(6.12.7): 즉시 상수 uniform과 굽기, `Plume.Assignment`, `RapidIterationParameter`·`TranslatorConstant` Input | 즉시 상수 변경이 재컴파일 없이 반영, 굽기 값 |
| PU4d | 최적화와 사용자 코드: 상수 접기·공통식 제거·속성 다듬기·`Particles.Initial.`/`Previous.` 속성, Plume 코드 파서(6.6절) | 최적화 전후 실행 값 같음, 파서 양성·음성 |
| PU4e | 합성·결과 형식·캐시·메시지: 시스템·이미터 스크립트 합성(인스턴스 데이터셋), `PlumeCompiledFormat` 구역 내용(4.6절), 컴파일 키·캐시, 메시지·고침(6.9절) | 시스템 하나 컴파일 → 형식 왕복, 같은 입력 같은 byte |
| PU4f | 기본 모듈 첫 묶음(20.2절 표의 14개) 자산과 golden | 모듈마다 golden(19.1절) |

### 6.12.1 IR

IR은 **스칼라 typed SSA**다. 값 하나는 행마다 32 bit lane 하나다. 벡터 타입(vec·color·quat·matrix·position)은 앞단이 성분 값으로 펼친다(PUD53).
- 스칼라로 두는 근거: VM register가 행마다 32 bit slot이다(7.2절). UE도 HLSL 벡터를 VVM 백엔드가 스칼라 명령으로 펼친다. GPU는 thread마다 스칼라로 실행하므로 HLSL 백엔드(PU9)가 스칼라 문장을 내도 손해가 없다. 펼치기를 앞단에서 한 번 하면 두 백엔드가 같은 IR을 그대로 옮긴다.
- 형 `PlumeIrType`: `Float`·`Int`·`Bool`(mask — 참은 모든 bit, 7.12절). half는 저장 형이라 IR에 없다(입출력 명령이 바꾼다).
- 계산 연산의 뜻은 VM 연산 의미 표(7.12절)를 그대로 쓴다. IR 계산 명령은 `PlumeVmOp`의 계산 꼴(`PlumeVmOpForm::Compute`) 값을 연산 이름으로 가진다. 그 표가 CPU·GPU 단일 정의이므로(PUD45) 별도 IR 연산 표를 두지 않는다(PUD53).
- 계산 연산 형 표(`PlumeIrSignature`, 입력 → 결과):
  - float 산술·초월·반올림(`add`…`step`, `clamp`·`lerp`·`mad` 포함): Float → Float. `random`: Float → Float. `noise`·`noise2D`·`noise3D`: Float 1·2·3개 → Float.
  - float 비교 6종: Float, Float → Bool.
  - `select`: Bool, T, T → T(T는 셋 중 아무것).
  - 정수 산술(`addi`…`signi`): Int → Int. `randomi`: Int → Int. 정수 비교 6종: Int, Int → Bool.
  - bit 연산(`bit_*`): Int → Int. 논리 연산(`logic_*`): Bool → Bool.
  - 변환: `f2i` Float→Int, `i2f` Int→Float, `f2b` Float→Bool, `b2f` Bool→Float, `i2b` Int→Bool, `b2i` Bool→Int, `fasi` Float→Int, `iasf` Int→Float, `half_to_float` Int→Float.
- 명령 종류 `PlumeIrKind`(값을 내는 것은 값 하나를 정의한다):

| 종류 | 피연산자 | 값 | 뜻 |
|---|---|---|---|
| `Constant` | 32 bit | 그 형 | 상수 |
| `Uniform` | uniform 번호 | 그 형 | 실행 때 호출자가 주는 상수 slot(매개변수 저장소 값·즉시 상수) |
| `Compute` | `PlumeVmOp`, 값 1–3개 | 형 표 | 계산 |
| `Input` | dataSet, 성분 형(float·int32·half), 성분 번호, noAdvance | Float(half·float), int32 성분은 Int(조립기 `Input`) 또는 Bool(조립기 `InputBool` — 같은 열이어도 다른 값) | 데이터셋 읽기. 같은 (dataSet, 형, 성분, noAdvance, 값 형) 읽기는 조립기가 한 값으로 합친다. int32 성분의 Bool은 bool 속성(저장 표현이 mask −1·0 — 5.1절)이라 bit가 같아 변환 명령이 없다(`i2b`는 `a > 0`이라 −1을 거짓으로 읽으므로 쓰면 틀린다) |
| `ExecIndex` | — | Int | 실행 안 행 번호 |
| `ExternalCall` | 외부 번호, 입력 값들 | — | 포트 함수 호출. 출력은 뒤따르는 `Project` 값들이다 |
| `AcquireId` | dataSet | — | 출력 둘(ID index·tag, Int)은 `Project` 값 |
| `Project` | 명령, 출력 번호 | 그 출력 형 | 여러 출력 명령의 출력 하나 |
| `AcquireIndex` | dataSet, Bool 값 | — | 남길 행 mask |
| `Output` | dataSet, 성분 형, 성분 번호, 값 | — | 데이터셋 쓰기(float·half ← Float, int32 ← Int·Bool) |
| `UpdateId` | dataSet, Int 값 | — | ID 표 갱신 |
| `EnterStat`·`ExitStat` | scope 번호 / — | — | 통계 구간 |

- 효과 명령(`ExternalCall`·`AcquireId`·`AcquireIndex`·`Output`·`UpdateId`·`EnterStat`·`ExitStat`)은 IR 순서가 실행 순서다. 값 명령은 피연산자보다 뒤에만 온다(SSA — 조립기가 앞에 정의된 값만 받는다).
- 조립기 `PlumeIrBuilder`: 데이터셋(`AddDataSet` — 성분 수 여섯, VM 데이터셋 layout과 같다), uniform(`AddUniform(type)`), 외부 함수(`AddExternal(portSlot, name, 입력 형들, 출력 형들, flags)`), 통계 scope(`AddStatScope(name)`)를 선언하고 명령 함수가 값 번호 `PlumeIrValue`를 돌려준다.
  - 검사: 피연산자 형이 형 표와 다르거나, 없는 값·데이터셋·성분·성분 형·uniform·외부 번호, 입력 수가 다른 외부 호출, `Project` 번호가 출력 수 밖, 같은 (dataSet, 형, 성분) `Output` 둘, dataSet마다 `AcquireIndex`·`UpdateId`·`AcquireId` 둘, `Output`·`UpdateId`가 그 dataSet `AcquireIndex`보다 앞 — 모두 앞단 결함이다.
  - 선언 검사(VM 검증기가 거부할 IR을 조립기에서 막는다 — 6.12.2의 5): 외부 함수·scope 이름이 비었거나 UTF-8이 아님, 외부 함수 flags에 `PlumeVmExternalRequiresSerial` 말고 다른 bit는 `InvalidArgument`다. 이름이 65535 byte(`PlumeIrMaxNameBytes`)를 넘음, 외부 함수 입출력 수가 255(`PlumeIrMaxExternalArity`)를 넘음, 데이터셋 8개·외부 함수 1024개·scope 256개·uniform `PlumeIrMaxUniforms`(VM 조립기 Uniform 번호 칸 0x3FFF)를 넘음은 `CapacityExceeded`다.
  - 처음 오류를 기억하고 뒤 호출은 무효 값을 돌려주며, `Finish`가 그 오류와 Error 로그 한 줄(그때까지 쌓은 명령 수·사유)을 낸다(VM 조립기 `failed_`와 같은 방식 — 앞단 코드가 호출마다 검사하지 않아도 된다). 같은 입력·출력·`Project` 찾기는 hash 색인이다(벡터를 펼친 그래프는 수천 명령이다).
  - 결과 `PlumeIrScript`: 선언 표와 명령 배열(불변).
- IR 글 `WritePlumeIrText(script, out)`: 시험 golden과 편집기 "생성 코드" 보기(PU19)가 쓰는 정규 글이다. 같은 IR은 같은 글이다. 선언 줄 뒤 명령마다 한 줄이다.
  - 선언 줄: `dataset 0 in f3 i1 h0 out f3 i1 h0`, `uniform 0 float`, `external 0 slot 2 "Sample" (float) -> (float float) flags 0`, `scope 0 "Module"`. 따옴표 안 이름의 `"`·`\`는 앞에 `\`, 제어 byte(0x00–0x1F·0x7F)는 `\xHH`다(서로 다른 이름이 같은 글이 되지 않게).
  - 값 줄 `%<번호> = <형> <이름> <인자>`: `%3 = float add %1 %2`, `%4 = float const 1.5`(실수는 Core 서식 기본인 가장 짧은 왕복 표기, NaN은 payload마다 다르므로 `nan 0x7FC00000`처럼 bit), `%5 = float input 0 float 2`, `%5 = float input.noadvance 0 half 0`, `%6 = float uniform 0`, `%7 = int project %5 1`, `%8 = int execindex`. 값 형이 없는 여러 출력 명령은 형을 쓰지 않는다: `%9 = call <외부 번호> <입력…>`, `%10 = acquireid <dataSet>`.
  - 효과 줄 `<이름> <인자>`: `output 0 float 2 %3`, `acquireindex 0 %7`, `updateid 0 %7`, `enter <scope 번호>`, `exit`.

### 6.12.2 VM 백엔드

`CompilePlumeIrToVm(script) → Result<PlumeCompiledVmScript>`.
1. 산 값: 효과 명령에서 거꾸로 피연산자를 따라 산 값을 표시한다. 효과 명령에 닿지 않는 값 명령은 내지 않는다(쓰지 않는 `Input` 포함 — 읽기 명령도 비용이다). 외부 호출은 늘 남긴다(포트 함수는 부수 효과가 있을 수 있다 — UE도 남긴다).
2. 피연산자: `Constant`는 프로그램 상수 slot(bit 값이 같으면 처음 쓴 순서로 한 slot), `Uniform`은 호출자 상수 slot이다. 둘 다 명령을 내지 않고 피연산자 word로 바로 쓴다(VM은 모든 입력 자리에 상수를 받는다 — 7.10절). 그 밖의 값은 register다.
3. register 배정: 명령 순서대로 한 번 돈다. 값의 마지막 사용 명령이 끝나면 그 register를 돌려준다. 계산·입력 명령의 결과는 같은 명령에서 끝나는 입력 register를 다시 쓸 수 있다(행마다 입력을 읽은 뒤 쓴다). 외부 호출·`AcquireId`의 출력은 같은 명령 입력과 겹치지 않게 새로 받는다. 쓰지 않는 `Project` 출력은 버림 word(`0xFFFF`)다. register를 다시 쓸 때는 가장 작은 번호부터 준다(같은 IR은 같은 byte). 4096개를 넘으면 `CapacityExceeded`와 Error 로그. 한 명령에서 같은 값을 두 번 써도(`mul %x %x`) 끝나는 register는 한 번만 돌려준다.
4. 명령 선택: 계산은 같은 VM 연산 하나, `Input`은 `inputdata_*`(noAdvance 판 포함), `Output`·`AcquireIndex`·`UpdateId`·`AcquireId`·`ExecIndex`·`ExternalCall`·통계는 같은 꼴 VM 명령이다. 끝에 `done`. 합친 연산(PUD13)은 PU4d 측정 뒤다.
5. 형식 상한: `Finish` 전에 서로 다른 상수 bit 수가 VM 조립기 상한(`PlumeVmBuilderMaxLiterals` = 0x4000)을, code word 수(opcode 포함, `done` 포함)가 `PlumeVmMaxCodeWords`(2^20)를 넘는지 보고, 넘으면 `CapacityExceeded`와 어느 칸인지 Error 로그를 낸다. 상수와 uniform 합은 두 상한 안이면 `PlumeVmMaxConstants` 안이다(정적 단언). 상수 표 할당 실패는 `OutOfMemory`로 알린다(조용히 slot을 더 쓰지 않는다).
6. 결과 `PlumeCompiledVmScript`: VM 바이트코드(`PlumeVmProgramBuilder::Finish` — 7.10절), uniform 수, 통계(`done`을 뺀 명령 수·register 수·상수 slot 수). 바이트코드는 `PlumeVmProgram::Load` 검증기를 통과해야 한다. 백엔드가 낸 프로그램이 검증기에 걸리면 백엔드 결함이므로 시험이 늘 `Load`까지 한다.

### 6.12.3 PU4a 시험

- 조립기: 형 표대로 각 계산 연산 하나씩 양성(결과 형·백엔드·`Load`까지, `select`는 Float·Int·Bool 셋), 형이 틀린 경우(float 연산에 Int, `select` 형 다름, 논리에 Float), 없는 값·번호(선언 안 한 외부 번호, `AcquireIndex`·`UpdateId`·`AcquireId`·`Output`의 없는 dataSet, 범위 밖 성분 형), `Project` 범위 밖, `Output` 중복·`AcquireIndex` 앞 `Output`·dataSet마다 둘인 ID 명령, 같은 입력 읽기가 한 값, 선언 검사(빈·UTF-8 아닌·너무 긴 이름과 상한 자체 양성, flags 알 수 없는 bit와 RequiresSerial 양성, 입출력 256개, 외부 함수·scope·uniform 개수 상한), 거부의 Error 로그 한 줄.
- 백엔드: 손으로 만든 IR → 바이트코드 → `Load` → `ExecutePlumeVm` 값(산술·비교·select·정수·변환·입력·noAdvance·출력·`AcquireIndex` 남김·`ExecIndex`·`AcquireId`·`UpdateId`·외부 함수·half 입출력), uniform·상수가 `Output` 값·외부 입력·`AcquireIndex` mask 자리(VM 조립기 fixup 자리) 실행 값, register 재사용(덧셈 100개 사슬이 register 1개), 같은 값을 두 번 쓰고 끝나는 명령(`mul %x %x`) 뒤 값들이 register를 나눠 갖지 않음, 상수 slot 공유, 죽은 값·쓰지 않는 입력이 바이트코드에 없음, 쓰지 않는 외부 출력이 `0xFFFF`, 같은 IR 같은 byte, 상한(register 4096개·상수 slot 0x4000개·code word 2^20은 경계 양성과 하나 넘는 `CapacityExceeded`·Error 로그).
- IR 글 golden(선언·명령 종류 전부), 이름 escape(따옴표·역사선·제어 byte·비ASCII)와 NaN bit.

### 6.12.4 그래프 앞단(PU4b)

PU4b는 호출 없는 입자 단계 그래프 하나를 IR로 옮긴다. 크기 때문에 둘로 나눈다. PU4b1은 틀이다: 요청·결과·메시지, 값, 순회, 맵 이력, 노드 규칙, static 접기, `Convert`·`AutoConvert`·`Select`·`If`, 그리고 연산은 산술 몇 개(`Numeric::Add`·`Subtract`·`Mul`)만 한다. PU4b2는 연산 100개 전부와 수치 출력 타입 규칙(6.12.5)이다. 구조는 머티리얼 번역기(MaterialSystem 6.3·6.8절)와 같다: 출력 노드에서 거꾸로 필요한 노드만 깊이 우선으로 낮추고(명시 스택 — 그래프 깊이가 C++ 스택을 쓰지 않는다) 노드마다 낮추기를 한 번 한다. 노드 낮추기는 먼저 필요한 근원 노드를 확인하고(아직 낮추지 않은 근원이 있으면 그 노드를 스택에 올리고 다시 돈다), 근원이 모두 준비된 뒤에만 IR을 만든다. 그래서 IR은 노드마다 한 번 나오고, 컴파일 때 고르는 분기(`StaticSwitch`·`UsageSelect`·`TargetSelect`)의 고르지 않은 입력 근원은 낮추지 않는다. `Select`·`If`는 UE처럼 모든 경우를 낮춘다(선택자·조건이 static이어도 — 고르지 않은 쪽의 결함도 오류다). 그래프 결함은 메시지로 남기고 값 자리에 무효 값을 두며, 무효 값을 받은 낮추기는 다시 메시지를 내지 않고 무효 값을 낸다(UE `INDEX_NONE`과 같다).

**두 번 번역**: 갱신 단계는 뒤에서 쓰는 속성을 앞에서 읽는다(`Age`를 읽고 `Age + dt`를 쓴다). 데이터셋 layout은 쓰는 속성을 알아야 정해지므로 컴파일은 그래프를 두 번 번역한다. 처음 번역(모으기)은 `attributes`만으로 layout을 잡고 커밋하는 맵의 입자 속성 쓰기를 모은다. 이때 layout에 없는 속성 읽기는 메시지 없이 0이고 메시지는 모두 버린다. 두 번째 번역이 모은 새 속성을 더한 layout으로 결과·메시지를 만든다.

**요청 `PlumeScriptCompileRequest`**
- `document`(`GraphDocument` — 정규 순서, `CanonicalizeGraphDocument` 뒤), `registry`(Plume schema를 등록한 `NodeTypeRegistry` — 핀 목록은 `GraphReadView::CollectPins`로 모으고, 이름 pool은 `registry.Names()`다: 문서 이름이 같은 pool에 있다), `outputNode`(단계 `Plume.Output` 노드 id — 주 그래프 안. 없거나 출력 노드가 아니거나 노드 `role`이 요청 `role`과 다르면 `OutputNodeMissing` 오류, 노드 속성을 읽지 못하면 `InvalidNodeProperties`).
- `role`(`PlumeScriptRole`): PU4b는 `ParticleSpawn`·`ParticleUpdate`만 받는다. 시스템·이미터 단계는 합성(PU4e)이 인스턴스 데이터셋으로 컴파일한다. 다른 역할은 `UnsupportedRole` 오류 메시지다.
- `target`(`PlumeSimTarget`): `Cpu`. `Gpu`는 PU9까지 `UnsupportedTarget` 오류 메시지다.
- `attributes`(`{이름, PlumeTypeId}` 목록): 이미터 입자 속성 전체다(UE는 이미터의 모든 입자 스크립트가 쓰는 속성의 합을 데이터셋으로 삼는다). 합성(PU4e)이 모든 스크립트의 쓰기를 먼저 모아 만든다. 비어 있으면 이 스크립트가 쓰는 속성만 쓴다.
- `staticValues`(`{이름, int32}` 목록): 스택이 정한 static 입력 값이다(bool은 0·1, enum은 값 — 6.5절).

**결과 `PlumeCompiledScript`**: `succeeded`, `ir`(`PlumeIrScript`), `vm`(`PlumeCompiledVmScript`), `particleLayout`(데이터셋 0의 `PlumeDataSetLayout` — `attributes` 순서 뒤에 이 스크립트가 새로 쓴 속성을 이름 순으로 붙인다), `uniforms`(호출자 상수 표 `{이름: String, PlumeTypeId, 첫 slot, slot 수, defaultValue: Array<uint8>}` — 처음 읽은 순서. `defaultValue`는 즉시 상수의 처음 읽은 곳 기본값 byte이고 외부 상수는 비어 있다(6.12.7절). 이름은 문자열이다: 속성 기본값의 근원 이름처럼 문서 pool에 없는 이름도 있다. 같은 이름은 uniform 하나다), `attributesRead`·`attributesWritten`(이름 순), `messages`. 그래프 결함은 `succeeded = false`와 Error 메시지이고 함수는 성공을 돌려준다. Warning 메시지만 있으면 `succeeded`는 참이다. 함수 실패는 할당 실패(`OutOfMemory`)뿐이다. IR 조립기·VM 백엔드가 한도 초과(`CapacityExceeded` — register·상수·code word·uniform)로 거부하면 `ScriptTooLarge`, 그 밖의 거부는 컴파일러 결함이므로 `InternalError` 메시지이고 둘 다 그 로그가 함께 남는다. 데이터셋 성분 종류 하나가 65535개를 넘어도 `ScriptTooLarge`다. 요청 `attributes`에 같은 이름이 둘이면 `TypeMismatch` 오류다.

**메시지 `PlumeCompileMessage`**: `{severity: PlumeCompileSeverity, code: PlumeCompileMessageCode, subject: 이름(변수·타입·노드 종류), node: Guid, pin: Name}`. 영어 문구는 `PlumeCompileMessageText(code)`의 틀에 subject를 넣는다(UE 문구를 따른다 — 예 `InvalidReadNamespace` "Variable {Name} is in a namespace that isn't valid for reading"). 같은 (code, node, pin, subject)는 한 번만 남는다. 편집기 현지화(PU17)는 code로 Loc 키를 고른다. code는 `UnsupportedRole`·`UnsupportedTarget`·`OutputNodeMissing`·`GraphCycle`·`DisabledNodeUsed`·`UnsupportedNode`·`UnsupportedType`·`UnsupportedFeature`·`InvalidNodeProperties`·`InvalidPinValue`·`InvalidReadNamespace`·`ConstantTypeMismatch`·`AttributeNotWritten`·`ExternalConstantWrite`·`InvalidWriteNamespace`·`EngineManagedWrite`·`TypeMismatch`·`IncompatiblePinType`·`UnresolvedConversion`·`InvalidComponent`·`UnresolvedNumeric`·`IncompatibleOperandTypes`·`StaticNotResolved`·`StaticSwitchOutOfRange`·`PositionOperand`·`AddPositions`·`SubtractPositions`·`MultiplyAddPositions`·`LerpPositions`·`ClampPositions`·`MinPositions`·`MaxPositions`·`ComparePositions`·`FloatNumericInput`·`IntegerNumericInput`·`ScriptTooLarge`·`InternalError` 37개다. 수준은 code가 정한다(`PlumeCompileMessageSeverity(code)`, PUD57): `StaticSwitchOutOfRange`와 위치 검사 code 아홉(`PositionOperand`부터 `ComparePositions`까지 — 6.12.5절)은 Warning(UE 입력 타입 검사 `InputTypeValidationFunction`·StaticSwitch clamp — 컴파일은 이어진다. 위치·수치 제한 문구는 UE 문구 그대로), 나머지는 Error다. 6.9절의 `Text`·고침 제안은 PU4e에서 이 구조에 더한다.

**값**: 핀 값 하나는 `{PlumeTypeId, 성분 IR 값 목록}`이다. 성분 순서는 타입 layout(`PlumeTypeLayout`)의 float 성분 → int32 성분 → half 성분이다(데이터셋 열 순서와 같다). IR 형은 float·half 성분이 Float, bool 타입의 int32 성분이 Bool, 그 밖의 int32 성분이 Int다. half 성분은 IR에서 Float다(입출력 명령이 바꾼다). bool 속성 열은 int32 열을 Bool 값으로 읽는다(IR 조립기 `InputBool` — 같은 열의 Int 입력과 다른 값)이고 Bool 값은 int32 열에 그대로 쓴다(참 −1). position은 시뮬레이션 공간 float3다(5.8.1절). 매개변수 맵 핀 값은 맵 상태(아래)다. 핀 타입과 들어온 값 타입이 다르면 연결 규칙과 같은 `PlumeGraphSchema::Assignable`(6.11.2절 — UE `TypesAreAssignable` 엄격 모드: int ↔ float ↔ bool, color ↔ vec4, enum → int)로 판정해 성분마다 바꾼다(`i2f`·`f2i`·`i2b`·`b2i` — static 값은 기반이 같은 타입으로만 오므로 값 그대로). 대입할 수 없으면 `IncompatiblePinType` 오류다(subject는 들어온 값 타입 — position → vec3 직접 연결이 이 경우, PUD58). static 핀에 static이 아닌 값이 오면 `StaticNotResolved` 오류다. 객체·포트 타입은 PU7·PU8에서 더하고 그 전에는 `UnsupportedType` 오류 메시지다.

**순회**: `outputNode`의 `Source` 입력에서 거꾸로 간선을 따라 필요한 노드만 모은다(노드 출력 핀마다 한 번 낮추고 결과를 기억한다). 순환이면(NodeGraph가 막지만 손상 문서) 그 간선은 `GraphCycle` 오류다. 비활성 노드(`NodeEnableState::Disabled`)는 NodeGraph 통과 쌍(`GraphSchema::FindPassThroughPins` — NodeGraph 6.5절)을 따른다. PlumeSchema가 이 hook을 둔다: 매개변수 맵 입력과 출력을 하나씩 가진 종류(`MapSet`·`MapFor`·`Assignment`·`OutputTag`·`ReadEvent`·`WriteEvent`의 `Source` → `Dest`, 모듈 `Call`의 첫 맵 쌍, `EmitterRef`의 `InputMap` → `OutputMap`)는 그 쌍이고 그 밖은 NodeGraph 기본(재경유·Flow 한 쌍)이다. 그래서 비활성 맵 노드는 맵을 그대로 넘기고(UE 비활성 노드와 같다), 편집기의 지우고 다시 잇기도 같은 쌍을 쓴다. 통과 쌍이 없는 출력을 쓰면 `DisabledNodeUsed` 오류다(UE는 무효 값 → 오류). 입력 핀 값은 간선이 있으면 그 출력 값, 없으면 핀 기본값(아래)이다. 고정 핀 이름(`Source`·`Dest`·`Condition`·`Selector`·`In`·`Out`·`Output`, 경우 핀 `<이름> if <경우>`, 기본값 핀 `<이름> Default`)은 PlumeSchema 공개 머리 `PlumePinNames.h`가 한 곳에 둔다(컴파일러·schema가 같은 이름을 쓴다).

**맵 상태와 이력(UE `FNiagaraParameterMapHistory`)**: 맵 상태는 쓰기 사슬이다(부모 상태 + 노드의 쓰기들). 읽기는 사슬을 거꾸로 찾는다. 같은 맵을 두 `MapSet`에 이은 갈래는 각자 사슬이고 출력 노드가 받은 사슬만 결과에 남는다.

**읽기 규칙(입자 단계 — UE `HandleParameterRead` 순서)**
1. 사슬에 그 이름의 쓰기가 있으면 그 값.
2. 이름공간 검사(UE `IsValidNamespaceForReading`): 입자 단계는 예약 이름공간(`Module.`·`Engine.`·`NPC.`·`User.`·`System.`·`Emitter.`·`Particles.`·`Array.`) 모두와 예약이 아닌 이름공간(`Local.`·`Transient.`·`Output.`·사용자 정의)을 읽는다. 읽을 수 없으면 `InvalidReadNamespace` 오류(PU4e 시스템 단계의 `Particles.`가 이 경우다).
3. `Engine.ExecIndex`는 `ExecIndex` 명령이다.
4. 외부 상수 이름공간(`Engine.`·`User.`·`NPC.`·`Array.`, 입자 단계의 `System.`·`Emitter.` — UE `IsExternalConstantNamespace`)은 uniform이다. static 타입이면 static 값(아래)이다. 엔진 상수 표 `PlumeEngineConstants`(UE `FNiagaraConstants::Init`의 `SystemParameters` 51개 이름·타입, Plume 런타임 모듈 — 런타임이 같은 표로 값을 채운다)에 있는 이름인데 타입이 다르면 `ConstantTypeMismatch` 오류(UE "Variable {0} is a system constant, but its type is different!"). 표의 두 비내장 타입(`Engine.Owner.ExecutionState`의 enum `PlumeExecutionState` — UE `ENiagaraExecutionState` 값 그대로이고 `Disabled`는 UE `UMETA(Hidden)`처럼 숨긴 값(5.8.1절), `Engine.Emitter.ID`의 struct `PlumeEmitterId{id: int}`)은 표를 처음 쓸 때 타입 등록표에 등록한다(같은 정의 재등록은 같은 id — 5.8.1절).
5. `Particles.` 속성:
   - 생성 단계에서 아직 쓰지 않은 속성은 기본값이다: 읽는 핀의 기본값 입력(MapGet `<이름> Default` — 연결이 있으면 그 값), 없으면 속성 기본값 표 `PlumeAttributeDefaults`(UE `FNiagaraConstants` `AttrDefaultsValueMap` 그대로 — 예: `Particles.Position` = `Engine.Emitter.SimulationPosition` 읽기, `Color` (1,1,1,1), `SpriteSize` (50,50), `Scale` (1,1,1), `Lifetime` 5), 그것도 없으면 0.
   - 갱신 단계는 데이터셋 입력이다. `attributes`에도 없고 이 스크립트가 앞서 쓰지도 않았으면 `AttributeNotWritten` 오류(어느 스크립트도 쓰지 않는 속성 읽기).
   - `Particles.Initial.`·`Particles.Previous.`는 PU4d, 생성 단계의 `Particles.ID`·`Particles.UniqueID` 값 만들기(영속 ID·`acquire_id`)는 합성(PU4e)이다. 그 전에는 `UnsupportedFeature` 오류.
6. `DataInstance.Alive`는 속성이 아니라 남김 mask다. 쓰지 않았으면 참. bool이 아닌 타입으로 읽으면 `TypeMismatch` 오류.
7. 그 밖(예약 아닌 이름공간, `Module.`)은 기본값 입력, 없으면 0이다. 호출 틀 안의 `Module.`은 별칭을 푼 이름으로 읽고 즉시 상수가 될 수 있다(6.12.7절).

**쓰기 규칙(UE `ParameterMapSet`·`IsWriteAllowedForNamespace`)**: 외부 상수 쓰기는 `ExternalConstantWrite` 오류, 입자 단계의 `System.`·`Emitter.` 쓰기는 `InvalidWriteNamespace` 오류, `Particles.ID`·`Particles.UniqueID`(엔진 관리 속성) 쓰기는 `EngineManagedWrite` 오류, 같은 이름을 다른 타입으로 쓰거나 요청 속성과 다른 타입으로 쓰면 `TypeMismatch` 오류(position ↔ vec3도 오류 — 엄격 모드, 6.11.2절), `DataInstance.Alive`에 bool이 아닌 값을 쓰면 `TypeMismatch` 오류. static 타입 쓰기는 static 값 전파(6.12.7절)다.

**출력 커밋(입자 단계)**: `AcquireIndex` mask는 `DataInstance.Alive`의 마지막 값(없으면 참)이다. `particleLayout`의 속성마다 쓴 값을 내고, 쓰지 않았으면 갱신 단계는 입력을 그대로(부분 갱신 — 8.8절), 생성 단계는 떨어진 값 기록(앞선 읽기가 정한 값 — 6.12.7절, PUD62), 없으면 기본값(읽기 규칙 5)을 낸다. 생성 단계의 `Particles.ID`·`Particles.UniqueID`는 id 배정(합성 PU4e)이라 그 전에는 `UnsupportedFeature` 오류다. 속성 열은 입력·출력이 같은 layout이다.

**노드 규칙**
- `Graph.Reroute`: 입력 값.
- `Plume.Input`: `usage`가 `TranslatorConstant`·`RapidIterationParameter`면 6.12.7절(PU4c2)이다. 그 밖에 타입이 `parameterMap`이면 빈 맵(사슬 뿌리 — 피호출 틀은 6.12.7절). `usage`가 `Parameter`면 그 이름의 읽기 규칙(static이면 static 값), `SystemConstant`면 읽기 규칙 4, `Attribute`면 그 이름의 속성 읽기(UE `GetAttribute`), 피호출 틀의 노출된 `Parameter`는 6.12.7절이다.
- `Plume.MapGet`: 출력마다 읽기 규칙. k번째 출력의 기본값은 `Source` 밖 k번째 입력(`<이름> Default` 핀 — 6.11.3절 핀 순서)이고, 연결도 저장 값도 없으면 기본값이 없다(규칙 5·7의 다음 근원). static 타입 출력은 static 값이다.
- `Plume.MapSet`: 입력마다 쓰기(핀 순서).
- `Plume.Output`: 커밋.
- `Plume.Select`: 모든 경우를 낮춘다(선택자가 static이어도). 첫 경우가 기본이고 뒤 경우가 차례로 `선택자 == 경우 값`일 때 덮는다(성분마다 select 사슬 — UE `NiagaraHlslTranslator` Select 번역). 그래서 맞는 경우가 없으면 첫 경우다. 경우 값은 정수 0부터, enum은 보이는 값(숨긴 값 제외 — UE `IsEnumIndexVisible`)의 값, bool은 첫 경우가 참이고 select 하나다. 출력 타입이 `genericNumeric`이면 `UnresolvedNumeric` 오류다(UE Select는 수치 해석이 없다). 경우 값 수가 핀과 맞지 않거나 `Selector` 핀이 없으면 `InvalidNodeProperties`, 경우 값의 성분 수가 다르면 `IncompatibleOperandTypes` 오류.
- `Plume.If`: 두 쪽을 낮추고(조건이 static이어도 — UE) 조건으로 성분마다 select. `genericNumeric` 출력은 두 입력 타입의 `Largest`(UE If `ResolveNumerics`)이고 입력은 그 타입에 맞춘다(성분 수가 같으면 성분마다 변환, 하나면 퍼짐, 그 밖은 `IncompatibleOperandTypes`).
- `Plume.StaticSwitch`·`Plume.UsageSelect`·`Plume.TargetSelect`: 컴파일 때 경우 하나를 골라 그 입력을 넘긴다. 고르지 않은 입력 쪽은 순회하지 않는다(IR에 없다). 사용 선택의 경우는 단계 역할(입자 단계 = `Particle`), 대상 선택은 `CPU VM`이다. `StaticSwitch`의 `genericNumeric` 출력은 모든 경우 입력의 연결 타입(낮춘 근원은 값 타입, 아직이면 근원 출력 핀의 선언 타입 — 일반 수치는 뺀다)의 `Largest`(UE StaticSwitch `ResolveNumerics`)이고, 사용·대상 선택의 `genericNumeric` 출력은 `UnresolvedNumeric` 오류다(UE 해석 없음).
- `Plume.Convert`: `connections`(입력 핀·성분 → 출력 핀·성분)대로 성분을 옮긴다. 연결 없는 출력 성분은 0이다. float ↔ int 성분 사이는 `f2i`·`i2f`, bool ↔ int는 `i2b`(`a > 0` — UE `VectorIntCompareGT(a, 0)`)·`b2i`(참 1), bool ↔ float는 `b2f`·`f2b`다. 성분 이름(PUD55)은 UE 구조체 속성 이름이다: 벡터·quat·position `X`·`Y`·`Z`·`W`, color `R`·`G`·`B`·`A`, id `Index`·`AcquireTag`, 스칼라 `Value`, 사용자 struct는 스칼라 성분의 이름. 두 성분 이름이 비면(None) 핀 전체를 옮긴다(성분 수가 같아야 한다). 모르는 이름·성분 수가 다른 전체 옮기기·없는 입력 핀은 `InvalidComponent` 오류, 연결 원소를 읽지 못하면 `InvalidNodeProperties` 오류다.
- `Plume.AutoConvert`: 입력 성분을 출력 타입 성분에 차례로 옮기고 남는 출력 성분은 0이다(성분 형이 다르면 `Convert`와 같은 변환). 입력 타입은 근원 출력 값의 타입, 출력 타입은 `Out`을 받는 첫 입력 핀의 타입이다(그 핀이 `genericNumeric`이면 입력 타입). 입력 연결이 없으면 `UnresolvedConversion` 오류(근원이 이미 결함이면 다시 알리지 않는다).
- `Plume.Op`: 연산 표 이름으로 낮추기 항목을 찾아 6.12.5절 규칙대로 낮춘다(연산 100개 전부). 표에 없는 이름은 `InvalidNodeProperties` 오류다.
- `Plume.Call`·`Plume.Assignment`: 6.12.7절.
- 그 밖의 종류(`CustomCode`·`MapFor`·`ReadEvent`·`WriteEvent`·`EmitterRef`·`OutputTag`)는 `UnsupportedNode` 오류다(맡은 세부 단계에서 채운다).

**static 값**: static 핀의 값은 컴파일 때 정해지는 int32 하나다. 근원은 다음과 같다.
- 연결 없는 핀 기본값.
- static `Plume.Input`: `staticValues`에 이름이 있으면 그 값, 없으면 노드 `defaultValue`.
- static 타입 MapGet 읽기: 같은 규칙. 맵 쓰기 전파·호출 핀 전달은 6.12.7절이다.
- `Graph.Reroute`.
- `supportsStaticResolution` 연산(UE `StaticVariableResolveFunction` 그대로 — 6.12.5절 접기).
- 그 밖의 근원은 `StaticNotResolved` 오류다.

`StaticSwitch`는 `exposeAsPin`이면 `Selector` 핀(없으면 `InvalidNodeProperties`, static이 아닌 값이면 `StaticNotResolved`), 아니면 `inputParameter` 이름의 static 값을 쓴다(없으면 0 — UE 기본). 경우 수는 경우 입력 핀 수다. bool 경우는 0이 아니면 `true`다. 정수는 그 값이 경우 번호다. enum은 보이는 값 중 그 값의 경우다(PUD56 — UE는 값을 번호로 쓴다. 값이 0부터 이어지는 enum은 같은 결과). 범위 밖 정수·맞는 값이 없는 enum은 값을 경우 번호로 `[0, 경우 수 - 1]`에 잘라 고르고(UE `GetBaseInputChannel` clamp) `StaticSwitchOutOfRange` Warning을 남긴다(subject는 선택자 값).

**핀 기본값 저장(PUD54)**: 입력 핀 값(`GraphNode.inputDefaults`)의 Record는 PlumeSchema `PlumePinValue{value: Array<uint8>}`다. 컴파일러는 NodeGraph `NodePropertyReader::ReadBytes(field)`로 byte 필드를 그대로 읽는다(빌린 Span — byte 배열 wire가 아니면 `TypeMismatch`, 기록이 없으면 빈 Span). byte는 매개변수 저장소 값 형식(타입 layout의 값 byte — 5.8.1절, `Plume.Input.defaultValue`와 같다)이고 크기가 타입 `valueBytes`와 다르면 `InvalidPinValue` 오류다. 값이 없는 핀의 기본값은 다음과 같다.
- 연산 핀: 연산 표 기본값 문자열을 `ParsePlumeOpDefault(type, text, out bytes)`(PlumeSchema — UE 형식: 실수 `1.0`, 벡터 `1.0,0.0,0.0`, bool `true`·`false`, 정수 `0`)가 읽은 값. 표 기본값이 비면 0이다.
- MapGet 기본값 핀: 읽기 규칙.
- 그 밖: 0.

값 편집기(`DescribePinValue`·`DecodePinValue`·`BuildPinValueCommands`)는 PU16이 이 struct 위에 만든다.

### 6.12.5 연산 낮추기(PU4b2)

UE는 연산마다 HLSL 식 글(`FNiagaraOpInOutInfo::HlslSnippet`)을 두고, CPU 경로는 그 HLSL을 VectorVM 백엔드(`ShaderFormatVectorVM`)로 컴파일한다. 식이 부르는 도움 함수(`Reciprocal`·`ModuloPrecise`·`rand`·`hash` 등)는 `NiagaraEmitterInstanceShader.usf`에 있다. Plume은 같은 식을 성분마다 IR로 바로 낸다. 계산 뜻은 VM 연산 의미 표(7.12절)다. 낮추기 항목 표(`PlumeOpLowering` — 연산 이름 → 꼴·실수 연산·정수 연산·상수·static 접기 종류 `PlumeOpFold`)는 컴파일러 안에 두고, 시험이 연산 표 100개 모두에 항목이 있는지와 접기 칸이 연산 표 `supportsStaticResolution`과 같은지 본다.

**공통 순서**(`Plume.Op` 노드마다)
1. 입력 값: 고정 타입 핀은 핀 타입으로 바꾼다(6.12.4절 값 규칙). `genericNumeric` 핀과 더한 입력 핀은 연결된 값의 타입이고, 연결이 없으면 `UnresolvedNumeric` 오류다.
2. 수치 제한(UE `bNumericsCanBeIntegers`·`bNumericsCanBeFloats`): `genericNumeric` 입력 타입이 float 계열(UE `IsFloatPrimitive` — float·vec2·vec3·vec4·matrix·color·quat·position)인데 실수를 받지 않는 연산이면 `FloatNumericInput` 오류, 그 밖의 타입(int·bool·enum)인데 정수를 받지 않는 연산이면 `IntegerNumericInput` 오류다(UE "The {OpName} node cannot have float/integer based numeric input pins"). 정수만은 `Rand Integer`·`SeededRand Integer`, 실수만은 `Rand Float`·`SeededRand Float`다.
3. 위치 검사(UE `InputTypeValidationFunction` — Warning, 컴파일은 잇는다): 연산 표 `positionRule`이 정한다(아래 표). 입력에 결함이 있으면 검사하지 않는다.
4. 출력 타입: 고정 출력 핀은 그 타입이다. `genericNumeric` 출력은 `numericOutputMode`다(UE `GetNumericOutputType`): 순서는 int < float < vec2 < vec3 < vec4 < color < position < quat(UE `OrderedNumericTypes` — 목록 밖 타입은 가장 앞)이고 `Largest`는 가장 뒤, `Smallest`는 가장 앞, `Scalar`는 float 계열(UE `FloatStructs` — float·vec2·vec3·vec4·color·position·quat, half는 아니다)이 있으면 float, 아니면 int, 아니면 bool이고 셋 다 없으면 가장 앞이다. `Custom`은 위치 규칙의 출력 칸(아니면 `Largest`)이다. 입력에 `genericNumeric`이 남았거나 정할 수 없으면 `UnresolvedNumeric` 오류다.
5. static 접기: `supportsStaticResolution` 연산의 입력이 모두 static이고 출력 타입이 int32 기반 static 타입(int·bool·enum)이면 컴파일 때 계산해 static 값을 낸다(UE `StaticVariableResolveFunction` 그대로 — 아래 표의 접기 칸. int32는 2의 보수로 감기고, 나누기는 `divi` 규칙이라 0으로 나누면 0, `INT32_MIN / −1`은 `INT32_MAX`. 비교·논리 결과는 0·1. static bool 값은 어디서 왔든 0·1로 맞춘다 — 저장 byte·핀 기본값의 참은 mask(−1)이고 UE는 `GetValue<bool>()`로 읽는다). `SelectStaticInt`는 static 입력만 받는다(아니면 핀 규칙의 `StaticNotResolved`).
6. 계산 꼴: 연산에 정수 꼴이 있고 입력·출력 성분이 모두 Int면 정수 꼴이다. 아니면 실수 꼴이고 Int 입력 성분은 `i2f`, Int 출력 성분은 결과를 `f2i`로 바꾼다(HLSL 암시 변환 — `int r = sqrt(i)`). Bool 성분은 논리 연산만 받고 다른 연산에서는 `IncompatibleOperandTypes` 오류다.
7. 성분 맞춤: 성분 하나인 입력은 모든 성분에 퍼진다(HLSL 스칼라 확장). 그 밖에 성분 수가 출력과 다르면 `IncompatibleOperandTypes` 오류다(HLSL은 긴 쪽을 잘라 경고하지만 Plume은 6.12.4절 `If`처럼 오류). 줄이는 연산(`Dot`·`Length`·`Normalize`·`Noise`·비교)은 입력끼리 같은 규칙으로 맞춘다.
8. 더한 입력은 왼쪽부터 접는다(UE `CreateHlslForAddedInputs` — `(A op B) op C`, `min(min(A, B), C)`, `hash(hash(A, B), C)`).

**위치 규칙**(p = 위치 타입 입력 수, 문구는 UE 문구 그대로)

| `PlumeOpPositionRule` | 연산 | 경고 조건 | code | `Custom` 출력 |
|---|---|---|---|---|
| `None` | 아래에 없는 연산 | — | — | — |
| `NoPosition` | Mul·Div·RcpFast·Rcp·RSqrt·Sqrt·OneMinus·Negate·Abs·Exp·Exp2·Log·Log2, 삼각 함수 Radians·Degrees 판 여섯, 역삼각 함수 열둘, FMod·FModFast·Pow·Sign·Step·Dot·Normalize·Length, Rand 셋·SeededRand 셋·Hash 둘 | p > 0 | `PositionOperand` | — |
| `Add` | Add | p > 1 | `AddPositions` | p > 0 → position |
| `Subtract` | Subtract | p > 2 | `SubtractPositions` | p = 1 → position, p > 1 → vec3 |
| `MultiplyAdd` | Madd | p > 1, 또는 p = 1인데 C가 위치가 아님 | `MultiplyAddPositions` | p = 1 → position |
| `Lerp` | Lerp | p > 0인데 p ≠ 2이거나 C가 위치 | `LerpPositions` | p = 2 → position |
| `Clamp` | Clamp | p가 0도 3도 아님 | `ClampPositions` | p = 3 → position |
| `Min`·`Max` | Min·Max | p가 0도 2도 아님 | `MinPositions`·`MaxPositions` | p = 2 → position |
| `Compare` | CmpLT·CmpLE·CmpGT·CmpGE·CmpEQ·CmpNEQ | p가 0도 2도 아님 | `ComparePositions` | (출력 bool 고정) |

**낮추기 표**(성분마다. `a / b`는 실수 꼴 / 정수 꼴, 정수 꼴이 없으면 실수 꼴만. k = float(π)/180, k′ = 180/float(π) — HLSL `PI/180.0f`처럼 float 나눗셈으로 미리 계산한 상수, `TP` = 2π)

| 연산 | 식 | static 접기 |
|---|---|---|
| Add·Subtract·Mul·Div | 왼쪽부터 `add`·`sub`·`mul`·`div` / `addi`·`subi`·`muli`·`divi` | 합·차·곱·몫 |
| Madd | `mad(A, B, C)` / `addi(muli(A, B), C)` | |
| Lerp | `lerp(A, B, C)` | |
| RcpFast·Rcp | `rcp(A)`·`div(1, A)`(UE `Reciprocal` = `1 / x`) | |
| RSqrt·Sqrt | `rsq`·`sqrt` | |
| OneMinus | `sub(1, A)` / `subi(1, A)` | `1 − a` |
| Negate·Abs·Sign | `neg`·`abs`·`sign` / `negi`·`absi`·`signi` | Negate `−a` |
| Exp·Exp2·Log·Log2·Ceil·Floor·Round·Frac·Trunc | 같은 이름 VM 연산 | |
| Sine·Cosine·Tangent | `f(mul(Angle, div(TP, Period)))` | |
| Sine·Cosine·Tangent(Radians) | `f(A)` | |
| Sine·Cosine·Tangent(Degrees) | `f(mul(k, A))` | |
| ArcSine·ArcCosine | `mul(f(clamp(A, −1, 1)), div(Period, TP))` | |
| ArcSine·ArcCosine(Radians) | `f(clamp(A, −1, 1))` | |
| ArcSine·ArcCosine(Degrees) | `mul(k′, f(clamp(A, −1, 1)))` | |
| ArcTangent·(Radians)·(Degrees) | `mul(atan(A), div(Period, TP))`·`atan(A)`·`mul(k′, atan(A))` | |
| ArcTangent2·(Radians)·(Degrees) | `mul(atan2(A, B), div(Period, TP))`·`atan2(A, B)`·`mul(atan2(A, B), k′)` | |
| PI·TWO_PI | float 상수 π·2π(bit `0x40490FDB`·`0x40C90FDB`) | |
| DegreesToRadians·RadiansToDegrees | `mul(k, A)`·`mul(k′, A)` | |
| FMod | `fmod(A, B)` / `subi(A, muli(B, divi(A, B)))`(UE `ModuloPrecise` 정수 판) | |
| FModFast | `fmod(A, B)` / FMod와 같은 정수 판(UE `Modulo` — 실수 판은 C `fmodf`, Plume `fmod`는 7.12절 식, PUD45. 정수 판은 usf `int Modulo(x, y) = x − y × (x / y)`) | |
| Clamp | `clamp(A, Min, Max)` / `clampi` | |
| Min·Max | 왼쪽부터 `min`·`max` / `mini`·`maxi` | |
| Pow | `pow(A, B)`(UE `pow(max(0, A), B)` — 7.12절 `pow`가 a ≤ 1e-8에서 0이라 NaN까지 값이 같아 `max`를 내지 않는다) | |
| Step | `step(0, A)`(HLSL `step(0, x)` = x ≥ 0) | |
| Noise | 성분 1·2·3개가 `noise`·`noise2D`·`noise3D`, 4개 이상은 `IncompatibleOperandTypes`(UE "Only 1, 2 and 3D noise is available") | |
| Dot | `d = mul(A0, B0)`, 다음 성분마다 `d = mad(Ai, Bi, d)` / `muli`·`addi` | |
| Normalize | `n = rsq(Dot(A, A))`, 성분마다 `mul(Ai, n)`(HLSL `normalize` 전개) | |
| Length·DistancePos | `sqrt(Dot(A, A))`·`D = sub(A, B)` 뒤 `sqrt(Dot(D, D))` | |
| Rand·Rand Float·Rand Integer | 실수 성분마다 `random(A)`, Int는 `randomi(A)`(UE CPU `rand`·`rand_float`·`rand_int` — VM `random`·`randomi`, 정수는 [0, A)) | |
| SeededRand·SeededRand Float·SeededRand Integer | 아래 seed 난수 | |
| Hash Integer·Hash Float | 아래 해시 | |
| CmpLT…CmpEQ | 성분마다 `cmplt`…`cmpeq` / `cmplti`…`cmpeqi`, 결과를 `logic_and`로 접는다(UE `NiagaraAll`) | 비교 |
| CmpNEQ | 성분마다 `cmpneq` / `cmpneqi`, `logic_or`로 접는다(UE `NiagaraAny`) | 비교 |
| BitAnd·BitOr·BitXOr·BitLShift·BitRShift | 왼쪽부터 `bit_and`·`bit_or`·`bit_xor`·`bit_lshift`·`bit_rshift` | |
| BitNot | `bit_not` | |
| SelectStaticInt | static만 | `A ≠ 0 ? B : C` |
| EnumEq·EnumNEq | `cmpeqi`·`cmpneqi` | 비교 |
| LogicAnd·LogicOr | 왼쪽부터 `logic_and`·`logic_or` | 논리곱·논리합 |
| LogicNot | `logic_not` | 부정 |
| LogicEq·LogicNEq | `logic_not(logic_xor(A, B))`·`logic_xor(A, B)` | 비교 |
| Transpose·Row0–Row3 | 성분 옮기기(아래 행렬) | |
| MatrixMultiply | 왼쪽부터 `C[i][j] = Σk A[i][k] × B[k][j]` | |
| MatrixVectorMultiply | `R[j] = Σk V[k] × M[k][j]`(HLSL `mul(V, M)` — 행 벡터) | |
| TransformPosition·TransformVector | `R[j] = Σ(k < 3) V[k] × M[k][j] + M[3][j]`·`Σ(k < 3) V[k] × M[k][j]`(j < 3) | |
| Cross | `(sub(mul(Ay, Bz), mul(Az, By)), sub(mul(Az, Bx), mul(Ax, Bz)), sub(mul(Ax, By), mul(Ay, Bx)))` | |
| ExecIndex | `ExecIndex` 명령 | |
| SpawnInterpolation | float 1.0(UE는 보간 생성이 아니면 `GetSpawnInterpolation()` = 1. 보간 생성 값은 합성 PU4e) | |

- 합(Σ)은 k 순서로 `d = mul(x0, y0)` 뒤 `d = mad(xk, yk, d)`다(7.12절 `mad`는 반올림 두 번이라 `mul` 뒤 `add`와 같은 값). `TransformVector`는 w = 0 항(`0 × M[3][j]`)을 내지 않는다: 4행이 무한·NaN이어도 방향 변환이 오염되지 않는다(GPU 컴파일러도 이 항을 접는다).
- 행렬 성분 번호는 `행 × 4 + 열`이다(UE `FMatrix44f` `M[행][열]`, 행 벡터 규약 — 5.1절 Matrix4). `Row r`은 성분 `4r`…`4r + 3`, `Transpose`는 (r, c) ← (c, r)다.

**seed 난수**(UE `rand(x, s1, s2, s3)`·`rand3`·`rand4`): 번역기는 seed 난수 연산을 낮출 때마다 호출 번호 c를 1부터 하나씩 늘린다(UE `RandomCounterDeterministic` — 생성 HLSL 호출 순서로 늘어나는 static 정수, PUD60). 두 번 번역은 번마다 1부터 다시 센다. 모든 정수 연산은 감김이고 `>>`는 산술이다(7.12절 `bit_rshift`).
- `rand3(s1, s2, s3, c)`: `v = (s1, s2, c | (s3 << 16)) × 1664525 + 1013904223`, 이어 `v.x += v.y × v.z; v.y += v.z × v.x; v.z += v.x × v.y`를 두 번, 결과 `i2f((v >> 8) & 0xFFFFFF) × 2⁻²⁴`(UE `/ 16777216`과 같은 값).
- `rand4(s1, s2, s3, c)`: `v = (c, s1, s2, s3) × 1664525 + 1013904223`, 이어 `v.x += v.y × v.w; v.y += v.z × v.x; v.z += v.x × v.y; v.w += v.y × v.z`를 두 번, 결과는 같은 식.
- 값: 실수 성분 n개는 n ≤ 3이면 `rand3`의 앞 n 성분 × X, n = 4면 `rand4` × X, 그 밖(행렬)은 `IncompatibleOperandTypes`다. `SeededRand`의 Int 판은 `f2i(rand3.x × i2f(X + 1))`([0, X] — UE `rand(int)`), `SeededRand Integer`는 `f2i(rand3.x × i2f(X))`([0, X) — UE `rand_int`가 `rand(x − 1, …)`를 부른다), `SeededRand Float`는 실수 판이다. 쓰지 않는 성분 계산은 VM 백엔드가 지운다(6.12.2절).

**해시**(UE `hash_single`·`hash`·`hash_float`): `hs(a)`는 `x = (a ^ 61) ^ (a >> 16); x += x << 3; x ^= x >> 4; x *= 0x27D4EB2D; x ^= x >> 15`, `hash(a, b) = hs(a) ^ hs(b × 31)`이다. `Hash Integer`는 `hash`를 왼쪽부터 접는다. `Hash Float`는 `i2f(hash(A, B) & 0xFFFFFF) × 2⁻²⁴`이고, 셋째 입력부터는 UE float 판 `hash_float(f, b) = i2f(hash(f2i(f × 2²⁴), b) & 0xFFFFFF) × 2⁻²⁴`로 접는다.

### 6.12.6 PU4b 시험

- 시험 문서 조립 도움 함수(노드·간선·핀 목록·핀 값·비활성 — 정규 순서로 정렬해 컴파일)로 만든 단계 그래프 → 컴파일 → VM 실행 → 속성 값(위치 += 속도 × dt, 생성 단계 기본값·위치 근원 uniform). 작은 갱신 단계의 IR 글 golden 하나.
- 맵 이력: 생성 단계 기본값(핀·표·0), 갱신 단계 입력 통과, 뒤에서 쓰는 속성 읽기(두 번 번역), 쓰지 않은 속성 읽기 `AttributeNotWritten`, 이름공간 쓰기 권한(외부 상수·부모 이름공간·엔진 관리 속성), 타입 다른 쓰기, 엔진 상수 타입 불일치, 지역 값 읽기, MapGet 기본값 핀, `Initial.`·`Previous.`·생성 단계 `ID` 읽기, `DataInstance.Alive` 죽이기(상수·행마다), 갈래 맵, `attributes` 순서·새 속성 이름 순 layout, 같은 외부 상수 uniform 하나.
- static: `Input`·`staticValues`·노드 기본값, StaticSwitch(bool·정수 노출 핀·enum·숨긴 enum 값·범위 밖 clamp Warning·값이 띄엄띄엄한 enum·`inputParameter` 없음 = 0), static 선택자 `Select`·static 조건 `If`(모든 경우를 낮춤 — 고르지 않은 쪽 결함도 오류), `UsageSelect`·`TargetSelect`·StaticSwitch는 고르지 않은 분기 쪽을 낮추지 않음(그쪽에 둔 망가진 근원이 메시지를 내지 않음), 풀 수 없는 근원, static 연산 접기(`Add`·`Subtract`·`Mul` → StaticSwitch 선택자).
- `Convert`(성분 이름·전체 핀·0 채움·잘못된 성분)·`AutoConvert`(vec3 → color, int → float, 입력 없음)·`Convert` 거부(전체 핀 성분 수·없는 입력 핀)·직접 연결 변환(int → float, position → vec3 `IncompatiblePinType`)·`Select`(정수 세 경우와 맞는 경우 없음 = 첫 경우, enum 선택자와 숨긴 값, `genericNumeric` 출력 오류)·`If`(bool 속성 조건, `genericNumeric` 출력 Largest)·`Reroute` 사슬·비활성 노드(맵 통과·재경유 통과·통과 입력 없는 맵은 빈 맵·값 출력 사용 오류 한 번)·순환 문서.
- 연산 타입 규칙: 연결 없는 수치 핀, 위치 + 위치 Warning(결과 위치), 위치 × float Warning, 위치 − 위치 = vec3, int + int 정수 덧셈, int × float.
- 연산 낮추기(PU4b2, 6.12.5절): 낮추기 표가 연산 표 100개를 덮음, 연산마다 VM 실행 값(손 계산·C++ 기준 식 — 0 나누기·정수 감김·범위 밖 역삼각·주기 핀·도 단위 상수 포함), 실수 꼴과 정수 꼴, Int 입력의 실수 꼴과 Int 출력 `f2i`, 스칼라 퍼짐·성분 수 불일치·Bool 입력 거부, 더한 입력 접기, 위치 규칙 아홉의 Warning과 `Custom` 출력 타입, 수치 제한 오류 둘, `supportsStaticResolution` 연산 모두의 static 접기(StaticSwitch 선택자로 확인), `Noise` 차원, 비교의 성분 접기, seed 난수(C++ 기준 구현 값·호출 번호가 늘어 같은 seed 두 연산이 다른 값·두 번 번역에서 같은 값), 해시(기준 구현 값·float 판 접기), 행렬(전치·행·곱·변환)·`Cross`, `ExecIndex`·`SpawnInterpolation`.
- 요청 오류: 역할·대상·출력 노드 없음·출력 노드가 아닌 노드·역할이 다른 출력 노드, 같은 이름 요청 속성, 요청 속성과 다른 타입 쓰기·읽기, `DataInstance.Alive`에 int 쓰기, 생성 단계 `Particles.ID` 커밋, 지원하지 않는 노드(`CustomCode`), 핀 값 크기 오류, 읽을 수 없는 핀 값 Record(메시지 하나).
- 조립기 `InputBool`(같은 열 Int 입력과 다른 값, Bool 출력 −1·0), PlumeSchema `ParsePlumeOpDefault`(양성·거부), `ReadBytes`, 통과 쌍(맵 노드·`EmitterRef`·`Call` 첫 맵 쌍·연산은 없음).
- 엔진 상수 표 51개(UE 순서 전체·이름 겹침 없음·모든 타입 해석)·엔진 타입 둘(실행 상태 `Disabled` 숨김, emitter id 성분 `ID`), 속성 기본값 표 38개 표본, enum 숨김 표지(등록 정의 비교·schema 경우 핀에서 빠짐).

### 6.12.7 호출과 즉시 상수(PU4c)

UE는 부른 그래프를 static 값 조합(permutation)마다 HLSL 함수로 만들고(`RegisterFunctionCall`) HLSL 컴파일러가 인라인한다. Plume은 부른 그래프를 IR 안에 바로 펼친다(PUD61 — VM에는 호출 명령이 없고 IR이 스칼라라 함수 경계의 이득이 없다. 값은 같다). PU4c1은 호출·별칭·static 전파, PU4c2는 즉시 상수·`Plume.Assignment`·번역기 상수다.

**요청 더함**
- `scripts`(`const PlumeScriptResolver*` — `ResolveScript(AssetId script, Guid version) const → Result<const GraphDocument*>`): 돌려준 문서는 정규 순서이고 요청 등록표의 이름 pool을 쓰며 컴파일 동안 살아 있다. 해석기가 없거나 `NotFound`·그 밖의 실패면 `ScriptNotFound` 오류(호출 노드 자리), `OutOfMemory`는 함수 실패다. 버전 해석(빈 Guid = 노출 버전)은 해석기(자산 쪽) 몫이다.
- `emitterName`(StringView — UE 이미터 고유 이름): 즉시 상수 이름의 이미터 마디와 `Translator.CallID` 기준이다.
- `rapidIteration`(bool, 기본 참 — 편집기)과 `rapidIterationValues`(`PlumeCompileConstant{name: StringView, type: PlumeTypeId, value: Span<const uint8>}` 목록 — UE `OverrideModuleConstants`): 참이면 즉시 상수는 uniform, 거짓(쿠킹 `bakeLiveConstants`)이면 이 값으로 굽는다. `value`는 타입 layout 값 byte다(position은 시뮬레이션 공간 float3 12 byte — 자산 매개변수의 double 24 byte(4.11.2절)는 부르는 쪽(편집기·쿠킹)이 double → float로 바꿔 넣고 tile을 빼지 않는다). 크기가 다르면 `InvalidPinValue`다.

**틀(frame)**: 번역 단위다. 틀은 (문서 그래프, 노드 상태 표, 모듈 별칭, 부모 틀·부른 노드, 호출 깊이)다. 단계 틀(요청 그래프) 하나에서 시작하고 `Plume.Call` 노드 하나(틀마다 — 같은 노드도 부른 틀이 다르면 따로)가 호출 틀 하나를 연다. 같은 스크립트를 두 번 부르면 틀 둘이다. 노드 상태·출력 값은 틀마다다. 낮추기 스택은 틀을 건너 하나다(호출 노드가 피호출 출력 노드를 근원처럼 올린다 — 6.12.4절 순회). 노드 상태 수 합이 `PlumeTranslatorMaxNodeStates`(2^20)를 넘으면 `ScriptTooLarge`다(순환 없는 인라인도 지수로 늘 수 있다). 메시지 노드 자리는 그 노드 Guid다(편집기 위치 경로는 PU4e 메시지 구조).

**호출 낮추기(`Plume.Call`)**
1. 비활성 호출은 낮추지 않는다: 6.12.4절 통과 쌍이 맵만 넘기고 다른 출력을 쓰면 `DisabledNodeUsed`다(UE도 활성 여부를 대상 해석보다 먼저 보고 입력 맵 → 출력 맵, 나머지는 무효). 그래서 비활성 호출의 대상은 해석하지 않는다.
2. 속성: `function`이 None이 아니면 포트 함수 호출이라 데이터 포트(PU7·PU8)까지 `UnsupportedFeature`다. `script`가 null이거나, `name`이 비었거나 `.`을 품었거나 예약 이름공간 첫 마디(5.2절 표 — `Engine`·`User`·`System`·`Emitter`·`Particles`·`Module`·`Local`·`Output`·`Transient`·`StackContext`·`Constants`·`NPC`·`Array`·`DataInstance` 등)와 같거나, 같은 틀의 다른 `Plume.Call`·`Plume.Assignment`와 같으면(대소문자 무시) `InvalidNodeProperties`(subject 이름)다.
3. 입력 핀(맵·값) 근원을 모두 확인한다.
4. 해석기로 문서를 얻는다. 부른 틀 사슬에 같은 문서(해석기가 돌려준 주소 — 빈 버전과 노출 버전이 같은 문서면 같은 키)가 있으면 `CallCycle` 오류다. 주 그래프에서 역할이 모듈·함수·동적 입력인 첫 `Plume.Output`(정규 순서 — UE `FindOutputNode`)이 없으면 `OutputNodeMissing`(호출 노드 자리, subject 호출 이름)이다.
5. 모듈 별칭 = 부른 틀 별칭 + `.` + `name`(단계 틀이 부르면 `name` — UE `FunctionNameContextStack`을 점으로 잇는다). 호출 깊이 = 부른 틀 깊이 + 1(단계 틀 0).
6. static 직접 설정 검사(UE `SwitchPinFoundForSetPin`): 들어온 맵 사슬에 `<별칭>.<P>` 쓰기가 있고 P가 호출의 static 입력 핀 이름이면 `StaticSwitchSetDirectly` 오류(subject 쓰기 이름)다.
7. 피호출 출력 노드를 낮춘 뒤 결과를 옮긴다: 모듈 역할은 출력 노드 `Source` 맵 값을 호출의 parameterMap 출력(`Dest`)에, 함수·동적 입력은 출력 노드 `outputs` 입력 값을 같은 이름 호출 출력에 둔다. 맞는 피호출 출력이 없거나 타입·static 표지가 다르면(모듈 역할인데 맵 아닌 호출 출력도) `CallInterfaceMismatch`(subject 핀 이름)다. UE "duplicated inputs" 오류는 schema가 핀 키 겹침을 막아(6.11.3절) 생기지 않는다.

**피호출 틀 안 규칙**
- 노출된(`exposed`) `Parameter` usage `Plume.Input`(UE `FNiagaraCompilationNodeFunctionCall` 입력 대응·`GetFunctionParameter`): parameterMap 타입이면 호출의 parameterMap 입력(`Source`) 값이다. 그 밖은 같은 이름 호출 입력 핀이다.
  - 핀이 없거나 타입·static 표지가 다르면 `CallInterfaceMismatch`다(UE "Function call is stale and needs to be refreshed.").
  - 핀에 연결이 있으면 그 값이다.
  - 연결이 없고 Input이 `required`면 호출 핀 저장 값(UE 핀 inline 기본값)이고, 저장 값이 없으면 피호출 기본값이다(PUD65 — UE는 호출 핀을 만들 때 피호출 기본값을 핀에 복사한다).
  - 연결이 없고 `required`가 아니면 호출 핀 값을 쓰지 않고 피호출 기본값이다(UE `INDEX_NONE` → 지역 기본값).
  - 피호출 기본값: Input의 `Default` 핀(연결·저장 값), 그다음 `defaultValue`, 없으면 0이다(UE "compile the local default").
  - 노출 안 된 Input과 다른 usage는 단계 틀과 같다.
- `Plume.StaticSwitch`(`exposeAsPin` 거짓): 이름이 `inputParameter`이고 타입이 switch 타입(bool·int, enum이면 `enumType`까지 같은 enum)과 같은 static 호출 입력 핀의 static 값이다(UE `EvaluateBranches` — 부른 함수 노드 핀). 핀이 없거나 타입이 다르면 0이다. 그 핀에 static 값이 연결되어도 받는다(PUD66). 단계 틀은 `staticValues`(6.12.4절)다.
- `Plume.Output`은 커밋하지 않고 틀 결과다(위 7).

**이름 별칭(UE `FNiagaraAliasContext`·`ResolveAliases`)**: 맵 읽기·쓰기 이름(MapGet 출력, MapSet 입력, Assignment 대상)은 맵 이력에 닿기 전에 별칭을 푼다. 이름을 `.`로 마디로 나눠 다음을 차례로 모두 적용한다(마디 비교는 대소문자 무시): (1) 첫 마디가 `StackContext`면 단계 이름공간(입자 단계 `Particles`)으로, (2) 호출 틀 안에서 첫 마디가 `Module`이면 모듈 별칭으로, 아니면 (3) 호출 틀 안에서 마디가 셋 이상이고 둘째가 `Module`이면 그 마디를 모듈 별칭으로(`Particles.Module.X`·`Local.Module.X`·`Output.Module.X`·`Transient.Module.X`) 바꾼다(UE와 다른 점은 PUD67). Assignment 이름(아래)에서는 별칭 다음 마디의 `StackContext`도 단계 이름공간으로 바꾼다(UE `AliasAssignmentInputNamespace`). `Emitter` → 이미터 이름은 시스템 합성(PU4e)이다. 바꾼 이름은 이름 pool에 넣는다(`TryIntern`). 6.12.4절 읽기·쓰기 규칙(이름공간 권한 포함)은 바꾼 이름에 적용한다 — `Module.X`는 `<별칭>.X`(예약 아닌 이름공간)다. 스택의 override MapSet은 호출 앞에서 `<호출 이름>.<입력>`을 쓰고(UE `CreateAliasedModuleParameterHandle`) 모듈 안 `Module.<입력>` 읽기가 별칭으로 그 쓰기를 찾는다.

**static 값 전파**: static 타입 맵 쓰기 값은 static이어야 하고(아니면 `StaticNotResolved`) 사슬에 static으로 남아 읽기 규칙 1이 그대로 준다(모듈 출력 static이 다음 모듈 StaticSwitch를 고른다 — 6.5절). 사슬의 static 읽기가 static 아닌 쓰기를 만나면 `StaticNotResolved`다. 쓰지 않은 static 읽기는 즉시 상수 후보(아래 조건에서 타입 조건만 뺀 것)면 `staticValues`에서 즉시 상수 이름으로 찾고(UE static 변수 즉시 상수 `ERapidIterationParameterMode::StaticVariables` — 스택이 static 모듈 입력을 이 이름으로 정한다. 5.4절의 "static 입력은 즉시 상수가 아니다"는 실행 값 갱신 방식 이야기이고 이름 꼴만 같다), 후보가 아닌 단계 틀 읽기는 `staticValues`의 그 이름(6.12.4절), 그다음 기본값 입력, 없으면 0이다. 호출 틀(깊이 1 이상)의 후보가 아닌 읽기와 깊이 2 이상의 쓰지 않은 static 읽기는 기본값 입력, 없으면 0이다. 호출 static 입력 핀 값은 피호출 `Plume.Input`·StaticSwitch로 그대로 간다 — 중첩 호출의 static 핀을 바깥 모듈 static 입력에 이으면 그 값이 안쪽까지 간다(UE `PropagatedStaticSwitchParameters`와 같은 결과 — PUD66).

**떨어진 값 기록(PUD62)**: 쓰지 않은 맵 읽기가 기본값(6.12.4절 읽기 규칙 5의 생성 단계 기본값·규칙 7)이나 즉시 상수로 정해지면, 그 값을 단계 번역의 암시 쓰기 표(이름 → 값)에 남긴다. 뒤의 같은 이름 읽기는 사슬에 쓰기가 없으면 이 표의 값을 쓴다(UE `ParamMapSetVariablesToChunks`에 기록 — 기본값 핀이 다른 두 MapGet은 처음 값을 같이 쓴다). 표 값과 타입이 다르면 `TypeMismatch`다.

**즉시 상수(PU4c2 — UE `HandleParameterRead`)**: 쓰지 않은 맵 읽기가 다음을 모두 만족하면 즉시 상수다. 별칭 전 이름이 `Module.`이다(UE `IsAliasedModuleParameter`). 호출 깊이가 1 이하다(단계 그래프와 단계 그래프가 바로 부른 모듈·동적 입력·Assignment — UE 입자 단계 `InTopLevelFunctionCall`은 호출 문맥 수 ≤ 1). 읽는 핀의 기본값 핀에 연결이 없다(지금 schema는 기본값 핀 연결을 막는다 — PUO10). 타입이 즉시 상수 타입이다(UE `IsRapidIterationType` — bool·enum·parameterMap·객체·포트가 아니다. static은 위 전파 규칙).
- 이름: `emitterName`이 있으면 `Constants.<emitterName>.<별칭 뒤 이름>`(UE `CreateRapidIterationConstantName`), 비면 별칭 뒤 이름 그대로다(UE는 이미터 별칭이 없으면 바꾸지 않는다). 깊이 0의 `Module.X`는 `Constants.<이미터>.Module.X`다(UE와 같다). 이름 안 `Emitter.` 마디의 이미터 이름 치환은 PU4e다.
- `rapidIteration` 참: 그 이름의 uniform이다(외부 상수와 같은 표 — 같은 이름은 하나, 타입이 다르면 `TypeMismatch`). `uniforms` 항목 `defaultValue`는 처음 읽은 곳의 기본값 byte(기본값 핀 저장 값, 없으면 타입 0)다 — 편집기가 매개변수 저장소에 값이 없을 때 처음 채운다. 이 길에서는 기본값 상수를 IR에 만들지 않는다(기본값 byte 길이가 타입 크기와 다르면 두 길 모두 `InvalidPinValue`).
- 거짓: `rapidIterationValues`에서 이름과 타입이 같은 항목의 값 상수, 없으면(이름만 같고 타입이 달라도 — UE `Find(Var)`는 이름·타입을 함께 본다) 기본값 핀 저장 값, 없으면 타입 0 상수다(UE "Likely added since this system was last compiled").
- 기본값 모드(UE 스크립트 변수 `DefaultMode`의 Binding·FailIfPreviouslyNotSet·Custom)는 스크립트 변수 메타데이터와 함께 더한다(PUO10).

**`Plume.Input` usage(PU4c2)**: usage가 parameterMap 판정보다 먼저다(6.12.4절 `Plume.Input` 규칙).
- `RapidIterationParameter`(UE `GetRapidIterationParameter`): 호출 틀 안이면 `RapidIterationFunctionParameter` 오류다(UE `GetFunctionParameter`는 함수 문맥 안이면 늘 참). static 타입이면(UE `IsRapidIterationType`은 static을 즉시 상수 타입으로 본다) static 값 전파대로 `staticValues`의 Input 이름, 없으면 `defaultValue`, 없으면 0이다. 그 밖에 즉시 상수 타입이 아니면 `RapidIterationType` 오류다. 단계 틀에서는 Input 이름 그대로(별칭·`Constants.` 없음)의 즉시 상수다: `rapidIteration` 참이면 그 이름 uniform(기본값 `defaultValue`), 거짓이면 `rapidIterationValues`의 그 이름·타입, 없으면 `defaultValue`, 없으면 0이다.
- `TranslatorConstant`: `Translator.CallID`(int)는 읽을 때마다 `기준 + n`(n은 번역마다 0부터 낮추는 순서 — UE `GetUniqueCallerID`, uint32 감김 뒤 int32 bit) 상수이고 기준은 `FNV-1a 32(emitterName UTF-8) + 역할 번호 × 1024`다(PUD63 — 해시는 Core `Fnv1a32`, `Core/Hash/Fnv1a.h`). 타입이 static이거나 int가 아니면 `ConstantTypeMismatch`다. `Begin Defaults`(parameterMap — UE 기본값 핀 사슬 뿌리)는 기본값 핀 연결과 함께 PUO10이라 그 전에는 `UnsupportedFeature`다. 다른 이름도 `UnsupportedFeature`다.

**`Plume.Assignment`(PU4c2 — UE `UNiagaraNodeAssignment` 생성 그래프)**: `name`의 모듈 호출처럼 이름 검사(호출 낮추기 2)·별칭·깊이를 한다(피호출 문서 없이 번역기가 바로 낮춘다 — 틀을 열지 않고 별칭·깊이만 하나 늘린다). static 직접 설정 검사는 하지 않는다: Assignment에는 StaticSwitch 핀이 없고 static 대상의 override 쓰기는 그 대상 값을 정하는 정상 경로다. 대상 첫 마디가 `Module`이면(대소문자 무시) `InvalidNodeProperties`다 — 쓰기 이름이 Assignment 자기 별칭 입력이 되고 UE 대상 고르기 목록에도 없다. `defaults`는 `PlumeAssignmentDefault{value: Array<uint8>, binding: Name}` 배열이다(PUD64). 대상 i마다(핀 순서) 값은 대상 핀에 연결이 있으면 그 값, 아니면 맵 읽기 `Module.<대상>`(별칭 `<name>.<대상>` — override 쓰기, 즉시 상수, 기본값 순)이다. 기본값은 `defaults[i]`다: `binding`이 None이면 `value`(타입 layout 값 byte — 비면 0), 아니면 들어온 맵에서 `binding` 읽기다(UE 엔진 상수 기본값 — 기본값 핀이 연결되므로 즉시 상수가 아니다). `binding`은 엔진 상수 표(`PlumeEngineConstants`)에 같은 타입으로 있어야 하고 `value`와 함께 있으면 안 되며 static 대상에는 둘 수 없다(엔진 상수는 실행 값이라 static이 아니다). 즉시 상수 길에서는 `value` byte를 그대로 즉시 상수 기본값으로 쓰고 기본값 상수는 굽기 때만 만든다. static 대상은 static 값 전파대로다(즉시 상수 후보면 `staticValues`의 즉시 상수 이름, 아니면 기본값). 그 뒤 대상 이름(별칭 규칙 적용)에 쓰기 규칙으로 쓴다. 대상 핀 저장 값은 쓰지 않는다(PUD64). `defaults` 수가 `targets`와 다르거나 binding 규칙을 어기면 `InvalidNodeProperties`다.

**메시지 code 더함(모두 Error)**: `ScriptNotFound`(UE "Function call missing FunctionScript and invalid signature" 뒤에 호출 이름 " ({Name})"을 붙인다 — 어느 호출인지 보이게), `CallCycle`("Function call {Name} calls a script that is already being called"), `CallInterfaceMismatch`(UE "Function call is stale and needs to be refreshed."), `StaticSwitchSetDirectly`(UE "A switch node pin exists but is being set directly using Set node! Please use the stack UI to resolve the conflict. Output Pin: {Name}"), PU4c2의 `RapidIterationType`·`RapidIterationFunctionParameter`(UE 문구 — `RapidIterationType`은 UE 문구의 타입 이름 `{1}`을 뺀다: 메시지 subject가 하나라 변수 이름만 담고 타입은 노드·핀으로 보인다). 37개 → 43개다.

**캐시 키(6.8절)**: 부른 스크립트마다 (AssetId, 버전, 문서 의미 해시), `emitterName`, `rapidIteration` 표지, 굽기면 `rapidIterationValues`를 더한다(PU4e).

### 6.12.8 PU4c 시험

- PU4c1 양성·golden: 시험 해석기(문서 표). 모듈 호출 golden(`Particles.Velocity += Module.Accel × Engine.DeltaTime`, override MapSet이 `<이름>.Accel`을 씀 — 실행 값과 IR 글), 모듈 안에서 처음 쓴 `Particles.` 속성이 모으기 번역에 잡혀 layout에 듦, 같은 모듈 두 번(이름이 달라 override가 따로), 함수 호출(연결 핀·연결 없는 required 핀의 저장 값·저장 값 없는 required 핀은 피호출 기본값·optional 핀은 저장 값을 무시하고 피호출 Default 핀·`defaultValue`·출력 이름 대응), 동적 입력(override 핀에 연결), 모듈 안 함수 호출의 중첩 별칭(`A.B.X`), `Local.Module.`·`Output.Module.`·`Particles.Module.`·`StackContext.` 별칭, 대소문자 다른 `module.`, 단계 틀 `Module.X`는 기본값, static 전파(모듈 출력 static → 다음 모듈 StaticSwitch), 호출 static 핀(저장 값·static 연결·바깥 static 입력에서 중첩 호출까지) → 피호출 StaticSwitch·static Input, 피호출 StaticSwitch의 타입 다른 핀은 0, 깊이 2 static 읽기는 기본값, 비활성 호출 맵 통과(대상이 해석 불가여도 무메시지), 떨어진 값 기록(기본값 핀이 다른 두 MapGet이 처음 값), 같은 입력 같은 byte.
- PU4c1 음성: 해석기 없음·못 찾음·해석기 `OutOfMemory`(함수 실패)·자기 호출·상호 재귀(A → B → A)·노드 상태 상한 `ScriptTooLarge`·출력 노드 없음·피호출 역할이 호출 꼴과 다름(모듈 노드가 함수 출력)·핀 없는 노출 입력·입력과 출력 타입 불일치·static 직접 설정·포트 함수·이름(빈 값·`.` 포함·예약 이름공간·같은 틀 겹침)·static 쓰기에 static 아닌 값·static 읽기가 static 아닌 쓰기를 만남·호출 static 핀에 static 아닌 연결.
- PU4c2: 즉시 상수 uniform(이름 `Constants.<이미터>.<모듈>.<입력>`·기본값 byte·IR 글 golden) — 한 컴파일 결과를 uniform 값 둘로 실행해 다른 결과(재컴파일 없음), 같은 이름 두 번 읽기는 uniform 하나·다른 타입은 `TypeMismatch`, 빈 `emitterName` 이름 꼴, 깊이 0 `Module.X`, 굽기(값·이름만 같고 타입 다름은 기본값·크기 다름 `InvalidPinValue`·기본값·0), 깊이 2 입력·bool·enum 입력은 즉시 상수가 아님, 최상위 static 입력은 `staticValues`의 즉시 상수 이름, 같은 이름 다른 기본값은 처음 읽은 기본값, Input usage `RapidIterationParameter`(단계 틀 양성 uniform·굽기, static은 `staticValues` 이름·`defaultValue`·0, 호출 틀 오류, 타입 오류), `Translator.CallID`(기준과 +1, 이미터 이름이 다르면 기준이 다름, static int는 `ConstantTypeMismatch`), `Begin Defaults`·모르는 번역기 상수 `UnsupportedFeature`, Assignment(즉시 상수 이름 `Constants.<이미터>.<name>.<대상>`·굽기·override·연결·엔진 상수 binding·`StackContext.` 대상·bool 대상·static 대상(최상위 `staticValues` 이름·기본값·override는 오류 없음)·`defaults` 수 불일치·binding 규칙 위반(static 대상 binding 포함)·`Module.` 대상), 즉시 상수 golden에 기본값 상수 없음.
