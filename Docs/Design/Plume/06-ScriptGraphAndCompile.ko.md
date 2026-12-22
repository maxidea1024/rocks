# 6. 스크립트 그래프와 컴파일

## 6.1 그래프 모델

Plume 스크립트 그래프는 NodeGraph 문서다(`PlumeSchema`가 도메인 schema). UE `UNiagaraGraph`는 `UEdGraph`를 직접 상속하지만(NodeGraph 2장 테이블), Plume은 NodeGraph의 모델 우선 구조를 따른다: 그래프 문서 = 데이터, 편집 = `GraphMutator` 명령, 화면 = GraphView.

한 그래프 문서 안에 여러 출력이 있을 수 있다. 이미터 그래프는 단계 스크립트마다 출력 노드 하나를 가진다(이미터 생성·갱신, 입자 생성·갱신, 이벤트 처리기마다, 시뮬레이션 단계마다). 시스템 그래프도 같다. 모듈·함수·동적 입력 그래프는 출력 하나다. 이 구조는 UE와 같다(`UNiagaraScriptSource`가 이미터 단계 스크립트 전부의 그래프 하나를 공유).

## 6.2 노드 종류

| Plume 노드 | UE | 설명 |
|---|---|---|
| `Plume.Input` | `UNiagaraNodeInput` | 그래프 입력: 매개변수(모듈 입력), 속성, 시스템 상수, 포트. 사용 방식 Parameter·Attribute·SystemConstant·TranslatorConstant |
| `Plume.Output` | `UNiagaraNodeOutput` | 단계 출력(역할·단계 id) |
| `Plume.MapGet` | `UNiagaraNodeParameterMapGet` | 매개변수 맵에서 이름으로 읽기(핀 동적 추가, 기본값 핀) |
| `Plume.MapSet` | `UNiagaraNodeParameterMapSet` | 매개변수 맵에 쓰기 |
| `Plume.MapFor` | `UNiagaraNodeParameterMapFor` | 매개변수 맵 반복(GPU 전용 동작 포함 — UE와 같은 제약) |
| `Plume.Call` | `UNiagaraNodeFunctionCall` | 모듈·함수·동적 입력 스크립트 호출, 또는 포트 함수 호출. 대상 버전 고정, 비활성 마커, 디버그 상태 |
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

UE 연산 등록부 `FNiagaraOpInfo`(`NIE/Private/NiagaraEditorCommon.cpp:142` 이하, 범주 Numeric 74·Int 9·Bool 5·Matrix 9·Vector3 1(Cross — `NiagaraEditorCommon.cpp:1890`)·Util 2 = 100개)와 같은 연산을 같은 이름·범주·설명·검색 별칭으로 둔다. 표시 이름 목록: Add·Subtract·Multiply·Divide·MultiplyAdd·Lerp·Reciprocal Fast·Reciprocal·Reciprocal Sqrt·Sqrt·One Minus·Negate·Abs·Exp·Exp2·Log·Log2·Sine·Cosine·Tangent·ArcSine·ArcCosine·ArcTangent·ArcTangent2(각각 기본·Radians·Degrees 판)·PI·TWO_PI·DegreesToRadians·RadiansToDegrees·Ceil·Floor·Round·Modulo·Modulo Fast·Frac·Trunc·Clamp·Min·Max·Pow·Sign·Step·Noise·Dot·Normalize·Length·Distance·Random·Random Integer·Random Float·Seeded Random·Seeded Integer Random·Seeded Float Random·Hash Integer·Hash Float·Less Than·Less Than Or Equal·Greater Than·Greater Than Or Equal·Equal·Not Equal·Bitwise AND·OR·XOR·NOT·Left Shift·Right Shift·Select Int (Static)·Enum Equal·Enum Not Equal·Logic AND·OR·NOT·Bool Equal·Bool Not Equal·Transpose·Row 0–3·Multiply (Matrix * Matrix)·Multiply (Matrix * Vector4)·Matrix Transform Position·Matrix Transform Vector·Cross·Execution Index·Spawn Interpolation. 연산 정의 테이블은 `PlumeSchema`의 `PlumeOpTable`이고 각 항목은 이름·범주·짧은 이름(노드 제목 글자 — 예: Add는 `+`)·입출력 핀·키워드·IR 생성 함수를 가진다. Quat·Transform 계열은 연산이 아니라 19장 함수 라이브러리 스크립트다(UE와 같다).

## 6.4 스택과 그래프의 관계

스택(16장)은 그래프의 **보기**다. 단계 출력 노드에서 거꾸로 따라가며 매개변수 맵 선으로 이어진 `Plume.Call`·`Plume.Assignment` 노드 사슬이 그 단계의 모듈 목록이다(UE `FNiagaraStackGraphUtilities`와 같다).
- 모듈 추가 = 사슬에 Call 노드 끼우기, 순서 바꾸기 = 사슬 다시 잇기, 끄기 = 노드 비활성 마커. 모두 `GraphMutator` 명령 하나(undo 한 번)다.
- 모듈 입력 값은 Call 노드 앞에 붙는 **override MapSet 노드**에 들어간다(UE `FNiagaraStackGraphUtilities::GetOrCreateStackFunctionOverrideNode`). 입력 값의 종류: 즉시 상수(5.4절), 다른 매개변수 연결(linked), 동적 입력(Call 노드), 포트 객체, 식(expression — 한 줄 사용자 코드), 기본값.
- 그래서 스택 편집과 그래프 편집은 같은 문서·같은 undo를 공유한다. 이미터 그래프를 직접 열어도 스택이 그대로 보인다.

## 6.5 static 값

- static 입력: `Plume.StaticSwitch`의 선택 값, `static` 마커가 붙은 매개변수(UE static variable)·enum. 값은 스택에서 정하고 **컴파일 입력**이다.
- static 값은 그래프에 전파된다(모듈 출력의 static 값이 다음 모듈 static switch를 고를 수 있다 — UE 5.x static variable 전파와 같다).
- static 값이 바뀌면 재컴파일한다. 즉시 상수와 구분해 편집기에 표시한다(16.4절).

## 6.6 사용자 코드 노드

UE Custom HLSL 노드는 CPU에서도 돈다(HLSL을 VM 백엔드로 컴파일하므로). Plume은 HLSL을 VM으로 컴파일하지 않으므로(6.7절) 다음 규칙을 둔다(PUD6).
- 노드 본문은 **Plume 코드**: HLSL 부분집합이다. 지역 변수 선언, 대입, 산술·비교·논리 식, 내장 함수(6.3절 연산과 HLSL 내장 이름 대응), `if`/`else`, 상수 상한 `for`, 입력·출력 핀 이름, 포트 함수 호출(`Port.Function(args)`), 매개변수 맵 접근(UE와 같은 `Particles.Position` 표기)을 지원한다.
- 컴파일러가 본문을 파싱해 IR로 낮춘다. VM에서 분기는 양쪽 계산 + select로, `for`는 펼친다(상한 상수 `PlumeCodeMaxUnrolledIterations` = 256 넘으면 오류 — 6.12.9절). UE VM도 같은 결과다(분기 없는 VM).
- GPU 이미터는 같은 IR에서 HLSL을 만든다. 부분집합 밖 HLSL(텍스처 직접 접근·`groupshared`·wave 연산 등)을 쓰려면 노드에 **GPU 전용** 마커를 단다. 그 노드는 원문을 그대로 넣고(머티리얼 CustomHlsl 금지 단어 규칙 공유 — MaterialSystem 6장 MS2f5), CPU 이미터에서 쓰면 컴파일 오류다.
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

**왜 HLSL을 거치지 않나(PUD5).** UE는 CPU 바이트코드도 HLSL을 거쳐 셰이더 컴파일러로 만든다. Plume은 이미 typed IR이 있으므로 VM 코드를 직접 만든다. 얻는 것: (1) HLSL 파서·크로스 컴파일러 의존 없음, (2) 컴파일 시간 — 셰이더 컴파일 왕복이 없다(메모리 "Shader compile time priority"), (3) VM 최적화 정보(타입·별칭 없음)가 IR에 그대로 있다. 잃는 것: 사용자 코드 노드가 HLSL 전부를 CPU에서 받지 못한다 → 6.6절 부분집합과 GPU 전용 마커로 대신한다.

**IR을 머티리얼과 공유하지 않는 이유(PUD8).** 머티리얼 IR은 정점·픽셀 문맥과 공급 기능 중심이고, Plume IR은 데이터셋 읽기·쓰기·포트 호출·ID 연산·생성 index가 중심이라 공통 부분이 산술뿐이다. 산술 연산 의미(정밀도·NaN·정수 나눗셈 0·초월 함수 허용 오차)는 머티리얼 컴파일러와 같은 테이블을 써야 한다. 그런 테이블이 아직 어느 문서에도 없으므로 ShaderSystem에 공용 테이블 `ShaderMathSemantics`의 소유를 요청한다(PUR13). 테이블이 생기기 전 Plume은 7.4절 규칙을 쓰고, 생기면 그 테이블로 옮긴다. HLSL 원문 조립 도우미는 ShaderCompilerCommon 것을 쓴다(메모리 "No duplicate shared utilities").

## 6.8 컴파일 캐시와 비동기

- 컴파일 키 = 합성 입력의 의미 해시(그래프 의미 바이트, static 값, 참조 스크립트 버전, 이미터 이름, 즉시 상수 방식(uniform·굽기 값), 포트 시그니처, 대상 VM/GPU 형식, IR 최적화 `optimize` 마커(6.12.9절), 컴파일러 버전). 결과는 에셋 너겟에 둔다.
- 편집기 컴파일은 worker에서 비동기다. 진행은 ProgressReporting으로 보인다. 컴파일 중에도 미리보기는 이전 결과로 계속 돈다(UE와 같다). 실패하면 이전 결과를 유지하고 메시지 패널에 오류를 띄운다(조용한 대체 아님 — 미리보기 위에 "컴파일 오류, 이전 결과 실행 중" 마커).
- 즉시 상수 변경은 컴파일하지 않는다(5.4절). static 값·구조 변경만 컴파일한다.
- 쿠킹은 같은 경로를 동기로 부른다. 쿠킹 처리기는 시스템마다 하나다.

## 6.9 메시지

컴파일러 메시지는 `{severity, code, subject, 원인 노드·핀, 이미터·단계, 호출 경로}`이고 편집기는 `Text`로 보인다(6.12.11절 PU4e5 — UE `FNiagaraCompileEvent`). 고침(fix)은 컴파일 메시지가 아니라 스택 검사가 낸다(UE 스택 issue fix — `FNiagaraStackGraphUtilities` fix delegate, PUD85). 고침은 그래프 명령으로 표현해 스택·그래프에서 한 번에 적용한다(16장). 예: "모듈 X는 Solve Forces and Velocity 앞에 있어야 한다 — 고침: 옮기기", "GPU 이미터에 Dynamic 경계 — 고침: Fixed로 바꾸기".

## 6.10 시험 연결

컴파일러는 headless로 돈다(Developer 모듈). 시험은 그래프 문서(텍스트 형식) → 컴파일 → VM 실행 → 속성 값 golden 비교다. GPU 백엔드는 같은 입력을 GPU에서 돌려 CPU 결과와 허용 오차 비교한다(22.2절).

## 6.11 PU3b `PlumeSchema`(구현 세부)

PU3b는 NodeGraph 도메인 `Plume`의 정책 층만 만든다: 핀 타입 테이블, 노드 종류 20개 등록(`Graph.Reroute`·주석은 NodeGraph 공통), 내장 연산 테이블 100개, 연결 판정, 기본 노드, 노드 속성 struct. 핀 값 편집기(`DescribePinValue`·`Encode`·`Decode`)와 메뉴 항목은 화면이 쓰는 PU16, 구조 검사(`Validate`)의 맵 이력 규칙은 컴파일러가 하는 PU4다. 모듈은 `PlumeSchema`(Runtime — 편집 데이터, 3.3절 테이블), 의존 NodeGraph·Plume이다.

### 6.11.1 핀 타입 테이블

- 핀 타입 id = `PlumeTypeId` 값(5.8절 — 내장 1–26, 사용자 256–4351). 정적(static) 핀은 같은 값에 `PlumeStaticPinTypeOffset`(= 4352)을 더한다. 테이블 크기는 그 두 배(8704)이고 0은 쓰지 않는 자리(`none`)다. 정적이 될 수 있는 타입은 bool·int·enum뿐이다(UE와 같다 — static float는 없다). 그 밖의 정적 id와 등록되지 않은 사용자 id는 테이블에 자리만 있고 연결 판정이 거부한다(`UnknownType`).
- 테이블 이름(진단·dump용, `Register`가 한 번 만든다): 0은 `none`, 내장은 5.1절 이름(`float`·`vec3`·`parameterMap`…), 사용자 자리는 `user#<번호>`(사용자 타입은 schema 등록 뒤에도 늘 수 있으므로 테이블은 자리만 둔다), 정적 자리는 앞에 `static `(`static bool`·`static int`·`static user#<번호>`), 쓰지 않는 자리(내장 27–255, 정적이 될 수 없는 내장의 정적 자리)는 `unused#<id>`.
- 저장 이름: data에 남는 타입 이름(접은 그래프 경계 핀 `GraphBoundaryPin.type`)은 테이블 이름이 아니라 schema hook `PinTypeStoredName`·`FindPinTypeByStoredName`(NodeGraph 개정 32)이 정한다. Plume은 `PlumeTypeRegistry` 이름을 쓰고(사용자 타입은 등록 이름 — 등록 순서에 따라 바뀌는 `user#<번호>`는 저장하지 않는다) 정적이면 앞에 `static `(`PlumeStaticPinTypePrefix`)을 붙인다. 찾을 때는 앞머리를 떼고 `PlumeTypeRegistry::Find`로 찾아 테이블에 있는 타입(`PlumeIsKnownPinType`)만 받는다. 없으면 `Unresolved`다.
- 변환 함수: `PlumePinType(PlumeTypeId, bool isStatic) → PinTypeId`, `PlumePinTypeOf(PinTypeId) → {PlumeTypeId, isStatic}`(범위 밖은 `PlumeTypeId{0}`).

### 6.11.2 연결 판정(UE `UEdGraphSchema_Niagara::CanCreateConnection`·`FNiagaraTypeDefinition::TypesAreAssignable` 엄격 모드 — UE 기본 `bEnforceStrictStackTypes = true`)

순서대로 본다.
1. 같은 노드·핀 종류가 다르면 거부. `Plume.MapGet` 노드의 값 편집 `ReadOnly` 입력(기본값 핀)은 이름 첫 마디가 `Engine`(대소문자 무시)일 때만 거부(`NotConnectable` — 노드 종류·핀 편집·이름을 본다. UE `SynchronizeDefaultInputPin`. 나머지 기본값 핀은 연결을 받고 모드 판정은 컴파일러가 한다 — 06.12.17절 PUD107).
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
- 비정적 int ↔ float, int ↔ bool, color ↔ vec4는 대입 가능(int ↔ float는 손실 마커). float ↔ bool은 아니다.
- `genericNumeric` ↔ 수치 타입(float·int·vec2·vec3·vec4·color·position·quat — 정적 int 출력, 그리고 `genericNumeric` 출력 → 정적 int 입력 포함: UE `NumericStructs`가 정적 int를 담고 정적 규칙은 같은 타입끼리만 본다)은 대입 가능. bool·half·matrix·id·randInfo는 아니다(UE `NumericStructs`). enum은 앞 enum 규칙이 먼저 막으므로 대입 불가다(UE 마지막 enum 절은 닿지 않는다).
- position ↔ vec3는 대입 불가(엄격 모드 — 변환 노드를 끼운다).

사유 코드와 영어 문구(`ConnectReasonMessage`): `TypeMismatch` "The pin types are not compatible.", `Cycle` "The connection would create a cycle.", `CycleCheckFailed` "The cycle check could not run.", `UnknownType` "A pin type is not registered.", `LossyConversion` "Converting this type may lose precision.", `ConversionInserted` "A Convert node will be inserted between the pins.", `NotConnectable` "This pin does not accept connections.".

### 6.11.3 노드 종류와 속성

종류 이름 `Plume.<이름>`, 모두 `schemaVersion = 1`. 속성은 `ROCKS_STRUCT`(id는 `PlumeSchema.rocksids.json`). 핀 목록이 속성에 있는 노드는 공용 `PlumeGraphPin{name: Name, type: Name(타입 이름), isStatic: bool}` 배열을 쓰고 동적 핀 함수가 키 = 이름으로 핀을 만든다(이름 빈 값·겹침·모르는 타입은 `InvalidArgument` — 노드 자리 진단). 매개변수 맵 핀 키는 고정 이름이다(`Source`·`Dest`). 핀 목록만 가진 종류(MapGet·MapSet·MapFor·If·UsageSelect·TargetSelect)는 공용 속성 `PlumePinListProperties{inputs, outputs}`를 쓰고 테이블의 목록만 읽는다.

| 종류 | 속성 | 핀(정적 → 동적 순) |
|---|---|---|
| `Plume.Input` | `name: Name`, `type: Name`, `isStatic`, `usage: PlumeInputUsage`(`Parameter`·`Attribute`·`SystemConstant`·`TranslatorConstant`·`RapidIterationParameter`, 기본 `Parameter`), `callSortPriority: int32`, UE `FNiagaraInputExposureOptions` 기본값 `exposed = true`·`required = true`·`canAutoBind = false`·`hidden = false`, `defaultValue: Array<uint8>`(4.11.2절 저장 형식) | (기본값 입력 `Default`, 그 타입 — UE `UNiagaraNodeInput`: 선택 입력(`required` 거짓)·`exposed`·`usage = Parameter`이고 Object·DataPort 계열이 아니며 그래프의 `Plume.Output` 역할이 모듈·함수·동적 입력일 때만), 출력 `Output`(그 타입, 표시 이름 = 매개변수 이름). 이름·타입이 둘 다 비면 핀 없음 |
| `Plume.Output` | `role: PlumeScriptRole`, `stageId: Guid`, `outputs: Array<PlumeGraphPin>` | 함수·동적 입력이면 `outputs` 입력들, 그 밖(모듈·단계 역할 — 빈 속성의 기본 모듈 포함)이면 입력 `Source`(parameterMap) 하나. `SinglePerDocument` 아님(이미터 그래프는 단계마다 하나 — 6.1절), `CanDelete` 없음 |
| `Plume.MapGet` | `outputs: Array<PlumeGraphPin>` | 입력 `Source`, `outputs` 출력, 출력마다 기본값 입력(키 `<이름> Default`, 표시 이름 없음, 값 편집 ReadOnly — UE `CreateDefaultPin`의 이름 없는 `bDefaultValueIsReadOnly` 핀. 연결은 받는다(Custom 기본값 모드 — 06.12.17절 PUD107), `Engine.` 이름만 연결 불가) |
| `Plume.MapSet` | `inputs: Array<PlumeGraphPin>` | 입력 `Source`, `inputs` 입력, 출력 `Dest` |
| `Plume.MapFor` | `inputs` | 입력 `Source`·`Iteration Count`(int), `inputs` 입력, 출력 `Dest` |
| `Plume.Call` | `name: Name`(호출 이름 — UE `FunctionDisplayName`, 그래프 안 고유. 편집기가 정하고 모듈 별칭이 된다 — 6.12.7절), `script: AssetId`(노드 속성 안 자산 참조는 MaterialSchema `MaterialAssetReference`와 같은 AssetId — 푸는 것은 PU4 컴파일러), `scriptVersion: Guid`, `function: Name`(포트 함수면 그 이름, 스크립트 호출이면 None), `portType: Name`, `debugState: PlumeFunctionDebugState`(`NoDebug`·`Basic`), `inputs`·`outputs: Array<PlumeGraphPin>`(대상 interface 사본 — 갱신은 편집기·컴파일러) | `inputs` 입력, `outputs` 출력(모듈은 첫 쌍이 `Source`·`Dest` parameterMap) |
| `Plume.Assignment` | `name: Name`(호출 이름 — UE `SetVariables_` 접두 이름), `targets: Array<PlumeGraphPin>`, `defaults: Array<PlumeAssignmentDefault{value: Array<uint8>, binding: Name}>`(대상과 같은 순서의 기본값 — 6.12.7절, PUD64) | 입력 `Source`, `targets` 입력, 출력 `Dest` |
| `Plume.Op` | `op: Name`(연산 이름 `Numeric::Add` 꼴 — 6.11.4절), `addedInputs: Array<PlumeGraphPin>`(UE `AddedPins` — 이름·타입은 편집기가 정한다, 새 핀 기본 타입은 연산의 `addedInputType`), `pinTypes: Array<PlumeGraphPin>`(테이블 핀 타입 지정 — UE는 핀마다 타입을 저장해 `genericNumeric` 테이블 핀도 구체 타입이 될 수 있다(예: UE `CalculateRandomRangeInteger`의 `Numeric::Add` B 핀 int 리터럴 1). 원소는 연산 테이블의 `genericNumeric` 입력·출력 핀 이름과 그 자리에 둘 구체 수치 타입(float·int·vec2·vec3·vec4·color·position·quat, static 아님 — 6.11.2절 대입 규칙으로 `genericNumeric`에 들어가는 타입)이다. 테이블에 없는 이름·`genericNumeric`이 아닌 테이블 핀·겹친 이름·static·수치가 아닌 타입·`genericNumeric`은 `InvalidArgument`. PU4f2a 리뷰에서 더함) | 연산 테이블 입력, 더한 입력(연산이 `supportsAddedInputs`일 때만 — 아니면 `InvalidArgument`), 연산 테이블 출력. 테이블 핀 타입은 `pinTypes`에 있으면 그 타입이다. 테이블 핀 표시 이름은 연산 핀 이름이다. `op`가 비면 핀 없음, 모르는 연산은 `InvalidArgument` |
| `Plume.CustomCode` | `code: String`, `gpuOnly`, `expression`(식 꼴 — PU4d4에서 더함, 6.12.9절), `inputs`·`outputs: Array<PlumeGraphPin>` | `inputs` 입력, `outputs` 출력 |
| `Plume.StaticSwitch` | `switchType`(`Bool`·`Integer`·`Enum`), `enumType: Name`, `caseCount: int32`(정수 경우 수 — 기본 2, 2–32), `inputParameter: Name`, `exposeAsPin`, `switchConstant: Name`(UE `SwitchConstant` — 비어 있지 않으면 컴파일러가 값을 정함, 6.12.11절), `outputs: Array<PlumeGraphPin>` | 경우마다 출력마다 입력 `<출력> if <경우>`, (`exposeAsPin`이고 `switchConstant`가 비면 정적 입력 `Selector`), `outputs` 출력 — UE 순서(경우 입력 → 선택자 → 출력). 경우 순서와 이름은 UE와 같다: bool `true`·`false`, 정수 `0`…, enum 값 이름 |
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

핀 세부: 매개변수 맵 핀은 값 편집이 없다(`Hidden` — `Plume.Call`·`Plume.Convert` 같은 목록 핀의 parameterMap도 같다). 목록 핀 타입에 `wildcard`는 쓸 수 없다(`InvalidArgument` — wildcard는 고정 핀만). 핀 키가 겹치면 `InvalidArgument`다: MapGet 출력 `A`와 `A Default`처럼 합친 이름이 다른 핀 이름과 같아도 막는다(UE는 표시 이름만 겹치고 핀 GUID로 구별한다 — 키가 이름인 NodeGraph에서는 거부한다, PUD52). 예외는 `Plume.Call`·`Plume.Convert`의 같은 이름 입력·출력이다(UE 함수와 Convert는 입력과 출력이 같은 이름일 수 있다 — TransformPosition 2.0 `Position`, Convert `Vector3f` → `Vector3f`, UE는 방향과 이름으로 핀을 찾는다): `inputs`에 같은 이름이 있는 출력의 핀 키는 `<이름>#Out`이고 표시 이름은 목록 이름 그대로다(PUD100, Convert는 PUD115). Convert `connections`의 핀은 목록 이름이다. 그 키가 다시 다른 핀과 겹치면 `InvalidArgument`다. 호출 출력과 피호출 출력의 짝은 키가 아니라 목록 이름으로 짓는다(6.12.7절). 키 규칙은 공개 함수 `PlumeCallOutputPinKey`(PlumeSchema — 입력 목록·출력 이름 → 키) 하나이고 동적 핀 함수·도구·시험이 같이 쓴다. 키가 입력 목록에 따라 바뀌므로(입력 `Value`를 지우면 출력 키 `Value#Out` → `Value`) 호출 핀을 대상 interface로 새로 고칠 때(편집기 갱신 — PU16, UE `RefreshFromExternalChanges`) 간선·저장 값은 키가 아니라 (방향, 목록 이름)으로 옮긴다(UE도 방향과 이름으로 핀을 찾아 연결이 남는다). 이 불변식은 새로 고침을 구현하는 단계의 시험이 본다. 이름을 합친 핀(분기 경우 `<출력> if <경우>`·MapGet `<이름> Default`)은 표시 이름을 비워 화면이 키 원문을 보인다(NodeGraph 10장 경계 핀과 같은 규칙 — 표시 이름은 핀 목록보다 오래 사는 data만 가리킨다). 목록 핀의 표시 이름은 노드 속성 byte 안 이름이다. 정수 경우 이름 `0`…`31`은 정적 테이블이라 상한이 32다(UE는 상한이 없지만 32개 넘는 분기는 쓰지 않는다 — 넘으면 `InvalidArgument`).

### 6.11.4 연산 테이블 `PlumeOpTable`

UE `FNiagaraOpInfo::Init`(`NiagaraEditorCommon.cpp`)의 100개를 같은 순서로 둔다. `compactName`은 57개가 UE `CompactName` 글자 그대로다(예: `(A×B)+C`·`2 π`·`<`·`Rcp Fast`). 기본값 문자열은 UE 값에서 공백만 뺐다(행렬 `1.0,0.0,…`). 항목: `name`(UE `Category::Name` 그대로 — 예: `Numeric::Mul`, `Numeric::Rand Integer`), `category`(Numeric·Integer·Boolean·Matrix·Vector3·Util), `displayName`(UE FriendlyName), `compactName`(노드 제목 글자 — `+`·`-`·`×`·`÷`·`1-A`·`Lerp`, 없으면 빈 값), `description`, `keywords`, `alternateSearchName`, 입력·출력 핀(`{name, type, default}` — 기본값은 UE 문자열 그대로이고 PU16 값 편집기가 풀이한다), `supportsAddedInputs`·`addedInputType`, `supportsStaticResolution`, `numericOutputMode`(`None`·`Largest`·`Smallest`·`Scalar`·`Custom` — UE 기본은 `Largest`), `positionRule`(위치 입력 검사 규칙 `PlumeOpPositionRule` — UE `InputTypeValidationFunction`마다 하나, 6.12.5절). 정적 핀(`Select Int (Static)`)은 정적 핀 타입을 쓴다. IR 생성 함수 자리는 PU4가 채운다(테이블은 이름으로 찾는다). 조회: `FindPlumeOp(name)`, `PlumeOps()`(전체 Span).

### 6.11.5 기본 노드와 등록

- `CreateDefaultNodes(role)`: 그래프 역할 `Main`(스크립트 그래프)에 `Plume.Output` 하나(속성 role = 모듈 — 문서 종류에 맞는 역할은 만드는 쪽이 속성을 바꾼다)와 `Plume.Input` 없이 시작한다. UE 새 모듈 스크립트처럼 `Plume.MapGet`·`Plume.MapSet`을 넣는 것은 편집기 템플릿(PU17)이다.
- `PlumeSchemaCatalog`(SoundGraphCatalog 꼴): `Register(registry, lease)`가 schema와 종류 20개를 등록하고, 실패하면 모두 되돌린다. `Unregister`, `FindKind(type, kind)`(종류 이름 토큰 → 종류), `TypeName(kind)`(종류 → 토큰), `PinTypes()`.

### 6.11.6 PU3b 시험

등록(종류 20개·schema, 두 번 등록 `AlreadyExists`, 해제 뒤 재등록), 연산 테이블(100개·범주 수 74·9·5·9·1·2·이름 겹침 없음·UE 순서 앞뒤 표본·핀 수 표본), 핀 타입 변환 왕복(정적 포함·범위 밖), 연결 판정 테이블(6.11.2절 규칙마다 양성·음성 — 같은 타입, enum↔int 방향, 정적 방향, int↔float 손실 마커, color↔vec4, genericNumeric, position↔vec3 변환, parameterMap 한쪽, 객체 타입, 순환, 입력 교체, 등록 안 된 사용자 타입), 동적 핀(종류마다 핀 이름·순서·타입, 잘못된 속성 `InvalidArgument`, 더한 입력 — 허용 안 하는 연산·이름 겹침, 연산 테이블 100개 모두 핀 수), 기본 노드.

## 6.12 PU4 `PlumeCompiler` CPU 경로(구현 세부)

`PlumeCompiler`는 Developer 모듈이다(`Engine/Source/Developer/PlumeCompiler`, 3.3절 테이블). 공개 의존은 Core·NodeGraph·PlumeSchema·Plume·PlumeVm이다. 컴파일 키 해시(6.8절)를 위해 ContentHashing을 비공개로 쓴다. 3.3절 테이블의 나머지 의존 가운데 ShaderCompiler는 HLSL 백엔드(PU9)에서 더하고, NodeGraphTools(그래프 텍스트 읽기)는 PU4b부터 시험·쿠킹 쪽이 쓴다. headless로 돌며 편집기(PU16 뒤)·쿠킹(PlumeCook)·시험이 같은 함수를 부른다. PU4는 일곱 세부 단계로 나눈다. 단계마다 이 절에 세부를 먼저 쓰고, 구현과 리뷰어 하나를 거쳐 push한다.

| 세부 | 내용 | 완료 기준 |
|---|---|---|
| PU4a | IR(6.12.1)과 VM 백엔드(6.12.2): IR 조립기·형 검사·IR 글, 명령 선택·register 배정·죽은 값 제거, 컴파일된 VM 스크립트 | 손으로 만든 IR → 바이트코드 → 검증기·실행 값, 오류 경우마다 시험 |
| PU4b | 그래프 앞단(호출 없는 그래프 하나): 출력 노드에서 거꾸로 순회, static 접기(StaticSwitch·UsageSelect·TargetSelect), 연산 100개 낮추기·수치 출력 타입, Convert·AutoConvert·Select·If, 맵 이력·이름공간 권한, 데이터셋·uniform layout | 그래프 텍스트 → 컴파일 → 실행 golden, 맵 이력 오류 시험 |
| PU4c1 | 호출(6.12.7): `Plume.Call` 인라인(모듈·함수·동적 입력 — 대상은 해석기 interface로 받음), 틀, 이름 별칭(`Module.`·`Local.Module.`·`Output.Module.`·`StackContext.`), override MapSet 읽기, static 값 전파 | 모듈 호출 golden, 중첩 별칭·static 전파·호출 오류 시험 |
| PU4c2 | 즉시 상수(6.12.7): 즉시 상수 uniform과 굽기, `Plume.Assignment`, `RapidIterationParameter`·`TranslatorConstant` Input | 즉시 상수 변경이 재컴파일 없이 반영, 굽기 값 |
| PU4d1 | IR 최적화(6.12.9): 조립기 공통식 합치기, 상수 접기(VM 한 행 실행), 상수 조건 select | 최적화 전후 실행 값 bit 같음 |
| PU4d2 | `Particles.Initial.`·`Particles.Previous.` 속성(6.12.9) | 생성·갱신 실행 golden |
| PU4d3 | Plume 코드 구문(6.6·6.12.9): 어휘·구문 분석·구문 나무·위치 있는 메시지 | 구문 양성·음성 |
| PU4d4 | Plume 코드 의미·낮추기(6.12.9): 이름·타입, 핀·맵 접근, 내장 함수, `if`·`for`, 식 꼴, GPU 전용 | 그래프 노드와 실행 값 같음, 의미 오류 |
| PU4e | 합성·결과 형식·캐시·메시지(6.12.11): PU4e1 시스템·이미터 단계 번역(인스턴스 데이터셋·`Plume.EmitterRef`·`Emitter` 별칭), PU4e2 시스템 합성(속성 모으기·영속 ID·다듬기 PUD70·압축·uniform 근원), PU4e3 `PlumeCompiledFormat` 구역 내용(4.6절), PU4e4 컴파일 키·캐시, PU4e5 메시지 위치·`Text`(6.9절) | 시스템 하나 컴파일 → 형식 왕복, 같은 입력 같은 byte |
| PU4f | 기본 모듈 첫 묶음(20장 PU4 줄의 14개) 자산과 golden(6.12.13절 — PU4f1a 원본 형식·가져오기, PU4f1b 갱신만 읽는 속성, PU4f1c 고정 id·golden 틀·Gravity Force, PU4f2 입자 생성(6.12.15절 — a–f), PU4f3 힘·적분(6.12.20절), PU4f4 외형(6.12.21절), PU4f5 이미터·`PlumeSpawnInfo`) | 모듈마다 golden(19.1절) |

6.12의 세부 절은 장 폴더의 절 파일이다(문서가 500줄을 넘어 나눔 — 절 번호는 그대로):

- [6.12.1 IR](06-ScriptGraphAndCompile/06.12.1-Ir.ko.md)
- [6.12.2 VM 백엔드](06-ScriptGraphAndCompile/06.12.2-VmBackend.ko.md)
- [6.12.3 PU4a 시험](06-ScriptGraphAndCompile/06.12.3-Pu4aTests.ko.md)
- [6.12.4 그래프 앞단(PU4b)](06-ScriptGraphAndCompile/06.12.4-GraphFrontEnd.ko.md)
- [6.12.5 연산 낮추기(PU4b2)](06-ScriptGraphAndCompile/06.12.5-OpLowering.ko.md)
- [6.12.6 PU4b 시험](06-ScriptGraphAndCompile/06.12.6-Pu4bTests.ko.md)
- [6.12.7 호출과 즉시 상수(PU4c)](06-ScriptGraphAndCompile/06.12.7-CallsAndRapid.ko.md)
- [6.12.8 PU4c 시험](06-ScriptGraphAndCompile/06.12.8-Pu4cTests.ko.md)
- [6.12.9 최적화·이전 값·Plume 코드(PU4d)](06-ScriptGraphAndCompile/06.12.9-OptimizeAndCode.ko.md)
- [6.12.10 PU4d 시험](06-ScriptGraphAndCompile/06.12.10-Pu4dTests.ko.md)
- [6.12.11 합성·결과 형식·캐시·메시지(PU4e)](06-ScriptGraphAndCompile/06.12.11-Composition.ko.md)
- [6.12.12 PU4e 시험](06-ScriptGraphAndCompile/06.12.12-Pu4eTests.ko.md)
- [6.12.13 기본 모듈 첫 묶음(PU4f)](06-ScriptGraphAndCompile/06.12.13-BasicModules.ko.md)
- [6.12.14 PU4f 시험](06-ScriptGraphAndCompile/06.12.14-Pu4fTests.ko.md)
- [6.12.15 입자 생성 모듈(PU4f2)](06-ScriptGraphAndCompile/06.12.15-ParticleSpawnModules.ko.md)
- [6.12.16 Add Velocity(PU4f2c)](06-ScriptGraphAndCompile/06.12.16-AddVelocity.ko.md)
- [6.12.17 Initialize Particle(PU4f2d)](06-ScriptGraphAndCompile/06.12.17-InitializeParticle.ko.md)
- [6.12.18 Shape Location(PU4f2e·PU4f2f)](06-ScriptGraphAndCompile/06.12.18-ShapeLocation.ko.md)
- [6.12.19 Shape Location 모듈(PU4f2f)](06-ScriptGraphAndCompile/06.12.19-ShapeLocationModule.ko.md)
- [6.12.20 입자 갱신 힘·적분 모듈(PU4f3)](06-ScriptGraphAndCompile/06.12.20-UpdateForceModules.ko.md)
- [6.12.21 입자 갱신 외형 모듈(PU4f4)](06-ScriptGraphAndCompile/06.12.21-UpdateAppearanceModules.ko.md)
- [6.12.22 SubUV Animation(PU4f4b)](06-ScriptGraphAndCompile/06.12.22-SubUvAnimation.ko.md)
- [6.12.23 이미터 생성 모듈(PU4f5a·PU4f5b)](06-ScriptGraphAndCompile/06.12.23-EmitterSpawnModules.ko.md)
- [6.12.24 이미터 상태 모듈(PU4f5c·PU4f5d)](06-ScriptGraphAndCompile/06.12.24-EmitterState.ko.md)
- [6.12.25 시스템 상태 모듈(PU4f5d)](06-ScriptGraphAndCompile/06.12.25-SystemState.ko.md)
