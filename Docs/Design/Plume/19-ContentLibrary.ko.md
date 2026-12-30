# 19. 기본 콘텐츠 라이브러리

## 19.1 원칙

- 위치: `/Engine/Plume/`(엔진 콘텐츠 mount — EC 규칙). 분류 폴더는 UE `NICT/` 구조를 따른다: `Modules/`, `DynamicInputs/`, `Functions/`, `Enums/`, `ParameterLibraries/`, `Templates/{Systems,Emitters,BehaviorExamples}/`, `DefaultAssets/`.
- 자산은 Rocks가 직접 만든다. 모듈 이름·입력 이름·기본값·분류·키워드는 UE와 같게 해서 UE 자료로 배운 사람이 그대로 찾게 한다(PUD32).
- **근거 등급**(UE 자산 원문을 볼 수 없는 경우가 많아서 표기한다 — 2.10절):
  - L = 로컬 클론에 `.uasset` 있음(그래프는 바이너리라 읽지 못하지만 이름·경로 확인).
  - P = `Engine/Build/Commit.gitdeps.xml`에 경로만 있음(GitDependencies로 받는 콘텐츠). 이름·폴더 확인, 입력·식은 받은 뒤 UE 편집기에서 기록(PUO1).
  - C = UE C++가 경로로 참조(`/Niagara/Modules/...`) — 존재 확인, 동작은 미확인.
  - S = Stateless C++ 모듈 구현이 있음 — 동작 식을 코드로 확인.
  - G = GitDependencies로 받은 자산을 연구용 판독기로 읽음 — 입력·타입·기본값·static·enum 값·메타데이터·노출 버전·식 확인(6.12.15절). 받은 자산과 옮긴 그래프는 저장소에 넣지 않는다.
- **범위는 전부다.** UE 5.8 Niagara 콘텐츠 `.uasset` 1,157개(Modules 283·DynamicInputs 303·Functions 250·Enums 184·DefaultAssets 87·VectorFields 24·ParameterDefinitions 7·그 밖 19, 버전 판 V2·V3 포함)의 전수 목록은 25장이다. 19.2–19.8절은 단계 순서를 정하는 1차 묶음이고, PU24 완료 조건은 25장 목록 전부(버전 판은 최신 판만 Rocks 자산으로, 옛 판은 변환 hook 대상으로 — 16.9절)다.
- 버전 변환 스크립트(`Modules/Spawn/Initialization/InitializeParticle.py` 하나)는 PUD31 변환 hook으로 옮긴다.
- 모듈마다 golden 시험(입력 고정 → 속성 값 비교)과 CPU·GPU 일치 시험을 둔다(22.2절).

## 19.2 시스템·이미터 모듈

| 모듈 | 단계 | 근거 |
|---|---|---|
| System State | 시스템 갱신 | L·C |
| Emitter State | 이미터 갱신 | L·C |
| Emitter Life Cycle | 이미터 갱신 | L·C |
| Spawn Rate | 이미터 갱신 | C |
| Spawn Burst Instantaneous | 이미터 갱신 | P |
| Spawn Per Unit | 이미터 갱신 | P |
| Spawn Per Frame | 이미터 갱신 | L |
| System Scalability · Emitter Scalability · Num Instances Cull | 시스템·이미터 갱신 | L |
| Play Persistent Audio | 이미터 갱신 | L |
| Beam Emitter Setup | 이미터 생성 | L |

## 19.3 입자 생성 모듈

| 모듈 | 근거 |
|---|---|
| Initialize Particle | C·S·G |
| Shape Location(박스·구·원기둥·원뿔·원환·링·평면 — 한 모듈 enum) | S·G |
| Sphere Location (System) · Grid Location · Place Particles On A Rectangle · Wedge Location | L |
| Static Mesh Location · Sample Static Mesh (Position Only) | L·P |
| Skeletal Mesh Location · Initialize/Prepare Traverse Skeletal Mesh | L·P |
| System Location | C |
| Add Velocity | C·S·G |
| Add Velocity from Point · Add Velocity in Cone | P |
| Inherit Velocity | L |
| Initial Mesh Orientation | L·S |
| Initialize Ribbon(FN Initialize Ribbon Attributes) | L |
| Spawn Beam | L |
| Calculate Size and Rotational Inertia by Mass | P |
| Pendulum Setup | L |
| Setup Rigid Body DI | L |

## 19.4 입자 갱신 모듈

| 모듈 | 근거 |
|---|---|
| Particle State(나이·수명·죽음) · Update Age | C·P |
| Gravity Force | S·G |
| Drag | S |
| Curl Noise Force | L·S |
| Acceleration Force | S |
| Point Attraction Force · Spring Force | L |
| Vortex Force · Point Force · Line Attraction Force · Wind Force · Limit Force | P |
| Solve Forces and Velocity | C·S |
| Apply Initial Forces · Apply Rotation Vector · Solve Rotational Forces and Velocity | L |
| Collision Query and Response · Scene Depth Test | L |
| Color(Update Color) · Scale Color | C·S |
| Scale Sprite Size · Scale Sprite Size by Speed | S |
| Scale Mesh Size · Scale Mesh Size by Speed | S |
| Scale Ribbon Width | L·S |
| Sprite Rotation Rate · Mesh Rotation Rate | S |
| Rotate Around Point | S |
| Sprite Facing and Alignment | S |
| SubUV Animation(V2) | L·S |
| Dynamic Material Parameters | S |
| Camera Offset | S |
| Light Attributes · Decal Attributes · Mesh Index | S |
| Apply Owner Scale to Attributes | S |
| Calculate Accurate Velocity | L·S |
| Kill Particles · Kill Particles in Volume | L·P |
| Jitter Position | L |
| Interpolate Over Time | L |
| Scale Attributes by Camera Distance · View Recycler | L |
| Pendulum Constraint | L |
| Avoid Cone · Avoid Distance Field Surfaces (GPU) · Move to Nearest Distance Field Surface (GPU) · Ray Trace Distance Field (GPU) · Read Distance Field (GPU) | L |
| Flight Orientation · Pure Roll Orientation · Slerp Vector · Cone Mask | L |
| Sample Runtime Virtual Texture | L(포트 후속 — 9.4절) |
| Debug Draw | L |

## 19.5 이벤트 모듈

Generate Location Event, Generate Death Event, Generate Collision Event, Receive Location Event, Receive Death Event, Receive Collision Event — 근거 P(`Modules/Events/`), 이벤트 payload struct `LocationEvent`·`LocationEvent_V2`·`CollisionEvent`는 L.

## 19.6 동적 입력·함수

- 동적 입력 303개(L 28 + P 나머지, 25장): 1차 묶음은 무작위(`RandomRange*`·`UniformRanged*` V2·V3), 커브(`FloatFromCurve` 등 `ValueFromCurve`·`ScaleByCurve`), 산술(Add·Subtract·Multiply·Divide·Lerp·Fmod·Power·Clamp), 벡터(Make·Break·Normalize·Distance), 형 변환 44개, 배열·메시·카메라·Bool·규모(`Scalability`) 묶음이다.
- 함수 250개(L 12 + P 나머지): 1차 묶음은 Math·Rotation·Localspace(LWC 변환)·Helpers·Camera·Collision·Intersections·DataPacking. PivotPainter 12개는 메시 포트 뒤(PU15).
- enum 184개(L 22 + P 나머지): 모듈 입력용 enum. Rocks `ROCKS_ENUM` 정의로 엔진 모듈에 둔다(자산이 아니라 코드 — 리플렉션 enum이 같은 역할).
- 매개변수 정의 7개(P: `CoreParameterDefinitions`·`CoreParameters`·렌더러별 5개)는 `PlumeParameterLibrary` 기본 자산이다.
- 벡터장 24개(P: `VectorFields/`)는 벡터장 자산(PU15)의 기본 콘텐츠다.

## 19.7 템플릿

| 종류 | 목록 | 근거 |
|---|---|---|
| 시스템 | Simple Explosion(L), Attribute Reader Trails, Directional Burst, Radial Burst(P) | L·P |
| 해석 이미터 시스템 | Directional Burst Lightweight, Fountain Lightweight, Minimal Lightweight(P — 14장 해석 이미터 템플릿) | P |
| 이미터 | Blowing Particles, Confetti Burst, Directional Burst, Dynamic Beam, Fountain, Hanging Particulates, Location Based Ribbon, Omnidirectional Burst(L), Minimal, Recycle Particles In View, Simple Sprite Burst, Single Looping Particle, Static Beam, Upward Mesh Burst(P) | L·P |
| 동작 예제 | 25개(`Templates/BehaviorExamples`, 25장): Renderers With No Particles, Renderer Visibility, Render Target Texture Painter, Ribbon ID, Ribbon Link Order, Ribbon Shapes, Spawn Groups, Spawn Interpolation, SubUV Animation, Wave Forms 등 | L·P |
| 빈 템플릿 | Completely Empty(P), 빈 시스템(마법사가 코드로 만듦 — UE와 같다) | P |

## 19.8 기본 자산

기본 머티리얼(sprite·texture sprite·ribbon·decal·depth fade·UV debug), 기본 모듈·함수·동적 입력·시스템 자산(새 자산 만들 때 복사 원본), 미리보기 메시(상자·gnomon·화살표), 거리 배율 기본 커브 셋(alpha·크기·생성 수)과 커브 템플릿 10개(EaseIn 등), 마법사 분류 자산 둘(`TABC_EmitterWizard`·`TABC_SystemWizard` — 18.10절), GeometryCache 기본 자산 5개(10.7절) — 25장 `DefaultAssets` 87개. Rocks 쪽 기본 매개변수 라이브러리는 19.6절 매개변수 정의 7개다.

## 19.9 시연 장면

Sandbox에 Plume 시연 장면 하나(라이브러리 템플릿 전부 + 렌더러 8종 + GPU 격자 예제 + 효과 채널 예제)를 두고, 렌더 기준 영상 시험의 입력으로 쓴다(22.3절).
