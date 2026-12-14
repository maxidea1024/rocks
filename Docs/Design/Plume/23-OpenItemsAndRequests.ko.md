# 23. 요청·열린 항목

## 23.1 다른 문서 개정 요청

PU0에서 각 문서 담당 세션에 알린다(대상 세션을 모르면 전체 공지 — 메모리 "Broadcast when session unknown"). 요청은 그 문서가 받아 적을 때 닫는다.

| ID | 대상 문서 | 요청 | 필요한 단계 |
|---|---|---|---|
| PUR1 | ComponentCatalog | `EffectComponent`(CD16)를 `EnginePlume` 위치로 카탈로그에 등록, 필드는 12.1절. 08장 185행 CR38의 "VFX 문서(없음)"를 이 문서로, 09장 119행 cull proxy 설명을 11.7절로 연결 | PU5 |
| PUR2 | MaterialSystem 6장 | 입자 문맥 공급 값 목록(10.8절)이 모두 있는지 확인, 없는 값 추가. `Plume` 머티리얼 사용 대상 flag | PU6 |
| PUR3 | EngineShaders | 영역 "A36 Plume"(`Engine/Shaders/Private/Plume/`) 추가, SLQ3의 "Niagara 셰이더 후속"을 이 문서로 연결 | PU6 |
| PUR4 | Renderer(광원) | MegaLights 대응 기능이 생기면 Light 렌더러의 많은 광원·그림자 flag(UE `bAllowMegaLights`·`bMegaLightsCastShadows`, 10.6절)를 연결할 자리 | 후속 |
| PUR5 | Renderer 40장 HV 설계 장 | A25가 이종 볼륨(HV)을 별도 설계 장으로 두기로 했으므로(40.1.4절), 그 장에 입자 볼륨 입력(입자마다 볼륨, step·조명 다운샘플·그림자 step·bias, binding 셋 — 10.7절)을 넣어 달라는 요청 | PU15 |
| PUR6 | Strata 9.3절 묶음 F·UiToolkit | 이미 계획된 공용 `EditorCurve`에 Plume이 쓰는 것을 넣어 달라는 요청: 여러 커브 원천을 한 편집기에 모으는 어댑터 interface, 그라데이션(색 커브) 편집기(UiToolkit 15장 "없음"), 분포(상수·범위·커브) 값 위젯 | PU20 |
| PUR7 | Sparks LSP | 효과 자산 User 매개변수 이름 자동완성·형 검사 | PU15 |
| PUR8 | Animation | 클립 알림 틀에 효과 알림 두 종류(한 번·구간) 등록 | PU15 |
| PUR9 | 컷신(SequencePlayer·`EditorSequence`) | 효과 트랙(시스템 생성 구간·User 매개변수 트랙 — UE `NI/Public/MovieScene/`)·기록 트랙. 재생은 `DesiredAge` seek, 굽기는 13장. 트랙 모델은 18.3절 효과 타임라인과 공유(PUD27) | 후속 |
| PUR10 | TraceSystem·개발 연결 | `Plume` 채널, 원격 디버거 명령 채널(대상 장치 효과 목록·캡처 요청·속성 표 응답) | PU22 |
| PUR11 | ShaderSystem | Plume compute 셰이더 종류(시뮬레이션·정렬 키·간접 인자·격자 단계)와 퍼뮤테이션 축, 원문 직접 생성 셰이더의 캐시 키 규칙 | PU9 |
| PUR12 | Renderer(장면 흐름) | GPU 시뮬레이션 지점 셋(view 준비 전·뒤·불투명 뒤, 8.11절) hook과 깊이·GBuffer·장면 색 읽기 허용, 반투명 지연(1프레임) 계약 | PU9 |
| PUR13 | ShaderSystem(또는 MaterialSystem) | 셰이더 산술 의미 공용 표 `ShaderMathSemantics`(정밀도·NaN·정수 나눗셈 0·초월 함수 허용 오차)의 소유 문서 정하기. 머티리얼·Plume HLSL 백엔드·PlumeVm이 같이 따른다(6.7절) | PU4 |
| PUR14 | RocksStrata 9장(9.3절 묶음 F 표) | 편집기 줄 `EditorPlume` 추가: 선행 `GraphView`·NodeGraph NG7·미리보기 viewport(ST9b)·`EditorCurve`, 이 문서 PU16–PU23 | PU16 |
| PUR15 | BuildTargets | `PlumeRender` ClientOnly 배치와 Server 타깃 링크 검사에 Plume 모듈을 넣는 확인(3.3절) | PU6 |

## 23.2 열린 항목

| ID | 내용 | 정하는 때 | 지금 기본 |
|---|---|---|---|
| PUO1 | 기본 콘텐츠 1,157개 중 로컬에 있는 것은 154개(등급 L), 나머지는 gitdeps 경로만 있다(등급 P — 25장). P 등급 자산의 입력·식 미확인 | PU4 착수 전 — GitDependencies로 Niagara 콘텐츠를 받아(UE 클론의 git 상태는 건드리지 않음) UE 편집기에서 열어 기록 | 이름·폴더는 25장, 식은 Stateless C++ 27종·코드 경로를 근거로 시작 |
| PUO2 | 결정성 범위: x64·Arm64 사이 bitwise 동일까지 보장할지(FMA 융합·초월 함수 구현 차이) | PU1 측정 뒤 | 같은 아키텍처 안 bitwise, 아키텍처 사이는 허용 오차 |
| PUO3 | GPU 시뮬레이션 결정성(UE도 보장 안 함) — 기록·네트워크에 쓰이는지 | PU9 | 보장 안 함, 결정성 flag 켠 시스템은 GPU 이미터에 경고 |
| PUO4 | Fluids 플러그인(UE `NiagaraFluids` 계열, 기본 클론 밖) 도입 시점 | PU10 뒤 | 범위 밖(1.4절), 격자 포트만 준비 |
| PUO5 | UI 렌더러(UE `NiagaraUIRenderer`, 실험) | UI 툴킷이 위젯 안 입자 그리기 방식을 정한 뒤 | 후속 |
| PUO6 | OpenVDB 출력(외부 라이브러리 반입 여부) | 볼륨 굽기가 필요할 때 | 후속 |
| PUO7 | 영속 ID 할당: chunk별 free ID 구간 vs 원자 연산(결정성 이미터는 행 index 순 배정으로 고정 — 7.6절) | PU5 측정 | chunk별 구간(잠금 없음) |
| PUO8 | `DataTablePort`: Rocks 데이터 표 자산 형식 | 데이터 표 자산 스펙이 생길 때 | 등급 C, 그 전엔 배열 포트로 대신 |
| PUO9 | GeometryCache 렌더러(10.7절): Rocks에 geometry cache 자산이 없다 | geometry cache 자산 스펙이 생길 때(메시·애니메이션 에셋 문서) | 렌더러 설정·binding만 정의, 그리기는 자산 뒤 |

## 23.3 미확인 목록

로컬 UE 5.8 클론으로 확인하지 못한 것. 착수 단계에서 확인하고 이 표를 지운다.

| 항목 | 이유 | 확인 방법 | 단계 |
|---|---|---|---|
| P 등급 모듈·동적 입력·함수의 입력·기본값·식 | uasset이 gitdeps 경로로만 있음 | GitDependencies 콘텐츠 + UE 편집기 | PU4·PU24 |
| UE 기준 영상·성능 값 | 장비에서 UE 실행 필요 | 같은 장비에서 UE Development 빌드 캡처·측정 | PU6·PU24 |
| 템플릿 시스템·이미터·동작 예제의 구성 | 대부분 P 등급 | 위와 같음 | PU23 |
| 초월 함수 ulp 허용치 | UE VectorVM이 플랫폼 수학 라이브러리를 씀 | PU1에서 UE 값 표 생성·비교 | PU1 |
