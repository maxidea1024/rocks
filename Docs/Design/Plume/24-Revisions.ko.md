# 24. 개정 기록

| 개정 | 날짜 | 내용 |
|---|---|---|
| 0 | 2026-12-14 | 첫 초안. UE 5.8.4 Niagara 조사(2장), 런타임(3–14장)·편집기(15–19장)·단계 PU0–PU24·결정 PUD1–PUD40·요청 PUR1–PUR12·열린 항목 PUO1–PUO8 |
| 1 | 2026-12-14 | 리뷰 반영(24.1절). 25장(콘텐츠 전수 목록) 추가, 11.9절(프로젝트 설정)·16.13절(편집 API) 추가, 결정 PUD41–PUD44·요청 PUR13–PUR15·열린 항목 PUO9 추가 |
| 2 | 2026-12-14 | PU0 요청 알림 결과(23.1절 상태 표 — PUR1·PUR2·PUR6·PUR7·PUR14 닫힘), 머티리얼 회신 반영(10.8절 쿠킹 태그·편집기 진단). PU1 세부: 7.9–7.15절(모듈·부호화·검증기·연산 의미 표·수치 핵·실행·NaN), SIMD 기준 SSE2(PUD12), 영속 ID 결정성 확대(PUD42), 결정 PUD45–PUD48, PUO2·PUO7 닫힘, 22.2절 VM 시험 |
| 3 | 2026-12-14 | PU1 구현에 맞춘 정정: 7.5절 외부 함수 맥락 API(`ErrorCode` 반환·`Random01` stream), 7.9절 헤더 이름·의존(`Task` 비공개)·kernel 본문 헤더 구성, 7.11절 규칙 6(dataSet마다 `update_id`·`acquire_id` 한 번)·규칙 7(scope 깊이 ≤ 32), 7.12절 `asin` 식(`atan2` — 0 근처 자리 상실), 7.13절 반올림 공통 식·π/4 다섯 조각 축소·역삼각 낮은 조각·측정 ulp 표(`asin` 3, `pow` 2 + \|b · log2 a\|), 7.14절 `ExecutePlumeVm`·바인딩 검사 목록·ID 후처리 검사(공유 ID 표 거부). 23.3절 ulp 항목 닫음. PU1 구현 리뷰 반영(24.2절) |
| 4 | 2026-12-14 | PU2 세부 5.8절(`Plume` 모듈 의존, 타입 등록표·값 표현·사용자 enum·struct 등록 규칙, 매개변수 저장소 API·결합·표지·position 원값, 데이터셋 layout·버퍼 크기 정책·셋 순환·ID 표 성장, 할당 모드 표·추정, PU2 시험). 5.6절 stride를 32 byte 정렬·끝 여백 없음으로 정정(PlumeVm은 register로 복사), 할당 모드 셋(UE `ManualEstimate` 포함)·상한 `PlumeMaxCpuParticlesPerEmitter` = 1,000,000 확정, 추정 기록 밀어내기를 결정적으로(UE 무작위). PU2 구현 리뷰 반영(24.3절): 버퍼 참조 수 소유, 셋 호출 순서 계약, FixedCount는 UE대로 preAllocationCount, `overLimit`, struct position 성분 취급 |
| 5 | 2026-12-15 | PU3a 자산 클래스 세부 4.11절(미룬 필드 표, 공용 struct·enum, 클래스 표, 컴파일 결과 형식 틀 `PLMC`, 시험). UE 기본값 정정: 확장성 `cullReaction` 기본 `KillAndClear`(UE `DeactivateImmediate`), 기록 속성 기본 `All`(13.1절). 형식 버전 불일치는 `Unsupported`. 매개변수 저장 함수에 이름 pool 인자, 사람이 읽는 문구 필드는 `Text`. PUD49(버전 데이터는 하위 객체). PU3a 구현 리뷰 반영(24.4절): UE 편집 전용 필드를 편집 데이터로, `gpuAlwaysRunUpdate` 뺌, `significance` 기본 `None`, 모듈 사용 bit 기본, 모듈 의존 `requiredVersion`·`evaluateUsageMask`, 채널·자산 버전 필드, 형식 예약 칸·크기 0 구역 검사, 매개변수 읽기의 결합 저장소 거부·bool·enum 값 검사 |
| 6 | 2026-12-15 | PU3b `PlumeSchema` 세부 6.11절(핀 타입 표·연결 판정·노드 종류 20개와 속성·연산 표 100개·기본 노드·시험). PUD50·PUD51. PU3b 구현 리뷰 반영(24.5절): 저장 타입 이름 hook(NodeGraph 개정 32), 출력 쪽 객체 타입 변환 허용, 분기 노드 핀 순서(경우 → 선택자 → 출력), 입력 노드 `Default` 핀, 목록 맵 핀 `Hidden`, 연산 표 compactName·행렬 기본값, 사유 `CycleCheckFailed`, PUD52 |
| 7 | 2026-12-15 | PU4 컴파일러 세부 단계 표 6.12절(PU4a–PU4f), PU4a IR·VM 백엔드 세부 6.12.1–6.12.3절, PUD53(스칼라 typed SSA IR, VM 연산 의미 표 재사용). PU4a 구현 리뷰 반영(24.6절): 조립기 선언 검사(이름 UTF-8·길이, flags, uniform 수 — 검증기가 거부할 IR을 조립기에서), 백엔드 형식 상한(상수 slot·code word) Error 로그, 상수 표 할당 실패 전파, IR 글 이름 escape·NaN bit, IR 글 꼴 전부, 찾기 hash 색인, 7.9절 VM 조립기 칸 상한 공개 상수 |
| 8 | 2026-12-15 | PU4b1 그래프 앞단 틀 6.12.4절 정정: 이름 pool은 `registry.Names()`(요청 `names` 뺌), 엔진 상수 51개(UE `SystemParameters` 실제 수), 두 번 번역(쓰는 속성 모으기 → 결과), 근원 확인 뒤 낮추기(고르지 않은 분기 근원은 낮추지 않음), uniform 이름은 문자열, bool 속성 열 `InputBool`, 핀 타입 바꿈 규칙, 메시지 code 24개, 고정 핀 이름 공개 머리 `PlumePinNames.h`, `NodePropertyReader::ReadBytes`, MapGet 기본값 핀 대응, `Convert` 성분 이름(PUD55), `AutoConvert` 타입 근원, 연산 `genericNumeric` 해석(`UnresolvedNumeric`·`Add`·`Subtract` custom 출력 타입·스칼라 확장), 6.12.6절 시험 목록(IR 글 golden으로 바꿈). PU4b1 구현 리뷰 반영(24.7절): `Select`는 첫 경우가 기본이고 `Select`·`If`는 모든 경우를 낮춤, 핀 타입 바꿈은 schema `Assignable`(PUD58, `IncompatiblePinType`), 메시지 수준은 code가 정함(PUD57 — 위치 검사·StaticSwitch 범위 밖은 Warning, `ScriptTooLarge`), StaticSwitch clamp와 enum 값 찾기(PUD56), enum 숨김 표지(5.8.1절), `Scalar` 규칙, static 연산 접기, 분기 `genericNumeric` 해석, 출력 노드 역할 검사, 메시지 code 29개 |
| 9 | 2026-12-15 | PU4b2 연산 낮추기 6.12.5절: 공통 순서(수치 제한·위치 검사·출력 타입·static 접기·계산 꼴·성분 맞춤·더한 입력 접기), 위치 규칙 표(PUD59, 연산 표 `positionRule`), 연산 100개 낮추기 표, seed 난수 호출 번호(PUD60)·해시 전개, 행렬 성분 번호, 메시지 code 37개. PU4b2 구현 리뷰 반영(24.8절): `FModFast` 정수 판(UE `Modulo(int)`), static bool 0·1 정규화, 낮추기 항목의 static 접기 칸(`PlumeOpFold`) |
| 10 | 2026-12-15 | PU4c 호출과 즉시 상수 6.12.7절: PU4c1(호출 인라인·틀·이름 별칭·override 읽기·static 전파·호출 오류)과 PU4c2(즉시 상수 uniform과 굽기·`Plume.Assignment`·번역기 상수·기본값 틀)로 나눔, 요청 `scripts`·`emitterName`·`rapidIteration`·`rapidIterationValues`, `Plume.Call`·`Plume.Assignment` 속성 `name`, 메시지 code 43개, PUD61–PUD66, PUO10. 설계 리뷰 반영(24.9절): 호출 입력 대응(UE stale·required·optional — PUD65), `RapidIterationParameter`는 단계 틀만, 기본값 핀 연결·`Begin Defaults`는 PUO10, 떨어진 값 기록(PUD62), 깊이 ≤ 1, 빈 이미터 이름 꼴, 굽기 대체(이름·타입), uniform `defaultValue`, position 값 byte, `PlumeAssignmentDefault`, 이름 검사, 노드 상태 상한, 캐시 키, 시험 목록 |
| 11 | 2026-12-15 | PU4d 세부 6.12.9·6.12.10절(6.12 세부 절은 장 폴더 파일로 나눔): PU4d1 IR 최적화(조립기 공통식, VM 한 행 실행 상수 접기, 상수 조건 select, 요청 `optimize`), PU4d2 `Particles.Initial.`·`Particles.Previous.`(이름·읽기·커밋), PU4d3 Plume 코드 구문(`PlumeCodeParse.h`), PU4d4 Plume 코드 의미·낮추기(맵 접근·HLSL 변환·내장 함수 표·`if`·`for` 펼침·식 꼴), 메시지 위치 칸·code 59개, 속성 다듬기는 PU4e로, 합친 연산은 성능 측정 단계로. 설계 리뷰 반영(24.12절 — 삼각 함수 라디안 판, HLSL bool 변환, 정수 `%`, 난수 자리, 별칭 바퀴, 식 꼴 `expression` 표지, 맵 타입 근원·swizzle 가르기, 난수·해시 내장). PUD68–PUD78 |
| 12 | 2026-12-15 | PU4e 합성·결과 형식·캐시·메시지 설계 6.12.11·6.12.12절(PU4e1 시스템·이미터 단계 번역, PU4e2 시스템 합성, PU4e3 형식 구역 내용, PU4e4 키·캐시, PU4e5 메시지 위치·`Text`). PUD81–PUD85, 4.11.3절 필드 `PlumeSystem.graph`·`graphLayout`·`PlumeScript.liveConstants`, 6.9절 고침은 스택 검사로 |
| 13 | 2026-12-15 | PU4e 설계 리뷰 반영(24.22절): 즉시 상수 값 덮어쓰기(캐시 뒤), 컴파일 상수 값표, 이미터 경계 가리기, 쓰기 이름공간 Warning, UE 별칭 차례, 영속 ID 꺼짐 읽기 오류, 형식 읽기 검사 보강·엔진 근원 이름, 키에 타입 정의·환경 표, 이미터 제어 결합·User 타입 검사. PUD86–PUD93 |

## 24.1 개정 0 리뷰

리뷰어 하나(초안을 모르는 서브에이전트)가 UE 5.8 원문과 다른 Rocks 설계 문서에 대조했다. 22건(높음 5·중간 9·낮음 8)과 의견 3건이다. 높음 다섯 중 넷(noise 미구현, gitdeps 목록, 단축키 주석 처리, 연산 수)은 UE 원문을 다시 열어 직접 확인했다. 모두 반영했다.

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 1 | 높음 | UE VM `noise`는 0을 돌려주는 미구현인데 "UE 식 golden 대조"로 씀. `random`은 batch별 xorwow라 값 대조 불가 | 7.4절: noise는 Plume 기준 simplex 식(PUD41), random은 분포 시험·시드 해시만 UE 대조. 20장 PU1·22.2절 고침 |
| 2 | 높음 | `EnginePlume`이 `PlumeRender`에 의존하는데 "서버는 Plume·EnginePlume만" — Server 타깃은 ClientOnly 링크 금지 | 3.3절: `PlumeRender`를 ClientOnly로, `EnginePlume`은 `PlumeSceneBridge` interface(PUD2). 22.2절 서버 링크 시험, PUR15 |
| 3 | 높음 | chunk별 free ID 구간과 "chunk 크기 바꿔도 bitwise 동일"이 모순. NEON bitwise 요구와 PUO2가 모순 | 7.6·8.10절: 결정성 이미터는 행 index 순 ID 배정(PUD42). 22.2절 VM 폭 줄을 아키텍처 안 bitwise로 |
| 4 | 높음 | gitdeps에 Niagara 콘텐츠 1,157개 uasset 경로가 있는데 "로컬 근거 없음"으로 범위를 작게 잡음 | 25장 전수 목록 생성, 19장 등급 P 신설·D 등급 폐지·범위 = 전수(PUD32), 2.10절·README·PUO1 고침 |
| 5 | 높음 | PUD36의 `Shift+D` 충돌은 UE에 없음 — Select Next·Previous Emitter·LOD 셋은 UE에서 주석 처리된 미구현 | 15.5절: 다섯 명령을 "UE 미구현, Plume 개선"으로 분리, PUD36 근거 고침, PUD44 |
| 6 | 중간 | VM 기본 98·합친 81(이전 100·79), 최적화기는 로드 시가 아니라 컴파일 시 | 2.4·7.4절·PU1·PUD13 고침, 1.3·3.3절 "로드 시 검증"으로 |
| 7 | 중간 | Sprite Alignment·Facing `Automatic`(기본값) 누락, GPU 반투명 지연 ProjectDefault 누락, SingleParticle은 Hidden | 10.3·8.11·8.7절 고침 |
| 8 | 중간 | 포트 표: Landscape GPU 전용, RenderTarget 계열 CPU도 가능, Array mesh 중복, MousePosition은 예제, "B = PU12" 오기, GPU 전용 A 포트가 PU8에 | 9.4·9.5절 고침, Texture 계열 B(PU9), A 포트 GPU 함수는 PU9 확인, PU9 내용 보강 |
| 9 | 중간 | 규모 모드 배치(v31·Emitter v1·Scalability Context·Active Scalability)와 다른 편집기 배치 누락 | 18.8·18.11절에 배치 이름·탭 구성, 디버거 배치 v1.11 |
| 10 | 중간 | SystemAdapter, 프로젝트 설정, GeometryCache 렌더러, Stateless Expressions, commandlet 넷, 레이 트레이싱 instance, 본체 MovieScene 트랙 누락 | 16.13절(PUD43)·11.9절·10.7절(PUO9)·14.3절·18.11절 표·10.1절 추가, 1.4절 MovieScene 행 고침 |
| 11 | 중간 | UE tick 그룹 → Rocks tick phase 대응 없음 | 8.2절 대응표(ERD3 demotion, ForceTickLast → PreRender) |
| 12 | 중간 | 장치 프로필을 TargetProfiles(쿠킹용)로 씀 | 11.2절: 실행 중 ConfigSystem `DeviceProfile`, 쿠킹 거르기만 TargetProfile |
| 13 | 중간 | 품질 수준을 CVarGroup이라 씀 — UE는 CVar + `sg.EffectsQuality` | 11.1절·3.4절·PUD22 고침 |
| 14 | 중간 | 스택 색이 틀림(UE는 System 파랑·Emitter 주황), 근거 파일 이름 틀림 | 16.2절 UE 값 표(`NiagaraEditorWidgetsStyle.cpp:103–113`) |
| 15 | 낮음 | 연산 범주 "Position 1"은 "Vector3"(Cross) | 6.3절 고침 |
| 16 | 낮음 | Stateless 모듈 27종(28번째는 공용 파일) | README·2장·14.3절·PU14·PUO1 고침 |
| 17 | 낮음 | 15.2절 "자산 종류 9개"인데 표는 11개 | 고침 |
| 18 | 낮음 | 의존 `Object` 모듈 없음 — `ObjectRuntime` | 3.3절 고침 |
| 19 | 낮음 | 6.7절 `ShaderMathSemantics`가 어느 문서에도 없음 | 소유 문서 요청 PUR13 |
| 20 | 낮음 | Strata 묶음 F `EditorPlume` 줄, ComponentCatalog 문구, PUR5 전제(A25가 HV 장을 이미 둠) | PUR14 추가, PUR1 범위 넓힘, PUR5 고침. "Strata 4장"을 9.3절로 고침 |
| 21 | 낮음 | 전역 예산을 EIP AAA05에 연결 안 함 | 11.4절 연결 |
| 22 | 낮음 | PU18 이미터 추가가 PU23 마법사에 기댐, PU5 `poolMethod`가 PU12 풀보다 먼저 | PU18에 이미터 고르기 화면만 앞당김, PU5는 None만 동작·다른 값은 경고 로그 |
| 의견 | — | PUD27 트랙 모델을 `EditorSequence`와 공유 | 18.3절·PUD27·PUR9 반영 |
| 의견 | — | PUD31 근거 — SystemAdapter 대응이 생기면 Sparks 안 기각 근거가 약해짐 | PUD31: hook은 편집 API 위, Sparks 바인딩은 후속으로 열어 둠 |
| 의견 | — | 시험 추가: 서버 링크, `CorruptData`·`VersionMismatch` 구분, 컴파일 결과 byte 재현, 분할 화면·VR view별 정렬 | 22.2·22.3절에 넷 모두 추가 |

## 24.2 PU1 구현 리뷰

리뷰어 하나(구현을 모르는 서브에이전트)가 `PlumeVm` 코드·시험을 7장 스펙과 UE 5.8 VectorVM에 대조했다. 정확성·메모리 안전 결함은 없었고, 결정성 결함 2건과 작은 결함·시험 공백을 찾았다. 모두 반영했다(개정 3).

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 1 | 중간 | 외부 함수가 일부 행만 쓰면 출력 register에 앞 chunk 값이 남아 순서·병렬 결과가 다름 | 부르기 전에 출력 register를 0으로 채움(입력과 같은 register는 제외). 7.14절, 시험 `ExternalPartialWritesAndUnwrittenColumnsStayDeterministic` |
| 2 | 낮음 | 병렬 압축이 프로그램이 쓰지 않는 출력 열까지 옮김 | 검증기의 출력 표지를 프로그램에 남기고(`WritesOutput`) 쓰는 열만 옮김. 7.14절 |
| 3 | 낮음 | 조립기 `Uniform(0x3FFF)`이 버림 피연산자(0xFFFF)가 됨 | 0x3FFF 이상을 `CapacityExceeded`로 |
| 4 | 낮음 | register 파일이 worker가 아니라 batch마다 | 스펙을 구현대로 고침(7.14절 — 정확성 영향 없음) |
| 5 | 낮음 | 부동소수점 환경 검사가 호출 스레드에만 | chunk 묶음 진입마다 검사(7.13절) |
| 6 | 낮음 | 시험: 꼬리 chunk 없음, 통계 누적 미단언, 병렬 외부 함수 성공 경로 없음, 무작위 행 수·chunk 1024가 22장과 다름, 검증기·바인딩 음성 일부 빠짐 | 행 수 5003, 시계 gate로 누적 > 0 단언, 새 시험(병렬·꼬리·쓰지 않는 열), 1만 행·chunk 1024, 상한(외부·scope·code·상수)·출력 component·noadvance 행·음수 count 음성 추가 |
| 7 | 낮음 | 공개 API 주석: 조립기 Add* 실패 시점·상한, 프로그램 index 접근자 전제 | 주석 보강 |

## 24.3 PU2 구현 리뷰

리뷰어 하나(구현을 모르는 서브에이전트)가 `Plume` 모듈 코드·시험을 5.8절 스펙과 UE 5.8 `FNiagaraDataSet`·`FNiagaraParameterStore`·할당 코드에 대조했다. 메모리 안전 결함 3건(ID 갱신 중 재할당, 읽히는 버퍼 해제, uint32 곱 넘침)과 UE 차이 2건을 포함해 17건을 찾았다. 모두 반영했다(개정 4).

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 1 | 중간 | ID 갱신이 열린 채 `Allocate`하면 `vmIds_`가 해제된 배열을 가리킴 | 열린 동안 `WrongContext`, 헤더 계약·5.8.3절 순서, 시험 |
| 2 | 중간 | `EndSimulate`가 열린 ID 갱신을 조용히 버려 ID가 중복됨 | 오류 로그 뒤 `EndIdUpdate`로 닫음, 시험 |
| 3 | 중간 | `BeginIdUpdate`를 다시 부르면 update가 돌려준 free ID를 잃음 | 열려 있으면 `WrongContext`, 시험 |
| 4 | 중간 | 셋 소멸자가 읽히는 버퍼를 해제(UAF) | 버퍼를 참조 수 소유로(`ParticleBuffer::Create`·`ReleaseReference`), 마지막 참조가 해제. `Init`의 `Busy` 없앰, 시험 |
| 5 | 중간 | layout 변경 뒤 재결합 실패 시 남은 결합이 옛 offset을 가짐 | 실패해도 모든 결합을 끝까지 다시 만들고 결합마다 오류 로그, 첫 오류 반환. 5.8.2절 |
| 6 | 중간 | FixedCount를 min(required, pre)로 잡음 — UE는 늘 preAllocationCount | UE대로 고침, 5.8.3절, 시험 표 |
| 7 | 중간 | 전역 상한에서 조용히 자름, 스펙의 경고·버림 구현 없음 | `overLimit` 표지를 돌려주고 UE 처리(그 프레임 생성 버림·추정 지움·경고)는 PU5 인스턴스 몫으로 5.8.3절에 적음 |
| 8 | 낮음 | 열 주소를 uint32 곱으로 계산해 4 GiB에서 돌아감 | `usize` 곱 |
| 9 | 낮음 | 버퍼 수준 `maintainExisting` 경로가 실행되지 않는 죽은 코드 | 없애고 보존은 셋이 현재 버퍼에서 복사. 5.8.3절 |
| 10 | 낮음 | 스펙의 `BeginIdUpdate`·`EndIdUpdate` 형이 코드와 다름 | 스펙을 코드대로 |
| 11 | 낮음 | 재등록 비교가 값·성분 이름을 대소문자 구분 | ASCII 대소문자 무시로 통일, 시험 |
| 12 | 낮음 | 등록 오류 주석이 실제 조건(값 크기 65535 byte)과 다름 | 주석 고침 |
| 13 | 낮음 | struct position 성분의 LWC 취급이 스펙에 없음 | 5.8.1절: 시뮬레이션 공간 float3, 저장소 재계산 없음, Rebase는 PU5 |
| 14 | 낮음 | 시험 공백: 원본 소멸 관찰 수단, 결합 중 객체·포트·position 제거, 대상 쪽 tile 원점, 1–3 오용 | `SourceCount`로 관찰, 시험 추가 |
| 15 | 낮음 | 이름 없는 수치(성분 종류 3, word 8, struct 정렬 4) | `ComponentKindCount`·`sizeof(uint64)`·`StructAlignment` |
| 16 | 낮음 | 한 헤더에 상수·enum·struct·함수 | `PlumeLimits.h`·`ParticleAllocationMode.h`·`PlumeSimTarget.h`·`PlumeTypeClass.h`로 나눔 |
| 17 | 낮음 | `ValueAt` Span·열 포인터 표의 수명이 주석에 없음 | 무효화 조건을 주석에 |

## 24.4 PU3a 구현 리뷰

리뷰어 하나(구현을 모르는 서브에이전트)가 `Plume` 자산 클래스·저장 형식 코드와 시험을 4.11절 스펙과 UE 5.8 `UNiagaraSystem`·`UNiagaraEmitter`·`UNiagaraScript`·`UNiagaraDataChannel`·`UNiagaraEffectType`에 대조했다. UE 기본값·편집 전용 구분 차이 8건, 되돌리기 계약 결함 2건, 형식 검사·로그 빈틈과 시험 빈틈을 찾았다. 모두 반영했다(개정 5).

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 1 | 중간 | 결합된 저장소에서 `AddParameter`가 매개변수를 넣은 뒤 재결합 실패로 실패를 돌려주면 되돌리기가 지우지 않음 | 2번과 함께: 결합 없는 저장소만 받으므로 재결합이 일어나지 않는다 |
| 2 | 중간 | 더하기·지우기마다 결합 복사가 일어나 대상 저장소 값이 바뀌고 되돌려지지 않음, 지우기 실패 무로그 | 결합이 있는 저장소(원본·대상)는 `InvalidArgument`와 Error 로그. 되돌리기 실패도 로그. 4.11.2절·헤더 |
| 3 | 중간 | `gpuAlwaysRunUpdate` 기본이 UE와 다름 — UE에서는 옛 콘텐츠용 호환 플래그 | 필드를 뺐다(하위 호환을 두지 않음). 4.4절 표에서도 뺐다 |
| 4 | 중간 | `significance` 기본 Distance — UE `SignificanceHandler` 기본 없음 | `PlumeSignificance::None = 0` 더하고 기본 None. 4.11.3절 |
| 5 | 중간 | `moduleUsageMask` 기본 0 — UE는 입자 단계 bit 다섯 | `PlumeDefaultModuleUsageMask` 상수를 기본으로. 4.11.3절 |
| 6 | 중간 | 모듈 의존 `requiredRoleMask`의 뜻·기본이 UE `OnlyEvaluateInScriptUsage`와 다르고 `RequiredVersion`이 없음 | `evaluateUsageMask`(`PlumeModuleDependencyUsage` Spawn·Update·Event·SimulationStage, 기본 전부)·`requiredVersion: String`. 4.5절 |
| 7 | 중간 | UE 편집 전용 필드가 쿠킹 필드(스크립트 버전 데이터 전부, 이미터 `changeNote`·`upgradeHook`·`attributesToPreserve`, 시스템 `cookOptions`) | `#if ROCKS_WITH_EDITOR_DATA` 안 EditorOnly로 옮김(스크립트 `versions`·`exposedVersion`·`versioningEnabled`도). 4.2·4.4·4.11.3절에 "편집" 표시 |
| 8 | 중간 | `importance`·`maxEmitterImportance`·`parentInlineScripts`가 코드에도 미룬 필드 표에도 없음 | 4.11.1절 표에 PU12·PU21로 |
| 9 | 낮음 | 채널 `keepPreviousFrameData`(UE 기본 true)·`enforceTickGroupReadWriteOrder` 없음 | 둘 다 더함(UE 기본값). 마지막 쓰기 틱 그룹은 PU11 |
| 10 | 낮음 | 자산 버전 `visibleInVersionSelector` 없음 | 더함(기본 true) |
| 11 | 낮음 | 형식 머리의 예약 칸이 스펙에 없고 0인지 보지 않음 | 4.11.4절에 예약 칸, 0이 아니면 `CorruptData` |
| 12 | 낮음 | 크기 0 구역 항목을 받음 | `CorruptData`, 시험 |
| 13 | 낮음 | 형식 쓰기 `InvalidArgument`·매개변수 저장 실패가 무로그 | 원인(종류 값·매개변수 이름) Error 로그 |
| 14 | 낮음 | `PlumeCompiledSections::Get`이 종류 범위를 보지 않음 | 전제를 주석에, assert |
| 15 | 낮음 | 스펙에 `AlreadyExists`·값 검사 여부 없음 | bool(0·-1)·enum(선언 값) 검사를 넣고 `CorruptData`, struct 성분은 보지 않음. 4.11.2절·헤더 |
| 16 | 낮음 | Localization 의존 이유가 Build.cs·스펙에 없음 | 둘 다 적음(`Text` 문구 필드) |
| 17 | 낮음 | 4.4절 이름(`summaryState`·`graphSource`)이 코드와 다르고 `parentVersion` 없음 | 4.4절 표를 `summaryView`·`graph`·`graphLayout`·`parentVersion`으로 |
| 18 | 낮음 | 익명 helper 이름이 일반적(unity 묶음 안 `WriteValue` 겹침) | `WriteArchiveValue` 등 파일 고유 이름 |
| 19 | 중간 | 기본값 시험이 일부 클래스·필드만 봄(3·4·5번이 이 때문에 통과) | 클래스마다 모든 기본값 단언 |
| 20 | 중간 | struct 왕복, 오류 뒤 저장소 그대로(수·기존 값), 결합 저장소, 목록 안 중복, 다른 pool 타입 토큰 시험 없음 | 모두 더함(`Plume_ParameterArchiveBoolEnumStruct` 새 시험 포함) |
| 21 | 낮음 | 왕복이 빠진 필드 | 스크립트 버전 `changeNote`·`description`·`deprecated`·`deprecationRecommendation`·`inlineFormat`·의존 값, 이미터 버전 `determinism`·`randomSeed`·`maxGpuSpawnPerFrame`·편집 `parent`·`parentVersion`·`summaryView`, 슬롯 `mode`·`isolated`, 시스템 `initialStreamingBounds`·`renderOverrides` int, 컬렉션 `parameterObjects`·`sourceMaterialCollection`을 더함. 그래프 문서·`inlineScripts`·기록 `frames`는 내용을 채우는 PU16·PU21·PU13 시험에서 |
| 22 | 낮음 | 형식 읽기 실패 가운데 없는 종류·크기 0·파일 끝 뒤 위치 시험 없음 | 셋과 예약 칸 시험을 더함 |

## 24.5 PU3b 구현 리뷰

리뷰어 하나(구현을 모르는 서브에이전트)가 `PlumeSchema` 코드와 시험을 6.11절 스펙과 UE 5.8 `UEdGraphSchema_Niagara`·`FNiagaraTypeDefinition`·`UNiagaraNode*`·`FNiagaraOpInfo::Init`에 대조했다. UE와 다른 결과 7건, 스펙·주석 불일치, 시험 빈틈을 찾았다. 모두 반영했다(개정 6).

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 1 | 높음 | 행렬 연산 기본값이 추출 도구가 여러 줄 UE 상수(`Default_MatrixOne`)를 놓쳐 비어 있음 | 추출 도구가 여러 줄 문자열·줄 이음을 읽게 고치고 표를 다시 만듦. 기본값은 공백만 뺌. 시험 `Matrix::Transpose` 기본값 |
| 2 | 중간 | compactName이 일부만 채워짐(`FromString` 꼴만 읽음) | `TEXT` 없는 꼴·`UTF8_TO_TCHAR`·`FormatOrdered`·이어 붙인 문자열을 읽어 57개 모두 UE 글자 그대로. 시험 수 57·표본 |
| 3 | 중간 | 출력이 객체 타입인 대입 불가 쌍을 거부함(UE는 변환 노드를 끼움) | 입력이 객체 계열이거나 정적일 때만 거부(6.11.2절 7). 시험 texture → float `MakeWithConversion` |
| 4 | 중간 | `StaticSwitch`·`Select` 핀 순서가 UE와 다름(선택자가 앞) | 경우 입력 → 선택자 → 출력(6.11.3절 표) |
| 5 | 중간 | 접은 그래프 경계 핀이 사용자 타입을 `user#<번호>`로 저장해 등록 순서가 바뀌면 다른 타입이 됨 | NodeGraph에 저장 이름 hook `PinTypeStoredName`·`FindPinTypeByStoredName`(개정 32). Plume은 등록 이름과 `static ` 앞머리(6.11.1절). 시험 `PlumeSchema_PinTypeStoredNames` |
| 6 | 중간 | 목록 핀(`Plume.Call` 등)의 parameterMap 핀에 값 편집이 열림 | 모든 parameterMap 핀 `Hidden`. 시험 |
| 7 | 중간 | 입력 노드에 UE `Default` 입력 핀이 없음 | UE 조건(선택·노출·`Parameter`·객체 아님·단독 스크립트 그래프)으로 만든다(6.11.3절 표). 시험 `PlumeSchema_PinsInputDefault` |
| 8 | 낮음 | 스펙·주석 불일치: Output 주석, WriteEvent 기본 참, genericNumeric → 정적 int 입력, caseCount 범위 | 주석과 6.11.2·6.11.3절 정정 |
| 9 | 낮음 | 순환 검사 실패를 `Cycle`로 보고함 | 사유 `CycleCheckFailed`와 문구 |
| 10 | 낮음 | 목록 핀에 `wildcard` 타입이 들어감 | `InvalidArgument`. 시험 |
| 11 | 낮음 | MapGet 기본값 핀 판정이 `ReadOnly`만 봄 | 노드 종류도 본다(6.11.2절 1) |
| 12 | 낮음 | 연산 이름 겹침 시험이 표본만 봄, 표 헤더의 시험 참조·빈 줄 | 전체 정렬 비교 시험, 헤더·빈 줄 정리 |
| 13 | 낮음 | UE 핀 이름 차이·이벤트 출력 삭제·찬 입력 변환·MapGet 키 겹침이 기록되지 않음 | PUD52·6.11절 |
| 14 | 낮음 | 등록 도중 실패 되돌리기 시험 없음 | 등록은 NodeGraph 등록부 실패를 주입할 자리가 없어 시험하지 않는다. 두 번 등록·해제 뒤 재등록으로 되돌리기 경로를 본다 |

## 24.6 PU4a 구현 리뷰

리뷰어 하나(구현을 모르는 서브에이전트)가 `PlumeCompiler` IR·VM 백엔드 코드와 시험을 6.12절 스펙과 PlumeVm 조립기·검증기(`PlumeVmProgram.cpp` CodeVerifier·Load)·kernel에 대조했다. register 배정(산 값, `Project` 제외, 끝나는 입력 재사용, 외부 출력, 버림 word, uniform fixup 자리)은 맞다고 확인했고, 조립기가 통과시킨 IR이 검증기에 거부되거나 조용히 잘리는 경로 넷과 문서·시험 빈틈을 찾았다. 모두 반영했다(개정 7).

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 1 | 높음 | 외부 함수·scope 이름(빈 이름·UTF-8 아님)과 외부 함수 flags 검사가 없어 올바른 IR이 `Load`에서 `BadExternal`·`BadStatScope`로 거부됨. 65535 byte를 넘는 이름은 로그 없이 실패 | 조립기 선언 검사(6.12.1절): 빈·UTF-8 아님·알 수 없는 flag bit는 `InvalidArgument`, `PlumeIrMaxNameBytes` 초과는 `CapacityExceeded`. 시험 `PlumeCompiler_BuilderRejectsDeclarations`(상한 자체·RequiresSerial 양성 포함) |
| 2 | 중간 | code word 상한(2^20) 검사가 없어 백엔드가 "성공"한 바이트코드가 `Load`에서 거부됨 | 백엔드가 word 수(opcode·`done` 포함)를 세어 넘으면 `CapacityExceeded`와 Error 로그(6.12.2절 5). 시험 `PlumeCompiler_BackendCodeWordLimit`(정확히 2^20 양성과 하나 넘음) |
| 3 | 중간 | uniform 수·번호가 uint16 cast로 조용히 잘리고 0x3FFF 이상은 로그 없이 실패 | 조립기 `PlumeIrMaxUniforms`(VM 조립기 `PlumeVmBuilderMaxUniforms`) 상한. 프로그램 상수는 `PlumeVmBuilderMaxLiterals` 검사와 Error 로그, 두 상한 합이 `PlumeVmMaxConstants` 안임은 정적 단언. 두 VM 조립기 상한을 공개 상수로(7.9절). 시험 `PlumeCompiler_BackendLiteralLimit` |
| 4 | 중간 | 상수 표 할당 실패를 버려 같은 bit가 다른 slot을 받고 `literalCount`가 실제와 달라짐 | `LiteralWord`가 `Result`로 `OutOfMemory`를 전파한다 |
| 5 | 중간 | 시험: 계산 연산마다 양성이 표본뿐, `mul %x %x` 끝남 경로·상수 fixup 자리 실행·half 입출력 실행·선언 음성이 없음 | `PlumeCompiler_ComputeOpsAll`(모든 계산 연산 결과 형·`Load`, select 셋), `BackendRepeatedDyingOperand`, `BackendConstantOperandSites`, `BackendHalfComponents`, 선언 음성 시험 |
| 6 | 낮음 | 스펙과 코드 불일치: 사슬 register 2개(코드는 1), `CompilePlumeIrToVm(script, out)`, IR 글 꼴 일부(`call`·`acquireid`·`input.noadvance`·`execindex`·`enter`·`exit`)가 스펙에 없음 | 6.12.1–6.12.3절 정정 |
| 7 | 낮음 | IR 글 이름을 escape 없이 써 다른 이름이 같은 글이 될 수 있고, NaN payload가 모두 `nan` | `"`·`\`는 `\` 앞붙임, 제어 byte는 `\xHH`, NaN은 `nan 0x…` bit. 시험 `PlumeCompiler_IrTextEscapesAndNan` |
| 8 | 낮음 | 여러 출력 임시 register 배열이 `AcquireId` 출력 수(2)인데 외부 호출에도 넘김 | 임시 register는 멤버 배열, 외부 호출은 버림 word만 쓴다 |
| 9 | 낮음 | 같은 뜻의 상수 둘(`AcquireIdOutputs`), 형 표 입력 칸 `[3]` | 공개 상수 `PlumeIrAcquireIdOutputCount`·`PlumeIrMaxComputeInputs`·`PlumeIrMaxExternalArity` |
| 10 | 낮음 | 입력·출력·`Project` 합치기와 상수·`Project` 찾기가 선형 탐색(큰 스크립트에서 O(n²)) | 조립기·백엔드 모두 hash 색인 |
| 11 | 낮음 | 거부 로그가 선언·Finish 단계 오류도 "명령 번호"로 찍음, 형식 칸 초과가 register 초과와 구별되지 않음 | "그때까지 쌓은 명령 수"로 문구를 바꾸고 칸마다 다른 로그 |
| 12 | 낮음 | 공개 API 주석: 조립기 수명·메서드별 오류, flags 허용값, 사용 예 없는 헤더, IR 글 예시의 정의 안 된 값 | 주석 보강 |
| 13 | 낮음 | 클래스당 파일: `PlumeCompiledVmScript` 생성자·`PlumeIrTypeName`이 다른 파일 | `PlumeCompiledVmScript.cpp`·`PlumeIrType.cpp`로 옮김 |
| 14 | 낮음 | 성분 형 범위 검사 없이 배열 색인 | 범위 밖은 `InvalidArgument`. 시험 |
| 15 | 낮음 | 시험이 Error 로그를 확인하지 않음, register 상한 경계 양성 없음 | 조립기 거부·register·상수·code word 로그 수 확인(시험 로그 포착), 동시에 산 값 4096개 양성 |

## 24.7 PU4b1 구현 리뷰

리뷰어 하나(구현을 모르는 서브에이전트)가 `PlumeCompiler` 그래프 앞단(번역기·컴파일 입구·메시지)과 시험, Plume 엔진 표·PlumeSchema 값 코드를 6.12.4절 스펙과 UE 5.8 번역기(`NiagaraHlslTranslator.cpp`·`NiagaraGraphDigest.cpp`·`NiagaraEditorCommon.cpp`·`NiagaraTypes.cpp`)와 대조했다. 지적은 UE 코드로 다시 확인한 뒤 반영했다.

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 1 | 높음 | `Select`가 맞는 경우가 없으면 마지막 경우를 고르고 static 선택자·조건이면 `Select`·`If`가 컴파일 때 골라 다른 쪽을 낮추지 않음 — UE는 첫 경우가 기본이고 모든 경우를 번역한다 | 첫 경우 기본·뒤 경우가 덮는 사슬, `Select`·`If`는 모든 경우를 낮춤(고르는 것은 StaticSwitch·사용·대상 선택만). 시험 |
| 2 | 높음 | 핀 타입 바꿈이 성분 형이 같을 때만 넘겨 schema가 받는 int → float·color ↔ vec4 연결이 `TypeMismatch`로 실패 | `PlumeGraphSchema::Assignable`로 판정하고 성분마다 변환, 대입 불가는 새 code `IncompatiblePinType`(PUD58). 시험 |
| 3 | 중간 | 조용한 실패 경로: `SelectValues` 성분 수 불일치, 분기 `genericNumeric` 출력, StaticSwitch `Selector` 핀 없음, `Convert` 연결 원소 읽기 실패, `DataInstance.Alive` int 쓰기가 메시지 없이 무효 값·통과 | 각각 `IncompatibleOperandTypes`·`UnresolvedNumeric`(If·StaticSwitch는 UE Largest 해석)·`InvalidNodeProperties`·`TypeMismatch`. 시험 |
| 4 | 중간 | 위치 입력 검사가 오류로 컴파일을 멈춤(UE는 Warning), `Mul`의 위치 검사 없음 | code가 수준을 정함(PUD57), `AddPositions`·`SubtractPositions`·`PositionOperand`(UE 문구) Warning, `Mul`은 `NoPositionTypeCheck`. 시험 |
| 5 | 중간 | StaticSwitch 범위 밖이 오류(UE는 clamp), enum의 UE 숨긴 값(`Disabled`)이 경우에 들어감 | clamp와 `StaticSwitchOutOfRange` Warning, enum은 값으로 찾음(PUD56), `PlumeEnumValue.hidden`(UE `UMETA(Hidden)`) — 등록 정의 비교·schema 경우 핀·번역기가 숨긴 값을 뺀다. 시험 |
| 6 | 중간 | `Scalar` 규칙의 float 판정에 half가 들고 vec·color·position·quat이 빠짐, 못 정한 경우가 Largest | UE `FloatStructs`, 못 정하면 정렬 앞 |
| 7 | 중간 | static 입력만인 `Add`·`Subtract`·`Mul`이 static 값을 내지 않아 StaticSwitch 선택자로 쓸 수 없음 | 컴파일 때 접기(UE `StaticVariableResolveFunction`). 시험 |
| 8 | 중간 | 같은 결함을 두 번 알림: `Select` 결과 `TypeMismatch`, 결함 근원 뒤 `UnresolvedConversion`, 읽을 수 없는 핀 값 뒤 크기 오류 | 근원이 결함이면 다시 알리지 않음. 시험(메시지 하나) |
| 9 | 낮음 | 생성 단계에서 `Particles.ID`·`UniqueID` 속성 커밋이 기본값 0을 씀 | 합성(PU4e) 전에는 `UnsupportedFeature`. 시험 |
| 10 | 낮음 | 조립기·백엔드 한도 초과가 `InternalError`(컴파일러 결함)로 보임 | `ScriptTooLarge`(데이터셋 성분 65535 초과 포함) |
| 11 | 낮음 | 출력 노드 `role`과 요청 `role`이 달라도 컴파일함 | `OutputNodeMissing`. 시험 |
| 12 | 낮음 | 엔진 타입 `PlumeEmitterId` 성분 이름 `id` — UE 속성 이름은 `ID`(PUD55 성분 이름 규칙) | `ID` |
| 13 | 낮음 | 스펙: `Convert` bool ↔ int 설명(mask 그대로)이 코드(`i2b`·`b2i`)와 다름, 6.12.1 `Input` 행 "형 인자", 분기 일반 수치·static 연산 접기·`If`·`Select` 전체 낮추기가 없음 | 6.12.1·6.12.4절 정정 |
| 14 | 낮음 | 코드 규칙: 번역기 내부 struct 일곱이 한 머리에, 이름 없는 상수(`3`·`2`·`2 * outputs`), 비시험 cpp의 `using` 선언, 컴파일 입구 스레드 주석(엔진 상수 표가 전역 등록표에 쓴다) | struct마다 머리(`PlumeFront*.h`), 이름 있는 상수, 한정 이름, 주석 정정 |
| 15 | 낮음 | 시험 빈칸: 동적 정수 `Select`·enum 선택자, static 조건 `If`, `Convert` 거부, `inputParameter` 없음·노드 기본값 선택자, 값이 띄엄띄엄한 enum, 속성 타입 충돌 읽기·쓰기, 같은 이름 요청 속성, 비활성 재경유·통과 입력 없는 비활성 맵, int → float 직접 연결, 엔진 상수 전체 순서 | 시험 추가(`PlumeScriptBranchTests.cpp` 등 — 6.12.6절) |

## 24.8 PU4b2 구현 리뷰

리뷰어 하나(구현을 모르는 서브에이전트)가 연산 낮추기(번역기 `PlumeScriptTranslatorOps.cpp`·낮추기 표 `PlumeOpLowering`·위치 규칙·시험)를 6.12.5절 스펙과 UE 5.8(`NiagaraEditorCommon.cpp` 식 글·static 접기·위치 검사·Custom, `NiagaraEmitterInstanceShader.usf` rand3·rand4·hash·ModuloPrecise·Modulo, `GetNumericOutputType`)과 대조했다. 상수·식 순서·rand·hash·행렬 규약·위치 규칙 60개·접기 20개·수치 제한은 UE와 같았다. 지적은 UE 코드로 다시 확인한 뒤 반영했다.

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 1 | 중상 | `FModFast`의 int 입력이 `i2f → fmod → f2i`라 UE `int Modulo(x, y) = x − y × (x / y)`와 다름(`FModFast(7, 0)` UE 7·Plume 0, 2²⁴ + 1 반올림) | 정수 판을 FMod와 같은 `Modulo` 꼴로. 6.12.5절 표 정정, 시험 |
| 2 | 중 | static bool 표현이 섞임(저장 byte·핀 기본값 −1, 접기·요청 값 1) — `LogicEq` 등의 접기 비교가 틀림 | `MakeStatic`이 bool을 0·1로 맞춤(UE `GetValue<bool>`). 시험(−1 기본값과 `CmpLT` 접기 결과의 `LogicEq`) |
| 3 | 중 | SeededRand int 두 판 시험이 `[0, X]`·`[0, X)`를 가리지 못함(X = 10에서 둘 다 0) | X = 25(두 판 값이 갈림)와 다름 확인 |
| 4 | 하 | 시험 판별력: `INT32_MIN / −1`·enum 출력 접기 없음, `MatrixMultiply` 값이 정확해 접는 방향을 못 가림, Custom 출력 타입은 position이 정렬 뒤라 Subtract p > 1만 Largest와 갈림 | 접기 끝값·enum 접기 시험, 반올림이 생기는 행렬 값과 오른쪽 접기와 다름 확인. Custom은 구현 결함이 아님(UE 규칙이 같은 결과) |
| 5 | 하 | 낡은 주석(`Row`·`SeededRandom`), 이름 없는 상수(`OpRand` 배열 4, MultiplyAdd 위치 수), TWO_PI 두 곳, 접기 대상을 연산 이름 문자열 20개로 고름, 메모리 부족 때 가짜 메시지 | 주석 정정, `PlumeOpRandLanes`·`OpsMultiplyAddMaxPositions`, 2π는 낮추기 항목 `constant`, 접기 종류 칸 `PlumeOpFold`(시험이 `supportsStaticResolution`과 대조), `Components` 할당 실패 뒤 메시지 없이 끝냄 |

## 24.9 개정 10 PU4c 설계 리뷰

리뷰어 하나가 6.12.7·6.12.8절을 UE 5.8 코드와 대조했다(15건). 모두 반영했다.

| # | 수준 | 지적 | 반영 |
|---|---|---|---|
| 1 | 높음 | 호출 입력 대응이 UE와 다름(핀 없음은 조용한 대체, 연결 없는 핀 값이 본문 0·시험 피호출 기본값으로 갈림) | UE 대응: 핀 없음 `CallInterfaceMismatch`(UE stale 문구), 연결 없는 required는 호출 핀 저장 값 → 없으면 피호출 기본값(PUD65), optional은 피호출 기본값. 시험 셋 |
| 2 | 높음 | `RapidIterationParameter` usage 깊이 규칙이 UE와 반대 | 호출 틀 안이면 `RapidIterationFunctionParameter`, 단계 틀에서 Input 이름 그대로. `RapidIterationNotTopLevel` 없앰 |
| 3 | 높음 | MapGet 기본값 핀은 연결 불가인데 기본값 틀·`Begin Defaults`가 그 연결에 기댐 | 기본값 틀·`Begin Defaults`·`DefaultMapSource`를 PUO10(스크립트 변수 기본값 모드 Custom)으로 옮김 |
| 4 | 중간 | 떨어진 기본값·즉시 상수를 맵에 기록하지 않음 | 암시 쓰기 표(PUD62), uniform 기본값은 처음 읽은 값 |
| 5 | 중간 | 순환·폭주 장치 | 기본값 틀 없앰, `CallCycle` 키는 문서 주소, 노드 상태 상한 `ScriptTooLarge` |
| 6 | 중간 | 굽기 대체가 편집기와 다르고 타입 다름 처리 | 이름·타입으로 찾고 없으면 기본값 → 0(UE), `RapidIterationNotFound` 없앰 |
| 7 | 중간 | 깊이 = 1이 UE(≤ 1)와 다름, 빈 이미터 이름 꼴 | 깊이 ≤ 1, 빈 `emitterName`은 별칭 뒤 이름 그대로, `Emitter.` 치환은 PU4e |
| 8 | 중간 | `Begin Defaults`와 parameterMap Input 규칙 순서 | 6.12.4절 `Plume.Input`은 usage 먼저 |
| 9 | 중간 | uniform `defaultValue`가 결과 정의에 없음 | 6.12.4절 결과 정의에 더함 |
| 10 | 중간 | position 값 byte 크기 | 컴파일 입력은 float3 12 byte, 자산 double은 부르는 쪽이 바꿈, 크기 다르면 `InvalidPinValue` |
| 11 | 중간 | Assignment 기본값 뜻·별칭 | `PlumeAssignmentDefault{value, binding}`(PUD64), binding은 같은 타입 엔진 상수, Assignment 별칭 다음 `StackContext` 치환, 별칭 규칙 적용 순서 |
| 12 | 중간 | 호출 `name` 검증 없음 | 빈 값·`.`·예약 이름공간·같은 틀 겹침 `InvalidNodeProperties` |
| 13 | 중간 | 시험 목록 빠짐 | 6.12.8절에 더함(양성·음성 나눔) |
| 14 | 중간 | 캐시 키에 `emitterName`·`rapidIteration` 빠짐 | 6.8절 키에 더함 |
| 15 | 낮음 | 비활성 검사 순서, CallID 순서, static 전달·debugState, 문구 | 비활성 먼저(낮추지 않음), PUD63에 순서·감김, PUD66(연결로 전달), debugState 상속은 PU19 디버그, `CallInterfaceMismatch`는 UE stale 문구, 깊이 2 static 읽기, 5.4절 이름 꼴 문장 |

## 24.10 PU4c1 구현 리뷰

설계 리뷰(24.9절)를 맡은 리뷰어가 호출 인라인(`PlumeScriptTranslatorCalls.cpp`·틀·별칭·떨어진 값 기록·호출 시험)을 6.12.7·6.12.8절과 UE 5.8(`NiagaraHlslTranslator.cpp` 기본값 기록·`SwitchPinFoundForSetPin`, `NiagaraGraphDigest.cpp` 호출 입력 대응·static switch, `NiagaraCommon.cpp` `AliasStandardParameter`)과 대조했다. 호출 입력 대응, 피호출 StaticSwitch 값, 비활성 호출, 순환 키, static 직접 설정, 틀 사이 노드 번호, 재할당 뒤 참조는 맞았다.

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 1 | 중 | 생성 단계 커밋이 떨어진 값 기록을 보지 않아, 기본값 핀으로 읽기만 한 속성이 읽기와 출력에서 다른 값(UE는 기록한 값을 출력) | 커밋이 기록 값을 먼저 쓰고 없으면 기본값 표. 6.12.4절 출력 커밋 문장 정정, 시험(`ScriptCallSpawnCommitsImplicit`) |
| 2 | 중 | 틀을 열 때 노드 표를 정확 크기로 예약해 인라인이 제곱 비용 | `TryEnsureCapacity`(기하 성장) |
| 3 | 중 | 맵 입력을 받는 피호출을 맵 핀 없이 부르면 조용히 빈 맵 | 호출에 맵 입력 핀이 없거나 맵이 아니면 `CallInterfaceMismatch`(핀 `Source`), 시험 |
| 4 | 중 | 속성을 읽지 못한 피호출 Output 노드를 메시지 없이 건너뜀 | 그 노드에 `InvalidNodeProperties`를 남기고 호출 실패 |
| 5 | 중 | 6.12.8절 시험 목록 빠짐(피호출 Default 핀, 깊이 2 static 읽기, 빈 Guid, Assignment 이름 겹침, static 표지만 다른 핀, 모듈의 맵 아닌 출력, 기록과 다른 타입 읽기, null 문서), 같은 byte 시험이 bytecode만 비교 | 시험 7개 더함·2개 보강, 같은 byte 시험은 `uniforms`·`particleLayout`도 비교 |
| 6 | 낮음 | 상한 상수 이름이 스펙과 다름, `ScriptTooLarge` 대상 글자가 그대로 | `PlumeTranslatorMaxNodeStates`, 대상은 이름 있는 상수 |
| 7 | 낮음 | `ScriptNotFound` 문구가 UE 원문 뒤에 호출 이름을 붙임 | 스펙에 "UE 문구 + 호출 이름"으로 적음(어느 호출인지 보이게) |
| 8 | 낮음 | 깊이 1의 즉시 상수 후보 아닌 static 읽기가 스펙에 없음 | "호출 틀(깊이 1 이상)의 후보 아닌 읽기는 기본값"으로 정정 |
| 9 | 낮음 | 별칭 규칙의 UE 차이(둘째 `Module` 재치환, 비교 대소문자)가 결정으로 없음 | PUD67 |
| 10 | 낮음 | 호출 이름 검사가 다시 들어올 때마다 그래프를 훑음 | 노드 상태 `nameChecked`로 한 번만 |
| 11 | 낮음 | `CallCycle` 주석이 자기 호출만 말함 | 상호 재귀 포함으로 정정 |
| 12 | 참고 | Assignment `defaults` 형이 아직 `PlumeStoredParameter` | PU4c2에서 `PlumeAssignmentDefault`로(PUD64) |

## 24.11 PU4c2 구현 리뷰

같은 리뷰어가 즉시 상수·`Plume.Assignment`·번역기 상수(`PlumeScriptTranslatorRapid.cpp`, MapGet·Input 갈래, uniform 기본값, Core `Fnv1a32`, 즉시 상수 시험)를 6.12.7·6.12.8절과 UE 5.8(`NiagaraHlslTranslator.cpp` `HandleParameterRead`·`GetRapidIterationParameter`·`GetUniqueCallerID`, `NiagaraNodeAssignment.cpp` 생성 그래프, `NiagaraParameterMapHistory.cpp` 별칭)과 대조했다. 후보 조건, 이름 꼴, 굽기 순서, CallID 기준, 떨어진 값 기록 연결은 맞았다.

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 1 | 중 | Assignment가 static 직접 설정 검사를 해, static 대상의 override 쓰기가 `StaticSwitchSetDirectly` 오류 | Assignment에서 검사를 뺌(StaticSwitch 핀이 없고 override는 정상 경로). 6.12.7절 정정, 시험(`ScriptAssignmentStatic` override) |
| 2 | 중 | 시험 빠짐: static `RapidIterationParameter` Input, static int CallID, Assignment static 대상·굽기, 기본값 핀 연결 읽기, 같은 이름 다른 타입 Input, 처음 읽은 기본값, static 대상 binding | 시험 3개 더함(`ScriptRapidFirstDefault`·`ScriptRapidStaticInputUsage`·`ScriptAssignmentStatic`)·4개 보강, static 대상 binding 거부를 스펙·`PlumeAssignmentDefault` 주석에 적음 |
| 3 | 낮음 | 즉시 상수 uniform 길에서도 기본값 상수를 만들어 IR에 죽은 상수가 남음 | 기본값은 byte로 넘기고 굽기 때만 상수로(MapGet·Input·Assignment), byte 길이 검사는 `RapidConstant`에서 `InvalidPinValue`. golden에서 죽은 상수 지움 |
| 4 | 낮음 | `Module.` Assignment 대상이 자기 별칭 입력에 씀 | `InvalidNodeProperties`(대소문자 무시), 스펙·시험 |
| 5 | 낮음 | 이름 마디 상수가 호출·즉시 상수 파일에 따로 있음 | 모듈 안 헤더 `PlumeTranslatorNames.h`로 모음 |
| 6 | 낮음 | `RapidIterationType` 문구가 UE의 타입 이름 `{1}`을 뺌 | 메시지 subject가 하나라 뺀다고 6.12.7절에 적음 |

## 24.12 개정 11 PU4d 설계 리뷰

리뷰어 하나가 6.12.9·6.12.10절과 PUD68–PUD76을 6.12.1–6.12.7절, 7장, 연산 낮추기 표(`PlumeOpLowering.cpp`), 작업 트리 조립기 합치기, UE 5.8(`NiagaraHlslTranslator.cpp`·`NiagaraNodeCustomHlsl.cpp`·`NiagaraParameterMapHistory.cpp`·`NiagaraAttributeTrimmer.cpp`·`NiagaraEmitterInstanceShader.usf`)과 대조했다. 메시지 code 수(59)·단계 표·`mul` 방향은 맞았다. 빠진 시험(상수 계산 조건 select, 별칭 대상 경계 승격, 맵 출력만·맵 입력 여럿, 생성 `Previous` 중간 읽기, 원본 없는 렌더러 `Previous`, 초기값 없는 지역, 식 안 `++`, 키워드 이름 핀)은 6.12.10절에 더했다.

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 1 | 높음 | `sin`류를 `Period` 핀이 있는 `Numeric::Sine` 등에 대응(`sin(2πx)`) | 라디안 판(`Sine(Radians)`·`ArcTangent2(Radians)` 등)으로, HLSL 뜻 golden |
| 2 | 높음 | `step`을 입력 하나인 `Numeric::Step`에 대응 | VM `step(y, x)`로 바로 낮춤 |
| 3 | 높음 | HLSL bool 변환을 `a > 0`인 `i2b`·`f2b`로 낮춤 | `cmpneq(a, 0)`·`cmpneqi(a, 0)`, 그래프 핀 변환과 다름을 PUD76에 |
| 4 | 높음 | 정수 `%`를 없는 VM 연산 `modi`로 낮춤 | `subi(a, muli(b, divi(a, b)))` |
| 5 | 높음 | 난수 site가 code word 자리라 최적화가 난수 값을 바꿔 bit 비교 기준이 성립하지 않음 | PUD77: 난수 값은 컴파일 결과에 묶임, bit 비교는 난수 없는 스크립트만, `optimize`는 컴파일 키에 |
| 6 | 중간 | 조건이 상수 `Compute`인 select는 1단계 분류에서 별칭이 되지 않음 | 바퀴 되풀이(접은 다음 바퀴에 별칭)로 명시, 시험 |
| 7 | 중간 | 경계 아닌 안쪽 상수가 다시 짓기에서 남고 `stats` 칸이 섞임 | 상수는 쓰는 곳에서만 내고 안쪽 상수는 내지 않음, `stats` 다섯 칸 |
| 8 | 높음 | 식 꼴을 동적 입력 틀 안인지로 판정해 스택 식 입력이 모두 `CodeSyntax`가 됨, 출력 수 검사가 UE와 다름 | 노드 속성 `expression` 표지로 판정, 출력 핀 전체 수 1 |
| 9 | 중간 | PUD71 근거 "UE 생성 중간 읽기 미정"이 틀림(`Initial`은 UE가 그 자리에서 씀) | PUD71을 `Initial` = UE, `Previous` = 차이로 |
| 10 | 중간 | `rand`류가 UE Custom HLSL에서 바로 쓰이는데 표에서 뺌 | `rand`·`rand_float`·`rand_int`·seed `rand`·`hash`·`hash_float` 줄 |
| 11 | 중간 | 식 안 `++`·`--`가 부수 효과를 만들어 단락 평가 없음·삼항 규칙이 깨짐 | 문장에서만 받고 식 안은 `CodeUnsupported`(PUD74) |
| 12 | 중간 | 맵 읽기 타입 근원이 셋뿐이라 uniform·다른 MapGet 읽기 이름이 `CodeUnknownParameterType`, 낮추는 순서에 좌우 | 모으기 번역 읽기 타입·uniform 표·수식 원본 타입을 근원에 더함 |
| 13 | 중간 | 모르는 이름에서 swizzle·맵 이름 가르기가 정해지지 않음 | 가르기 규칙(전체 이름 → swizzle 꼴 + 벡터 앞부분 → 전체 이름), 모르는 이름 swizzle 쓰기 오류 |
| 14 | 중간 | 맵 출력만 있는 노드·맵 핀 여럿·출력 핀 이름 꼴이 빔, PUD75 분류가 틀림 | 세 경우를 정하고 PUD75를 차이로(코드 쓰기도 속성을 만든다) |
| 15 | 중간 | 수식 읽기의 원본 의존이 결과에 없고, 원본 없는 렌더러 `Previous`가 오류가 됨 | `attributesRead`에 원본도, 합성은 원본이 있을 때만 `Previous`를 더함 |
| 16 | 중간 | 코드 시험이 그래프 Op와의 비교뿐이라 대응 연산 오류를 못 잡음 | HLSL 뜻 golden 따로, 벡터 비교는 `all()` |
| 17 | 낮음 | 초기값 없는 지역 값이 정해지지 않음 | 0(PUD73) |
| 18 | 낮음 | 상수 index의 "상수" 정의와 PUD68 예외가 없음 | `for`의 상수 정수 식 정의를 index에도, PUD68은 IR 접기로 한정 |
| 19 | 낮음 | 실행 조건 `if` 안 static 맵 이름 규칙 없음 | `StaticNotResolved` |
| 20 | 낮음 | `float3x3`·`asint`·`asfloat` 빠짐, `sign` 결과 타입이 HLSL과 다름 | `asint`·`asfloat` 추가, `float3x3`은 `CodeUnsupported`, `sign`은 int 결과 |
| 21 | 낮음 | 조립기 합치기는 늘 켜져 기존 golden이 바뀔 수 있는데 계획에 없음, 캐시 키에 `optimize` 없음 | golden 재생성 명시, 6.8절 컴파일 키에 `optimize` |
| 22 | 낮음 | 메시지 중복 제거 키에 줄·열이 없음 | 키에 `line`·`column` |
| 23 | 낮음 | 수식어 자리 제한이 PUD로 없고 이벤트 생성 처리 연기 기록이 없음 | PUD78, 이벤트 단계(PU5)로 연기 기록 |
| 24 | 낮음 | `\r\n`·단독 `\r` 줄 세기, `-2147483648`, 범위 밖 swizzle code가 빔 | 줄 끝 규칙, `-` 뒤 `2147483648` 허용, 범위 밖 `CodeTypeMismatch` |

## 24.13 PU4d1 구현 리뷰

같은 리뷰어가 조립기 공통식(`PlumeIrBuilder`), `OptimizePlumeIr`(`PlumeIrOptimize.cpp`), 컴파일러 연결(`optimize`·`optimizeStats`), 최적화 시험과 그래프 시험 교차 비교(`ScriptDoc::Compile`이 `optimize` 거짓으로도 컴파일해 실행 bit 비교)를 6.12.9·6.12.10절과 대조했다. 분류·경계·다시 짓기, 되풀이 종료, stats, 65535 분할과 slot, mask 아닌 Bool, 합치기 hash는 맞았다.

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 1 | 중간 | 접은 경계 값이 모두 서로 다른 리터럴이 되어 VM 리터럴 한도를 넘으면 `optimize` 거짓으로는 되는 스크립트가 `ScriptTooLarge` | PUD79: 원 `Constant` bit를 먼저 세고 명령 순서로 받아들이다가 넘으면 그 경계 값과 사슬을 계산으로 남김(`unfoldedValues`), 시험(결과가 한도 안·실행 값 같음) |
| 2 | 낮음 | 상수 조건 → 섞인 select → 다음 조건 사슬의 깊이만큼 IR 전체를 다시 짓고 VM을 실행 | 같은 명령 배열에서 분류·경계·접기를 고정점까지 되풀이하고 다시 짓기는 한 번 |
| 3 | 중간(시험) | 다시 짓기가 모든 명령 종류를 보존하는지 보는 시험 없음 | `OptimizeKeepsAllKinds`: 선언·uniform·noAdvance·bool 입력·외부 호출·ID·scope, 상수 계산을 받는 외부 호출 입력·남김 mask, 외부 함수·ID 표를 묶어 실행 비교 |
| 4 | 낮음(시험) | 접은 bit = SIMD 실행 bit가 확인되지 않음, NaN이 quiet 하나 | 원 스크립트를 Scalar·Four·Eight(지원 폭)로 8행 실행해 비교, signaling NaN·−∞·비정규 묶음 추가(상수는 bit로) |
| 5 | 낮음 | 접은 float을 float 배열로 읽어 NaN payload가 ABI에 기댐 | uint32 저장소로 받아 bit 그대로 읽음 |
| 6 | 낮음(시험) | 컴파일러 경로의 최적화 거부(`ScriptTooLarge`·`InternalError`) 시험 없음 | 반영하지 않음: 접기 IR은 원 스크립트의 부분이라 거부는 원 스크립트도 같은 한도를 넘을 때뿐이고(register 4096개 동시 생존 그래프), 리터럴은 PUD79로 넘지 않는다. 코드 대응(`CompilerFailureCode`)은 조립기·백엔드 경로와 같은 함수이고 `ScriptTooLarge` 시험이 있다. `OptimizePlumeIr`의 거부는 `OptimizeFoldRejected`가 본다 |
| 7 | 낮음(시험) | 나눠 실행이 Float만, Bool 경계 값을 `AcquireIndex`가 쓰는 경우 없음 | Float·Int 사슬을 번갈아 두어 섞인 분할, 남김 mask 경계는 3번 시험 |
| 8 | 낮음 | 바뀐 것이 없어도 마지막 바퀴에 다시 짓기 | 2번 구조로 다시 짓기는 늘 한 번 |
| 9 | 낮음 | `droppedValues`가 원래 죽은 상수 계산도 셈 | 스펙·주석을 "안쪽과 원래 쓰이지 않던 상수 계산"으로 |
| 10 | 낮음 | 접기 프로그램 거부 로그에 사유 없음 | load error 값과 code word 자리를 로그에 |
| 11 | 낮음 | 조립기 주석 절 번호 7.4절 | 7.13절 |

## 24.14 PU4d2 구현 리뷰

같은 리뷰어가 수식 속성 번역(`PlumeScriptTranslatorModifiers.cpp`, 맵 읽기·쓰기·커밋 연결)과 시험을 6.12.9절 PU4d2·UE `HandlePreviousValuesForSpawn`·`BuildMissingDefaults`·`GetSourceForInitialValue`와 대조했다. 생성 커밋 값 순서, 갱신 `Previous`·`Initial` 값, 타입 검사 순서, 두 번 번역의 layout 모으기, 메시지 중복 막기, 수식어 위치·대소문자는 맞았다.

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 1 | 높음 | Input 노드 `Attribute` 용도 읽기가 수식 처리를 거치지 않아 수식 이름을 보통 속성으로 조용히 읽음(생성 0, 갱신은 수식 열 자체) | `ReadAttribute` 머리에서 수식을 갈라 `ReadModified`로(head 없음), 시험 `ScriptModifierInputAttribute` |
| 2 | 중간 | 생성 단계 수식 읽기가 읽는 핀의 기본값 입력을 버림 | `ReadModified`가 기본값 입력을 원본 읽기에 넘김, 스펙에 원본 기록(PUD62)과 UE 차이를 적음, 시험 `ScriptModifierSpawnDefaultPin`(뒤 원본 읽기·커밋이 같은 값) |
| 3 | 중간 | `attributes`로만 받은 수식 속성이 커밋되지만 `attributesWritten`에 없음 | `CommitModified`가 값을 내면 `NoteCommitted`(갱신 `Initial` 통과는 넣지 않음 — 스펙에 적음), 두 시험이 `attributesWritten`을 봄 |
| 4 | 낮음 | 원본 타입을 모를 때 layout의 수식 속성 타입과 읽는 타입을 견주지 않음 | 읽기에서 수식 속성 자체 타입도 비교, 시험 `ScriptModifierOwnType` |
| 5 | 낮음 | 커밋 경로에 이중 수식·생성 단계 id 원본 검사가 없어 0으로 커밋 | `ModifierSourceUnsupported`를 읽기·커밋이 같이 씀(한 번만 알림), id 이름 상수를 `PlumeTranslatorNames.h`로, 시험 `ScriptModifierCommitUnsupported` |
| 6 | 낮음(시험) | 원본이 이 스크립트 쓰기로만 layout에 들어오는 `Previous`, `StackContext.Previous.X` 별칭, `Initial.Position` 생성 기본값 시험 없음 | `ScriptModifierSourceWrittenHere`, `ScriptCallAliasNamespaces`에 `StackContext.Previous.Age`, `ScriptModifierSpawnPosition` |

## 24.15 PU4d3 구현 리뷰

같은 리뷰어가 Plume 코드 어휘기·파서·나무 글(`PlumeCodeLexer.cpp`·`PlumeCodeParser.cpp`·`PlumeCodeTreeText.cpp`)과 시험을 6.12.9절 PU4d3·HLSL(DXC) 문법과 대조했다. 연산자 우선순위·결합, 위치(줄 끝 세 꼴·코드 포인트 열), 수 꼴·16진 경계·`-2147483648`, 처음 오류 하나 규칙, 나무 글 꼴은 맞았다.

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 1 | 높음 | 함수 정의(`float f(float x) { … }`)가 선언으로 읽혀 `(`에서 `CodeSyntax` — 받지 않는 꼴인데 문법 오류로 보임 | 선언 이름 뒤 `(`·`[`는 `CodeUnsupported`(subject 그 기호), 시험 |
| 2 | 높음 | 몸 꼴을 낱말로만 판정해 `expression` 표지(PU4d4)와 어긋날 때 오류가 표지 쪽을 따르지 않음 | `ParsePlumeCode`에 `PlumeCodeForm`(`Auto`·`Body`·`Expression`) 인자, `tree.form`, PU4d4는 표지로 꼴을 정해 넘김(6.12.9절), 시험 `CodeForms` |
| 3 | 중간 | 받지 않는 낱말 표가 좁음(`_t` 타입·`unsigned`·리소스 타입·수식어 다수 빠짐), 실수 접미사 `l`·`L`이 조용히 float | 숫자 타입 바탕 표(`_t` 꼴 포함)·낱말 표·머리 표(`Texture`·`RWTexture`·`RasterizerOrdered`)로 넓힘, 실수 `l`·`L`은 `CodeUnsupported`, 시험이 표의 낱말마다 확인 |
| 4 | 중간 | `a++ + 1;`·`float3(1, 2, 3);`·쉼표 연산자가 `;` 없음 `CodeSyntax`로 보여 원인을 가림 | 식 안 증감·쉼표는 `CodeUnsupported`, 생성자 식 문장은 식 문장 판정, 시험 |
| 5 | 중간 | 대상 문법이 `name ('.' name)* ('[' expr ']')?`라 `a[i].x = 1`·`a[i][j] = 1`이 문법 오류 | 대상을 `name ('.' name \| '[' expr ']')*`로 넓힘(뜻 검사는 PU4d4), 시험 `CodeTargets` |
| 6 | 중간 | 식 문장과 깊이 초과가 `CodeUnsupported`를 같이 써서 편집기 문구가 원인을 말하지 못함, 메서드 꼴 호출 subject가 이름 | 새 code `CodeExpressionStatement`·`CodeTooDeep`(메시지 code 47개), 메서드 꼴 subject는 `(` |
| 7 | 중간 | 이항 연산이 재귀라 깊이 상한 밖에서 stack을 씀, 깊이에 드는 꼴이 문서에 없음 | 이항은 우선순위 표 반복 파싱(10단 고정 배열), 깊이 꼴 목록을 공개 머리·스펙에 적음, 시험이 꼴마다 양성·하나 넘음과 최악 사슬 |
| 8 | 낮음 | 나무 글 쓰개가 긴 식에서 재귀, escape 시험 없음 | 명시 stack, 시험 `CodeLongExpressionText`(1000항) |
| 9 | 낮음 | 줄 잇기 `\`가 오류 문자로만 처리돼 줄 주석 끝 `\`(다음 줄을 삼키는 전처리 뜻)를 조용히 다르게 읽음, 여러 줄 블록 주석 뒤 `#`가 줄 첫으로 보임 | `\` + 줄 끝·원문 끝은 `CodeUnsupported`(줄 주석 끝 포함), 블록 주석은 논리 줄을 잇게 함, 시험 `CodePreprocessorEdges` |
| 10 | 낮음(시험) | `(uint)y`·`uint(y)`·`unsigned int`·겹친 정수 접미사·`a - 2147483648` 시험 없음 | 시험 더함 |

## 24.16 PU4d4a 구현 리뷰

같은 리뷰어가 Plume 코드 노드 틀(`PlumeScriptTranslatorCode*.cpp`, 메시지 위치, `expression` 속성)과 시험을 6.12.9절 PU4d4a·HLSL(DXC) 규칙·UE `HandleCustomHlslNode`와 대조했다. 이름 찾기 순서·블록 범위, 입력 핀 사본·출력 핀 0, 암시 변환·줄임 Warning, swizzle·생성자·캐스트, 정수 나머지·나눗셈, 결함 뒤 이어 낮추기는 맞았다.

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 1 | 높음(시험) | half·halfVec·position·color·quat·matrix·enum·static 입력 핀 시험 없음 | `CodePinTypes`(half bit 저장 값, matrix 행 순서, 사용자 enum 입력·출력, static int·bool), 스펙에 matrix 핀 행 순서 |
| 2 | 높음(시험) | 같은 계산의 그래프 Op 노드와 bit 비교가 없음 | `CodeMatchesGraphOps`(산술·벡터·정수 wrap·divi·shift·비교·논리·negate, 34경우) |
| 3 | 중간 | 상수 정수 식 접기가 산술만이라 bit·shift·`~` index가 `CodeUnsupported` | 접기에 `& \| ^ << >>`·`~`, 스펙에 접기 목록 |
| 4 | 중간 | 초기 식을 선언 앞 범위에서 읽어 HLSL과 다름(`float a = a + 1`은 새 `a`) | 변수를 먼저 넣고(0) 초기 식을 낮춤, 재선언 검사가 먼저, 시험 |
| 5 | 중간 | 연산 결함 위치가 마디 첫 낱말이라 `a.w`·`a[3]`·`x += v`가 대상 이름 자리 | `PlumeCodeNode::symbolLine`·`symbolColumn`(이항·대입·증감 연산자, 멤버 이름, `[`, `?`), 연산 결함은 기호 자리, 값 식 변환은 첫 낱말, 시험 위치 고침 |
| 6 | 낮음(문서) | DXC 정수 리터럴 64 bit 접기와의 차이 미기록 | 스펙에 차이와 VM 32 bit 우선 |
| 7 | 중간(시험) | 실행(비상수) `INT_MIN / -1`·`INT_MIN % -1`·옮김 33 시험 없음 | `CodeRuntimeIntRules` |
| 8 | 낮음 | 정수 도움 함수가 연산 낮추기와 코드 노드에 따로 있음 | `PlumeVmIntRules.h`로 모아 둘이 같이 씀 |
| 9 | 낮음 | 핀 값 성분 수 어긋남이 `UnsupportedType`(번역기 결함인데 사용자 결함으로 보임) | `InternalError` |
| 10 | 중간 | 식 꼴 서명이 두 결함을 다 내고, 맵 하나 출력도 `MissingOutputs`(UE는 출력 수만 보고 첫 결함에서 멈춤) | 출력 수 → 첫 입력 맵 차례로 첫 결함 하나, 몸을 낮추지 않음, 맵 하나 출력은 `CodeTypeMismatch`, 시험 |
| 11 | 낮음 | float·bool index가 `CodeUnsupported` | index는 int 스칼라(아니면 `CodeTypeMismatch`), 실행 int만 `CodeUnsupported`, 스펙·시험 |
| 12 | 낮음(문서) | "노드마다 한 번 파싱"이 두 번 번역과 맞지 않음 | "낮출 때마다 파싱" |
| 13 | 낮음 | 메모리 부족 경로가 출력 없이 돌아가 뒤 노드가 근원 없음 | 출력을 오류 값으로(`FailOutputs`), 낮추는 도중 부족도 출력 전체 오류 |
| 14 | 중간(시험) | 임시 `if`·`for`·맵 이름, 실패 노드 뒤 조용함, 키워드 핀 이름, 출력 핀 받지 않는 타입, `m._m00`, `~true`, bool 벡터 비교·bit, int/bool 삼항, 벡터 조건 스칼라 쪽, 메시지 문구·수준 표 시험 없음 | 시험 더함. 키워드·타입 낱말·이름 아닌 글 핀 이름은 `CodeSyntax`(subject 핀 이름 — 스펙에 적음) |

## 24.17 PU4d4b1 구현 리뷰

같은 리뷰어가 Plume 코드 내장 함수 틀·수학·행렬(`PlumeScriptTranslatorCodeCalls.cpp`, `PlumeFrontCodeFunction.h`)과 시험을 6.12.9절 PU4d4b1·HLSL(DXC) 내장 함수 규칙·UE `NiagaraHlslTranslator`·`NiagaraShaderFunctions.ush`와 대조했다. 함수 표·인자 꼴 규칙, 연산 표 줄 호출, 성분별 낮추기, dot·cross·mul(행 벡터) 전개, 메시지 위치는 맞았다.

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 1 | 중간 | int·bool 행렬 `transpose`가 연산 표 줄(float 행렬)로 가 `InternalError` | `transpose`는 연산 표 줄 없이 성분 순서만 바꾸고 성분 형을 지킴(`CodeTranspose`, `mul(m, v)`도 같이 씀), 시험 `transpose(sign(m))`·`transpose(m > 0)`·`mul(sign(m), v)` |
| 2 | 낮음(문서) | `mul` 표 줄의 행렬·벡터 핀 순서와 식 표기가 연산 표(`MatrixVectorMultiply` 핀 (M, V), R[j] = Σk V[k]·M[k][j])와 어긋남 | 표 줄을 핀 순서 (m, v)와 그 식으로, transpose는 성분 재배치로 적음 |
| 3 | 낮음(문서) | `sign` 결과 int(DXC)가 UE CPU VM 경로(hlslcc genType — float)와 다름 | 차이 줄 더함(`sign(-2.5) / 2`가 UE CPU −0.5, Plume 0 — GPU 경로와 같게 둠) |
| 4 | 낮음 | `smoothstep` 곱 순서가 DXC 전개(`t*t*(3-2t)`)와 달라 마지막 bit가 다를 수 있음 | `t*(t*(3-2t))`로 DXC 순서, 스펙에 `smoothstep(a, a, x)` = 0(VM 0 나눗셈)·lerp 전개 차이 적음 |
| 5 | 중간(시험) | float `sign`·`saturate`·`distance`의 그래프 비교 없음 | `Numeric::Sign`(float 둘)·`Numeric::Clamp(x, 0, 1)`·`Numeric::DistancePos`(position 인자) 비교. `lerp(matrix)`는 그래프 `Numeric::Lerp`가 행렬을 받지 않아(`IncompatibleOperandTypes`) golden, int 벡터는 그래프 int 벡터 타입이 없어 golden |
| 6 | 중간(시험) | 스칼라 판·VM 안전값·bool 벡터·int 벡터·행렬 거절 golden·오류 시험 부족 | `normalize(-4)`·`distance(1, 4)`·`length`·`normalize` 0 벡터·`smoothstep(2, 2, 5)`·`any`·`all`·NaN `any`·`isnan(1)`·`asint(true)`·`step` 벡터·`abs`·`min`·`max` int 벡터, 오류 `normalize`·`reflect`·`distance`·`all`·`isnan`(행렬)·`clamp` 인자 둘·`mul(m, float3)`·`transpose(float4)` |
| 7 | 낮음 | `asfloat(bool)` 결과 미기록 | 스펙에 `asfloat(true)`는 가장 작은 비정규 수(bit 1), 시험 |
| 8 | 낮음 | 연산 표 줄 낮추기 실패가 위치 없이 끝남 | 메모리 부족이 아니면 호출 자리 `InternalError`(subject 연산 이름 — 번역기 결함) |
| 9 | 낮음(문서) | 지원하지 않는 HLSL 내장 함수 목록 없음 | 스펙에 `log10`·`sinh`·`cosh`·`tanh`·`fma` 등 목록과 후속 후보 |

## 24.18 PU4d4b2 구현 리뷰

같은 리뷰어가 Plume 코드 난수·해시 내장 함수(`CodeCallRandom`·`CodeCallHash`, 인자 수 범위 줄 고르기)와 시험을 6.12.9절 PU4d4b2·UE `NiagaraEmitterInstanceShader.usf`(`rand3`·`rand4`·`rand`·`rand_float`·`rand_int`·`hash_single`·`hash`·`hash_float`)·그래프 `OpSeededRandom`·`OpHash`와 대조했다. seed 난수·해시 bit, int x 범위, seed 없는 판 `random`·`randomi`, float 첫 인자 `hash_float`, 호출 번호 c 공유·번역마다 다시 셈, `random` 합치기 제외는 맞았다.

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 1 | 중간(시험) | 한 식 안 형제 인자·이항 피연산자 차례 시험이 없어 차례가 바뀌어도 통과 | golden `rand(1.0, …) - rand(2.0, …)`, `hash(rand(5, …), rand(7, …))`, seed 자리 호출 `rand(1.0, rand(5, …), 2, 3)` |
| 2 | 낮음(문서) | 왼쪽부터 차례의 근거를 DXC로 듦(언어 보장 없음) | 근거를 UE CPU VM hlslcc `process_parameters`(앞에서부터)로, GPU 경로 DXC 차례는 PU9에서 확인 |
| 3 | 낮음(문서) | `if` 두 쪽 셈 차이를 "UE GPU만"으로 적음 — UE CPU VM도 분기를 select로 펴서 지난 쪽만 셀 수 있음 | UE CPU 경로(`ir_vm_flatten_branches_to_selects_visitor.cpp`) 가능성을 적고 PU4d4d 설계에서 확인 |
| 4 | 낮음 | bool 인자 거부가 HLSL 암시 변환·PUD76(수치 함수는 bool을 int로)과 어긋남 | `rand(bool)`만 거부(int·float 판 모호), `rand_float`은 float으로, `rand_int`·seed·해시는 int로 받음, 양성·음성 시험 |
| 5 | 낮음(문서) | "그래프 핀도 int만"이 연산 표(`numericsCanBeFloats`)와 다름 — 거부는 낮추기 | "그래프 낮추기도 int만", 표·낮추기 어긋남과 `Hash Float` 첫 입력 float은 PUO11 |
| 6 | 낮음(문서) | 해시 인자 수 상한 8의 근거 없음 | 8은 코드 호출 상한, 9개 이상은 중첩으로 같은 값(시험 있음) |
| 7 | 낮음(시험) | 그래프 대조·카운터·seed 없는 판·오류 조합 부족 | `rand_float(float4, …)`·음수 x `rand_int`·`hash`·`hash_float` 4입력 그래프 대조, seed 판 int3 x = float3 x, 코드 노드가 그래프보다 먼저 c = 1·한 코드 노드 두 번 써도 한 번 셈(`CodeRandomCounterOrder` — 스펙에 노드 출력은 한 번 낮춤), `rand(int3)` 범위, 같은 원문 `rand(1.0)` 둘 다른 값, 오류 `rand(true, …)`·`rand_int(1.5, …)`·`rand_float(m)`·`hash_float(float2, 3)` |

## 24.19 PU4d4c1 구현 리뷰

같은 리뷰어가 Plume 코드 노드 맵 읽기(`CodeIsMapPath`·`CodeMapRead`·`CodeMapKnownType`, 모은 읽기 타입, 모으기 재실행)와 시험을 6.12.9절 PU4d4c1·UE `HandleCustomHlslNode`(`NiagaraHlslTranslator.cpp` — 맵 핀이 있을 때만 점 낱말을 풂, `ResolveAliases`, 이력 밖 이름 "hasn't been encountered yet", `SearchArrayForPartialNameMatch`)와 대조했다. 맵 경로 판정, 별칭, 즉시 상수 후보 조건, static 읽기 길, 모르는 이름 메시지, 재실행이 필요한 까닭(오류 값 쓰기는 커밋하지 않는다)은 맞았다.

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 1 | 중간 | 타입 근원 "이미 만든 uniform"이 낮추는 차례에 좌우됨(Input 노드 `User.*`를 코드가 먼저 읽으면 모르는 이름), 재실행도 MapGet 표만 넘김 | 모은 표에 Plume.Input 이름도 담고 uniform 근원은 뺌, Input 노드와 코드의 차례를 뒤집은 두 판 시험 |
| 2 | 중간 | 코드의 즉시 상수·static·떨어진 값 읽기에 기본값이 없어 코드가 먼저 낮춰지면 uniform 기본값·굽기 값·static 값이 0 | 모은 표에 저장 기본값 byte·static 기본값을 담고(`FrontGatheredTable`) 코드 읽기가 그것을 넘김, 차례 × 편집기·굽기, 저장 기본값 `Local.*`, static 값·기본값 시험. 핀 연결 기본값은 담지 못해 PUO12 |
| 3 | 중간 | 재실행이 한 번뿐이고 요청 속성만으로 layout을 만들어, 다른 사슬 MapSet만 쓴 속성을 코드가 읽으면 코드 출력 속성 쓰기가 메시지 없이 버려질 수 있음 | 모으기를 요청 속성 + 모은 쓰기 layout으로 되풀이(아는 이름 수가 늘 때만), 마지막 번역의 layout 밖 속성 쓰기는 `InternalError`, 요청 속성 없이 차례를 뒤집은 두 판 시험 |
| 4 | 낮음 | 모은 표가 MapGet 읽기만 담음 — UE는 다른 사슬 쓰기 이력도 찾음 | MapSet 쓰기도 모은 표에 담음, 다른 사슬 `Local.*` 쓰기 이름 읽기 시험 |
| 5 | 낮음 | 끝 마디 하나만 swizzle — UE는 가장 긴 접두 이름 뒤 꼬리를 HLSL에 둠(`Particles.Color.rgb.x`) | 끝에서 swizzle 꼴 마디를 떼며 가장 긴 알려진 앞부분(두 마디 이상)을 찾고 뗀 마디를 안쪽부터 차례로 swizzle, struct 멤버는 Plume 코드 타입에 없어 swizzle만(스펙 근거 정정), `.zy.x`·`M.`·`.xy.yx`·멈춤 음성 시험 |
| 6 | 낮음 | 읽기 규칙 메시지(`AttributeNotWritten`·`TypeMismatch`·`StaticNotResolved`·`InvalidPinValue`)에 코드 위치 없음 | 별칭·읽기 규칙이 남긴 그 노드의 위치 없는 메시지에 경로 첫 낱말 자리(`CodeMapPlaceMessages`), `AttributeNotWritten` 자리 시험 |
| 7 | 낮음 | `rapidIterationValues` 근원이 모드에 좌우(편집기 모드는 빈 목록일 수 있음) | 근원에서 뺌(두 모드 같은 근원 — UE도 이력 밖 이름은 받지 않음), 스펙에 근거 |
| 8 | 낮음(문서) | 스펙 근원 순서(속성, 수식)가 코드(수식 먼저)와 다르고 재실행 근거가 c2 쓰기만 말함, `DataInstance.Alive` 근원 없음 | 순서·근거 정정(코드 출력을 받은 그래프 MapSet 쓰기), `DataInstance.Alive`(bool)를 근원에 더함, `Engine.ExecIndex`는 엔진 상수 표, 두 이름 읽기 시험 |
| 9 | 낮음 | 오타 같은 진짜 모르는 이름에도 재실행, `again` 번역기를 늘 만듦 | 모르는 이름(별칭 뒤)을 모아 그중 하나가 모은 표나 쓴 속성에 생길 때만 다시 함, 번역기는 반복 안에서 만듦 |
| 10 | 낮음(시험) | 시험 빠짐(호출 틀 별칭, 즉시 상수 두 모드, static, `UnsupportedType`, Initial, 생성 단계 기본값, 맵 이름 쓰기, 차례 회귀 등) | 위 시험에 더해 `UnsupportedType`(id 모은 이름), 생성 단계 `Particles.Age`·`Particles.Initial.Age`가 MapGet과 같은 값, 맵 이름 쓰기는 아직 `CodeUnknownName`. 호출 틀 안 `Module.` 별칭 읽기는 별칭 함수(`AliasName`)가 MapGet과 같아 PU4d4c2 호출 틀 시험에 함께 둠, 맵 입력 오류 무메시지는 오류 맵을 만드는 노드가 PU4e 합성이라 그때 |

## 24.20 PU4d4c2 구현 리뷰

같은 리뷰어가 Plume 코드 노드 맵 쓰기(`CodeMapTarget`·맵 대상 쓰기·맵 출력 핀 값)와 시험을 6.12.9절 PU4d4c2·UE `HandleCustomHlslNode`(`NiagaraNodeCustomHlsl.cpp` — 코드 낱말은 `HandleExternalVariableRead` 읽기로만 등록, 출력 맵 핀은 `RegisterParameterMapPin`, 이력 밖 이름 "hasn't been encountered yet", 두 맵 핀 이름 모두 Context 맵)와 대조했다. 맵 출력 값(쓴 때만 노드 안 사슬 머리), 값 먼저 계산 뒤 대상 지금 값 읽기, 일부 성분 쓰기, static 쓰기 거부, 엔진 관리 이름 거부, 쓰기 거부 때 노드 실패, 모르는 이름 복합 대입의 모으기 반복 대상은 맞았다.

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 1 | 중간 | 코드가 만든 새 이름의 타입이 모은 표에 처음 기록 우선으로 들어가 낮추는 차례에 좌우됨(`Local.X = 1` int 뒤 MapGet float는 `TypeMismatch`) | 코드는 새 이름을 만들지 않음(UE와 같음), 코드 쓰기를 모은 표에 담지 않음, 모르는 이름은 대입 꼴과 무관하게 `CodeUnknownParameterType`·모으기 반복 대상, 맵 입력이 오류인 MapGet·MapSet도 이름을 모음(실패한 코드 노드 뒤 MapGet이 타입을 알려 줌). 뒤 MapGet이 float로 읽는 `Local.X = 1`(int → float)·뒤 MapGet vec3의 `Local.Foo.x = 9` 시험 |
| 2 | 중간 | 끝 마디가 swizzle 꼴인데 앞부분을 모르면 전체를 새 이름으로 만들어 UE 최장 접두와 반대이고 오타(`Particles.Colr.r`)를 숨김 | 1의 조치로 오류, `Particles.Colr.r`·`Local.Foo.x` 음성 시험 |
| 3 | 중간 | 새 이름의 이름공간을 검사하지 않음(`Partciles.Age`·한 마디 `MapOut.Foo`) | 새 이름이 없어 모르는 이름 오류, 두 음성 시험 |
| 4 | 낮음 | int 리터럴 새 속성이 int 속성 | 새 이름이 없어 알려진 타입으로 바꿈(`Particles.Mass = 5` → 뒤 MapGet float 5.0) 시험 |
| 5 | 낮음(문서) | 리터럴 static 쓰기도 막힘 — MapSet static 핀과 다름 | 스펙에 코드 값은 리터럴이어도 static 값이 아님(static 전파는 그래프만) |
| 6 | 낮음 | `CodeMapPlaceMessages` 범위가 같은 노드의 line 0 메시지 전체 | 주석에 불변식(first 뒤 그 노드 메시지는 이 호출의 읽기·쓰기 규칙만 — 노드 핀 메시지는 코드 실행 전) |
| 7 | 낮음(문서) | 쓰기 거부 때 노드 단위 실패가 MapSet(다른 핀 계속)과 다른데 근거가 없음 | 스펙에 근거(코드 문장은 앞 문장 결과에 기댐) |
| 8 | 낮음(시험) | 시험 빠짐(호출 틀 `Module.` 별칭, 수식 이름 쓰기, 출력 핀만 있는 노드, 쓰지 않은 맵 출력 통과, 두 뿌리 섞기 등) | 호출 틀 안 `Module.`·`Local.Module.` 읽기·쓰기(깊이 1 — 깊이 2 별칭은 MapGet과 같은 `AliasName`이라 호출 시험), `Particles.Previous.Age = 1` `EngineManagedWrite`, 출력 핀만 있는 노드 쓰기, 쓰지 않은 맵 출력이 입력 사슬 통과, `M.Local.X = 1; Out = MapOut.Local.X`, bool 이름 쓰기. `DataInstance.Alive` 쓰기(입자 죽이기)는 남김 mask 실행이 PU4e 합성과 같이 시험 |

## 24.21 PU4d4d 구현 리뷰

같은 리뷰어가 Plume 코드 노드 `if`·`for`(`CodeIf`·`CodeMergeBranches`·`CodeLoopHead`·`CodeFor`·담기·되돌리기, seed 호출 번호 실행 값)와 시험을 6.12.9절 PU4d4d·UE(`NiagaraEmitterInstanceShader.usf` `RandomCounterDeterministic`, CPU VM `ir_vm_flatten_branches_to_selects_visitor.cpp` — then 대입을 임시값으로, else는 원래 값에서, select로 합침)와 대조했다. 지역 비교(성분 자리 `first`), 맵 쓰기 기록 이름 거르기·중첩 뒤 합친 기록, 실패 때 되돌림, 조건 안 호출을 담기 전에 셈, 번호 select와 rand3·rand4 감김 식, VM 감김 반복 셈·정확한 수 공식의 int64 범위, 머리 계산 동안 상수 아닌 루프 변수, 몸의 모든 쓰기 꼴이 `CodeLoopNotConstant`, 0번 반복 되돌림, 코드 규칙은 맞았다.

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 1 | 높음 | 상한 256이 루프 하나 기준이라 중첩 루프는 몸 낮추기 수에 상한이 없음(4중 256이면 2^32번 — 편집기 컴파일 정지), 앞서 실패한 노드는 몸이 실패해도 끝까지 돎 | 상한을 몸 낮추기 수로: 바깥 반복 수의 곱(`codeLoopScale_`) × 이 루프 반복 수가 256을 넘으면 `CodeLoopLimit`(subject 그 곱, 자리 안쪽 `for`). 앞서 실패한 노드도 곱 상한이 양을 묶음. 16×16 받음·16×17 "272"·4×1000 "4000" 시험 |
| 2 | 중간 | 반복 사이 메시지 거르기를 시험이 검증하지 못함(`ReportAt`이 이미 같은 메시지를 거름 — 나중에 자리가 붙는 맵 규칙 메시지만 대상) | 반복 전용 거르기를 없애고 `CodeMapPlaceMessages`가 자리를 붙일 때 `ReportAt`과 같은 규칙으로 거름(한 곳 규칙). 앞서 실패한 노드의 루프 안 `Engine.DeltaTime = 1.0` `ExternalConstantWrite` 하나 시험 |
| 3 | 중간 | if 합치기의 쓰지 않은 쪽 읽기가 읽기 규칙을 그대로 돌아, 커밋하지 않는 맵 출력에서 한 쪽만 쓴 새 속성이 `AttributeNotWritten`(사용자가 읽지 않음), 호출 틀 `Module.` 쓰기는 즉시 상수 읽기를 만듦 | 합치기 읽기는 사용자 읽기가 아니므로 갱신 단계에서 어느 커밋도 쓰지 않은 속성은 0(그 값은 커밋 출력에 닿지 않음 — 닿으면 쓴 속성). `Module.` 즉시 상수 읽기는 유지(UE도 코드 원문 맵 이름 낱말을 읽기로 기록해 Context에 실음). 커밋하지 않는 `NewAttr` 한 쪽 쓰기 {0,0,1,1}·사용자 읽기는 `AttributeNotWritten`·호출 틀 if 안 `Module.T` 쓰기 시험 |
| 4 | 낮음(문서) | 감겨서 끝나는 루프의 subject `unbounded`가 스펙 문구("끝나지 않으면")와 어긋남 | 스펙을 "감김 없이는 끝나지 않으면 `unbounded`"로, 256번 안에서 감겨 끝나는 루프는 VM 의미대로 펼침(2147483600부터 `i > 0; i += 1` 48번 시험), 걸음 0 `unbounded` 시험 |
| 5 | 낮음 | 몸 가장 바깥에서 루프 변수 이름을 다시 선언해도 받음(DXC는 redefinition) | `CodeDuplicateName`(블록이면 바로 안, 아니면 그 문장) 시험 |
| 6 | 낮음 | init 초기 식이 새 루프 변수가 아니라 바깥 이름을 봄 | 루프 변수를 초기 식 계산 전에 만듦(일반 선언과 같음 — `int i = i + 1`은 상수가 아님) 시험 |
| 7 | 낮음 | 머리가 실패하면 몸을 낮추지 않아 몸 결함이 늦게 보임 | 루프 변수를 만든 뒤 머리 결함·상한 넘음·0번 반복은 몸을 한 번 검사하고 되돌림(만들기 전 결함은 이름이 번지지 않게 낮추지 않음 — 스펙). 머리 결함 + 몸 결함 두 메시지 시험 |
| 8 | 낮음(문서) | cond·update 빈 칸 자리가 스펙에 없음 | 스펙에 "빈 칸이면 `for` 낱말" |
| 9 | 낮음 | 자식 번호·seed 걸음이 숫자 그대로 | `CodeFlowDeclaratorChild`·`CodeFlowLeftChild` 등·`OpsSeedCounterStep` 상수 |
| 10 | 낮음 | 이항 비스칼라 조건의 자리(첫 낱말)와 subject(연산자)가 어긋남 | 자리를 조건 뿌리로(이항이면 연산자 — 삼항 결함과 같음) `a > b` 시험 |
| 11 | 낮음(시험) | 시험 빠짐(float 조건, 조건 안 호출, 두 쪽 실행 값 번호, for 몸 호출 이음, for 안 if 번호, 조건 결함 뒤 두 쪽 메시지, 루프 뒤 루프 변수, 몸의 `i++`·`i += 1`, 선언자 둘, `>`·`>=` 정확한 수, 0번 반복 몸 안 상한·if 맵 되돌림, 반복 k > 1 실패, golden) | 모두 더함. 다른 노드로 이어지는 번호는 번역기 하나의 상태라 그래프 SeededRandom과 같은 차례(PUD60) — 시험은 코드 안 이음으로 갈음. 두 쪽이 같은 이름을 다른 타입으로 쓰는 경우는 코드 쓰기가 아는 타입으로 바꿔 생기지 않음. IR golden(if select 하나, for 펼침 상수 접기) |

## 24.22 PU4e 설계 리뷰

같은 리뷰어가 6.12.11·6.12.12절(개정 12)을 UE(`NiagaraHlslTranslator.cpp`·`NiagaraParameterMapHistory.cpp`·`NiagaraCommon.cpp`·`NiagaraSystem.cpp`·`NiagaraScript.cpp`)와 대조했다. 이미터 노드 깊이·자리, 비활성 통과, `UniqueID`·`AcquireID` 순서, `UpdateID`, 압축 타입 표, 다듬기 씨앗, 이벤트 다듬기 끔은 맞다고 확인했다.

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 1 | 높음 | 즉시 상수 값이 키에 없는데 캐시 원소가 값을 품어, 값만 바꾼 요청이 앞 값을 돌려받음 | `LiveConstants`에 기본값·값을 두고 적중·새 컴파일 모두 `ApplyPlumeLiveConstantValues`로 요청 값을 입힘(PUD93), 값만 바꾼 적중 시험 |
| 2 | 높음 | 이미터 컴파일 상수(`Emitter.Localspace` 등)·`Script.Usage`·`Script.Context`·`Function.DebugState`가 없어 static 분기가 UE와 다른 쪽을 탐, `A.LocalSpace` uniform 시험이 틀림 | 컴파일 상수 값표(PUD92), 요청·이미터 표지 `localSpace`·`determinism`·`interpolatedSpawn`, enum 타입 셋, 로컬 공간 `SimulationPosition`, 키에 표지, 시험 고침 |
| 3 | 중간 | 이미터 경계에서 모듈 매개변수·`Transient.`·모듈 출력 쓰기가 다음 이미터로 샘 | 이미터 경계 가리기(열기 전 `Module.`, 닫은 뒤 `Transient.`·`Module.`·틀 안 모듈 이름공간) |
| 4 | 중간 | 쓰기 이름공간 위반 수준이 UE(기본 Warning·쓰기 건너뜀)와 다름, 시스템 틀 `Emitter.X` 쓰기 규칙 없음 | `InvalidWriteNamespace` Warning·쓰기 버림(PUD86 — 입자 단계 포함), 단계별 금지 이름공간을 UE대로 |
| 5 | 중간 | 별칭 차례가 UE와 다름(엔진 이름에 표준 별칭, 이미터 대응 뒤 모듈 대응) | UE `ResolveAliases` 차례: 엔진 이름은 둘째 마디만, 표준은 `StackContext` → `Emitter`(아니면 `Module`) → 둘째 마디 `Module`, Assignment 마디 |
| 6 | 중간 | 다듬기 bit 같음 시험이 씨앗 없는 난수 스크립트에서 깨질 수 있음 | 시험은 씨앗 없는 난수가 없는 스크립트만, 주의에 기록 |
| 7 | 중간 | 다듬기 시작이 모든 외부 호출이라 UE보다도 넓음, 코드 노드 차이 기록 없음 | 효과가 있는 외부 호출만, 코드 노드는 IR 의존(PUD88) |
| 8 | 중간 | 영속 ID가 꺼진 `Particles.ID` 읽기가 생성에서 0 — UE는 Error | `PersistentIdsRequired` Error(생성·갱신) |
| 9 | 중간 | 형식이 엔진 근원을 표 번호로 씀(표가 늘면 깨짐), 읽기 검사 빠짐 | 이름 표로, role 순서·uniform 이름 겹침·slot 크기·겹침·이미터 겹침·바이트 코드 0·즉시 상수 길이 검사 |
| 10 | 중간 | 키에 타입 정의·엔진 상수 표·외부 함수 표가 없음 | 환경 표 해시·쓰는 타입 정의(이름 순, 타입 번호 제외) |
| 11 | 중간 | 런타임이 이미터 실행 상태·생성 정보를 찾을 결합이 없음, User 타입 다름 처리 없음 | 이미터 제어 결합 `executionState`·`spawnInfos`(UE 이름 규칙), `EmitterStateNotWritten`(PUD90), `userParameters`·`TypeMismatch` |
| 12 | 낮음 | `DataInstance.` 읽기를 UE는 받음 | 읽기 받음(`Alive` 참), 쓰기 Warning(PUD87) |
| 13 | 낮음 | 압축 예외가 부분 이름 맞춤·`Previous`만인 것을 적지 않음 | UE `SearchArrayForPartialNameMatch`·`Previous`만, `Initial` 주의 |
| 14 | 낮음 | 자기 이미터 파티클 읽기·시뮬레이션 단계 binding이 다듬기 조건에 없음 | 다듬기 끔 조건·씨앗에 더함(PU8·PU10) |
| 15 | 낮음 | 인스턴스 이미터 이름공간 범위가 모호 | 활성·낮춘 이미터만 |
| 16 | 낮음 | `Engine.Emitter.ID` 런타임 값 정의 없음 | slot 번호, 이미터 틀은 int 상수 |
| 17 | 낮음 | 이미터 이름 글자 규칙·모듈 이름과 겹침 | 식별자 꼴(PUD89), 겹침 주의 |
| 18 | 낮음 | 같은 역할 출력 노드 둘을 조용히 넘김 | `DuplicateOutputNode` Warning(PUD91) |
| 19 | 낮음 | 다듬기를 끈 요청도 보존·렌더러 목록이 키를 바꿈, 비활성 이미터 문서가 키를 바꿈 | 다듬기 켤 때만, 비활성은 id·이름·활성만 |
| 20 | 시험 | 위 규칙의 시험 빠짐 | 6.12.12절에 더함 |

반영 확인에서 같은 리뷰어가 넷을 더 지적했다.

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 21 | 중간 | 시스템 컴파일 이미터 틀의 `System.X` 쓰기를 받는다고 함 — UE 쓰기 검사는 지금 용도 문맥(`GetCurrentUsageContext`, 이미터 노드 안은 이미터 용도)으로 해 막는다 | 이미터 틀은 혼자 컴파일하는 이미터 단계와 같은 금지 규칙, 시험 고침 |
| 22 | 중간 | `Engine.<이름>.ID`를 int 상수라 함 — 엔진 상수 표 타입은 `PlumeEmitterId` | 표 타입 상수(`ID` = slot 번호), 시험 |
| 23 | 낮음 | `System.ExecutionState` 결합 규칙 없음(UE `SystemExecutionStateAccessor`) | `systemExecutionState`·`SystemStateNotWritten` Warning |
| 24 | 낮음 | 즉시 상수 값 타입 다름을 조용히 기본값으로 | `LiveConstantTypeMismatch` Warning, 덮어쓰기는 Warning 로그 |

## 24.23 PU4e1 구현 리뷰

같은 리뷰어가 시스템·이미터 단계 번역(`PlumeScriptTranslatorStage.cpp`, 별칭·즉시 상수 이름·경계 가리기·컴파일 상수·쓰기 규칙)과 시험을 6.12.11절·UE(`NiagaraHlslTranslator.cpp` `ParameterMapSet`·`ParameterMapGet`·이미터 노드 낮추기, `NiagaraNodeStaticSwitch.cpp`, `NiagaraParameterMapHistory.cpp`)와 대조했다. 별칭 차례·즉시 상수 이름·경계 가리기 규칙·이미터 틀 깊이·컴파일 상수 타입 비교는 UE와 같다고 확인했다. 구현 중에 하나를 먼저 찾았다: 시스템 틀 모듈이 남긴 떨어진 값 기록(`G.Accel`)이 이미터 틀 같은 모듈의 즉시 상수 읽기를 막음 — UE처럼 `Module.`로 별칭된 적 있는 이름을 틀 입구에서 가림(`ConditionalUpdateAliasedVariable`).

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 1 | 높음 | static switch가 컴파일 상수로 고르지 못함(스펙은 static 분기도 같은 값이라 함) — UE는 노드 속성 `SwitchConstant`(`IsSetByCompiler`)로 고름 | 노드 속성 `switchConstant`(UE static switch 상수 목록, 상수 자기 타입 값, 목록 밖 `StaticSwitchConstantUnresolved`, `Selector` 핀 없음), 시험 |
| 2 | 높음 | 코드 노드 맵 읽기가 컴파일 상수 이름의 타입 근원을 몰라 모르는 이름 오류 | 별칭 전 이름이 컴파일 상수면 그 상수 타입(사슬·모은 표보다 먼저), 시험(MapGet 같이 읽기 포함) |
| 3 | 중간 | 입자 단계 `System.`·`Emitter.` 쓰기를 Warning으로 함 — UE는 별칭 전 이름으로 `IsExternalConstantNamespace` Error가 먼저 | `ExternalConstantWrite` 오류(별칭 전 이름, PUD86 고침), 입자 단계 `A.X` 직접 쓰기는 받음, 시험 |
| 4 | 중간 | `EmitterRef` 속성 오류 뒤 `EmitterRefMissing`이 겹침 | 속성 오류가 있으면 빠짐 검사 생략, 시험을 메시지 하나로 |
| 5 | 낮음 | 시스템 단계 요청의 `emitterName`을 조용히 받아 시스템 틀에 이미터 별칭이 걸림 | `InvalidEmitterName`, 시험 |
| 6 | 낮음 | `EngineTableName` 할당 실패·엔진 타입 등록 실패를 삼킴 | 할당 실패는 `outOfMemory_`, 등록 실패는 `InternalError` |
| 7 | 낮음 | 시스템 단계 `Particles.` 읽기 검사가 `Attribute` 용도 Input 노드·코드 노드에서 빠짐 | 같은 `InvalidReadNamespace`, 시험 |
| 8 | 낮음 | `Engine.<이름>.ID`가 맵 기록에 없어 이미터 노드 뒤 시스템 틀에서 uniform | 틀 입구가 맵 기록에 남김(UE `History.AddVariable`), 시험 |
