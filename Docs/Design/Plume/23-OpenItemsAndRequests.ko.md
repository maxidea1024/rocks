# 23. 요청·열린 항목

## 23.1 다른 문서 개정 요청

PU0에서 각 문서 담당 세션에 알린다(대상 세션을 모르면 전체 공지 — 메모리 "Broadcast when session unknown"). 요청은 그 문서가 받아 적을 때 닫는다. 렌더링 세션 몫(PUR3·PUR4·PUR5·PUR11·PUR12·PUR16, PUR13의 ShaderSystem 부분)은 급한 요청만 받는 규칙에 따라 필요한 단계 직전에 보낸다.

| ID | 상태(2026-12-14) |
|---|---|
| PUR1 | **닫힘** — ComponentCatalog 개정 11(d2aaf80ed): 8.4·8.5·8.7절, 9장 Niagara 행 |
| PUR2 | **닫힘** — MaterialSystem 개정 127(d7c8dfc7b): 10.8절 값 모두 6.9절에 있음, 사용 대상 셋(8.4절). 받은 수정 요청 둘(쿠킹 태그 `VertexInputType`, 편집기 자동 켜기 대신 진단·명령 — MD6)은 10.8절에 반영 |
| PUR3·PUR4·PUR5 | PU6·PU7e 직전에 렌더링 세션에 보냄 |
| PUR11·PUR12·PUR26–PUR29 | PU9 계획(8.25절, 개정 220)과 함께 렌더링 세션에 보냄(2027-01-01) |
| PUR16 | PU7e 설계 때 렌더링 세션에 보냄(2026-12-31) — 접수, VS7 뒤 스펙(입자 프레임 광원 Span, light grid·반투명 볼륨, 상한 통계). 행 가시성에 묶는 줄 덧붙임. PU7e6이 기다림 |
| PUR17 | 렌더링 세션이 받음(2026-12-30) — TS5 구현이 계약을 지키고 시험으로 덮는다. TS5 착수 전이라 TS5 커밋 때 닫는다 |
| PUR18·PUR19 | PU8g5a 구현과 같은 커밋에서 Plume이 문서 줄을 더하고 물리 세션·엔진 런타임 계획 세션에 알림 |
| PUR20 | 트렁크 616361e08e에 들어옴(2026-12-30 — `PlayerController::GetMousePosition`·`GetViewportSize`, 값은 `GameInstance::SetGameScreen`, EngineRuntime ERD266). PU8h2가 소비함(개정 207 — 24.180절) |
| PUR21 | PU6c1 구현과 같은 커밋에서 Plume이 Renderer 23.7절 줄을 더하고 push 때 렌더링 세션에 알림 |
| PUR22 | 렌더링 세션이 끝냄(2026-12-31): (2)는 답만(경계 갱신은 정적 그림자 캐시를 무효로 하지 않음), (1)·(3)은 render-ts3 304615ff02(Renderer 27.10절, 개정 924 — `AddParticlePrimitive` 셋째 인자 `RenderOcclusionTest`, 기본 Automatic이라 Plume 변경 없음, sprite Additive·Modulate는 정렬 안 함). 렌더 묶음 다음 묶음에 트렁크로 들어옴 |
| PUR24 | 렌더링 세션이 끝냄(origin/render-ts3 cb9790da22 — Renderer 53.13절 5.4, 개정 925: `SetRecordsParticleOrder`·`Particles().Orders()`·`OrderIndices`). 렌더 묶음으로 트렁크에 든 뒤 PU6e3b가 씀 |
| PUR25 | PU7e2에서 구현하고 Renderer 23.7절 줄을 같은 커밋에 더함(묶음 API·묶음 단위 바꾸기·메시 칸·칸 묻기, 시험 WorldIntegration_RenderSceneParticle_ResourceGroups). 남은 것: push 때 렌더링 세션에 알림 |
| PUR23 | PU6d3 공용 함수 이동 커밋과 함께 지형 세션·Materials 세션에 알림 |
| PUR6 | **닫힘** — UiToolkit 15장 4절 G16·1.8절 `SColorGradientEditor`(UT6과 함께), RocksStrata 9.3절 `EditorCurve` 줄(3791a9f9a) |
| PUR7 | **닫힘** — SparksTools 개정 21, 13절(ef782beea). 엔진이 User 매개변수 테이블을 사전으로 내보낸다(EI5h 틀). 스크립트 쪽 효과 API는 PU15 전에 Sparks 세션에 알린다 |
| PUR8·PUR9·PUR10·PUR15 | 담당 세션 미상 — 엔진 런타임 계획 세션·로컬라이징 세션에 공지 |
| PUR13 | 소유 문서는 ShaderSystem으로 정해짐(MaterialSystem 16절 MSR20). 테이블이 생기기 전 정본은 MaterialSystem 6.5절(정확히 반올림되는 연산만 상수 접기, NaN·Inf 결과는 접지 않음, 호스트 libm 금지). PU4 때 렌더링 세션에 요청 |
| PUR14 | **닫힘** — RocksStrata 9.3절 묶음 F `EditorPlume` 줄(3791a9f9a) |

| ID | 대상 문서 | 요청 | 필요한 단계 |
|---|---|---|---|
| PUR1 | ComponentCatalog | `EffectComponent`(CD16)를 `EnginePlume` 위치로 카탈로그에 등록, 필드는 12.1절. 08장 185행 CR38의 "VFX 문서(없음)"를 이 문서로, 09장 119행 cull proxy 설명을 11.7절로 연결 | PU5 |
| PUR2 | MaterialSystem 6장 | 입자 문맥 공급 값 목록(10.8절)이 모두 있는지 확인, 없는 값 추가. 머티리얼 사용 대상 `PlumeSprite`·`PlumeRibbon`·`PlumeMesh` | PU6 |
| PUR3 | EngineShaders | 영역 "A36 Plume"(`Engine/Shaders/Private/Plume/`) 추가, SLQ3의 "Niagara 셰이더 후속"을 이 문서로 연결 | PU6 |
| PUR4 | Renderer(광원) | MegaLights 대응 기능이 생기면 Light 렌더러의 많은 광원·그림자 flag(UE `bAllowMegaLights`·`bMegaLightsCastShadows`, 10.6절)를 연결할 자리 | 후속 |
| PUR5 | Renderer 40장 HV 설계 장 | A25가 이종 볼륨(HV)을 별도 설계 장으로 두기로 했으므로(40.1.4절), 그 장에 입자 볼륨 입력(입자마다 볼륨, step·조명 다운샘플·그림자 step·bias, binding 셋 — 10.7절)을 넣어 달라는 요청 | PU15 |
| PUR6 | Strata 9.3절 묶음 F·UiToolkit | 이미 계획된 공용 `EditorCurve`에 Plume이 쓰는 것을 넣어 달라는 요청: 여러 커브 소스를 한 편집기에 모으는 어댑터 interface, 그라데이션(색 커브) 편집기(UiToolkit 15장 "없음"), 분포(상수·범위·커브) 값 위젯 | PU20 |
| PUR7 | Sparks LSP | 효과 자산 User 매개변수 이름 자동완성·형 검사 | PU15 |
| PUR8 | Animation | 클립 알림 틀에 효과 알림 두 종류(한 번·구간) 등록 | PU15 |
| PUR9 | 컷신(SequencePlayer·`EditorSequence`) | 효과 트랙(시스템 생성 구간·User 매개변수 트랙 — UE `NI/Public/MovieScene/`)·기록 트랙. 재생은 `DesiredAge` seek, 굽기는 13장. 트랙 모델은 18.3절 효과 타임라인과 공유(PUD27) | 후속 |
| PUR10 | TraceSystem·개발 연결 | `Plume` 채널, 원격 디버거 명령 채널(대상 장치 효과 목록·캡처 요청·속성 테이블 응답) | PU22 |
| PUR11 | ShaderSystem | 머티리얼이 아닌 모듈이 생성한 compute 원문을 셰이더 집합으로 컴파일·쿠킹하는 길(원문·엔트리·퍼뮤테이션 축·layout 서명이 집합 id를 정함), IEEE 엄격 컴파일 옵션(`-Gis`), Plume compute 셰이더 종류(시뮬레이션·정렬 키·간접 인자·격자 단계) — 8.25.3절 | PU9b |
| PUR12 | Renderer(장면 흐름) | GPU 시뮬레이션 지점 셋(view 준비 전·뒤·불투명 뒤, 8.11절) hook과 깊이·GBuffer·장면 색 읽기 허용, 반투명 지연(1프레임) 계약 | PU9 |
| PUR13 | ShaderSystem(또는 MaterialSystem) | 셰이더 산술 의미 공용 테이블 `ShaderMathSemantics`(정밀도·NaN·정수 나눗셈 0·초월 함수 허용 오차)의 소유 문서 정하기. 머티리얼·Plume HLSL 백엔드·PlumeVm이 같이 따른다(6.7절) | PU4 |
| PUR14 | RocksStrata 9장(9.3절 묶음 F 테이블) | 편집기 줄 `EditorPlume` 추가: 선행 `GraphView`·NodeGraph NG7·미리보기 viewport(ST9b)·`EditorCurve`, 이 문서 PU16–PU23 | PU16 |
| PUR15 | BuildTargets | `PlumeRender` ClientOnly 배치와 Server 타깃 링크 검사에 Plume 모듈을 넣는 확인(3.3절) | PU6 |
| PUR16 | Renderer(광원) | 입자 광원 입력(UE `FSimpleLightArray` — 광원마다 색·반경·지수·노출 역보정 혼합·산란·diffuse·specular, view마다 위치·이전 위치): light grid 단순 광원 목록(그림자 없음)·반투명 볼륨 주입(52장 TLV2 범위 정리가 이름 붙인 의존)·상한과 버린 수 통계(10.6절). Light 렌더러(10.14절 PU7e)가 쓴다 | PU7e 직전 |
| PUR17 | TextureStreaming 4.9절(TS5) | 상주 LOD의 정점·index byte를 상주하는 동안 패키지에 남기는 계약(4.9절 "상주 LOD의 CPU 사본" 줄 — Plume이 더함)을 TS5 구현이 지키고 시험해 달라는 요청. StaticMesh 포트의 편집기 문제 판정이 없는 근거다(PUD359) | TS5 |
| PUR18 | PhysicsModule 4.1절·7.1.32절(PH7b3) | `HitResult` native 칸 `friction`·`restitution`(질의·접촉 hit, 기본 재질 값, `TurnAround`가 지움, 리플렉션 복사·복제에 실리지 않음)과 실패를 알리는 `TryLineTraceFirst`. Plume이 구현하고 문서 줄을 더한다(9.22.4절 — PUD399) | PU8g5a |
| PUR19 | EngineRuntime 15.4절(프레임 차례) | `WorldSubsystem::OnFrameEnd` — PreRender 뒤·파괴 정리 뒤·`ScriptFrameEnd` 앞, pause 중에도, 초기화 차례(UE `OnWorldPostActorTick`). Plume이 구현하고 문서 줄을 더한다(9.22.4절 — PUD403) | PU8g5a |
| PUR20 | EngineRuntime 20.5절(PlayerController, Game Play 세션) | UE 대응 `bool GetMousePosition(float& x, float& y) const`(viewport 전체 기준 커서 픽셀을 입력 원천 `inputSource_`에서 바로 읽음 — 스냅숏 `playerInput_` 아님, 원천이 없거나 `HasMousePosition` 거짓이면 거짓·값 그대로, UE `PlayerController.cpp` 6166)와 `void GetViewportSize(int32& x, int32& y) const`(먼저 0, viewport가 있으면 viewport 전체 크기 — 화면 나눔의 플레이어 rect가 아님, UE 1262). 입력 스냅숏은 Plume 포트 앞 tick과 차례가 없어 프레임이 정해지지 않는다(9.23.4절 — PUD415) | PU8h2 |
| PUR21 | Renderer 23.7절(RS0b4b 렌더 장면) | 입자 행 `AddParticlePrimitive`·`SetParticleBounds`·`ParticleInstanceOf`, 행 자원 `SetParticleResources`·`ParticleMaterialOf`·`FindParticleMaterial`·`FindParticleTexture`, 프레임 공급자 `RenderParticleSource`·`SetParticleSource`(View 뒤·단순 요소 앞), `PrimitiveComponent` 공용 행 값 읽기와 모든 행의 투명 정렬 값, `WantsRenderScenePrimitive`(10.18.3절 — Plume이 구현하고 줄을 더함) | PU6c1 |
| PUR22 | Renderer | 인스턴스 "가림 판정 제외"·"늘 가림 판정" 플래그(UE `CanBeOccluded`, NC:537–548), Particles 행 경계 갱신이 그림자 캐시를 매번 무효로 만드는지 확인(UE `bHasDeformableMesh = false`, NC:282), 반투명 정렬 판단 blend 집합을 UE(Translucent·AlphaComposite·AlphaHoldout)와 맞춤(10.18.4·10.18.5절) | PU6e |
| PUR23 | Terrain·MaterialCook(지형 세션·Materials 세션) | 지형 변형 함수(`DescribeTerrainVariant`·`LinkTerrainVariant`·`UseOnlyVertexInput`·`SyncTerrainVariant`) 가운데 지형과 무관한 부분을 MaterialCook 공개 `MaterialDerivedInstance.h`로 옮김(이동 커밋, 동작 같음, 지형 전용 EmptyWeightmap 의존은 남김 — 10.19.5절) | PU6d3 |
| PUR25 | Renderer 23.7절(RS0b4b 렌더 장면) | 입자 행 자원을 렌더러별 묶음으로: `SetParticleResources(primitive, groups)` — 묶음마다 머티리얼·텍스처·메시 LOD 키(`ParticleMeshKey{asset, lod, lease}` — 캐시가 첫 사용 때 lease를 복제해 메시 행과 같은 캐시 항목, 연결이 World 에셋 매니저를 쓰지 않으면 null 판으로 에셋 id를 스스로 요청), 묶음 단위 바꾸기(새 묶음이 다 준비될 때까지 옛 묶음), 묶음·칸 묻기(`ParticleGroupOf`·`ParticleMeshOf` — 렌더 id·섹션 slot·섹션 그림자). 평평한 지금 API(PUR21)를 바꿈(10.21.3절 — Plume이 구현하고 줄을 더함) | PU7e2 |
| PUR26 | EngineShaders A21·Renderer | 공용 GPU 정렬(key·value 32 bit, 간접 수)과 prefix sum(A21 `RadixSort`·`GlobalPrefixSum`) — 8.25.3절 | PU9d |
| PUR27 | RenderBase·Renderer | 비동기 버퍼 readback(n프레임 지연 링, 시뮬레이션 dispatch는 기다리지 않음) — 8.25.3절 | PU9e |
| PUR28 | Renderer 53.13절(FU13 후속) | 입자 그리기의 GPU 버퍼 입력 갈래와 간접 draw 인자 버퍼 — 8.25.3절 | PU9f |
| PUR29 | RenderGraph·Renderer | 외부 모듈이 프레임을 넘어 쥐는 GPU 버퍼의 export·import 규칙과 수명, 원자 연산 대상 raw 버퍼(GLES SSBO), 같은 버퍼의 raw UAV·typed SRV 두 view — 8.25.3절 | PU9c |
| PUR30 | ShaderSystem·RenderBase(렌더링 세션) | 플러그인 셰이더 디렉터리 등록(`/Plugin/<이름>` → 플러그인 `Shaders`, 셰이더 쿠킹과 런타임이 함께 읽음 — UE `AddShaderSourceDirectoryMapping`) — 8.29.3절 | PU9b2 |
| PUR31 | Materials | 머티리얼 컬렉션 월드 값(월드마다 컬렉션별 값 저장소, 이름으로 scalar·vector Get·Set — base 상속 포함, 바뀐 이름 알림 — UE `UMaterialParameterCollectionInstance`) — 12.10.3절 | PU11a3 |
| PUR24 | Renderer(렌더링 세션) | 입자 CPU 정렬 결과 관찰: 켜면 프레임마다 view별로 입자 묶음(행 component·묶음 차례로 가림)의 정렬 결과(그린 입자 인덱스 차례)와 정렬했는지를 시험·도구가 받는다. 꺼져 있으면 복사·할당이 없다. Sandbox 레벨 검사가 같은 단계의 덤프를 두 번 실행에서 byte로 비교한다(10.20.4절 PUD453) | PU6e3 |

## 23.2 열린 항목

| ID | 내용 | 정하는 때 | 지금 기본 |
|---|---|---|---|
| PUO1 | 기본 콘텐츠 1,157개 중 로컬에 있는 것은 154개(등급 L), 나머지는 gitdeps 경로만 있다(등급 P — 25장). P 등급 자산의 입력·식 미확인 | PU4 착수 전 — GitDependencies로 Niagara 콘텐츠를 받아(UE 클론의 git 상태는 건드리지 않음) UE 편집기에서 열어 기록 | 이름·폴더는 25장, 식은 Stateless C++ 27종·코드 경로를 근거로 시작. PU4f(6.12.13절): 로컬 L 자산의 평문(변수 이름·입력 설명·연산 이름·enum 값)을 모듈 근거로 함께 쓰고, 셋으로 정하지 못한 부분은 모듈 절에 "미확인"과 Rocks 선택을 적는다. **2026-12-16**: UE 편집기 없이 해결 — GitDependencies pack을 받아(1,276개 전부) 연구용 판독기로 그래프를 읽는다(등급 G — 6.12.15절). 모듈마다 단계 절에서 G로 바꾼다 |
| PUO2 | **닫힘(개정 2)** — x64·Arm64 사이 bitwise 동일을 보장한다(PUD48: 융합 금지·자체 초월 함수·명시한 min·max·`f2i` 규칙) | — | — |
| PUO3 | GPU 시뮬레이션 결정성(UE도 보장 안 함) — 기록·네트워크에 쓰이는지 | PU9 | 보장 안 함, 결정성 flag 켠 시스템은 GPU 이미터에 경고 |
| PUO4 | Fluids 플러그인(UE `NiagaraFluids` 계열, 기본 클론 밖) 도입 시점 | PU10 뒤 | 범위 밖(1.4절), 격자 포트만 준비 |
| PUO5 | UI 렌더러(UE `NiagaraUIRenderer`, 실험) | UI 툴킷이 위젯 안 입자 그리기 방식을 정한 뒤 | 후속 |
| PUO6 | OpenVDB 출력(외부 라이브러리 반입 여부) | 볼륨 굽기가 필요할 때 | 후속 |
| PUO7 | **닫힘(개정 2)** — 영속 ID는 모든 이미터에서 행 번호 순 배정(7.6절, PUD42) | — | — |
| PUO8 | `DataTablePort`: Rocks 데이터 테이블 자산 형식 | 데이터 테이블 자산 스펙이 생길 때 | 등급 C, 그 전엔 배열 포트로 대신 |
| PUO9 | GeometryCache 렌더러(10.7절): Rocks에 geometry cache 자산이 없다 | geometry cache 자산 스펙이 생길 때(메시·애니메이션 에셋 문서) | 렌더러 설정·binding만 정의, 그리기는 자산 뒤 |
| PUO10 | 스크립트 변수 메타데이터(UE `UNiagaraScriptVariable` — 기본값 모드 Value·Binding·Custom·FailIfPreviouslyNotSet, binding 이름)의 저장 자리와 컴파일 규칙(6.12.7절 즉시 상수 읽기). Custom 모드의 MapGet 기본값 핀 연결(UE `bNotConnectable` 해제)과 그 사슬 뿌리 `Begin Defaults`(UE는 쓰지 않은 변수에서만 기본값 핀을 컴파일하고 `Begin Defaults`가 그때의 단계 맵) | 스크립트 편집기 Selected Details(17장, PU17) 설계 때 | **일부 닫힘(PUD105 — 6.12.16절 PU4f2c1)**: 저장 자리(버전 `variables`)와 Value·Binding 컴파일, 진단 없는 FailIfPreviouslyNotSet. PUD107·PUD108(6.12.17절 PU4f2d1)이 Custom(기본값 핀 연결·`Begin Defaults`·입구 평가)과 생성 단계 속성 변수의 Binding·Custom을 닫는다. 남은 것: FailIfPreviouslyNotSet 진단(`UsedBeforeSet`·시스템 의존), 갱신 단계 속성 변수의 모드(`BuildMissingDefaults` — PUO17), 깊이 2 이상 함수 자기 테이블의 별칭 없는 이름 모드(모듈 테이블과 함께 쓰는 규칙 — 지금 `UnsupportedFeature`), 나머지 메타데이터(입력 표시 메타데이터는 PUO20 — PU16 전) |
| PUO11 | 그래프 `Hash Integer`·`Hash Float` 핀과 낮추기의 어긋남: 연산 테이블 핀은 float(`numericsCanBeFloats`)을 받는데 낮추기(6.12.5절 해시)는 int만 받아 `IncompatibleOperandTypes`다. 테이블을 int로 좁힐지, `Hash Float` 첫 입력 float을 UE float 판 `hash_float(float, int)`(`f2i(a × 2²⁴)` — 코드 노드는 받는다, 6.12.9절 PU4d4b2)으로 받을지 | 스크립트 편집기 Op 노드 핀 표시(17장, PU17) 전 | 그 전엔 float 연결이 낮추기 오류 |
| PUO12 | **닫힘(PUD80)** — 코드 읽기는 떨어진 값을 기록하지 않는다(뒤 MapGet은 제 연결 기본값, 코드 값의 차례 의존은 UE와 같은 한계 — 6.12.9절 주의). 원래 문제: 코드 노드 맵 읽기와 핀에 연결된 MapGet 기본값: 모은 테이블은 저장 기본값 byte·static 기본값만 담는다(연결 값은 그 번역 안 노드 값이다). 그래서 다른 사슬 MapGet이 연결 기본값으로 읽는 이름을 코드가 먼저 읽으면 타입 0이 떨어진 값으로 기록되고 뒤 MapGet도 그 값을 받는다(MapGet이 먼저면 연결 값). UE는 사슬마다 맵 값이 따로라 다른 사슬 코드는 그 기본값을 보지 않는다. 떨어진 값 기록을 사슬별로 나눌지, 코드 읽기는 기록하지 않을지 | PU4e(합성) 전 | 그 전엔 연결 기본값 이름의 코드 읽기가 낮추는 차례에 좌우된다(6.12.9절 PU4d4c1) |
| PUO13 | **닫힘(24.30절)** — UE는 연결된 식을 생성에서 계산하지 않는다(`HandleReadUnknownMissingDefault`: 외부 상수 MapGet 읽기·지역 MapGet 기본값 핀 따라감·핀 자신의 저장 값). Rocks가 같은 순회를 따르고 `AttributeDefaultNotConstant`는 없앴다. 원래 문제: 갱신만 읽는 속성의 기본값 입력이 식(연결)이면 UE는 그 식을 입자 생성 스크립트 안에서 컴파일한다고 보았다(6.12.13절 PU4f1b) | 그 식을 쓰는 UE 기본 모듈을 만나면 — 갱신 문서의 그 핀 식을 입자 생성 번역에서 낮추는 방법(호출 틀 경로 포함)을 정함 | Warning으로 드러냄 |
| PUO14 | `Plume.Call`의 대상 스크립트가 패키지 의존으로 기록되지 않는다(참조자 찾기·삭제 경고에 안 보임 — 머티리얼은 `SyncMaterialReferences`가 기록). 개정 120(PUD181)이 Build 의존 hook으로 기록을 당겼다 | PU16 스크립트 편집기 — 삭제 경고 화면·참조 필드 동기화 | 엔진 원본은 엔진 자산 시험이 대상을 테이블과 대조(6.12.14절) |
| PUO15 | 데이터 포트에 기대는 모듈 분기와 enum 자산: Initialize Particle의 Mesh Renderer Info 분기(UE `UNiagaraDataInterfaceMeshRendererInfo`), Shape Location의 Lathe Profile(Curve 포트), Scale Color 커브 모드(ColorCurve 포트)·Scale Sprite Size 커브 모드 둘(Curve·Vector2DCurve 포트 — 기본 모드가 Uniform Curve), SubUV Animation의 Automatic·Curve·재생 배율 커브(SpriteRendererInfo·MeshRendererInfo·Curve 포트 — 6.12.21절 PU4f4b 예고, 기본 설정이 Automatic), 사용자 enum 자산 타입(엔진 라이브러리 enum은 코드 등록 — PUD98) | PU8(포트 틀)·PU16(편집기) | PU4f2는 그 분기 없이 만들고, 포트가 들어오면 같은 버전에 분기를 더한다(입력 이름·기본값은 UE와 같게 미리 둔다). 그 전에 그 분기를 고르면 컴파일 `UnsupportedFeature`(조용히 다른 분기로 가지 않는다). Initialize Particle Mesh Random 분기의 `CalculateRandomRangeInteger` seed 번호 차례는 PU8 golden으로 확인(24.47절). 모듈 호출에 숨은 노출 `dataPort` 핀(UE는 숨은 노출 입력에도 호출 핀을 만든다 — `NiagaraNodeFunctionCall.cpp` 423–431)을 만들어 Shape Location `LatheCurve` 기본값 그래프가 `CallInterfaceMismatch` 없이 낮아지게 한다(24.51절) |
| PUO17 | 속성 이름 변수의 FailIfPreviouslyNotSet(생성·갱신 단계): UE `ValidateFailIfPreviouslyNotSet` 진단 (`UsedBeforeSet`)과 함께 연다. 갱신 단계 Binding·Custom과 미룬 속성의 기본값 모드는 PUD116(6.12.20절 PU4f3a)이 닫았다 | PU17(스크립트 변수 진단) | 24.40절 리뷰 6. 지금은 `UnsupportedFeature` |
| PUO16 | 엔진 모듈 사용 mask를 UE 그대로 옮기기: Gravity Force는 UE 184(생성·보간 생성·갱신·시뮬레이션 단계 — 이벤트 없음)인데 Rocks는 PU4f1c부터 기본 mask(이벤트 포함). PUD106(UE `RequiredDependencies` 그대로)을 사용 mask까지 넓힐지 | 이벤트 단계(PU8 이후)·스택 편집기(PU16) 전 | 6.12.16절 PU4f2c3 리뷰(24.39절 참고 8). 지금은 이벤트 단계가 없어 값 차이가 드러나지 않는다 |
| PUO18 | (닫음 — 8.18.2절: 보간 스크립트의 생성 부분은 역할 `ParticleSpawn`으로 번역한다) 생성 판정(`spawn_`)에 보간 생성 `ParticleSpawnInterpolated`가 없다(UE `IsSpawnScript`는 넣는다). 지금 그 역할은 `UnsupportedRole`이라 차이가 없다 | 보간 생성 단계를 열 때(PU5) | 판정에 넣는다. 넣지 않으면 PUD108 Binding(Initialize Particle Ribbon 거리)이 `UnsupportedFeature`(24.47절) |
| PUO19 | 컴파일 태그(PUD118)의 쿠킹 데이터와 실행 조회(UE `GetCompilerTag` — 상수 byte, 아니면 스크립트 즉시 상수 저장소, 그다음 override 저장소)와 매개변수 이름 바꾸기 때 태그 근원 갱신(UE NiagaraScript.cpp 3691–3712) | 첫 소비자: 디버그 그리기 데이터 인터페이스(PU8 — UE에서 태그를 읽는 곳은 여기뿐) | 설계함(9.19.4절 — 형식 구역 `CompileTags`, `PlumeFindCompileTag`, 이름 바꾸기는 다시 컴파일로 닫음), 구현은 PU8g2 |
| PUO20 | 입력 표시 메타데이터: UE `UNiagaraScriptVariable` 메타데이터의 `EditCondition`·`VisibleCondition`·`bInlineEditConditionToggle`·`bAdvancedDisplay`·설명·`EditorSortPriority`·`WidgetCustomization`(정수 입력 `EnumStyle` 경우 이름 — Scale Color 1.1 `Scale Mode` 등)·`DisplayInOverviewStack` 등. 저장 자리는 PUO10의 변수 메타데이터 칸(버전 `variables`)이고, 변환기가 옮긴다(지금은 static switch 변수 정렬 값과 Input `callSortPriority`만). PUO10 "나머지 메타데이터" 중 표시 몫을 떼어 앞당긴 항목이다 | 스택 편집기(PU16 — 16장 입력 조건·고급 접기·정수 이름 표시) 착수 전: 저장 칸·변환기 옮기기·라이브러리 다시 만들기 | 그 전엔 원본에 없다. 실행·golden에는 영향이 없다(편집기 표시만) — 6.12.21절 PU4f4. 06.12.15절·06.12.17절의 고급 표시·설명·조건 미룸도 이 항목이다 |
| PUO21 | `EffectComponent.autoManageAttachment`(UE 자동 부착 — 활성 때 부모에 붙이고 완료 때 떼기, 위치·회전·크기 규칙) | PU12 앞 별도 세부 | 그 전엔 필드 저장만, 기본이 아니면 활성 때 경고 한 번(8.22.1절) |
| PUO22 | 겹침 실행(UE `Overlapping` pass — `requireCurrentFrameData = false` 시스템이 프레임 끝까지 다른 일과 겹침) | 비동기 묶음 실행 설계 때 | 그 전엔 phase 항목 안에서 끝남, 실효 phase 규칙(`ForceFirst`)만 UE와 같음(8.22.6절) |
| PUO23 | 컴포넌트 풀(UE `UNiagaraComponentPool`·`ENCPoolMethod`) | PU12 규모 | 그 전엔 `AutoRelease`는 경고 한 번 뒤 None, `ManualRelease`는 `Unsupported`(8.22.8절 PUD165). 풀을 만들 때 재사용이 컬렉션 override를 비운다(UE `NiagaraComponent.cpp:1976` — 12.12.2절) |
| PUO24 | 마지막 phase 뒤(PreRender·완료 알림) 활성한 인스턴스의 같은 프레임 생성(UE `PostActorTick` `Spawn_GameThread`, WM 1455–1463) — 묶음 안 새 인스턴스만 도는 spawn pass 필요 | PUO22와 함께 | 그 전엔 다음 프레임 `PrePhysics`에 처음 돈다(한 프레임 늦음, 8.22.3절) |
| PUO25 | 컴파일러 static 쓰기 정리: UE는 static 변수를 데이터셋 속성(`AttributesWritten`)에 넣지 않고 시스템 단위로 스크립트 사이에 전파한다. Plume은 static 쓰기가 데이터셋 이름이면 속성으로도 커밋하고 전파는 한 사슬 안뿐이다 | PU16 기본 콘텐츠 확인 전 컴파일러 세부 | 그 전엔 지금 규칙(입자 갱신이 읽는 static 속성 값이 바뀌는 의미 변경이라 PU7d1에서 바꾸지 않음 — 10.17.2절) |
| PUO26 | 코드 노드 안 포트 함수 호출(UE Custom HLSL의 DI 함수 호출 — `NiagaraHlslTranslator.cpp:8954–9070`) | 코드 노드로 포트를 쓰는 콘텐츠가 생길 때(PU9 GPU 함수와 함께 검토) | 그 전엔 코드 노드의 포트 타입 핀은 `UnsupportedType`(09.8.2절) |
| PUO27 | 단독 스크립트 컴파일의 쓰지 않은 포트(UE CDO 자리 표시 — `NiagaraHlslTranslator.cpp:7866–7877`) | 단독 컴파일(PUD84)을 열 때 | 그 전엔 단독 역할이 `UnsupportedRole`이라 닿지 않음(09.8.1절) |
| PUO28 | 효과 반복·완료 가능 조회(Components 세션 요청 — Ability cue가 효과가 스스로 끝나는지 알아야 함). UE `UNiagaraSystem::IsLooping`은 늘 false를 돌려주는 미완성(`NiagaraSystem.cpp:599–602`)이라 그대로 옮길 것이 없다. 이미터 수명 주기(8장 — 반복 횟수·무한 반복)와 시스템 수명 설정에서 쿠킹 때 계산해 시스템 에셋 조회로 내놓을지 정한다 | PU12(게임플레이 연결) 세부 설계 | 급하지 않음. 그 전엔 조회 없음 |
| PUO29 | `IdArrayPort`의 실험 표시(UE class meta `Experimental` — 포트 메뉴·Details에서 실험 기능으로 표시) | PU19 포트 메뉴·Details | 그 전엔 다른 배열 포트와 같이 보임(9.13.1절) |
| PUO30 | UE 판 0 배열 함수 서명의 핀 이름(UE 5.8 소스에 판 0 서명이 없음 — 판 1과 다르면 Plume 판 올림에 `renames`를 더함) | 판 0 배열 자산이나 옛 판 UE 소스를 얻을 때 | 그 전엔 판 1 이름으로 잇고, 다른 핀은 retainedPins → 컴파일 오류(9.13.4절) |
| PUO32 | Rocks 게임 viewport 분할 화면 배치(UE `GetCurrentSplitscreenConfiguration`)와 CameraPort의 분할 화면 값·viewport 전체 크기 | 분할 화면이 들어올 때(그 기능 세션) | `None`, viewport 크기는 플레이어 장면 자리(지금은 viewport 전체와 같음 — 9.18.8절) |
| PUO33 | Strata가 World마다 `PlumeWorldSubsystem::SetEditorView`를 프레임마다 넣음(레벨 viewport·Plume 미리보기·Tryout — 9.18.7절) | 구현함(2026-12-28 — RocksStrata 37.21절 STD414). 조종 중인 Tryout은 player 카메라가 있어 넣지 않음 | 편집기 World의 CameraPort는 player 카메라가 없으면 0과 경고 한 줄 |
| PUO34 | 전역 원근 near clip 설정(UE `r.SetNearClipPlane`)과 `render::ViewDesc::nearPlane` 기본값을 `CameraViewInfo::GlobalPerspectiveNearClipPlane`에 잇기 | 끝남: `GlobalPerspectiveNearClipPlane()`(EngineRuntime 37.14절) | CameraPort가 설정 값을 읽는다 |
| PUO35 | 새 매개변수·모듈 입력 등 포트 호출 밖 편집기 길의 기본값이 타입 편집기 기본값(`PlumeTypeEditorDefaultBytes` — 9.19.9절 PUD340)을 쓰는지 확인 | PU13 편집기 단계 | 포트 호출 입력만 고침(PU8g2) |
| PUO36 | 컴포넌트 정점 색 override(UE `LODData.OverrideVertexColors` — 메시 페인트)가 Rocks에 없어 메시 색만 읽는다(9.20.7절) | 메시 페인트 기능이 생길 때 | `GetVertexColor`·`GetTriangleColor`는 메시 색 |
| PUO37 | (닫음 — 24.152절 7) CVar 2의 조건은 `allowSamplingFromStreamingLods`만 본다(9.20.4절) | — | — |
| PUO38 | Actor 찾기 재귀(UE `GetParentActor` — ChildActorComponent, 9.20.4절) | 해소(2027-01-02, EngineRuntime 47장 CHA5) | 부모 Actor로 올라감 |
| PUO39 | UE `DrawDebugHud`(포트 인스턴스 글 — 메시·컴포넌트 이름) | Plume 디버거 HUD 단계(PU22) | 넣지 않음(포트 공용 틀로 더함) |
| PUO40 | SkeletalMesh 포트 `FilteredBonesLodOut`의 가상 뼈 이름 판정(9.21.11절) | PU8g4e 구현 | — |
| PUO41 | 천 섹션 표본(UE 변형 geometry 읽기 `readDeformedGeometry`)과 그 설정 켬 글 | PU9 | CPU 길은 칸을 읽지 않음(UE와 같다) |
| PUO42 | 컴포넌트 연속성: 순간 이동·pose 건너뜀 프레임에 메시 포트 이전 값을 버릴지(StaticMesh·SkeletalMesh 함께) | 컴포넌트가 "이번 프레임 pose 이어짐"을 내놓는 API | 이어지지 않은 항목만 이전 = 지금(9.21.5절) |
| PUO43 | SkeletalMesh 포트 cloth 시뮬레이션 위치 섞기(UE `GetTypedSkinnedVertexPositionWithCloth`) | PU8g4c 시작 때 ClothSimulation API 확인, 없으면 천 세션 요청 | 천 섹션 정점은 skinning 위치 |
| PUO44 | 가중치 프로필·override(UE `GetSkinWeightBuffer(LOD)`) | Rocks 컴포넌트 가중치 override 기능 | 쿠킹한 기본 가중치 |
| PUO45 | StaticMesh 포트 속도 dt를 SkeletalMesh 포트(PUD368 (y) — 프레임 dt)와 맞출지 | PU8g4 구현 뒤 StaticMesh 포트 개정 | step dt·`captureTransformsPerFrame`(9.20.5절) |
| PUO46 | 스크립트 메타 이슈 보이기: 모듈이 스택에 있는 동안 `usageNote`(Info "Module Usage Note" — 펼침 기본값은 편집기 설정, UE `bExpandModuleNotesByDefault`)·`experimental`(Info)·폐기(추천이 있으면 바꾸기 고침) | PU16 스택 편집기 | 9.21.14절 PUD392(칸과 엔진 원본 값은 PU8g4f) |
| PUO47 | 스크립트 판의 매개변수 정의 구독(UE `ParameterDefinitionsSubscriptions` — 엔진 원본은 CoreParameters)과 스크립트 검증 규칙(UE `ValidationRules` — 엔진 원본은 NoFixedDeltaTime)을 옮기기 | 4.8절 `PlumeParameterLibrary`·18장 검증 규칙 구현 | 생성 도구가 알려진 값만 알림 줄과 함께 받는다(9.21.14절 PUD395) — 그때 엔진 원본을 다시 만든다 |
| PUO48 | 스크립트 입력 묶음(UE `InputSections` — UE는 매개변수 계층으로 옮긴다, `UNiagaraGraph::MigrateParameterScriptDataToHierarchyRoot`) 옮기기 | PU16·PU17 매개변수 계층 칸 | 생성 도구가 아는 항목 칸만 알림 줄과 함께 받는다(9.21.14절 PUD395, 개정 192) — 그때 엔진 원본(Shape Location)을 다시 만든다 |
| PUO49 | SkeletalMesh 포트 공유 skinning 방어 길 시험 둘: 판이 다른 사본(인스턴스 메시는 새 객체·컴포넌트는 옛 사본 — 로더 통지 전)과 pose 길이 어긋남(등록·tick — pose 상태 다시 만들기 실패) | 메시 다시 가져오기(Strata 에셋 다시 가져오기 — PU16)·컴포넌트 pose 상태 실패를 흉내 낼 시험 길 | 코드는 검사하고 Warning 한 번·옛 값 유지(9.21.5절 PUD378). 지금은 두 상태를 만드는 길이 없어 시험이 없다(9.21.12절, 개정 193) |
| PUO50 | World 호스트 worker 실행(UE `Tick_Concurrent` — 시스템·이미터·입자 VM을 worker에서, 게임 스레드 일과 나눔). 지금은 scheduler 없이 게임 스레드에서 돈다(호스트·VM은 행 병렬 지원). 붙일 때 동기 CollisionQuery 질의(worker에서 World 질의 — 물리 동시 읽기 계약)와 나눔 경계를 정한다 | PU12(규모) 성능 측정과 함께 | 9.22절 PUD398(지금은 다른 스레드면 VM `WrongContext`), 사용자 질문(2026-12-29)으로 단계표에 빠진 일임을 확인 |
| PUO51 | `PlumeCollisionChannel` 핀에 프로젝트 충돌 채널 이름 보이기·숨김 풀기(UE `UCollisionProfile`) | PU16 편집기 enum 핀 표시 | 지금은 enum 이름, 8–63 숨김(9.22.3절) |
| PUO52 | 에셋 태그 `CPUCollision`(UE `GetAssetTagsForContext`) | Plume 에셋 태그 길(18장 자산 고르기) | 9.22.7절 |
| PUO53 | `MousePositionPort` viewport 두 경우: 화면 나눔의 viewport 전체 크기(UE `GetViewportSize` — PlayerController에 viewport 전체 크기가 필요), 플레이어 없는 편집기 미리보기의 마우스(UE `GCurrentLevelEditingViewportClient`) | 화면 나눔 호스트, PU16 Strata 미리보기 viewport | 9.23.4절 |
| PUO54 | 포트 글(`PlumePortText` — 함수 설명 9.7.2절·문제 종류 글 9.23.2절)의 영어 Loc 테이블 수집. 글이 `Loc("키", "원문")` 호출이 아니라 정적 테이블 값이라 text-sync가 모으지 못한다(9.16절 "text-sync로 영어 테이블을 맞춘다"도 지금 테이블에 없다). text-sync가 `PlumePortText` 초기화를 모으게 하거나(Localization 세션 요청) 편집기가 등록표에서 글을 내보내는 길 가운데 고른다 | PU17 | 9.23.2절 |
| PUO55 | `occlusionQueryMode` AlwaysEnabled·AlwaysDisabled 동작(Default가 Renderer 일반 규칙과 같은지 PU6c1에서 확인) | PUR22 뒤 | 미룬 필드 경고(10.18.4절) |
| PUO56 | 입자 정렬 판단 blend 집합(Renderer는 반투명 pass 전부, UE는 Translucent·AlphaComposite·AlphaHoldout) — 결과 색은 같고 Additive·Modulate 정렬 비용만 다름 | PUR22(Renderer 몫) | Renderer 규칙(10.18.5절) |
| PUO59 | 컴포넌트 User override 머티리얼의 사용 대상 알림·"사용 대상에 추가" 명령, 레벨·prefab 쿠킹의 override 진단, 렌더러 알림, 편집기가 컴파일마다 `PlumeRefreshRendererStaticValues`를 부름 | PU15–PU16 | 렌더러 실행 중 Warning과 `plume-refresh-static-values` 명령(10.19.3·10.19.4.4절) |
| PUO60 | 입자 메시의 LOD 스트리밍 요청(UE `GetStreamingMeshInfo`) | TextureStreaming TS5(메시 LOD 스트리밍) | 메시 전체 상주(10.21.1절) |
| PUO63 | 입자 스크립트의 채널 `Write`·`Append` 병렬 실행(덩어리마다 수를 세고 차례 합으로 자리 주기) — 지금은 행 차례 직렬(PUD592) | 큰 입자 수의 쓰기 비용을 잴 때(PU11g) | 입자 스크립트가 한 스레드로 돎(12.15.5절) |
| PUO31 | UE 자산의 `PositionData`(`FNiagaraPosition`) 직렬화 꼴 확인(tagged X·Y·Z로 읽음) | Position 배열을 쓰는 UE 자산을 가져올 때 | 꼴이 다르면 읽기기 `ReadError`로 멈춤(9.13.8절) |

## 23.3 미확인 목록

로컬 UE 5.8 클론으로 확인하지 못한 것. 착수 단계에서 확인하고 이 테이블을 지운다.

| 항목 | 이유 | 확인 방법 | 단계 |
|---|---|---|---|
| P 등급 모듈·동적 입력·함수의 입력·기본값·식 | uasset이 gitdeps 경로로만 있음 | GitDependencies 콘텐츠 + UE 편집기 | PU4·PU24 |
| UE 기준 영상·성능 값 | 장비에서 UE 실행 필요 | 같은 장비에서 UE Development 빌드 캡처·측정 | PU6·PU24 |
| 템플릿 시스템·이미터·동작 예제의 구성 | 대부분 P 등급 | 위와 같음 | PU23 |
