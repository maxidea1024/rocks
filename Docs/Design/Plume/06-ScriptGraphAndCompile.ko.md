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

- 컴파일 키 = 합성 입력의 의미 해시(그래프 의미 바이트, static 값, 참조 스크립트 버전, 포트 시그니처, 대상 VM/GPU 형식, 컴파일러 버전). 결과는 에셋 너겟에 둔다.
- 편집기 컴파일은 worker에서 비동기다. 진행은 ProgressReporting으로 보인다. 컴파일 중에도 미리보기는 이전 결과로 계속 돈다(UE와 같다). 실패하면 이전 결과를 유지하고 메시지 패널에 오류를 띄운다(조용한 대체 아님 — 미리보기 위에 "컴파일 오류, 이전 결과 실행 중" 표지).
- 즉시 상수 변경은 컴파일하지 않는다(5.4절). static 값·구조 변경만 컴파일한다.
- 쿠킹은 같은 경로를 동기로 부른다. 쿠킹 처리기는 시스템마다 하나다.

## 6.9 메시지

컴파일러 메시지는 `{severity, text(Text), 원인 노드·핀, 원인 스택 항목 경로, 고침 목록}`이다. 고침(fix)은 그래프 명령으로 표현해 스택·그래프에서 한 번에 적용한다(UE `FNiagaraStackGraphUtilities` fix delegate). 예: "모듈 X는 Solve Forces and Velocity 앞에 있어야 한다 — 고침: 옮기기", "GPU 이미터에 Dynamic 경계 — 고침: Fixed로 바꾸기".

## 6.10 시험 연결

컴파일러는 headless로 돈다(Developer 모듈). 시험은 그래프 문서(텍스트 형식) → 컴파일 → VM 실행 → 속성 값 golden 비교다. GPU 백엔드는 같은 입력을 GPU에서 돌려 CPU 결과와 허용 오차 비교한다(22.2절).
