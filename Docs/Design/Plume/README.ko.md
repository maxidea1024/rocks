# Plume — VFX 시스템 설계

기준일: 2026-12-25 · 개정 127 · 상태: **PU7 세부 단계(PU7a–e)와 PU7a Ribbon·Mesh·Light 렌더러 자산·binding·layout·경계 설계·설계 리뷰 반영(개정 127 — 10.14절, PUD215–PUD221, PUR16, 24.107절), PU6b cutout 굽기 구현·구현 리뷰 반영(개정 126 — 10.13절 정정, 24.106절 — `ComputeConvexHull2D`·`BakePlumeCutout`·이미터 처리기·시스템 처리기 cutout 교환(처리기 버전 2)·Build 의존 hook·경고 code 둘, 너겟 경고 칸·렌더러 중복 제거·시스템 패키지 안 이미터만), PU6b cutout 굽기 설계·설계 리뷰 반영(개정 125 — 10.13절, PUD206–PUD214, 24.105절 — 2D 볼록 껍질·굽기 함수·이미터·시스템 패키지 cutout 쿠킹·텍스처 Build 의존, 머티리얼 찾기는 PU17·미리보기는 PU16), PU6a 렌더러 자산(Sprite 렌더러 속성·binding·머티리얼 매개변수 struct·enum 열하나), binding 이름 함수, 컴파일 요청 렌더러 이름(`rendererAttributes`·`rendererPreviousAttributes`)·이전 값 합성·키, 런타임 Sprite layout·경계 서술 구현·구현 리뷰 반영(개정 124 — 10.12절, PUD203 정정·PUD205, 24.104절), PU6 세부 단계(PU6a–e)와 PU6a 렌더러 자산·binding·컴파일·런타임 layout·경계 설계·설계 리뷰 반영(개정 123 — 10.12절, PUD196–PUD204, 24.103절), PU5h4 효과 생성 함수(`SpawnEffectAt`·`SpawnEffectAttached` — 효과 Actor 수명, 부착 위치 방식 넷, 풀 방식, 그릴 수 없는 World의 null handle), 카탈로그 metadata 구현·구현 리뷰 반영(개정 122 — 8.24절, PUD191–PUD195, 24.102절), PU5h3c 실효 phase 다시 계산(소유자 `phaseOf`·`SetTickBehavior`·부착), solo(subsystem `SetEffectSolo`·`TickSoloEffect`, 보조 tick, 프레임마다 정확히 한 번 — phase 항목 0 priority −2), 시간(`AdvanceSimulation`·나이 setter·seek), 시스템·이미터 고정 경계, 필드 리플렉션 쓰기 반영 구현·구현 리뷰 반영(개정 121 — 8.23절, PUD183–PUD190, 24.101절), PU5h3b2 시스템 쿠킹 처리기(`PlumeSystemCookProcessor` — 호출 대상 미리 열기·쿠킹 선택 컴파일·에셋 너겟 컴파일 캐시·처리기 경고), 호출 대상 Build 의존 hook, 로드 왕복(PUD182) 구현·구현 리뷰 반영(개정 120 — 8.22.12절, PUD178–PUD182, 24.100절), PU5h3b1 `EffectComponent` 매개변수(`Set*`·`Get*` 열 가지, 이름 규칙, `parameterOverrides` — 새 인스턴스는 warmup 전에 적용)·첫 tick 소유 Actor 속도(활성 때·phase 항목) 구현·구현 리뷰 반영(개정 119 — 8.22.12절, 24.99절), PU5h3a `EffectComponent` 뼈대(필드·미룬 필드, 자산 slot 6, 자동 활성, `Activate` 단계 1–8, 수명 API, 완료 한 번·`systemFinished`·자동 파괴, 해제, `SetSystem`, 모듈 catalog의 subsystem) 구현·구현 리뷰 반영(개정 118 — 8.22.12절, PUD170–PUD177, 24.98절), PU5h2 `EnginePlume` 모듈(`PlumeWorldSubsystem` phase 항목·묶음 표·강등·완료 알림·World 끝 정리, 자산 → 실행 설정 `PlumeSystemRuntimeData`) 구현·구현 리뷰 반영(개정 117 — 8.22.11절, PUD166–PUD169, 24.97절), PU5h1 기반(World subsystem tick 함수 ERD195, 호스트 무리 tick `BeginFrame`·`TickGroup`·`EndFrame`, `MoveInstance`, 인스턴스 setter) 구현·구현 리뷰 반영(개정 116 — 24.96절), PU5h World 연결·`EffectComponent` 설계·설계 리뷰 반영(개정 115 — 8.22절, PUD159–PUD165, PUO21–PUO24, EngineRuntime ERD195 요청, 24.95절), PU5g4 이벤트 런타임(생성기 이벤트 데이터셋, 해시 생성 수, SpawnedParticles·EveryParticle 실행, 쉬는 이미터 비우기, `emitterOrder` 실행 순서, `CarryIds`, 쿠킹 시험) 구현·구현 리뷰 반영(개정 114 — 24.94절, 미빌드), PU5g3 결과 형식 판 6(처리기 스크립트, `EventGenerators`·`EventHandlers`·`EmitterOrder` 구역 쓰기·읽기·읽기 검사) 구현·구현 리뷰 반영(개정 113 — 24.93절), PU5g2 이벤트 번역·합성(쓰기·읽기 낮추기, 처리기 두 모드, link 이벤트 데이터셋, 생성기·원천·layout 검사, 실행 순서) 구현·구현 리뷰 반영(개정 112 — 24.92절), PU5g1 이벤트 처리기 요청(처리기·실행 모드 에셋, 요청 검사, 메시지 code 일곱, 컴파일 키, 자산 요청) 구현·구현 리뷰 반영과 렌더러 계약 정리(10.8절 static bool·매개변수 덮어쓰기, 10.9절 렌더러 view별 정렬·컬링 — Renderer 53.13절 FU13 대조)(개정 111 — 24.91절), PU5g 이벤트(생성기·처리기·실행 순서) 설계·설계 리뷰 반영(개정 110 — 8.21절·24.90절, PUD154–PUD158), PU5f 시간·결정성(PU5f1 묶음 시간, PU5f2 solo·전진·warmup, PU5f3 나이 갱신) 구현·구현 리뷰 반영(개정 109 — 8.20.7절·24.89절), PU5f 시간·결정성 설계·설계 리뷰 반영(개정 108 — 8.20절·24.88절, PUD148–PUD153), PU5e 공간·경계(PU5e1 소유자 값·LWC tile, PU5e2 tile 다시 정하기, PU5e3 이미터·시스템 경계) 구현·구현 리뷰 반영(개정 107 — 24.87절), PU5e 설계(개정 106 — 8.19절, PUD145–PUD147, 설계 리뷰 24.86 반영), PU5d 생성 세부(PU5d1 보간 생성 컴파일 link·결과 형식 판 5, PU5d2 런타임 이전 값, PU5d3 생성 세부 확인) 구현·구현 리뷰 반영(개정 105 — 24.85절), PU5d 생성 세부 설계·설계 리뷰 반영(개정 104 — 8.18절·24.84절, PUD141–PUD144), PU5c2 인스턴스 일시정지 구현·구현 리뷰 반영(개정 103 — 24.83절), PU5c1 인스턴스 수명 조작 구현·구현 리뷰 반영(개정 102 — 24.82절), PU5c 인스턴스 상태 기계 설계·설계 리뷰 반영(개정 101 — 8.17절·24.81절, PUD137–PUD140), PU5b3 이미터 tick·이미터 스크립트·호스트(`PlumeSimulationHost`) 구현·구현 리뷰 반영(개정 100 — 24.80절), PU5b2 시스템 묶음(`PlumeSystemBatch`·시스템·이미터 인스턴스) 구현·구현 리뷰 반영(개정 99 — 24.79절), PU5b1 엔진 값 공급·시드 규칙·스크립트 입력 계획 구현·구현 리뷰 반영(개정 98 — 24.78절), PU5b 시뮬레이션 핵심 설계(개정 97 — 8.16절, PUD132–PUD136), PU5a 인스턴스 매개변수 구현·구현 리뷰 반영(개정 96 — 24.76절), PU5 세부 단계(8.14절)·PU5a 인스턴스 매개변수 데이터셋 설계(개정 95 — 8.15절), PU4e2 구현·리뷰 반영(24.24절), PU4e3 결과 형식(a 쓰기·읽기, b 읽기 검사 시험)·리뷰 반영(24.25절), PU4e4 컴파일 키(a)·캐시(b) 구현·리뷰 반영(24.26절), PU4e5 메시지 위치(a)·문구(b) 구현·리뷰 반영(24.27절), PU4f 기본 모듈 설계·리뷰 반영(6.12.13절·24.28절), PU4f1a 스크립트 원본 가져오기(`PlumeCook`)·리뷰 반영(24.29절), PU4f1b 갱신만 읽는 속성 기본값(6.12.13절)·리뷰 반영(24.30절), PU4f1c1 공용 fixture·고정 id 테이블·golden 틀·Gravity Force·리뷰 반영(24.31절), PU4f1c2 엔진 패키지 검사·리뷰 반영(24.32절), PU4f2 입자 생성 모듈 설계·리뷰 반영(6.12.15절·24.33절), PU4f2a 라이브러리 enum 등록·무작위 함수 다섯(6.12.15절)·리뷰 반영(`Plume.Op` `pinTypes` — 24.34절), PU4f2b1 공간 함수 다섯·Gravity Force Coordinate Space(6.12.15절)·리뷰 반영(24.35절 — 함수 안 외부 상수 접기, 호출 같은 이름 입력·출력 PUD100)·구현 리뷰 반영(24.36절 — 공개 키 규칙·상수 접기 범위), PU4f2b2 회전 함수 아홉·`TransformStack_Rotation` 구현(6.12.15절 — PUD101·PUD102)·리뷰 반영(24.37절 — 아는 이름 함수 매개변수 PUD103, 삼각 함수 VM probe bit PUD104)·구현 리뷰 반영(24.38절 — PUD103 UE 차이 명시, 행별 입력·의미 시험), PU4f2c Add Velocity 설계(6.12.16절 — 스크립트 변수 기본값 모드 PUD105, 함수 넷, 모듈 의존 PUD106)·리뷰 반영(24.39절 — binding 푸는 틀·안쪽 읽기, 숨은 핀 기록, Gravity 의존 값)·PU4f2c1 기본값 모드 구현·구현 리뷰 반영(24.40절 — 컴파일 상수 binding, 둘째 마디 Module, 입구 진단·숨음은 노드 틀 테이블, 2차 — 보이는 읽기가 숨은 기록을 명시로, 숨음은 원래 모드·`Engine.` 이름), PU4f2c2 함수 넷 구현(그래프 UE 1.1 대조 정정)·구현 리뷰 반영(24.41절), PU4f2c3 Add Velocity 1.2·모듈 의존 구현·구현 리뷰 반영(24.42절 — seed 셋 시험, probe bit 단언), PU4f2d Initialize Particle 설계(6.12.17절 — Custom 기본값·입구 평가 PUD107, 생성 단계 속성 Binding PUD108, 색 함수 셋)·설계 리뷰 반영(24.43절 — static 기본값 UE 값, 입구 평가 등록 차례, d1a·d1b, 2차 반영 24.43절 2차 테이블), PU4f2d1a 읽는 자리 Custom 기본값 핀·`Begin Defaults`·메시지 넷·컴파일러 버전 8 구현·구현 리뷰 반영(24.44절 — 속성 판정 통일, `BeginDefaultsShared`, 항목 없는 연결 컴파일), PU4f2d1b 호출 입구 평가·생성 단계 속성 Binding·Custom·컴파일러 버전 9 구현(24.45절), PU4f2d1b 구현 리뷰 반영(24.45절 — 비활성 노드·맵 핀 빈 코드 노드 걷기, 구간 없음 진단, 컴파일러 버전 10, 시험 빈틈 T1–T14 보강), PU4f2d2 색 함수 셋·`PlumeHsvToRgbInput` 구현·구현 리뷰 반영(24.46절 — `suggested` 필드, 사슬 차례 시험), PU4f2d3 Initialize Particle 1.0·`dataPort` 맵 읽기 막음·생성 단계 입자 속성 PUD108 값을 쓴 속성으로·컴파일러 버전 11 구현·구현 리뷰 반영(24.47절 — UE `If` 노드, 묶음 전파 간선 단언, 연결 Custom 합성 시험, PUO18), PU4f2e·PU4f2f Shape Location 설계(6.12.18절 — 함수 아홉과 모듈 전체로 다시 나눔 PUD109)·설계 리뷰 반영(24.48절 — vec4 성분, 같은 이름 Input 차례), PU4f2e Shape Location 함수 아홉 구현·구현 리뷰 반영(24.49절 — UE 그래프 변환 도구 `Tools/PlumeUeGraphImport/`, 컴파일러 변경 없음), PU4f2f Shape Location 모듈 설계(6.12.19절 — 옛 버전 호출·enum 값·데이터 포트 입구·변환기 모듈 규칙, 세부 f1–f4)·설계 리뷰 반영(24.50절 — 막힌 포트 마커, vec3 ↔ position Convert, 곡선 기본값 PU8 PUD114, 재리뷰 — 마커 판정 차례·막는 자리), PU4f2f1 Shape Location 모듈 원본·패키지·막힌 포트 마커·PUD115 구현(개정 69)·구현 리뷰 반영(24.51절), PU4f2f2a Sphere golden·구현 리뷰 반영(24.52절), PU4f2f2b Box/Plane golden·구현 리뷰 반영(24.53절), PU4f2f2c Cylinder·PU4f2f2d Cone golden·구현 리뷰 반영(개정 72 — 24.54절), PU4f2f3 Ring/Disc·Torus golden·구현 리뷰 반영(개정 73 — 24.55절), PU4f2f4 공통 변환 golden·구현 리뷰 반영(개정 74 — 24.56절), PU4f3 입자 갱신 힘·적분 모듈 설계·설계 리뷰 반영(개정 75 — 6.12.20절·24.57절), PU4f3a–PU4f3e 기반·함수 셋·Drag·Particle State·Solve·사슬 golden 구현·리뷰 반영(개정 76–81 — 24.58–24.63절, 빌드 대기), PU4f4 입자 갱신 외형 모듈 설계·설계 리뷰 반영(개정 82 — 6.12.21절·24.64절), PU4f4a 구현·리뷰 반영(개정 84 — 24.65절, 빌드 대기), PU4f4b 설계 리뷰 반영(개정 85 — 24.66절), PU4f4b 구현·리뷰 반영(개정 86 — 24.67절), PU4f3–PU4f4b 묶음 빌드·시험 정정(개정 87 — 24.68절, 814개 통과), PU4f5 이미터 생성 모듈 설계(개정 88 — 6.12.23절)·설계 리뷰 반영과 PU4f5a 구현(개정 89 — 24.69절, PUD125), PU4f5d 시스템 상태 모듈(System State·System Change State) 설계·구현·구현 리뷰 반영(개정 93·94 — 6.12.25절·24.74절), PU4f5c 이미터 상태 모듈(Emitter State·Emitter Change State) 설계·구현·구현 리뷰 반영(개정 91·92 — 6.12.24절·24.72절), PU4f5b Spawn Rate·Spawn Burst Instantaneous·무작위 함수 둘·시스템 여러 프레임 bench 구현·구현 리뷰 반영(개정 90 — 24.70절), PU4f4b SubUV Animation 설계(개정 83 — 6.12.22절), PU4f2b1 공간 함수 설계(6.12.15절)**(결정 PUD1–PUD104 권장안으로 확정, PU4b1 구현 리뷰 반영 — 24.7절). PU0 끝, PU1 `PlumeVm` 구현·시험 끝(개정 3에 구현 정정 반영), PU2 `Plume` 뼈대(5.8절) 완료, PU3a 자산 클래스(4.11절) 완료, PU3b 스크립트 그래프 스키마(6.11절) 완료, PU4a 컴파일러 IR·VM 백엔드(6.12절) 완료, PU4b1 그래프 앞단 틀(6.12.4절) 완료, PU4b2 연산 낮추기(6.12.5절) 완료(구현 리뷰 반영 — 24.8절), PU4c 호출과 즉시 상수 설계(6.12.7절), PU4c1 호출 인라인·별칭·static 전파 완료(구현 리뷰 반영 — 24.10절), PU4c2 즉시 상수·`Plume.Assignment`·번역기 상수 완료(구현 리뷰 반영 — 24.11절, 메시지 code 43개), PU4d 최적화·이전 값·Plume 코드 설계(6.12.9절 — PU4d1–PU4d4, 설계 리뷰 반영 — 24.12절). PU4d1 IR 최적화(조립기 공통식·VM 접기·상수 조건 select·리터럴 한도) 완료(구현 리뷰 반영 — 24.13절). PU4d2 `Particles.Initial.`·`Particles.Previous.` 완료(구현 리뷰 반영 — 24.14절). PU4d3 Plume 코드 구문(어휘·파서·나무 글, 메시지 code 47개) 완료(구현 리뷰 반영 — 24.15절). PU4d4a Plume 코드 노드 틀(위치 메시지·`expression`·핀·지역·타입·연산·식 꼴, 메시지 code 61개) 완료(구현 리뷰 반영 — 24.16절). PU4d4b1 Plume 코드 내장 함수(함수 틀·수학·행렬) 완료(구현 리뷰 반영 — 24.17절). PU4d4b2 Plume 코드 난수·해시(`rand`·`rand_float`·`rand_int` seed 판 포함·`hash`·`hash_float`) 완료(구현 리뷰 반영 — 24.18절, PUO11). PU4d4c1 Plume 코드 맵 읽기(가장 긴 앞부분 이름·모은 테이블·모으기 반복) 완료(구현 리뷰 반영 — 24.19절, PUO12). PU4d4c2 Plume 코드 맵 쓰기(아는 이름만·성분·복합 대입·맵 출력 사슬) 완료(구현 리뷰 반영 — 24.20절). PU4d4d Plume 코드 `if`·`for`(두 쪽 select 합치기·seed 호출 번호 실행 값·상수 펼침·중첩 곱 상한 256) 완료(구현 리뷰 반영 — 24.21절). PUO12 닫음(PUD80 — 코드 읽기는 떨어진 값을 기록하지 않음). PU4e 합성·결과 형식·캐시·메시지 설계(6.12.11절 — PU4e1–PU4e5).

Plume은 Rocks의 VFX(입자 효과) 시스템이다. UE 5.8 Niagara에 대응한다(사용자 결정 2026-12-14: "언리얼의 나이아가라 시스템을 도입해야함. 이름은 Plume임"). 범위는 런타임만이 아니라 Rocks Strata 안의 편집기까지 완성하는 것이다. 이 문서는 UE 5.8.4 원본 조사(2장)를 바탕으로 Plume의 데이터 모델·실행 모델·렌더·게임 연결·편집기·단계를 정한다.

| 항목 | 내용 |
|---|---|
| 기준 문서 | [전체 계획](../EngineImplementationPlan.ko.md) 21절 · [컴포넌트 도입](../ComponentCatalog/08-OutsideFolder.ko.md) CD16·CR38·CM21 · [노드 그래프](../NodeGraph/README.ko.md) · [머티리얼 시스템](../MaterialSystem/README.ko.md) · [렌더러](../Renderer/README.ko.md) · [Rocks Strata](../RocksStrata/README.ko.md) · [머티리얼 에디터](../MaterialEditor/README.ko.md) · [엔진 셰이더](../EngineShaders/README.ko.md) SLQ3 |
| UE 기준 | 로컬 클론 `C:\github\UnrealEngine` 5.8.4 `release`(commit `f45729c0b6f0`) |
| 코드 기준 | `origin/feature/engine-runtime` `48ef381d7`(2026-12-14) |
| 이름 | 시스템 이름 **Plume**. 모듈·타입 접두 `Plume`. 효과 컴포넌트는 CD16의 `EffectComponent` 그대로. UE 이름은 3장 대응 테이블과 근거 열에만 적는다 |
| 식별자 | 단계 PU0–PU24(20장), 결정 PUD1–PUD221(21장), 다른 문서 개정 요청 PUR1–PUR16(23장), 열린 항목 PUO1–PUO24(23장) |

## UE 경로 약어

| 약어 | 경로 |
|---|---|
| `NI/` | `Engine/Plugins/FX/Niagara/Source/Niagara/` |
| `NIC/` | `Engine/Plugins/FX/Niagara/Source/NiagaraCore/` |
| `NIS/` | `Engine/Plugins/FX/Niagara/Source/NiagaraShader/` |
| `NIV/` | `Engine/Plugins/FX/Niagara/Source/NiagaraVertexFactories/` |
| `NIE/` | `Engine/Plugins/FX/Niagara/Source/NiagaraEditor/` |
| `NIW/` | `Engine/Plugins/FX/Niagara/Source/NiagaraEditorWidgets/` |
| `NISH/` | `Engine/Plugins/FX/Niagara/Shaders/` |
| `NICT/` | `Engine/Plugins/FX/Niagara/Content/` |
| `VVM/` | `Engine/Source/Runtime/VectorVM/` |
| `RE/` | `Engine/Source/Runtime/Engine/` |

## 요약

1. **구조는 Niagara 그대로.** 효과 자산 `PlumeSystem`이 이미터 여럿을 담고, 이미터는 단계별 스크립트 묶음(이미터 생성·갱신, 입자 생성·갱신, 이벤트, 시뮬레이션 단계)과 렌더러 목록을 가진다. 스크립트는 모듈(그래프 자산)을 순서대로 쌓은 **스택**이고, 모듈은 이름공간이 있는 매개변수 맵(`Particles.`·`Emitter.`·`System.`·`User.`·`Engine.`)을 읽고 쓴다(4·5장).
2. **두 실행기.** CPU 이미터는 자체 SIMD 벡터 VM `PlumeVm`으로, GPU 이미터는 compute 셰이더로 돈다. 시스템·이미터 스크립트는 같은 시스템의 모든 인스턴스를 한 번에 묶어 VM으로 돌린다(UE와 같다, 8장).
3. **컴파일 경로는 UE와 다르다.** UE는 그래프 → HLSL → 셰이더 컴파일러(VectorVM 백엔드) → 바이트코드다. Plume은 그래프 → typed IR → (VM 바이트코드 | HLSL) 두 백엔드로 바로 간다. 전체 계획 21절 "typed module IR에서 CPU bytecode·GPU shader를 생성"을 따른 것이고, HLSL을 다시 파싱하지 않아 컴파일이 빠르다(6·7장, PUD5).
4. **렌더러 8종.** sprite·ribbon·mesh·light·component·decal·volume·geometry cache(마지막은 자산이 생긴 뒤 — PUO9). 머티리얼의 입자 공급 기능과 렌더러의 반투명·정렬·간접 draw를 그대로 쓴다(10장).
5. **외부 데이터는 데이터 포트.** UE Data Interface 대응 `PlumeDataPort`가 커브·메시·텍스처·충돌·격자·배열·렌더 타깃 등을 CPU 함수와 GPU 함수 두 형태로 노출한다. UE 5.8 목록 약 80종을 우선순위로 나눠 모두 들인다(9장).
6. **규모 조절.** 품질 수준·플랫폼 필터·스케일 프로필(UE Effect Type)·중요도·거리/가시성 컬링·전역 예산·풀링·cull proxy(11장).
7. **게임 연결.** `EffectComponent`(CD16), Sparks 노출, 효과 채널(UE Data Channel), 매개변수 컬렉션, 프리팹·네트워크 규칙(12장). 기록(UE Sim Cache)·굽기(Baker)(13장), 해석 이미터(UE Stateless/Lightweight Emitter)(14장).
8. **편집기 완성.** UE 시스템 편집기 배치 v30을 그대로 따르는 `EditorPlume`: 미리보기, 개요 그래프, 스택 편집기, 매개변수 패널, 타임라인, 커브, 메시지, 스크립트 통계, 모듈 그래프 편집기(GraphView 위), 인라인 모듈(UE Scratch Pad), 버전·상속, 디버거·속성 테이블·성능, 굽기·기록 보기, 규모 모드, 검증 규칙, 새 효과 마법사(15–18장). 축소하지 않는다.
9. **기본 모듈 라이브러리.** 로컬 클론에는 Niagara 콘텐츠 자산이 일부만 있다(`.uasset` 154개). GitDependencies 목록에는 1,157개 경로가 있어 전수 목록을 25장에 두었다. Plume 라이브러리는 이 목록 전부를 범위로 하고, 이름·입력·기본값은 UE와 같게 Rocks가 직접 만든다. 식 근거는 Stateless 모듈 C++ 구현(27종)과 콘텐츠를 받은 뒤 UE 편집기 기록이다(19장, PUO1).

## 장 목록

| 장 | 내용 |
|---|---|
| [01-Scope](01-Scope.ko.md) | 목적·범위·범위 밖·연결 문서 |
| [02-UnrealSurvey](02-UnrealSurvey.ko.md) | UE 5.8 Niagara 조사: 모듈 규모, 구성 요소, 로컬 클론 한계 |
| [03-TermsAndModules](03-TermsAndModules.ko.md) | 용어 대응 테이블, 모듈 배치·의존 |
| [04-AssetModel](04-AssetModel.ko.md) | 자산 종류·필드·쿠킹 형식 |
| [05-ParametersAndData](05-ParametersAndData.ko.md) | 타입·이름공간·매개변수 저장소·데이터셋 |
| [06-ScriptGraphAndCompile](06-ScriptGraphAndCompile.ko.md) | 스크립트 그래프 schema, 스택 합성, IR, 백엔드, 컴파일 캐시 |
| [07-PlumeVm](07-PlumeVm.ko.md) | 벡터 VM 설계 |
| [08-Simulation](08-Simulation.ko.md) | 실행 모델: 틱, 묶음, 수명, 생성, 이벤트, 시뮬레이션 단계, GPU |
| [09-DataPorts](09-DataPorts.ko.md) | 데이터 포트 틀과 목록 |
| [10-Renderers](10-Renderers.ko.md) | 렌더러 8종, 정렬, 머티리얼 계약 |
| [11-Scalability](11-Scalability.ko.md) | 품질·플랫폼·스케일 프로필·컬링·예산·풀링 |
| [12-GameplayIntegration](12-GameplayIntegration.ko.md) | `EffectComponent`, Sparks, 효과 채널, 컬렉션, 네트워크 |
| [13-RecordingAndBaking](13-RecordingAndBaking.ko.md) | 기록(Sim Cache)과 굽기(Baker) |
| [14-AnalyticEmitter](14-AnalyticEmitter.ko.md) | 해석 이미터(Stateless) |
| [15-EditorFrame](15-EditorFrame.ko.md) | 편집기 모듈, 자산별 편집기, 시스템 편집기 배치·명령·미리보기 |
| [16-StackEditor](16-StackEditor.ko.md) | 스택 모델과 화면 |
| [17-ScriptEditor](17-ScriptEditor.ko.md) | 모듈·함수·동적 입력 그래프 편집기 |
| [18-EditorTools](18-EditorTools.ko.md) | 개요 그래프, 매개변수 패널, 타임라인, 커브, 디버거, 굽기·기록 화면, 규모 모드, 검증, 마법사 |
| [19-ContentLibrary](19-ContentLibrary.ko.md) | 기본 모듈·동적 입력·함수·템플릿 라이브러리 |
| [20-Stages](20-Stages.ko.md) | 단계 PU0–PU24, 선행, 완료 기준 |
| [21-Decisions](21-Decisions.ko.md) | 결정 PUD1–PUD221, 버린 대안 |
| [22-Testing](22-Testing.ko.md) | 시험·검증 방법 |
| [23-OpenItemsAndRequests](23-OpenItemsAndRequests.ko.md) | 다른 문서 개정 요청, 열린 항목, 미확인 |
| [24-Revisions](24-Revisions.ko.md) | 개정 기록 |
| [25-ContentInventory](25-ContentInventory.ko.md) | 부록: UE 5.8 Niagara 콘텐츠 전수 목록(1,157개) |
