# 22. 시험

## 22.1 원칙

- 시험은 과하게 둔다(메모리 "Asset tests exhaustive"). 규칙마다 양성·음성·golden.
- 시간 운에 기대지 않는다. tick·GPU readback·채널 순서는 명시 gate로 단언한다(메모리 "No timing dependence").
- World·렌더 없이 돌 수 있는 것은 headless 호스트(`PlumeSimulationHost`, 8.1절: 가짜 시간·매개변수 공급)에서 돈다. 렌더러·편집기만 Sandbox·Strata 스냅샷을 쓴다.
- 단계마다 바뀐 범위 시험만 돈다(메모리 "Tiered verification"). 전체 묶음은 단계 끝에서 한 번.
- 실패 메시지는 영어(메모리 "Runtime messages in English").

## 22.2 시뮬레이션·컴파일

| 묶음 | 내용 | 판정 |
|---|---|---|
| VM 연산 | 연산마다 무작위 입력 1만 행 + 특수값(0, −0, ±inf, NaN, denormal, INT_MIN, INT_MAX)을 7.12절 표를 그대로 옮긴 독립 스칼라 C++ 기준 구현과 비교. 초월 함수는 `DeterministicMath` double 값과 ulp 거리 | 산술 bitwise, 초월 함수는 7.13절 상한 |
| VM 폭 | 같은 바이트코드를 스칼라·SSE2·AVX2(x64), 스칼라·NEON(Arm64 CI)로 실행. 고정 프로그램·입력의 출력 해시 golden | 모든 경로 bitwise 동일, 해시 golden이 x64·Arm64에서 같음(PUD48) |
| VM 분할 | chunk 크기 8·128·1024, 병렬 켬·끔으로 같은 실행(출력 압축·`acquire_id`·`update_id`·`random` 포함) | 출력·ID 표·free 목록 bitwise 동일(PUD42·PUD46·PUD47) |
| VM 검증기 | 7.11절 규칙마다 음성 시험(magic·버전·잘림·남는 byte·opcode·피연산자 범위·쓰기 전 읽기·`acquireindex` 순서·중복 출력·scope 짝·외부 함수 수), 바인딩 검사 음성 시험 | 실행 전 거부, `ErrorCode`와 세부 오류·offset 일치 |
| UE 대조 값 | 정수 나눗셈(0·INT_MIN/−1), 시드 난수 해시 식(UE `rand3`를 정수 연산 프로그램으로 짜 C++ 기준과 대조 — PU1, 컴파일러 대응은 PU4) | UE 5.8 식으로 만든 golden 표와 일치. `random`(UE는 batch별 xorwow 상태)은 대조하지 않고 분포·범위 성질로 시험 |
| noise | 1–3D simplex 기준 식(7.4절, UE는 0을 돌려줌 — 대조 안 함) | Plume golden 표, CPU·GPU 일치, 값 범위·연속성 |
| 컴파일 | 그래프 텍스트 → 컴파일 → 실행 → 속성 값 golden. 맵 이력 오류(쓰지 않은 속성 읽기·이름공간 권한·타입 불일치)마다 음성 시험 | golden 일치, 오류 메시지·노드 위치 일치 |
| 즉시 상수 | 값 바꾸기가 재컴파일 없이 반영, static 값 바꾸기는 재컴파일 | 컴파일 횟수 계측 |
| 컴파일 캐시 | 같은 입력 → 캐시 적중, 라이브러리 모듈 버전 변경 → 무효화 | 캐시 키 비교 |
| 결정성 | 결정성 시스템을 두 번 실행, chunk 크기·worker 수를 바꿔 실행(영속 ID 배정 포함) | 데이터셋·ID 표 bitwise 동일 |
| 컴파일 결과 재현 | 같은 입력을 두 번(다른 프로세스·다른 worker 수) 컴파일 | `CompiledSystem` byte 동일 |
| 상태 기계 | 8.4절 전이 표의 칸마다(실행 상태 × 원천) | 전이 결과 표와 일치 |
| 생성·죽음 | 보간 생성 셋, burst, 생성 상한, 죽음 압축, 영속 ID 재사용 순서 | golden |
| LWC | tile 경계 넘기(세 모드), Rebase 경고 속성 | 위치 오차 허용치, 경고 목록 |
| 이벤트 | 이벤트 생성·처리기 실행 모드 셋·최대 이벤트 수 | golden |
| 데이터 포트 | 포트마다 CPU golden, GPU 포트는 같은 입력으로 CPU·GPU 비교, 외부 등록 예제 포트, 이름 충돌 음성 | golden, 허용 오차 |
| CPU·GPU 일치 | 기본 라이브러리 모듈마다, 해석 이미터 모듈마다 같은 입력을 두 경로로 | float 상대 오차 1e-5(초월 함수가 낀 모듈은 모듈 표에 따로) |
| 효과 채널 | 처리기 넷 × (현재 프레임·이전 프레임) 읽기, tick gate | 명시 gate 단언 |
| 규모 | 거리·수·가시성·예산 판정, 컬링 반응 다섯, 풀 세대 검사, 쿠킹 거르기 | 판정 표 |
| 기록 | 기록 두 번 비교 0 차이, 재생 데이터 = 실시간 데이터, 손상 파일은 `CorruptData` | bitwise, 오류 코드 |
| 자산 | 저장·읽기 왕복, 버전 올림 변환, 상속 병합 규칙 표 항목마다. `CompiledSystem`·바이트코드 로드 음성: 잘린·손상 byte는 `CorruptData`, 형식·연산 표 버전 다름은 `VersionMismatch`(7.3절) | 왕복 동일, 오류 코드 구분 |
| 컴포넌트 | API마다(활성·비활성·reset·seek·부착·User 매개변수 설정), 전용 서버·`PlumeSceneBridge` 구현 없음에서 비활성 | 상태 단언 |
| 서버 링크 | Server 타깃 빌드에 `PlumeRender`(ClientOnly)가 들어가지 않고 `Plume`·`EnginePlume`만 링크됨(BuildTargets 3.3절 검사) | 빌드 검사 통과, 의존 위반은 빌드 오류 |

## 22.3 렌더 기준 영상

- 렌더러마다 장면 셋: 정지, 카메라 이동(motion vector), 많은 입자(정렬·간접 draw).
- 경로 × backend: Forward+·Deferred × D3D12·Vulkan·D3D11·GLES. 소프트웨어 장치(WARP·lavapipe)에서 CI 비교, 실제 장치는 단계 끝 확인.
- 여러 view: 분할 화면 2·4 view와 VR 양안에서 view마다 정렬 결과(반투명 입자 앞뒤)가 그 view 카메라 기준인지 기준 영상으로 확인(10.9절), GPU 정렬도 같은 장면.
- 비교는 Renderer 기준 영상 규칙(허용 픽셀 차·PSNR)을 따른다.
- UE 5.8에서 같은 효과(같은 모듈·같은 입력)를 캡처해 나란히 두고 내가 스냅샷으로 직접 대조한다(메모리 "Self-verify visual checks"). 이 대조는 자동 판정이 아니라 단계 완료 기록에 남긴다.
- 시연 장면(19.9절)이 렌더러 8종·GPU 격자·효과 채널 예제를 모두 담는다.

## 22.4 성능 기준

- 기준 효과 셋: (1) sprite 10만 입자 CPU, (2) sprite 100만 입자 GPU, (3) ribbon 트레일 1천 개, (4) mesh 입자 5만, (5) 같은 시스템 인스턴스 1천 개(묶음 실행), (6) 2D 격자 연기 256², (7) 해석 이미터 10만.
- 같은 장비에서 UE 5.8 Development 빌드와 Rocks Development 빌드로 측정한다. 측정 구간: 게임 스레드 tick, worker 시뮬레이션 합, GPU 시뮬레이션 시간, 렌더 제출 시간(메모리 "Measure root cause" — 구간별 숫자).
- 판정: 구간마다 UE와 같거나 빠르다. 느린 구간은 원인 측정 기록과 함께 단계를 닫지 않는다.
- 컴파일 시간: 기본 템플릿 시스템 전부를 캐시 없이 컴파일한 시간을 UE(DDC 비움)와 비교한다(메모리 "Shader compile time priority").

## 22.5 편집기

- 스택 모델·명령·병합 규칙은 headless 시험(그래프 ↔ 스택 왕복, undo·redo).
- 화면은 `--snapshot`으로 찍어 내가 직접 본다(메모리 "UI visual check before push"). 배치는 UE 시스템 편집기 v30·스크립트 편집기 v13과 대조한다.
- 단축키 등록 중복 검사(15.5절)는 음성 시험 하나.
- 검증 규칙마다 위반 자산 하나·통과 자산 하나.
