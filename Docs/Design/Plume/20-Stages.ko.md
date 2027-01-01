# 20. 단계

## 20.1 원칙

- 계획 순서를 따른다(EIP 21절: VFX 기본 M4, 확장 M6–M8). 이 표는 Plume 안의 순서이고, 언제 착수하는지는 전체 계획과 사용자 지시가 정한다.
- 단계마다 스펙 세부(필요하면 이 문서에 절 추가) → 구현 → 바뀐 범위 시험 → 리뷰어 하나 → 병합·push(메모리 "Spec first", "Token budget: one reviewer", "Merge feature branches ASAP").
- "선행"이 끝나지 않은 단계는 착수하지 않는다. 선행이 늦으면 막힌 것만 미루고 다음 단계로 간다.

## 20.2 런타임

| 단계 | 내용 | 선행 | 완료 기준 |
|---|---|---|---|
| PU0 | 이 스펙 확정, 리뷰 반영, 다른 문서 개정 요청(23장) | — | 리뷰 지적 반영, 24장 기록 |
| PU1 | `PlumeVm`(7.9–7.15절): 바이트코드 형식·조립기·검증기·해석기(스칼라·SSE2·AVX2·NEON)·기본 연산 98개·외부 함수·영속 ID 연산·출력 압축·chunk 병렬·NaN 검사·통계 scope | Core·Task(완료) | 22.2절 VM 다섯 묶음(연산·폭·분할·검증기·UE 대조)과 noise golden, 초월 함수 정확도 측정값을 7.13절에 기록 |
| PU2 | `Plume` 뼈대: 타입 등록표, 매개변수 저장소·결합, `ParticleSet`(SoA·이중 버퍼·할당 모드), ID 표 | PU1 | 저장소 결합·변경 표지 시험, 데이터셋 layout·stride 시험 |
| PU3 | 자산 타입 전부(4장, 리플렉션·쿠킹 형식 틀), `PlumeSchema`(노드 종류·연산 표 100개·핀 타입) | PU2, NodeGraph NG0–NG3(완료) | 자산 저장·읽기 왕복, 노드 종류 등록·핀 검사 |
| PU4 | `PlumeCompiler` CPU 경로: 사본·합성·static·맵 이력·IR·최적화·VM 백엔드, 즉시 상수, 메시지·고침, 컴파일 캐시. 기본 모듈 첫 묶음(19장: Emitter State·Spawn Rate·Spawn Burst·Initialize Particle·Shape Location·Add Velocity·Gravity·Drag·Solve Forces and Velocity·Particle State·Scale Color·Scale Sprite Size·SubUV Animation·Sprite Rotation Rate) | PU3 | 그래프 텍스트 → 컴파일 → 실행 golden, 맵 이력 오류 시험(쓰지 않은 속성 읽기·이름공간 권한), 즉시 상수 변경이 재컴파일 없이 반영 |
| PU5 | CPU 시뮬레이션: `SystemBatch`·`SystemInstance`·`EmitterInstance`, 상태 기계, 생성(보간 셋), 죽음·압축, 영속 ID, 이벤트, 로컬 공간·LWC tile, 경계 셋, warmup·seek·고정 틱·결정성. `EnginePlume`: 월드 관리자·tick 연결·`EffectComponent`(필드·API — `poolMethod` 필드는 여기서 두되 None만 동작하고 다른 값은 PU12 전까지 경고 로그와 함께 None으로 처리) | PU4, World tick phase(EngineRuntime 완료) — 세부 단계는 8.14절 | World 없는 호스트 golden, 결정성 bitwise 동일(두 번 실행·chunk 크기 바꿔도), 상태 전이 표 전부, 컴포넌트 API 시험 |
| PU6 | 첫 화면: Sprite 렌더러(CPU 데이터), `PlumeSpriteVertexInput`, 머티리얼 사용 대상, CPU 정렬, cutout 굽기 | PU5, Renderer RS5(반투명), MaterialSystem 입자 공급 값(PUR2) | Sandbox 장면 기준 영상(두 경로·네 backend), 정렬 결정성 |
| PU7 | Ribbon·Mesh·Light 렌더러(CPU), motion vector, 메시 flipbook | PU6, RS4 간접 draw(완료) | 렌더러별 기준 영상, motion vector 시험 장면 |
| PU8 | 데이터 포트 틀 + 등급 A 포트(9.4절) | PU5, Mesh·Animation·Physics 질의 | 포트마다 CPU golden, 외부 등록 예제 포트 |
| PU9 | GPU 시뮬레이션: HLSL 백엔드, `PlumeGpuSimulator`, 인스턴스 수·free ID·간접 인자·GPU 정렬·readback, 반투명 지연, GPU 렌더러 경로(sprite·ribbon GPU 초기화·mesh), 등급 A 포트의 GPU 함수, GPU 전용 Texture 계열 포트 | PU7, PU8, ShaderSystem compute 컴파일, EngineShaders A21 정렬, RenderGraph async compute | 같은 효과 CPU·GPU 결과 허용 오차 일치, GPU 기준 영상, readback 지연 n프레임 시험 |
| PU10 | 시뮬레이션 단계·격자: 단계 필드 전부, 단계 묶음 반복, 등급 B 격자 포트(Grid2D/3D·Neighbor·Raster·RenderTarget 계열) | PU9 | 격자 예제(연기 2D·입자 이웃 질의) golden·기준 영상 |
| PU11 | 효과 채널(처리기 셋·포트·게임 API), 매개변수 컬렉션, 등급 B 나머지 포트(`VectorFieldPort`는 PU15 — PUD516). 나눔은 12.10절 | PU9(GPU 쪽만 — PUD517) | 채널 tick 순서 gate 시험(현재·이전 프레임), 컬렉션 값 전파 |
| PU12 | 규모: 품질 CVarGroup, `PlatformFilter`(쿠킹 거르기 포함)와 `PlatformSetPort`(9.4절), 스케일 프로필·판정·컬링 반응·전역 예산, 풀링, cull proxy | PU5, TargetProfiles, CVarSystem | 판정 시험(거리·수·가시성·예산), 풀 세대 검사, 쿠킹 거르기 결과 |
| PU13 | 기록(기록·재생·비교·JSON·포트 기록 hook)과 `RecordingReaderPort` | PU9 | 기록 두 번 비교 0 차이(결정성 시스템), 재생 기준 영상 = 실시간 |
| PU14 | 해석 이미터: 자산·모듈 27종·분포 표현식·CPU SIMD·GPU 경로 | PU9 | 모듈별 golden(UE 식), CPU·GPU 일치 |
| PU15 | Component·Decal·Volume 렌더러, 등급 C 포트, 벡터장 자산, 애니메이션 알림, Sparks 노출 | PU9, 각 포트 선행 | 렌더러 기준 영상, 포트별 시험 |

## 20.3 편집기

| 단계 | 내용 | 선행 | 완료 기준 |
|---|---|---|---|
| PU16 | `EditorPlume` 틀: 여는 함수, 시스템 편집기 창·배치 v30·툴바·명령·단축키, 미리보기 viewport·재생 제어·겹쳐 그리기, 저장·컴파일 대기 | PU6, NodeGraph NG7, Renderer RS14(완료), Strata 셸 | 스냅샷으로 배치·툴바 확인, 명령 시험 |
| PU17 | 스택 모델·화면: 묶음·모듈·입력(값 종류 전부)·렌더러·문제·고침·drag·복사·검색 | PU16 | 스택 모델 headless 시험(그래프 ↔ 스택 왕복), 스냅샷 |
| PU18 | 개요 그래프, 매개변수 패널, User Parameters·계층 편집기, 이미터 추가(자산 고르기 화면 18.10절 중 이미터 고르기 부분을 여기서 만들고, 마법사 전체는 PU23) | PU17 | 시험·스냅샷 |
| PU19 | 스크립트 편집기: 배치 v13, Plume 노드 모양 전부, 메뉴(`suggested` 스크립트는 맨 위 Suggested 묶음 — UE bSuggested)·핀 값·매개변수 끌기, Input Preview, Stats, 생성 코드 보기, 노드 디버그 | PU17, NG7 | 그래프 편집 명령 시험, 스냅샷 |
| PU20 | 타임라인, 커브 탭·커브 그림·그라데이션 편집기 연결, 분포 편집기 | PU17, EditorCurve(PUR6) | 시험·스냅샷 |
| PU21 | 인라인 모듈, 버전(패널·갱신·변환 hook·이름 대응표), 상속·병합, 매개변수 라이브러리 | PU19 | 병합 규칙 표의 항목마다 시험 |
| PU22 | 디버거: HUD·Outliner·속성 표·캡처·원격 연결·VM 추적, 성능 측정 표시 | PU17, TraceSystem | 시험·스냅샷 |
| PU23 | 굽기·기록 보기, 규모 모드, 검증 규칙 26종 + Plume 추가, 마법사·자산 고르기, 그 밖 편집기(컬렉션·라이브러리·템플릿·채널), thumbnail, commandlet | PU13, PU14, PU12 | 시험·스냅샷 |
| PU24 | 라이브러리 완성(25장 전수 목록 전부·P 등급 자산을 UE 편집기 기록과 대조), 시연 장면, UE 대조 효과 셋 성능 측정 | 위 전부 | 22.4절 성능 기준, 시연 장면 기준 영상 |

## 20.4 지금 착수할 수 있는 것

PU0 다음 PU1–PU5는 Rocks 쪽 선행이 이미 끝나 있다(Core·리플렉션·NodeGraph NG0–NG3·World tick). 화면이 필요한 PU6부터는 Renderer·MaterialSystem 쪽 확인(PUR2)이 먼저다.
