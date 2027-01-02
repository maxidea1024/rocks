## 18. 화면 마일스톤과 구현 순서

### 18.1 화면 마일스톤 범위

**성격.** 처음에는 화면에 최소한으로 그려 시험하는 단계였으나, 그 목적은 의미가 없어졌다. 렌더 기반을 제대로 세우는 단계로 정의한다(2026-11-16 사용자 결정 "원래 목표는 미니멀하게 테스트하고자 했던건데 이제 의미없음. 렌더코어 제대로 구현하는게 나음"). 고정 순서(A0-B → A0-O → B9 → Curve → A0-G → A1–A6 → 화면 마일스톤)에서의 자리는 그대로이고, 렌더 세션이 맡는다.

**결정(2026-11-16).**
- 셰이더 경로: 쿠킹 셰이더 위에서 그린다. 셰이더 시스템 결정 11 (나)다. backend별 원문·런타임 컴파일 경로(`ShaderSource`·`D3DCompile`·Vulkan 컴파일 훅)는 SH2e2(2026-11-24)에서 없앴다.
- 렌더 기반 구조: 렌더 lane·장치 자원 수명·내장 자원 팩을 마일스톤 안에서 만든다.
- 텍스처 범위: AssetSystem A5의 텍스처 전부를 화면에서 확인한다.
- 검증 backend: 셰이더 경로를 따른다. D3D12·Vulkan·GLES 미리보기다.

**포함.**

| 영역 | 항목 |
|---|---|
| Core | CP1–CP7, CP4·CP8(콘솔 설정·Config, 별도 스펙) |
| 셰이더 시스템 | 6절 4항 순서의 P2·P8·P10·P3·P4·SH0·P6a·P5·SH1·P14·P9·P11·P6b·SH2. 결정 2–7과 SX1–SX14를 그 기한에 정한다. P7·SH3·SH4는 렌더러 RS0 전으로 옮겼다(18.4절 SM11·SM12, 개정 46) |
| Graphics | GX1–GX11. VulkanGraphics(SH2), OpenGLGraphics의 GLES 미리보기 전환(P11) |
| RenderBase | RB1–RB7 |
| RenderGraph | RG1–RG2 |
| 텍스처 표시 | 6.5절 계약으로 쿠킹된 A5 텍스처를 GPU 자원으로 만들어 그린다. 다섯 차원 전부다: 2D 사각형, Cube 하늘 상자, 2DArray·CubeArray는 slice 선택, Volume은 단면. 모든 비압축 형식(HDR은 tone map pass로 표시), 샘플러 설정·swizzle(셰이더 복제 — 6.5절)·sRGB, CPU Availability의 대체 표시도 포함한다 |
| 통합 | WorldIntegration 텍스처 컴포넌트(텍스처 렌더 캐시 `TextureRenderCache` — 18.5절 8항)가 `RenderHandle`을 예약하고 프레임 packet으로 넘긴다(업로드와 함께 — 18.4절 SM8). Sandbox에서 키보드·마우스·게임패드로 텍스처·slice·카메라를 바꾼다 |

**범위 밖(다음 단계).**
- Forward+·Deferred 조명 경로와 GI(계획 11·14절).
- 메시 에셋. 내장 메시만 쓴다.
- 텍스처 압축·색 보정(에셋 세션)과 텍스처 스트리밍(렌더 세션, 마일스톤 다음 단계). 6.5절 계약의 상주 꼬리 덩어리는 마일스톤에서도 그대로 읽는다.
- D3D11·Metal(SH5), Android(SH6).
- RG3–RG5, GX12·GX13.

**완료 기준.**
- 셰이더 시스템 SH0–SH2 완료 기준(SH3·SH4는 18.4절 SM11·SM12).
- 이 문서 RB1–RB7·RG1–RG2 완료 기준.
- Sandbox self-test가 다섯 차원·형식별 장면을 D3D12·Vulkan·GLES 미리보기에서 허용 오차 안으로 대조한다. Vulkan·GLES는 CI에서 NOT RUN일 수 있고, 그때는 로컬 결과를 기록한다.
- 검증 계층 오류 0.
- Release 실행 파일에 셰이더 컴파일러가 없다(셰이더 시스템 9절).
- 렌더 lane 모드와 인라인 모드의 결과가 같다.

### 18.2 구현 순서(제안)

괄호는 의존이다. 셰이더 시스템 단계는 그 문서 6절 4항 순서를 따른다.

1. Core: CP1 → CP2·CP3·CP6·CP7(병행) → CP8 → CP4 → CP5.
2. Graphics:
   - GX7 → GX11 → GX10. GX8·GX9는 GX7 뒤 언제든.
   - A0-G 뒤 GX1·GX2.
   - 셰이더 SH2 뒤 GX3 → GX4 → GX5. GX6은 P2·SH2 뒤.
   - 후속: GX12(GX5 뒤), GX13(모바일 렌더러·SH6과 함께 — 4.4절 GX13 결정, 개정 40).
3. RenderBase:
   - RB1(CP1·CP6·GX7·GX10·GX11, 설정 snapshot은 CP4 뒤)
   - RB2(GX2·GX7·GX8·GX11)
   - RB3(SH2·P14·P6b·GX1·GX11·CP7, 일괄 생성 선택은 CP2)
   - RB4(GX3·GX6·GX8·CP3, SH2·SH3)
   - RB5(P14·SX4·GX3·GX4)
   - RB6(GX3·GX4·RB2)
   - RB7(GX9·CP5)
4. RenderGraph: RG1(RB4·RB7·GX1·GX2·GX4·GX5·CP3) → RG2(GX8) → RG3(CP2·GX11, 같은 attachment 연속 pass 병합은 GX13과 무관 — 개정 40) → RG4(GX1) → RG5(GX12).

### 18.3 RB3–RB6 남은 항목(개정 40, 2026-11-25)

SH2e3(RB3 셰이더 집합·RB4의 SH2분)·GX3·GX4(개정 37)·GX6(개정 39) 뒤에 스펙(5·6·9–11절)과 코드(`Engine/Source/Runtime/RenderBase`·`RenderGraph`·`Graphics`)를 대조한 결과다. "결정"은 권장안으로 확정했고(애매하면 UE 5.8), "순서"는 화면 마일스톤(18.1절)에 필요한 순서다. 1–4는 개정 41–45에서 구현했다(각 행의 "구현 개정").

| ID | 단계 | 항목 | 지금 | 결정 | 순서 |
|---|---|---|---|---|---|
| RR1 | RB6 | 상태 프리셋(11.2절) | 없음(`AlphaBlend()` 하나) | 구현(11.4절 1항) — **구현 개정 41** | 1 |
| RR2 | RB6 | 전체화면 pass: 엔진 셰이더 `FullscreenTriangle`·RenderBase 그리기 도우미·그래프 `AddFullscreenPass`(11.2절) | Sandbox 시험 셰이더만 있음 | 구현(11.4절 2·3항) — **구현 개정 41** | 1 |
| RR3 | RB6 | RenderBase 경로 null 텍스처 바인딩 0건 계수(11.3절) | 장치가 null을 흰 텍스처로 바꿀 뿐 세지 않음 | 구현: 장치 계수 `NullTextureBindings`(11.4절 4항) — **구현 개정 41** | 1 |
| RR4 | RB5 | 정점 입력 타입 등록(늦은 등록 거부·결정성, 10.2·10.3절) | 등록부 없음 — 셰이더 집합·쿠커가 호출자 목록을 받음 | 구현: 셰이더 타입 등록부에 함께 둔다(10.6절 1항) — **구현 개정 42** | 2 |
| RR5 | RB5 | include 연결 `/Engine/Generated/VertexInput.rsh`(10.2절) | 없음 — job이 정점 입력 타입을 받지 않아 축이 컴파일에 반영되지 않음 | 구현(10.6절 2항, 셰이더 시스템 개정 48) — **구현 개정 42** | 2 |
| RR6 | RB5 | 엔진 기본 정점 입력 타입(10.2절 (2)) | 없음 | 구현(10.6절 3항) — **구현 개정 43** | 2 |
| RR7 | RB6·RB2 | 내장 자원 팩 1차(11.1절 — 2D 넷·차원별 대체·0·1·identity 버퍼·기본 메시·fallback 셰이더), `Pending`·`Failed` handle의 대체 자원과 계수(6.2·6.4절) | 없음(`OnLaneStart` hook만) | 구현(11.4절 5–7항) — **구현 개정 43** | 3 |
| RR8 | RB4 | 셰이더 교체(9.8절) | 없음 | 구현(9.8절 "구현 설계") — SH4 감시 재컴파일이 이것을 부른다 — **구현 개정 44** | 4 |
| RR9 | RB3 | 엔진 → 프로젝트 라이브러리 조회 순서·중복 키 오류(9.2절) | 집합 하나가 라이브러리 하나 | 후속: 프로젝트 라이브러리는 머티리얼 시스템이 연다(MS 단계). 마일스톤에는 프로젝트 셰이더가 없다 | — |
| RR10 | RB3 | 로드 때 일괄 생성 선택(9.2절) | 없음 | 버림: SH2e2부터 장치 셰이더는 검사·복사·decode만 하는 CPU 사본이다(셰이더 시스템 16.1절 SH2e2 메모). 비용은 파이프라인 생성이며 그 미리 준비는 9.7절 후속이다 | — |
| RR11 | RB3 | 엔진 셰이더 집합을 렌더 lane 시작 단계에서 열기(5.5·9.2절) | Sandbox 장치별 집합만 | 구현(9.12절): 엔진 셰이더 호스트 서비스(등록부·원문 디렉터리·공급자·쿠킹 원천 자리)와 lane 시작의 `EngineRenderResources`, Developer `DevelopmentShaderProvider` 모듈 — **구현 개정 45**. 쿠킹 원천 구현은 에셋 쪽 매니페스트 v2 뒤 | 3 |
| RR12 | RB4 | `ParameterBatch` 자원 부분(단계별 여러 텍스처·샘플러·버퍼 view, null·종류 불일치 검증, 9.3절) | 장치는 텍스처 slot 하나·이름 표 개발 경로 | 구현(9.13절, 설계 개정 50 — 18.4절 SM9): 장치 텍스처·샘플러 slot을 layout 위치로, 자원 지도 `ShaderResourceMap`과 `ParameterBatch`. 버퍼 view의 위치 묶기는 후속 — **구현 개정 51** | 5 |
| RR13 | RB4 | 공유 상수 slot 표(9.5절) | 없음 | 기반 구현(9.14절, 개정 53 — 표·파이프라인 지도·묶음, SX8 identity로 찾기). 렌더러 slot 등록·view마다 묶기는 렌더러 RS0 | — |
| RR14 | RB4 | 바인딩 지도를 MetaSchema 스키마로 만들기(결정 R11) | 손으로 쓴 레이아웃 표 | 후속(SH3·P7) | — |
| RR15 | RB5 | 정적 정점 배치 등록·PSO 미리 준비(10.2·9.7절) | 없음 | 후속(9.7절 미리 준비와 함께). 엔진 기본 정점 입력 타입의 배치는 RenderBase 상수다(10.6절 3항) | — |
| RR16 | RB5 | 메시 정점 입력 `.rsh` 함수 인터페이스(10.2·10.5절) | 없음 | 후속(렌더러 RS0) | — |
| RR17 | RB6 | viewport 부분 clear·UAV clear 셰이더, (값, 형식, 차원) 기본 텍스처 캐시(11.1·11.2절) | 없음 | 구현(개정 62 — SM13과 함께, 엔진 셰이더 14.4절 4항·14.5절 3·4항) | — |
| RR18 | RB2 | 장치 재생성(6.2절, BR04의 device loss) | 없음 | 후속(장치 손실 복구 단계) | — |
| RR19 | GX13 | subpass·framebuffer fetch 검토 | 후속 | 후속 확정(4.4절 GX13 결정) | — |

이미 끝난 것(대조 결과): RB3 9.10절 완료 기준(SH2e3), RB4의 바인딩 지도(상수)·상수 블록·파이프라인 캐시(그래픽·compute)·GLES 업로드 판단·상수 버퍼 묶기(GX6 — `PerFrame` 블록 회수는 마지막 사용 fence, 9.11절), RB5의 정점 배치 ⊇ 입력 마스크·형식 계열 검사(`MatchShaderVertexInputs`, SH2e2)와 다중·인스턴스 stream 픽셀 대조(GX3a `VertexSelfTest`), RB6의 attachment load clear.

### 18.4 화면 마일스톤 남은 항목(개정 46, 2026-11-25)

18.1절 완료 기준과 코드(HEAD `b7b405f8`)를 대조한 결과다. 쿠킹 텍스처 업로드(6.5절)는 에셋 세션이 쿠킹 텍스처 데이터를 올린 뒤 다음 단계에서 한다. "결정"은 권장안으로 확정했고(애매하면 UE 5.8), "순서"는 이번 단계 안의 순서다. "다음 단계"는 업로드와 함께 하는 일, "후속"은 마일스톤 밖이다.

| ID | 항목 | 지금 | 결정 | 순서 |
|---|---|---|---|---|
| SM1 | Sandbox `--engine --window` 렌더 경로: 장치 생성, 렌더 lane(Thread), 표면 작업(스왑체인 생성·resize·표면 소실), lane 시작의 `EngineRenderResources`, 프레임 packet, 장면 HDR 타깃 → tone map → 스왑체인, 엔진 종료 hook으로 lane 종료 순서(5.5절) | RR11의 등록부 Freeze까지만. 장치·lane이 없고 창은 `PresentBlankFrame` | 구현(18.5절) | 1 |
| SM2 | 화면 view: CameraDirector `CameraView` → 카메라 상대 view·투영 | 없음 | 구현(18.5절 2항): reversed-Z 무한 원평면, near 10 cm(UE `NearClipPlane`), 수평 FOV, 창 종횡비 | 1 |
| SM3 | HDR tone map pass(18.1절 "HDR은 tone map pass로 표시") | 없음 | 구현(18.5절 3항): 엔진 셰이더 `Color/FilmicToneCurve.rsh`(엔진 셰이더 A03 filmic — SL0 몫)와 `PostProcess/TonemapPass.rsf`의 최소 판(A17 — LUT 없이 곡선 직접). LUT 굽기·자동 노출·bloom·vignette·grain은 SL8(RS6) | 2 |
| SM4 | 입력 조작: 카메라(마우스·키보드·게임패드) | Pawn이 눌림을 로그로 남길 뿐 | 구현(18.5절 4항): UE DefaultPawn 바인딩 | 3 |
| SM5 | 엔진 렌더 경로 self-test | 없음 | 구현(18.5절 5항): 숨긴 창, D3D12·D3D11·Vulkan·GLES 미리보기, tone map 결과 = CPU 기준, Thread = Inline, backend 사이 대조, 검증 오류 0 | 4 |
| SM6 | 텍스처 표시 pass(엔진 셰이더 `Debug/TextureInspector.rsf` — 다섯 차원·slice·mip, HDR은 노출 + filmic)와 표시 대상·slice 고르기 입력 | 없음 | 구현(18.5절 6항): 셰이더·pass·입력은 이번에 lane에서 만든 절차 생성 텍스처로 시험하고, 쿠킹 텍스처 연결은 다음 단계 | 5 |
| SM7 | 다섯 차원·형식별 쿠킹 텍스처 장면 대조(18.1절 완료 기준 3항) | — | 구현(18.5절 7항, 설계 개정 48·구현 개정 49): 6.5절 업로드(RenderBase `CookedTexture.h`), swizzle 셰이더 복제, TextureInspector 정수 엔트리, Sandbox 표시 목록·쿠킹 시험 콘텐츠·장면 대조 — **구현 개정 49** | 6 |
| SM8 | WorldIntegration 텍스처 컴포넌트(`RenderHandle` 예약 → 프레임 packet) | 모듈은 메시 세션이 만들었다(D2b). 변환·업로드 연결은 Sandbox(SM7) | 구현(18.5절 8항, 설계 개정 54·구현 개정 55): 텍스처 에셋마다 GPU 자원 하나를 만드는 `TextureRenderCache`(UE `UTexture::UpdateResource` 자리). 리플렉션 World 컴포넌트는 만들지 않는다(UE 대응 없음 — 첫 World 사용자는 `BillboardComponent` CM2·머티리얼 MS). 변환 `PlatformTextureSource`를 Sandbox에서 옮겼다 — **구현 개정 55** | 8 |
| SM9 | RR12 `ParameterBatch` 자원 부분·장치 다중 텍스처 slot | 18.3절 후속 | 구현(9.13절, 설계 개정 50·구현 개정 51): 렌더러 RS0 전에 당겼다(2026-11-26 렌더 세션 순서) | 7 |
| SM10 | RR13 공유 상수 slot 표 | 18.3절 후속 | 기반(표·파이프라인 지도·묶음)은 구현(9.14절 개정 53). 렌더러 slot 등록·view마다 묶기는 RS0(view 상수 slot이 첫 소비자다) | — |
| SM11 | 셰이더 시스템 SH3(파라미터 구조체 P7·생성 HLSL·그래프 파라미터 수집기) | 손으로 쓴 레이아웃 표 | 렌더러 RS0 전으로 옮김: 마일스톤 셰이더(유틸리티·tone map·텍스처 표시)는 루트 상수와 텍스처 하나라 손으로 쓴 표(셰이더 시스템 7.2절 5항)로 충분하다. 생성 구조체의 첫 소비자는 view 상수(SM10)와 머티리얼(MS)이다 | SH3a(상수 멤버·생성 C++ 표·HLSL·바인딩 layout v4 identity·엔진 셰이더 이관)는 구현(셰이더 시스템 16.2절 개정 55), SH3b(자원 멤버·바인딩 layout v5·생성 표 자원 지도·`SetParameters`)는 구현(개정 57), SH3c(그래프 수집기)는 구현(개정 58) — SH3 끝 | — |
| SM12 | 셰이더 시스템 SH4(감시 재컴파일 → `ShaderSetSlot::Propose`, 오류 위치, 디버그 심볼) | 런타임 교체(RR8)만 | 설계 셰이더 시스템 16.3절(개정 60)·연결 9.8절 "SH4 연결"(개정 59). 렌더러 RS0 전으로 옮김: 교체 경로(RR8)는 끝났고, 감시·재컴파일은 개발 반복 편의라 화면 완료 기준(픽셀 대조·검증 오류 0·Release 컴파일러 없음)에 들지 않는다. 셰이더 수가 늘어나는 RS0에서 이득이 크다 | — |
| SM13 | 엔진 셰이더 SL1 나머지: `GenerateMips`·`ClearResources`(RR17)·`CopyDepth`·`PlaceholderShaders`·`TextureSamplingHelpers`·`ComputeDispatch`·`WaveOperations` probe·`LutCoordinates`·`ColorMaps` | 없음 | 렌더러 RS0 전으로 옮김(개정 62, 2026-11-27 렌더 세션 순서): RS0 첫 pass가 clear·깊이 복사·자리표시·compute 보조를 바로 쓰고, CS 전용 API는 SL3·SL6의 바탕이다. 설계는 [엔진 셰이더 14장](../EngineShaders/14-ScreenMilestoneScope.ko.md)(개정 6 — `DisplayEncoding` SDR과 SL0 compute probe 포함, SM13 행 밖 SL1 항목은 남김). 밉 생성 도우미는 그래프 밖 기록 판이고 그래프 판은 RS0 첫 소비자와 함께다. SM6이 쓰는 깊이·정수 시각화는 SM6에서 그 셰이더 안에 둔다 | — |
| SM14 | Release 실행 파일에 셰이더 컴파일러 없음(18.1절) | SH2 9절 정책이 검사 | 확인만(바뀐 것 없음) | — |

이에 따라 18.1절 완료 기준의 "셰이더 시스템 SH0–SH4"는 SH0–SH2가 된다(SH3·SH4는 셰이더 시스템 16절 표의 순서 그대로 RS0 전).

### 18.5 엔진 창 렌더 경로 설계(SM1–SM8·UI overlay, 개정 46·48·54·69)

Sandbox(실행 파일)에 둔다. 엔진 층에는 SM3 셰이더와 그 타입만 더한다. 정식 장면 렌더러는 RS0 `Renderer`다(렌더러 17절).

1. **구조(SM1).**
   - `ScreenRenderer`(렌더 lane 처리기): lane 시작에 `EngineRenderResources::Open`(9.12절) → 파이프라인 캐시·그래프 풀 → `UiLaneRenderer`를 만든다. 종료에 역순으로 `Retire`한다. 창 스왑체인은 UI 창 표면이다(9항, 개정 69).
   - `ScreenHost`(게임 lane): 장치(명령줄 `--graphics=auto|d3d12|d3d11|vulkan|opengl`, 기본 auto — 만들 수 있는 첫 장치를 D3D12 → Vulkan → OpenGL ES 순으로, 플랫폼 분기 없음)·`RenderLane`을 만들고 엔진 루프 hook에서 프레임마다 view와 장면 목록을 프레임 packet으로 넘긴다. 엔진 종료 hook 다섯을 lane 종료 단계(`BlockFrames` → `WaitFramesIdle` → `DrainRetires` → `CloseResources` → `Stop`)에 잇는다. 장치는 엔진 `Shutdown` 뒤, 창보다 먼저 파괴한다.
   - 프레임 그래프: `SceneColor`(`RGBA16Float`)·`SceneDepth`(`D32Float`, clear 0) → `BasePass`(내장 메시를 fallback 메시 셰이더로, 깊이 `GreaterEqual`) → `Tonemap`(전체화면 pass, `SwapChainTarget`). present는 그래프가 그 스왑체인의 마지막 pass에서 한 번 한다(8절 "스왑체인 공유 설계", 개정 64 — 텍스처 표시·UI pass가 뒤에 붙어도 같다). 스왑체인의 그리기 view가 sRGB(장치 계약)라 tone map은 선형 값을 쓰고 부호화는 view가 한다. UE는 UNORM 백버퍼에 셰이더가 sRGB 부호화를 하지만 결과 값은 같다.
   - 표면 작업: 창 크기 변경은 UI 창 표면 resize(0 크기면 건너뜀), Android 표면 소실은 창 표면 파괴(대기) 뒤 장치 대기(`PostSurfaceAndWait`) 다음 `AcknowledgeSurfaceLost`, 새 표면은 다시 생성(9항). 스왑체인이 없는 프레임은 packet을 보내지 않는다.
   - lane 시작 실패(예: Release·Android에 셰이더 공급자가 없어 `UnsupportedCapability`)는 Warning을 남기고 렌더 없이 엔진을 계속 돌린다(빈 프레임 경로). 실패를 숨기지 않되 입력·게임 시험 경로를 막지 않기 위해서다.
   - 장면: 이번 단계는 실행 파일이 고정 목록(바닥 plane, HDR 색 cube 셋, 내장 텍스처)을 만든다. World 추출은 렌더러 RS0(RQ20)이다. 이 고정 목록은 이제 게임 월드가 없는 화면 시험만 그린다. 월드 장면이 붙어 있으면 그 장면이 준비될 때까지 검은 화면이다. SM8은 텍스처 자원 쪽만 엔진 층으로 옮긴다(8항).
2. **view(SM2).** 게임 lane이 첫 LocalPlayer의 `CameraDirector::View()`로 double 행렬을 만든다: 항목 local → 카메라 상대 world(이동에서 카메라 위치를 뺌, 계획 2.2절) × `MakeViewRotation`(UE `FInverseRotationMatrix` × 축 바꿈) × `TryMakePerspective(fov/2, 폭, 높이, 10 cm, ∞)`(reversed-Z). 항목마다 float `localToClip`을 packet에 담는다(fallback 메시 셰이더 `BuiltinMeshConstants`). 컬은 뒤면(앞면 반시계 — 10.6절 3항 내장 메시 감김)이고 view 행렬식이 음수면 뒤집는다(UE `bReverseCulling`).
3. **tone map(SM3).** UE 5.8 기본 경로(`PostProcessCombineLUTs.usf` 색 경로를 LUT 없이 픽셀마다)와 같다: 장면 색 × 노출 배율 → 작업 색 공간 sRGB → AP1 → 넓은 색역 확장(`ExpandGamut` 1) → blue correction(0.6) → `FilmToneMap`(ACES glow·red modifier·AP1 desaturate·toe·shoulder) → `ToneCurveAmount`(1) → blue correction 되돌림 → sRGB(음수 0) → 스왑체인 sRGB view. 기본값은 UE `FPostProcessSettings`와 같다(slope 0.88, toe 0.55, shoulder 0.26, black clip 0, white clip 0.04 — `Engine/Private/Scene.cpp:436–450`). 색 보정(`ColorCorrectAll`)은 기본값에서 항등이라 넣지 않는다(SL8). 노출 배율은 packet 값이고 기본 1이다(자동 노출 SL8). 상수는 루트 상수 48 byte(`TonemapConstants`, 손으로 쓴 레이아웃 표)이고 타입 `TonemapPixel`은 RenderBase가 등록한다(RS0에서 `RendererShaders`로 옮긴다).
4. **입력(SM4).** SandboxPawn이 UE `ADefaultPawn` 바인딩을 따른다(`Engine/Private/DefaultPawn.cpp:94–126`): 앞뒤 W·S·위아래 화살표·왼쪽 스틱 Y, 좌우 A·D·왼쪽 스틱 X, 위아래 E·Space·남쪽 버튼·왼쪽 스틱 누름(+)과 Q·C·왼쪽 Ctrl·오른쪽 스틱 누름(−)(월드 Z), 회전율 좌우 화살표·오른쪽 스틱(45 °/s, UE `BaseTurnRate`). 속도는 1200 cm/s(UE `FloatingPawnMovement::MaxSpeed`)이고 입력 벡터를 길이 1로 자른다. 가속·감속(4000·8000)은 이동 컴포넌트 단계에서 넣는다. 마우스는 오른쪽 버튼을 누른 동안만 회전한다(창이 마우스를 가두지 않으므로 UE 편집 viewport 방식), 1 pixel당 0.175°(UE 기본 축 감도 0.07 × 컨트롤러 배율 2.5), pitch는 ±89.9°(UE `ViewPitchMin·Max`). 이동은 Pawn root, 회전은 Controller `controlRotation`에 쓴다.
5. **self-test(SM5).** 실행 파일 안에서 장치마다 숨긴 창과 Sandbox 게임(GameInstance·SandboxPawn)으로 엔진을 몇 프레임 돌린다. 마지막 프레임은 tone map을 capture 텍스처(`RGBA8UnormSrgb`)에도 그려 읽는다. 단언: (a) 화면 가운데 HDR 색 cube 픽셀 = CPU 기준 tone map(같은 식의 C++ 구현, 채널 ±2) (b) Thread·Inline 모드 픽셀 동일 (c) backend 사이 채널 ±8·2%(8절 기준) (d) 검증 오류 0, 남은 lane 작업·handle·장치 회수 0 (e) 주입한 W 입력 N 프레임 뒤 카메라 위치 = 1200 cm/s × N × 고정 delta(시간 운 없음).
6. **텍스처 표시(SM6).** `Debug/TextureInspector.rsf`에 차원별 PS(2D·2D array slice·cube 가로 십자 펼침·cube array 원소 펼침·volume z 단면)와 mip 선택을 두고 루트 상수 64 byte(`TextureInspectorConstants` — tone map 상수 셋 + mip·층·volume 깊이·표시 방식)로 받는다. 표시 방식: LDR은 선형 값 그대로, HDR은 SM3 곡선, 깊이는 빨강 채널을 회색으로(reversed-Z라 가까울수록 밝다). 정수 형식 표시는 `Texture2D<uint>` 엔트리가 따로 필요해 쿠킹 텍스처 형식과 함께 다음 단계(SM7 — 7항)에서 넣는다. 표시는 장면을 대신하는 전체화면 view다(스왑체인·capture). 입력(호스트): 숫자 0 장면, 1 2D, 2 HDR 2D, 3 2D 배열, 4 cube, 5 cube 배열, 6 volume, `[`·`]` 층(패드 어깨 버튼), `-`·`=` mip. 이번 단계는 lane 시작에 만든 절차 생성 텍스처(2D 4×4 mip 셋, HDR 1×1, 배열 층 셋, cube 면 여섯 색, cube 배열 둘, volume 깊이 넷)를 쓰고, self-test가 차원마다 픽셀을 단언한다.

**버린 대안.** (가) 게임 lane에서 장치를 직접 쓰는 렌더(lane 없이) — 18.1절 완료 기준 "lane 모드 = 인라인 모드"와 5절 구조를 건너뛴다. (나) Sandbox `SampleRenderer` 재사용 — Sandbox 시험 셰이더라 엔진 셰이더 집합·내장 자원 팩 경로를 거치지 않는다. (다) UNORM 스왑체인 + 셰이더 sRGB 부호화(UE 방식) — 스왑체인 계약(그리기 view sRGB)을 바꿔야 하고 결과 값이 같다. (라) 32³ LUT 굽기 — LUT 생성 pass는 색 보정과 함께 SL8이 맡는다(엔진 셰이더 A17 "RS0은 LUT 없이 곡선 직접").

**구현(개정 46, 2026-11-25).** SM1–SM6을 위 설계대로 구현했다.
- 파일: 엔진 셰이더 `Engine/Shaders/Private/Color/FilmicToneCurve.rsh`·`PostProcess/TonemapPass.rsf`·`Debug/TextureInspector.rsf`, RenderBase `EngineShaderTypes.h`(`TonemapPixel`·`TonemapConstants`, `TextureInspector*Pixel` 다섯·`TextureInspectorConstants`·`TextureInspectorDisplay`), Sandbox `ScreenRenderer`(lane 처리기·프레임 그래프·표면 작업·표시 텍스처)·`ScreenHost`(장치·lane·view·장면·종료 hook·표시 입력)·`ScreenSelfTest`, `SandboxGame`(DefaultPawn 방식 이동), `EngineHost`·`Main`(`--graphics=`·`--graphics-validation`·`--gpu-validation`(D3D12의 GPU 기반 검증까지)·`--no-render`).
- 설계와 다르게 정한 것: (1) 기본 backend는 플랫폼 분기 대신 `auto`(D3D12 → Vulkan → OpenGL ES 순으로 만들 수 있는 첫 장치 — 실행 파일에도 플랫폼 경계 정책이 걸린다). (2) `EngineRenderResources::Retire`가 lease 없는 집합 객체를 그 자리에서 놓는다(9.12절 2항 — 엔진 묶음의 공급자 모듈이 `Engine::Shutdown` 끝에서 내려갈 때 그 저장소가 남아 있으면 Fatal이었다). (3) 0인 채널의 `log10`을 `1e-10`으로 막았다(UE는 NaN이 나는 자리 — UE-29935 주석).
- 함께 고친 것: `Sandbox --engine`이 설정 단계에서 `Settings of module Collision could not be registered: NotFound`로 실패했다(CD1). 원인은 `HostSettings::RegisterModuleSettings`가 모듈의 `RegisterSettings`를 부르기 전에 그 모듈의 리플렉션 타입을 설정 문맥의 타입 등록에 넣지 않는 것이다(스스로 넣는 것은 Config·TraceControl뿐 — UE의 "적재되지 않은 모듈 구획 무시"와는 다른 문제다: Collision 모듈은 적재되어 있다). HostConfig는 다른 세션 몫이라 Sandbox가 `HostSettingsOptions::registerModuleTypes = RegisterCollisionTypes`로 막힘을 풀었다. 설정 struct를 올리는 모든 모듈의 타입을 HostSettings가 모듈 표 순서로 넣는 정공법은 HostConfig 세션에 넘긴다(Commandlet 호스트도 같은 문제가 있다).
- 시험(Sandbox `--self-test`, Debug): 여덟 장치(D3D12·D3D12 WARP·D3D11·D3D11 WARP·OpenGL ES·GL core 위 ES·Vulkan·lavapipe)에서 엔진 창 경로 Thread·Inline 두 모드 — 장면 HDR cube·과노출 cube·Pending 텍스처 typed 대체·배경 = CPU tone map(±2), 텍스처 표시 2D mip 0·1·HDR·배열 층·cube 십자 다섯 칸·cube 배열 원소·volume z 단면, 두 모드 픽셀 동일, 검증 오류 0, lane 작업·handle·장치 회수 0. 헤드리스 엔진의 카메라 입력(W 6 프레임 120 cm, 오른쪽 화살표 6 프레임 4.5°). 엔진 호스트 자식 다섯 항목 PASS.

7. **쿠킹 텍스처(SM7, 개정 48).** 6.5절 계약의 텍스처를 GPU에 올려 텍스처 표시로 그리고, 다섯 차원·형식별 장면을 대조한다(18.1절 완료 기준 3항). 텍스처 스트리밍은 범위 밖이다(18.1절) — 상주 꼬리와 스트리밍 mip bulk를 모두 읽어 한 번에 올린다. 블록 압축은 에셋 빌드 몫이고(TC2부터 쿠킹 데이터에 BC1·BC3·BC4·BC5, TC3부터 BC6H·BC7 — 6.5절 "블록 압축 형식과 비압축 대체"), 업로드는 그 byte를 그대로 올린다(아래 "TC2 뒤 쿠킹 형식", 개정 63 — "BC6H·BC7과 공용 디코더", 개정 65).
   - **엔진 층.** RenderBase `CookedTexture.h`(6.5절 "업로드")와 엔진 셰이더 둘이다. `Material/MaterialTextureSampling.rsh`(엔진 셰이더 A05)에 sampler type 복제 `ReplicateRedChannel`과 쿠킹 swizzle 적용 `ApplyCookedChannelSwizzle`을 먼저 둔다(6.5절 "swizzle의 뜻과 적용" — 파일의 나머지 내용은 SL2 그대로). `Debug/TextureInspector.rsf`는 그것을 거친다.
   - **TextureInspector 확장.** 상수를 96 byte로 늘린다(`TextureInspectorConstants`): 앞 64 byte는 그대로이고, `swizzle`(쿠킹 swizzle 네 칸 — `SwizzleSource` 번호 0 R·1 G·2 B·3 A·4 0·5 1)과 `integer`(x = 정수 값 → 표시 값 배율)를 더한다. `selection.z`는 고른 mip의 volume 깊이다(SM6은 mip 0 깊이를 넣어 mip > 0 volume 단면이 어긋났다). 정수 형식 엔트리 여섯을 더한다: 2D·2D 배열·volume × uint·int(`Texture2D<uint4>` 등). texel을 `Load`로 읽고(정수 형식은 필터 표본이 없다), swizzle 뒤 배율을 곱해 LDR로 표시한다. cube·cube 배열 정수 형식은 표시하지 않는다: HLSL `TextureCube`에는 `Load`가 없다. 쿠킹은 정수 형식을 만들지 않고(AssetSystem 12.4.3절 출력 형식), 업로드 자체는 그 차원도 받는다.
   - **표시 목록(Sandbox).** 표시는 RenderHandle 하나와 표시 값(차원·성분 계열 float·uint·int·표시 방식·swizzle·정수 배율·층 수·mip 수·mip별 volume 깊이)이다. 게임 lane의 `ScreenHost`가 목록을 갖고, 프레임 packet에 고른 항목을 담는다. 렌더 lane은 handle이 Ready면 그 텍스처로, Pending·Failed면 차원·성분 계열이 맞는 typed 대체로 그린다(6.2절). 맞는 대체가 없는 조합(정수 2D 배열·volume)은 검정으로 그리고 대체 계수를 올린다.
     - 엔진 절차 텍스처(SM6 여섯)는 메모리 `TexturePlatformData`로 만들어 같은 업로드 경로로 올린다. lane 시작의 직접 생성은 없앤다. SM6 표시 시험 기대값은 그대로다.
     - 쿠킹 텍스처: EngineAssets가 있으면(`--set=asset.cooked_root=<쿠킹 루트>` 또는 엔진 쿠킹 루트) 매니페스트에서 대표 타입이 Texture 파생인 항목을 경로 순서로 요청한다. 준비 callback(패키지 공개, 게임 lane)에서 `TexturePlatformData`와 패키지 bulk를 `CookedTextureSource`로 바꿔 `PrepareCookedTexture` → `CreateCookedTextureOnLane`으로 올린다. lease는 handle `Retire` 뒤 엔진 종료 hook에서 놓는다(EngineAssets 종료 계약 11.8절 6).
     - CPU Availability 텍스처는 올리지 않고 표시가 `Black2D` 대체다(6.5절).
     - 변환(`TexturePlatformData` → `CookedTextureSource`): 차원 Texture2D·TextureCube·Texture2DArray·TextureCubeArray·Volume → GraphicsTypes 차원, `pixelFormat` 번호 → `PixelFormatFromNumber`, 기준 크기 sizeX·sizeY, depth는 volume의 sizeZ(아니면 1), slice는 `numSlices`(volume 1), 샘플러 필터 다섯·주소 넷·border 셋 → GraphicsTypes 같은 값, swizzle 넷 → `SwizzleSource` 같은 번호. 스트리밍 mip bulk는 `Package::BulkBytes`, 꼬리 덩어리는 `tailBulk`다. bulk를 읽지 못하면 `CorruptEntry`와 같은 처리(올리지 않고 Failed)다.
   - **입력.** SM6 그대로(0 장면, 1–6 절차 텍스처, `[`·`]` 층, `-`·`=` mip)에 `,`·`.`(패드 D-pad 왼쪽·오른쪽) 목록 전체의 이전·다음을 더한다(쿠킹 텍스처 포함). 고른 항목 이름·층·mip을 Info 로그로 남긴다.
   - **시험 콘텐츠.** `Programs/Sandbox/TestContent/`가 프로젝트다(텍스처 20개 — 개정 63 BC·Displacementmap 넷, 개정 65 BC6H·BC7 셋 포함)(`SandboxTestContent.rocksproject`). 원본은 `Sources/`(무손실 PNG·Radiance HDR), 에디터 패키지는 `Content/Textures/*.rasset`이고 둘 다 커밋한다. `Saved/`·`Intermediate/`는 gitignore다. 쿠킹은 `Commandlet asset-cook --profile=Windows --project=Programs/Sandbox/TestContent`(결과 `TestContent/Saved/Cooked/Windows`)다. 텍스처는 다섯 차원 × LDR(sRGB 켬·끔)과 2D 형식 대표(회색 Grayscale R8 `.rrrr`, 회색 sRGB, HDR `RGBA16Float`, HDR_F32 `RGBA32Float`, HalfFloat `R16Float`, 16비트 PNG Masks `RGBA16Unorm`, CPU Availability)다. 원본 픽셀은 사분면 색(2D·배열·volume)과 면마다 한 색(cube)이라 표본점이 필터와 무관하게 한 texel 값이다.
   - **self-test(장치: D3D12·WARP·D3D11·D3D11 WARP·Vulkan·lavapipe·GLES 미리보기·GL core 위 ES).**
     - (가) 메모리 플랫폼 데이터 장면: 다섯 차원 × `RGBA8Unorm`·`RGBA8UnormSrgb`·`RGBA16Float`·`RGBA32Float`·`R8Unorm`(`.rrrr`) 와 2D·2D 배열·volume × `R8Uint`·`RGBA16Sint`. 장면마다 고른 mip·층의 표본점 픽셀 = CPU 기준(형식 byte decode → 쿠킹 swizzle → 표시 방식(LDR 그대로·HDR filmic·정수 배율) → capture sRGB 부호화, 채널 ±2). 장치가 형식·차원을 못 하면(`UnsupportedCapability`) 그 장면만 NOT RUN 사유를 남긴다.
     - (나) 쿠킹 장면: 시험 콘텐츠 쿠킹이 있으면 엔진(EngineAssets, 쿠킹 루트 지정)을 돌려 텍스처를 요청하고, 모두 Ready가 된 뒤(통지 gate — 프레임 수에 기대지 않는다) 텍스처마다 표시 프레임을 그려 같은 CPU 기준(쿠킹 byte에서 계산)으로 대조한다. CPU Availability는 검정이다. 쿠킹이 없으면 NOT RUN(사유에 쿠킹 명령). GLES는 Windows 쿠킹 대상 backend가 아니다: 사유를 남기되, 장치가 그 형식을 올릴 수 있는 장면은 그대로 대조한다.
     - 공통: Thread·Inline 두 모드 픽셀 동일, backend 사이 표본점 채널 ±8(8절 기준 — 처음 돈 장치가 기준), 검증 오류 0, lane 작업·handle·장치 회수 0.
     - EngineTests `CookedTexture_*`: 양성(다섯 차원 desc·크기, 꼬리 패딩을 뺀 묶기, BC·ASTC 블록 크기 — ASTC 올림, 샘플러 바꿈·이방성 0 → 4), 음성(잘린 bulk·잘린 꼬리·mip 크기 사슬·byte 수 불일치·꼬리 정렬·겹침·형식 sRGB 불일치·모르는 형식·깊이 형식·BC 블록 배수 아님·형식 능력 없음·cube array 기능 없음·장치 한도 초과), lane 작업의 Ready·Failed 통지.
   - **TC2 뒤 쿠킹 형식(개정 63, 2026-11-27 — 에셋 세션 TC2 f607b09c 뒤).** 쿠킹 텍스처가 BC1·BC3·BC4·BC5와 BGRA8 대체로 바뀌었다(6.5절). 렌더 쪽은 다음을 맞춘다.
     - 셰이더: `MaterialTextureSampling.rsh`에 Normal sampler type 법선 복원 `DecodeTangentNormal`(6.5절 "swizzle의 뜻과 적용"), `TextureInspector.rsf`에 표시 방식 `Normal`(3 — `rg01`이면 복원 법선 n × 0.5 + 0.5, UE 텍스처 편집기와 같다). Displacementmap `r001`은 셰이더 변경이 없다. view swizzle은 그대로 항등이다.
     - 표시 목록: `DescribeInspectorTexture`가 형식과 쿠킹 swizzle을 함께 받아 swizzle이 `rg01`이면 표시 방식을 `Normal`로 둔다(형식과 무관 — BC5·BGRA8·RGBA8 대체가 같다).
     - CPU 기준(Sandbox `TexelCodec`): 블록 형식 texel 해석 `DecodeImageTexel`(mip byte·크기·plane·x·y → 셰이더가 읽는 값)과 메모리 장면용 블록 부호화 `EncodeBlockImage`를 더한다. 해석은 D3D 블록 압축 명세 식이다: 565 끝점을 비트 복제로 8 bit로 펴고 반올림 없는 float로 보간한다(장치 디코더마다 다른 반올림의 가운데 값), BC1은 c0 > c1이면 4색·아니면 3색 + 투명 검정, BC3 색 블록은 늘 4색, BC4·BC5 값 블록은 v0 > v1이면 8값·아니면 6값 + 0·1, sRGB 짝은 보간 뒤 선형화한다. 부호화는 유효한 블록만 목표로 하는 단순 인코더다(끝점 = 가장 먼 두 texel·최대·최소, 가장 가까운 index, 블록 밖 자리는 가장자리 복제) — 기준은 만든 byte를 해석하므로 품질과 무관하다. BGRA8은 전부터 byte B, G, R, A로 해석한다. 노멀 표시 기준은 셰이더와 같은 식(xy = 2·rg − 1, z = sqrt(saturate(1 − xy·xy)), n × 0.5 + 0.5)이다. (개정 65에서 블록 해석은 공용 디코더 Texture `TextureBlockDecode.h`로 바뀌고 이 명세 식 사본은 지웠다 — 아래 "BC6H·BC7과 공용 디코더".)
     - 버린 대안: 에셋 빌드의 TextureTools `DecodeTextureBlock`(AssetSystem 12.17절 TD7 기준 디코더)·`EncodeTextureBlocks` 재사용. TextureTools는 텍스처 에디터 칸(`ROCKS_WITH_EDITOR_DATA`)을 쓰는 Developer 모듈이라 에디터 데이터가 없는 Sandbox(Game 타깃)에서 빌드되지 않는다(시도에서 `Texture::source` 등 컴파일 오류). 블록 코덱(TextureTools `TextureBlockEncode`)은 Core에만 기대므로 에디터 데이터가 필요 없는 공용 모듈로 나누면 Sandbox가 그것을 쓰고 이 해석을 지울 수 있다 — 에셋 세션 TC3가 같은 파일(BC6H·BC7)을 고치는 중이라 분리는 에셋 세션에 요청한다. (개정 65: 에셋 세션이 디코더를 런타임 Texture 모듈로 옮겼고(AssetSystem 12.17.7) Sandbox는 그것을 쓴다. 전 판의 "독립 명세 식이 기준으로 더 맞다"는 근거는 거둔다 — 기준이 대조하는 것은 장치가 표본점에서 내는 값이고, 장면이 끝점 texel(BC1·BC3)과 장치 오차가 허용 차 안인 값 블록(BC4·BC5)만 표본으로 쓰므로 정수식·명세 식의 차이(보간 값 1 단위 미만)는 판정에 들어오지 않는다. 사본을 두는 대가(공용 기능 중복)가 더 크다. 차이 자체는 아래 "BC6H·BC7과 공용 디코더"의 확인 결과에 적는다.)
     - 메모리 장면(가)에 쿠킹 형식 장면을 더한다: 2D `BGRA8UnormSrgb`·`BGRA8Unorm` 노멀(`rg01`), 2D `BC1Unorm`·`BC1UnormSrgb` 꼬리 mip(2 × 2)·`BC3UnormSrgb`·`BC4Unorm`(`.rrrr`)·`BC5Unorm` 노멀(mip 0과 꼬리 1 × 1), 2D 배열 `BC1UnormSrgb`(2 × 2)·`BC4Unorm`, cube `BC1Unorm`·`BC3UnormSrgb`(2 × 2), cube 배열 `BC5Unorm` 노멀, volume `BC1UnormSrgb`·`BC4Unorm`(2 × 2). 색 BC(BC1·BC3) 장면은 표본 texel이 끝점인 블록만 고른다(한 색 블록, 또는 사분면 짝수·홀수 두 색 계열 `Duo` — 끝점이 곧 두 색이다). 끝점 사이 보간 색은 장치마다 다르기 때문이다: sRGB 짝의 보간 공간이 WARP는 sRGB 값, 하드웨어 D3D12·D3D11·Vulkan은 선형 값이었고(첫 실행 — 끝점이 먼 블록에서 표시 4–5 단위 차이), 선형 형식도 반올림이 다르다. D3D 명세는 보간 색에 구현 오차를 허용하므로 장치 결과를 한 값으로 단언할 수 있는 것은 끝점뿐이다. BC4·BC5 값 블록은 보간 값도 모든 장치가 기준 ±2 안이다.
     - 쿠킹 장면(나): 텍스처마다 프레임을 하나 더 그린다 — 가장 작은 mip(블록 하나인 4보다 작은 mip, capture 자리 = 요청 수 + 요청 번호, mip이 하나뿐이거나 CPU 대체면 없음). 2D·배열·volume의 1 × 1 mip은 필터와 무관한 한 texel이다. cube 계열은 2 × 2 mip이다: 1 × 1 면은 표본점이 면 가운데에서 조금만 벗어나도 이음매 없는 cube 필터가 이웃 면을 섞는다(첫 실행에서 모든 장치가 같은 값으로 약 1% 섞임 — 장치 차이가 아니라 기준 쪽 장면 정의를 고쳤다).
     - 시험 콘텐츠에 BC3·BC4·BC5·Displacementmap 대표를 더한다: `T_Translucent`(Default, 반투명 알파 → `BC3UnormSrgb`), `T_AlphaMask`(Alpha → `BC4Unorm` `.rrrr`), `T_Normal`(Normalmap → `BC5Unorm` `rg01`), `T_Displacement`(Displacementmap, 알파 복제 → `R8Unorm` `r001`). 원본은 16 × 16 사분면 PNG다(`Sources/Translucent.png`·`AlphaMask.png`·`Normal.png`·`Displacement.png`).
     - GLES: Windows 쿠킹 대상이 아니다(위 (나)). GLES backend는 압축 형식에 3D 능력을 주지 않으므로(ES 3.2 — S3TC·RGTC 3D 조건 미대조) BC volume은 `UnsupportedCapability`로 NOT RUN 사유이고, ES에 BGRA sRGB 내부 형식이 없어 `BGRA8UnormSrgb`도 그렇다.
     - **구현(개정 63, 2026-11-27).** 위대로 구현했다. 설계와 다르게 정한 것: (1) CPU 기준 블록 해석은 TextureTools 재사용 대신 Sandbox `TexelCodec`의 명세 식이다(위 "버린 대안" — 빌드 시도에서 확인). (2) 색 BC 장면을 끝점 블록으로 좁혔다(첫 실행에서 sRGB 짝 보간 공간이 장치마다 달랐다 — 위). (3) cube 계열 가장 작은 mip 프레임은 2 × 2다(위). (4) 메모리 장면 음성 시험의 잘린 bulk·mip byte 수 불일치 기대 오류를 `CorruptData`로 고쳤다(6.6절 개정 58 뒤 갱신이 빠져 있었다). (5) 쿠킹 장면이 처음 돈 장치에서 텍스처마다 쿠킹 형식·swizzle·크기·mip 수를 한 줄씩 찍는다(에셋 빌드가 고른 형식의 기록).
       - 쿠킹 결과(Windows, TextureBuildVersion 3): `TA_Layers`·`TCA_Cubes`·`TC_Faces`·`TV_Slices`·`T_CheckerSrgb` `BC1UnormSrgb`, `T_CheckerLinear`·`T_Mask16` `BC1Unorm`, `T_Translucent` `BC3UnormSrgb`, `T_AlphaMask` `BC4Unorm` RRRR, `T_Normal` `BC5Unorm` RG01, `T_Gray` `R8Unorm` RRRR, `T_Displacement` `R8Unorm` R001, `T_GraySrgb` `BGRA8UnormSrgb` RRRR, `T_CpuOnly` `BGRA8UnormSrgb`(올리지 않음), `T_HalfFloat` `R16Float`, `T_Hdr16` `RGBA16Float`, `T_Hdr32` `RGBA32Float`. 시험 콘텐츠와 엔진 셰이더 라이브러리를 다시 쿠킹했다(`asset-cook --profile=Windows --project=Programs/Sandbox/TestContent` 17 targets, `asset-cook --engine --profile=Windows`).
       - 시험(Sandbox Debug `--texture-self-test`·`--cooked-shader-self-test`, 여덟 장치 Thread·Inline): 실패 0. 메모리 장면 49개 — D3D12·D3D12 WARP·D3D11·D3D11 WARP·Vulkan·lavapipe는 49개 219 표본점, OpenGL ES는 42개 189점(NOT RUN 7: `BGRA8UnormSrgb`, sRGB BC1·BC3 다섯, volume BC4 — S3TC sRGB 확장 없음·압축 3D 없음), GL core 위 ES는 41개 185점(더해 `BGRA8Unorm` — BGRA 확장 없음). 쿠킹 장면 17개 — 여섯 장치 137 표본점(mip 0과 가장 작은 mip — 1 × 1 블록 하나, cube 2 × 2), GLES 두 장치 73점(NOT RUN 7: sRGB BC1 다섯·`BC3UnormSrgb`·`BGRA8UnormSrgb` — 선형 BC1·BC4·BC5는 GLES 두 장치도 샘플링해 그대로 대조). backend 사이 ±8 대조 통과, 검증 오류 0. 쿠킹 셰이더 self-test 통과(GLES는 엔진 쿠킹 형식이 없어 NOT RUN — 전과 같다).
   - **BC6H·BC7과 공용 디코더(개정 65, 2026-11-27 — 에셋 세션 TC3b AssetSystem 12.17.6, 디코더 이동 12.17.7 뒤).** 쿠킹 데이터에 BC7(`BC7Unorm`·`BC7UnormSrgb` — 알파가 있으면 알파 프로필, 형식은 같다)과 BC6H(`BC6HUfloat` — HDR_Compressed, 알파 없음)가 들어왔다. 렌더 업로드·셰이더·표시 목록은 바뀌지 않는다: 업로드는 블록 byte를 그대로 올리고, 형식 성분이 Ufloat인 BC6H는 `DescribeInspectorTexture`가 이미 HDR 표시(노출 + filmic)로 둔다. 바뀌는 것은 Sandbox CPU 기준·메모리 장면 인코더·장면·시험 콘텐츠다.
     - CPU 기준(`TexelCodec` `DecodeImageTexel`): 블록 형식은 공용 디코더 Texture `TextureBlockDecode.h`로 푼다(BC1–BC5·BC7 → RGBA8, BC6H → `DecodeTextureBlockHalf` RGBA16F half, 알파 1). 전 판의 D3D 명세 float 식 사본(565 확장·끝점 보간·값 팔레트)은 지운다. `PixelFormat` → `TextureBlockFormat` 대응 `TextureBlockFormatOf`만 Sandbox에 둔다(Texture 모듈 헤더는 GraphicsTypes 형식을 모른다).
     - 메모리 장면 인코더는 `TexelCodec`에서 `BlockEncode.h`로 떼어 BC6H·BC7을 더한다(유효한 블록이 목적인 단순 인코더 — 기준이 그 byte를 해석하므로 품질과 무관하다). BC7은 mode 6 하나(1 subset, RGBA 7 bit + 끝점마다 p-bit, 4 bit index), BC6H는 mode 11 하나(1 subset, 10 bit 끝점, 변환 없음, 4 bit index — 끝점 양자화는 공용 디코더로 푼 값을 이분 탐색), 끝점은 가장 먼 두 texel, anchor(texel 0) index의 맨 위 bit가 1이면 끝점을 바꾸고 index를 뒤집는다(가중치 표가 대칭). 가장 가까운 index를 고르는 팔레트는 BC1–BC5·BC6H·BC7 모두 공용 디코더(index 0…15를 담은 블록을 푼 값, BC4·BC5는 `TextureBlockAlphaPalette`)에서 얻는다 — 해석 식을 Sandbox에 다시 두지 않는다. BC6H 부호화 입력은 `RGBA16Float`다(`BlockStagingFormat`). TextureTools 인코더(NVTT 이식·ISPC)는 Game 타깃이 링크하지 못한다(위 "버린 대안").
     - 메모리 장면(가)에 13개를 더한다(62개 — capture 자리 63/64): 2D `BC7Unorm`(bilinear)·`BC7UnormSrgb` mip 1(4 × 4 블록 하나에 네 색 — 보간 texel)·`BC6HUfloat`(bilinear)·`BC6HUfloat` mip 1(4 × 4 보간)·`BC6HUfloat` 꼬리 mip 2(2 × 2), 2D 배열 `BC7UnormSrgb`·`BC6HUfloat` mip 1(2 × 2), cube `BC7Unorm`·`BC6HUfloat` mip 1(2 × 2), cube 배열 `BC7UnormSrgb`·`BC6HUfloat`, volume `BC7UnormSrgb`·`BC6HUfloat` mip 1(2 × 2). BC6H·BC7은 형식 명세(D3D11)가 정수 해석을 정해 장치 결과가 한 값이어야 하므로 끝점 사이 보간 texel도 표본으로 고른다(BC1·BC3 색 장면을 끝점으로 좁힌 것과 다르다).
     - 시험 콘텐츠에 셋을 더한다(원본은 있는 것을 다시 쓴다): `T_Bc7Srgb`(`Sources/Checker.png`, `--compressionSettings=BC7` → `BC7UnormSrgb`, 기본 프로필), `T_Bc7Alpha`(`Sources/Translucent.png`, BC7 → `BC7UnormSrgb`, 알파 프로필), `T_HdrCompressed`(`Sources/Radiance.hdr`, `--compressionSettings=HDR_Compressed` — float 원본의 기본 설정 → `BC6HUfloat`). 쿠킹 장면(나)은 형식과 무관하게 mip 0과 가장 작은 mip(1 × 1 블록 하나)을 그린다.
     - GLES: Windows 쿠킹 대상이 아니다. BPTC(`GL_EXT_texture_compression_bptc`)가 없는 장치는 BC6H·BC7 장면이 `UnsupportedCapability`로 NOT RUN 사유이고, 압축 3D는 GLES backend가 주지 않으므로 BC volume은 BPTC가 있어도 NOT RUN이다.
     - **구현(개정 65, 2026-11-27).** 위대로 구현했다.
       - 디코더 교체 결과: 장면 정의를 바꾸지 않고 여덟 장치 모두 CPU 기준 ±2 안이다(실패 0). 두 디코더의 차이를 짚어 두면: (1) BC1·BC3 색 블록의 보간 색 — 공용(NVTT `BlockDXT1::evaluatePalette`)은 `(2·c0 + c1) / 3`·`(c0 + c1) / 2` 정수 바닥 나눗셈, 명세 식 사본은 반올림 없는 실수였다(차이 1 단위 미만). 색 BC 장면 표본은 끝점 texel뿐이라(개정 63) 판정에 들어오지 않는다. (2) BC3·BC4·BC5 값 팔레트 — 공용은 `((7 − k)·a0 + k·a1) / 7`·`/ 5` 바닥, 사본은 실수였다(차이 1 단위 미만). 보간 값 표본(회색·노멀 mip 1 등)은 장치 결과가 그대로 ±2 안이다 — 하드웨어 디코더도 명세가 허용하는 오차 안에서 반올림이 제각각이라 어느 식도 장치와 비트로 같지 않다. (3) BC3 색 블록의 c0 ≤ c1 — 공용은 BC1 규칙(3색 + index 3 투명 검정)이고 D3D 명세·하드웨어는 BC2·BC3 색 블록을 늘 4색으로 푼다(DirectXTex `D3DXDecodeBC3`도 4색). Rocks 인코더(NVTT·Sandbox)는 BC3에 c0 ≥ c1만 쓰고 c0 = c1이면 두 해석이 같아 지금 데이터에서는 드러나지 않는다. 다른 출처의 BC3 byte를 기준으로 풀 때만 장치와 다르다 — 에셋 세션에 알린다(디코더의 명세 4색 처리, 18.4절 표 밖 후속).
       - 메모리 장면 인코더 확인: 한 색 블록은 BC7이 RGBA8과 같은 표시 값, BC6H가 `RGBA16Float`와 1 단위 안이다(10 bit 끝점 양자화). 네 색 블록(mip 1)은 1 subset 직선 근사라 원래 색과 다르지만 기준이 그 byte를 풀므로 대조에는 영향이 없다(그 보간 texel이 모든 장치에서 기준과 같다는 것이 이 장면의 목적이다).
       - 쿠킹 결과(Windows): `T_Bc7Srgb`·`T_Bc7Alpha` `BC7UnormSrgb` RGBA, `T_HdrCompressed` `BC6HUfloat` RGBA, 셋 다 16 × 16·5 mip. 나머지 17개는 개정 63 목록 그대로다. `asset-cook --profile=Windows --project=Programs/Sandbox/TestContent` 20 targets, `asset-cook --engine --profile=Windows`.
       - 시험(Sandbox Debug `--texture-self-test`·`--cooked-shader-self-test`, 여덟 장치 Thread·Inline): 실패 0. 메모리 장면 62개 — D3D12·D3D12 WARP·D3D11·D3D11 WARP·Vulkan·lavapipe는 62개 279 표본점, OpenGL ES는 53개 241점(NOT RUN 9: 개정 63의 일곱 + volume `BC7UnormSrgb`·`BC6HUfloat` — 압축 3D 없음, 이 장치는 BPTC가 있어 다른 BC6H·BC7 장면은 대조한다), GL core 위 ES는 41개 185점(NOT RUN 21: 개정 63의 여덟 + BC6H·BC7 열셋 — BPTC 확장 없음). 쿠킹 장면 20개 — 여섯 장치 161 표본점, OpenGL ES 97점(NOT RUN 7: 개정 63과 같다 — BC7·BC6H 셋은 대조), GL core 위 ES 73점(NOT RUN 10: 일곱 + `T_Bc7Alpha`·`T_Bc7Srgb`·`T_HdrCompressed`). backend 사이 ±8 대조 통과, 검증 오류 0. 쿠킹 셰이더 self-test 통과(GLES 두 장치는 엔진 쿠킹 형식이 없어 NOT RUN — 전과 같다).
       - 다시 임포트하다 찾은 것: origin `f19cc0f50`에서 `asset-import`가 모든 원본에 `NotFound: cannot register the importers`로 실패했다. 커브 임포터(CurveAssets CA3) 등록이 출력 타입을 찾는데 명령 호스트의 기본 타입 모듈 목록(AssetCommandlets `AssetTypeModules`)에 `CurveAssets`가 없었다. 목록에 더했다(Commandlet은 이미 링크한다 — 커브 세션에 알린다).
     - **쿠킹 장면의 자리와 블록 색의 식(개정 136, 2027-01-02).** 시험 콘텐츠의 텍스처가 135개로 늘어 capture 자리를 384개로 올렸다. 장치 사이 대조도 자리 수만큼 본다(전에는 512점까지만 견주고 나머지를 말없이 건너뛰었다). 쿠킹한 BC1·BC3은 표본이 끝점 사이 색일 수 있고, NVIDIA GPU는 그 색을 D3D 식과 다른 정수식으로 푼다(Troubleshooting 7.116). 기준을 두 식으로 셈해(`NvidiaColorBlock.h`) 하나와 ±2 안이면 통과한다. 허용 차는 넓히지 않는다. 머티리얼 장면 FT는 글꼴 페이지 전체가 한 식과 맞는지 본다.
   - **버린 대안.** (가) RenderBase가 Texture 모듈에 기대어 `TexturePlatformData`를 직접 받기 — RenderBase가 에셋 타입 모듈에 묶이고, 텍스처 에셋을 모르는 UE RenderCore 층과 어긋난다. (나) view swizzle 적용 — 6.5절 합의. (다) 렌더 lane이 패키지 bulk를 직접 읽기 — Package·bulk는 게임 스레드 전용이다(AssetRuntime `Package.h`). (라) self-test가 그 자리에서 쿠킹(TextureTools)하기 — 실행 파일이 Developer 쿠커 모듈에 기대게 되고 쿠킹 명령 경로를 거치지 않는다. 메모리 장면(가)이 쿠킹 없이 형식 범위를 덮는다.

**구현(개정 49, 2026-11-26).** 7항을 위 설계대로 구현했다(커밋 e5032c7f·6dbb98d6·183fe524).
- 파일: RenderBase `CookedTexture.h`(`CookedTextureSource`·`CookedTextureIssue`·`CheckCookedTexture`·`PackCookedTexturePixels`·`PrepareCookedTexture`·`CreateCookedTextureOnLane`), `RenderNotices.h`의 `RenderBlob::TryAllocate`·`MutableView`(조각을 이어 채우는 lane 소유 byte — 묶기가 두 번 복사하지 않게), `EngineShaderTypes.h`(상수 96 byte, 정수 엔트리 여섯 `TextureInspector{2D,2DArray,Volume}{Uint,Int}Pixel`), 엔진 셰이더 `Material/MaterialTextureSampling.rsh`·`Debug/TextureInspector.rsf`. Sandbox: `PlatformTextureSource`(변환), `MemoryPlatformTexture`(쿠킹 배치의 메모리 플랫폼 데이터), `TexelCodec`(texel 부호화·해석), `CookedTextureLibrary`(매니페스트 텍스처 요청 → 준비 callback → 업로드), `ScreenHost` 표시 목록(`InspectorEntry`·`AddTexture`·`AddUnchecked`·`ProcessNotices`), `ScreenRenderer` 차원·성분 계열 열한 파이프라인, `CpuDisplayColor`(SM5 CPU tone map을 옮겨 텍스처 표시 기준과 함께 씀), `TextureSceneCapture`·`TextureSceneSelfTest`·`CookedTextureSelfTest`, `Main`의 `--texture-self-test`(텍스처 장면만).
- 설계와 다르게 정한 것: (1) 표시 목록 이동은 `,`·`.` 끝에서 장면(0)으로 돌아간다(목록 끝 → 장면 → 처음). (2) 메모리 장면의 선형 필터 장면은 고른 mip의 사분면이 2 texel 이상인 것만 둔다(사분면이 1 texel인 mip에서 bilinear는 이웃 사분면과 섞인다 — 첫 실행에서 모든 backend가 같은 값 187로 섞여 CPU 기준 쪽 장면 정의를 고쳤다). (3) `RenderLane` 통지는 `ScreenHost::ProcessNotices`가 프레임마다 거둔다(전에는 아무도 거두지 않아 FrameCompleted가 쌓였다).
- 시험 콘텐츠(`Programs/Sandbox/TestContent`): 원본 `Sources/`(PNG 8·16 bit, Radiance HDR — JPEG 없음), 패키지 `Content/Textures/*.rasset` 13개, `Config/CookSettings.json5`(`alwaysCook: ["/Game/Textures/"]` — 경로 인자 없이 쿠킹 대상이 정해진다). 만든 명령(프로젝트 폴더에서, Git Bash는 `MSYS_NO_PATHCONV=1`): `asset-import /Game/Textures/<이름> Sources/<파일> [--srgb=off] [--compressionSettings=Grayscale|Masks|HDR|HDR_F32|HalfFloat] [--filter=Nearest --addressX=Clamp --addressY=Clamp] [--availability=CPU]`, cube `--cube=px:…,nx:…`, 배열 `--array=…`, cube 배열 `--cube-array=…;…`, volume `--volume=…`. 쿠킹은 `RocksCommandlet asset-cook --profile=Windows --project=Programs/Sandbox/TestContent`(13 targets — 결과 `Saved/Cooked/Windows`, gitignore). 에셋 세션 코드는 고치지 않았다.
- 시험(Sandbox `--texture-self-test`·`--self-test`, Debug): 여덟 장치(D3D12·D3D12 WARP·D3D11·D3D11 WARP·OpenGL ES·GL core 위 ES·Vulkan·lavapipe)에서 Thread·Inline 두 모드.
  - (가) 메모리 장면 34개 — 153 표본점이 CPU 기준(±2)과 같고, 처음 돈 D3D12와 다른 일곱 장치가 표본점 ±8 안(실측은 모두 같은 값), 음성(잘린 bulk BulkSize·잘린 꼬리 TailRange·mip byte MipByteSize·한도 DeviceLimit·ASTC4x4 UnsupportedFormat — GLES 두 장치는 ASTC·ETC2·BC7을 모두 샘플링해 NOT RUN, 장치 생성 실패 ResourceFailed → typed 대체 흰색, 정수 cube 검정), 검증 오류 0, lane·handle·회수 0.
  - (나) 쿠킹 장면 13개 — 53 표본점이 쿠킹 byte에서 계산한 CPU 기준과 같다(CPU Availability는 검정). GL core 위 ES는 `RGBA16Unorm`(Masks 16 bit)을 샘플링하지 못해 그 텍스처만 NOT RUN 사유(쿠킹 대상 backend 아님)를 남긴다. lavapipe는 쿠킹 장면을 돈 실행에서 데스크톱 세션이 끊겨 창 경로 전체가 NOT RUN이었다(`WindowPresentUnavailableReason` — 같은 날 앞선 실행에서 메모리 장면은 lavapipe도 PASS). 개정 51(RR12)에서 다시 돌려 lavapipe 쿠킹 장면 13개·53 표본점이 Thread·Inline 두 모드 모두 PASS다.
  - EngineTests `RenderBase_CookedTexture*` 일곱(위 7항 목록), `RenderBase_*` 20, `EngineShaders_CompileMatrix`(정수 엔트리·swizzle 함수가 모든 형식에서 컴파일).

8. **WorldIntegration 텍스처 렌더 캐시(SM8, 개정 54).** 18.1절 "통합" 행의 텍스처 컴포넌트다. 텍스처 에셋(AssetId)마다 GPU 자원 하나를 만들고, `RenderHandle`과 표시 값을 쓰는 쪽(프레임 packet을 만드는 쪽)에 준다. 6.5절 "업로드"의 변환 층을 Sandbox에서 엔진 층으로 옮긴다.
   - **UE 5.8 대응.** 텍스처 GPU 자원은 에셋이 가진다.
     - 만들기: `UTexture::PostLoad`가 `UpdateResource`를 부른다(`Engine/Private/Texture.cpp:1292, 1327`). `UpdateResourceWithParams`가 `CreateResource`로 `FTextureResource`를 만들고, `ENQUEUE_RENDER_COMMAND(SetTextureReference)`로 렌더 스레드에서 `InitResource`한다(`:330, 442–454`).
     - 해제: `ReleaseResource`가 `DeleteResource` 명령을 넣는다(`:300–327`). 파괴 때는 `BeginFinalReleaseResource`가 `ReleaseFence`를 걸고 `IsReadyForFinishDestroy`가 그것을 기다린다(`:1332–1347, 1365`).
     - 컴포넌트는 GPU 자원을 갖지 않는다. billboard proxy는 `Texture->GetResource()`를 읽기만 한다(`Engine/Private/Components/BillboardComponent.cpp:115`). 텍스처 편집기 viewport도 컴포넌트 없이 그 자원을 그린다(`Editor/TextureEditor/Private/Models/TextureEditorViewportClient.h`).
     - RenderCore는 텍스처 에셋을 모른다.
   - **결정: "텍스처 컴포넌트"는 WorldIntegration `TextureRenderCache`다.** 리플렉션 World 컴포넌트는 새로 만들지 않는다. 이유는 셋이다.
     - UE에는 텍스처만 보여 주는 일반 컴포넌트가 없다. 가장 가까운 `BillboardComponent`는 EditorOnly이고, CM2 묶음에서 icon sprite 렌더(CR23·RS13)와 함께 들어온다([컴포넌트 도입](../ComponentCatalog/03-RequiredComponents.ko.md) 3.11절).
     - 텍스처 자원은 에셋마다 하나다. 컴포넌트마다 두면 같은 텍스처가 중복된다. [엔진 런타임](../EngineRuntime/11-Assets.ko.md) 11절도 "WorldIntegration 텍스처 캐시가 AssetId별로"다.
     - 엔진 층 원칙상 자리표시 컴포넌트를 두지 않는다.

     첫 World 사용자는 `BillboardComponent`(CM2)와 머티리얼 텍스처 파라미터(MS)다. 렌더 상태를 만들 때(UE `CreateRenderState_Concurrent`) `Acquire`하고, 파괴할 때 `Release`한다. Sandbox 텍스처 표시는 UE 텍스처 편집기 viewport 자리라 캐시를 직접 쓴다.
   - **파일.** `Engine/Source/Runtime/WorldIntegration/Public/WorldIntegration/Textures/`에 둔다.
     - `PlatformTextureSource.h`: Sandbox에서 옮긴 변환이다(`TexturePlatformData` + bulk reader → `CookedTextureSource`·쿠킹 swizzle). 동작은 7항 "변환"과 같다. 차원 함수 이름만 `GraphicsTextureDimension`으로 바꾼다(`rocks` 이름공간에서도 뜻이 드러나게).
     - `TextureRenderCache.h`: 캐시다.
     - 모듈 의존에 `Texture`와 `RenderBase`를 더한다. `Texture`는 Texture 타입과 `TexturePlatformData`를 주고, AssetRuntime은 그것을 거쳐 들어온다. `RenderBase`는 lane과 `CookedTexture.h`를 준다.
     - EngineAssets에는 기대지 않는다. 캐시는 `AssetManager&`를 받는다(엔진은 `EngineAssetsSubsystem::Manager()`, 시험은 직접 만든 AssetManager).
   - **소유와 수명.**
     - 렌더 lane과 장치를 가진 쪽이 만든다. 지금은 Sandbox 엔진 호스트다. RS0 뒤에는 엔진 렌더 통합(WorldIntegration RenderScene 추출 — 렌더러 RQ20)이 가진다.
     - EngineSubsystem으로 두지 않는다. Engine·World는 Graphics를 모르고, lane은 실행 파일이 만든다([엔진 런타임](../EngineRuntime/03-Modules.ko.md) 3절).
     - 준비 callback이 캐시를 가리키므로 캐시는 AssetManager Shutdown(엔진 Shutdown) 뒤까지 산다. 엔진보다 먼저 선언해 엔진보다 뒤에 파괴한다.
     - 스레드는 게임 lane 전용이다(AssetManager 소유 스레드).
   - **항목과 상태.** 키는 AssetId다. 값은 사용자 수·티켓·lease·`RenderHandle`·상태·오류(`ErrorCode` + `CookedTextureIssue`)·표시 값(`TextureRenderInfo`)이다. 표시 값은 차원·형식·쿠킹 swizzle·폭·높이·깊이·slice 수·mip 수다. 상태는 다섯이다.
     - `Loading`: 요청했고 lease를 기다린다. handle이 없다.
     - `Uploading`: 예약한 handle로 업로드를 게시했다. 이때 그리면 typed 대체다(6.2절).
     - `Ready`: `ResourceReady` 통지를 받았다.
     - `Failed`: 두 경우다. 로드·변환·검사·게시가 실패했으면 handle이 없다. `ResourceFailed`를 받았으면 handle이 있다. 그 handle로 그리면 typed 대체이고, `Release`가 Retire한다.
     - `CpuPlaceholder`: CPU Availability다. 올리지 않으므로 handle이 없고, 그리는 쪽이 `Black2D`로 대체한다(6.5절). lease는 사용자가 있는 동안 쥔다(CPU 데이터를 읽는 쪽이 쓴다).
   - **흐름.**
     - `Acquire(id)`: 사용자 수를 올린다. 첫 `Acquire`면 `RequestAsset`(기대 타입 `Texture`)과 준비 callback(`TaskLane::Game`)을 건다. 요청 자체가 실패하면 항목을 만들지 않고 그 오류를 돌려준다. 종료 뒤면 `ShuttingDown`이다.
     - 준비 callback: lease를 쥐거나 실패(`Failed`)를 적고, 업로드는 하지 않는다.
       - callback은 Pump 안(엔진 3단계)에서 불린다. 그래서 lease 객체 접근(`AssetManager::With`)은 Pump 밖에서 한다.
       - 항목마다 순번(serial)이 있고, callback은 순번으로 항목을 찾는다. 그래서 `Release`·`Shutdown` 뒤 늦게 온 callback(놓은 티켓의 `Cancelled`, 종료의 `ShuttingDown`)은 아무것도 하지 않는다.
     - `Update()`: 프레임마다 게임 lane에서 부른다. Sandbox는 엔진 `EndFrame` hook에서 부르며, 같은 프레임 Pump 뒤라 지연이 없다. lease가 온 `Loading` 항목을 다음 순서로 처리한다.
       1. 텍스처·패키지를 연다.
       2. CPU Availability면 `CpuPlaceholder`로 끝낸다.
       3. `MakePlatformTextureSource`로 바꾼다(bulk는 `Package::BulkBytes`).
       4. `ReserveHandle` → `PrepareCookedTexture` → `PostResource(CreateCookedTextureOnLane)`.
       5. `Uploading`이 된다.

       handle을 예약한 뒤 실패하면 그 handle을 곧바로 Retire하고 `Failed`가 된다.
     - `HandleNotices(notices)`: lane 소유자가 `RenderNotices::TakeAll`로 거둔 통지를 넘긴다. 통지 큐의 소비자는 하나다(5.2절). 캐시 handle의 `ResourceReady`·`ResourceFailed`만 보고, 다른 통지는 무시한다.
     - `Find(id, out)`: 표시 값 사본을 준다.
       - 프레임 packet에는 이 값(handle + 표시 값)을 담는다. 캐시 포인터는 lane에 넘기지 않는다(1절 "프레임 packet과 handle만").
       - 렌더 lane은 handle을 6.2절 규칙대로 그린다.
       - `CpuPlaceholder`는 handle이 없으므로 packet을 만드는 쪽이 `Black2D`를 고른다.
     - `Release(id)`: 사용자 수를 내린다. 0이 되면 handle을 Retire하고, lease·티켓을 놓은 뒤 항목을 지운다(6.5절 "lease를 놓기 전에 handle을 Retire"). 모르는 id는 `NotFound`다.
       - 장치 자원은 패키지 byte를 빌리지 않는다(`PrepareCookedTexture`가 `RenderBlob`으로 복사한다). 그래서 Retire를 게시하는 것만으로 순서가 서고, `ResourceRetired`는 기다리지 않는다.
       - 회수는 lane FIFO와 장치 fence가 맡는다(UE `ReleaseFence` 자리 — 6.2절).
     - `Shutdown()`: 모든 handle을 Retire한 뒤 모든 lease·티켓을 놓는다. 이후 `Acquire`는 `ShuttingDown`, `Update`는 무동작이다. 소멸자도 `Shutdown`을 부른다.
       - 엔진 종료 hook `BeginShutdown`에서 부른다. 이때는 `BlockFrames` 전이라 lane이 아직 Retire를 받고, 종료 3단계 `DrainRetires`가 회수한다.
       - EngineAssets 종료 계약도 지킨다. `EngineLoopHooks`는 lease를 `CompleteInFlightWork`까지 놓아야 한다([AssetSystem](../AssetSystem/11-RuntimeLoading.ko.md) 11.8절 6).
     - `WithPlatformData(id, visit)`: lease가 있는 항목의 쿠킹 데이터와 bulk reader를 방문하는 동안 빌려 준다. 도구·self-test가 CPU 기준값을 만들 때 쓴다.
   - **Sandbox로 남는 것.**
     - 메모리 플랫폼 데이터 업로드(엔진 절차 텍스처·메모리 장면)는 에셋이 아니다. 그래서 캐시를 거치지 않고 옮긴 변환만 쓴다(`ScreenHost::AddTexture`).
     - `CookedTextureLibrary`는 매니페스트의 텍스처 항목을 경로 순서로 `Acquire`하고, `Uploading` 이후 항목을 표시 목록에 더한다(`ScreenHost::AddCachedTexture`). 엔진 호스트는 사용자가 목록을 처음 넘길 때 요청한다. 요청한 텍스처는 전체가 상주해 스트리밍하지 않는다. 그 handle은 캐시 것이라 ScreenHost가 Retire하지 않는다. self-test 기준 데이터는 `WithPlatformData`로 읽는다.
     - ScreenHost는 거둔 통지를 표시 목록과 캐시에 함께 넘긴다.
     - 종료 hook `BeginShutdown`은 `TextureRenderCache::Shutdown` → `ScreenHost::BlockFrames` 순으로 부른다.
   - **한계.**
     - 스트리밍 없음: 모든 mip을 한 번에 올린다(18.1절).
     - 에셋 다시 읽기·교체 hook 없음: lease를 쥐는 동안 패키지는 상주한다. 핫 리로드는 에셋 쪽 교체 통지가 생길 때 더한다.
     - 장치 재생성 없음(RR18).
     - 캐시 하나가 lane 하나를 쓴다.
     - 컴포넌트별 샘플러 override 없음: 쿠킹 샘플러를 그대로 쓴다(UE도 샘플러는 텍스처 자원에 있다).
   - **시험(EngineTests `WorldIntegration_TextureRenderCache*`·`WorldIntegration_PlatformTextureSource*`).** 순서가 결정적인 것만 쓴다. 로더 IO·worker는 손으로 돌리고(AssetRuntime 시험 도구), lane은 Inline 기록 장치이며, 통지는 lane 표지를 기다려 거둔다.
     - 변환 양성: 다섯 차원 대응, volume depth·slice 규칙, 샘플러·swizzle 값.
     - 변환 음성: 모르는 차원·형식 번호·샘플러 enum·swizzle, mip 수 불일치, 빈 bulk ref(스트리밍 mip·꼬리), reader 오류 전달.
     - 캐시 양성:
       - 쿠킹 텍스처 패키지 로드 → `Update` → `Uploading`(handle 예약, 장치 생성 한 번) → 통지 → `Ready`, 표시 값 대조.
       - 같은 id를 두 번 `Acquire`해도 요청은 하나고, 첫 `Release` 뒤에도 `Ready`다.
       - 마지막 `Release`가 Retire한 뒤(lane handle 0, 장치 회수) lease를 놓는다(패키지 내림).
     - 캐시 음성:
       - CPU Availability → `CpuPlaceholder`(handle·장치 생성 없음).
       - 빈 bulk ref → `Failed`(InvalidArgument, handle 없음).
       - mip byte 수 불일치 → `Failed`(`MipByteSize`, 예약한 handle Retire).
       - 장치 생성 실패 → `ResourceFailed` → `Failed`(handle 있음), `Release`가 Retire.
       - 모르는 AssetId·로드 실패 → `Failed`.
       - `Loading` 중 `Release` → 늦은 callback 무시, 업로드 없음.
       - `Release` 뒤 다시 `Acquire` → 옛 callback은 순번이 맞지 않아 무시.
       - 다른 handle의 통지 무시.
       - `Shutdown` 순서: Retire 게시가 lease 놓기보다 먼저이고, 이후 `Acquire`는 `ShuttingDown`.
     - Sandbox: `--texture-self-test`·`--self-test`가 여덟 장치에서 쿠킹 장면(나)을 캐시 경로로 돌려 같은 결과를 낸다(13 텍스처·53 표본점).
   - **버린 대안.**
     - (가) Rocks 고유 리플렉션 `TextureComponent`(World 컴포넌트가 텍스처를 들고 handle을 예약): UE 대응이 없는 자리표시이고, 컴포넌트마다 GPU 자원이 중복된다.
     - (나) `BillboardComponent`를 지금 넣기: EditorOnly·CM2다. icon sprite 렌더(CR23·RS13) 없이 데이터만 넣으면 자리표시다.
     - (다) 캐시를 EngineSubsystem으로 두기: Engine은 Graphics·lane을 모른다.
     - (라) 준비 callback 안에서 곧바로 업로드: callback은 Pump 안이라 lease 객체 접근 범위가 겹친다. 같은 프레임 hook에서 올려도 지연이 없다.
     - (마) `ResourceRetired`까지 lease를 쥐기: GPU 자원이 패키지 byte를 빌리지 않으므로 필요 없다. 게다가 종료 때 lease는 `CompleteInFlightWork`까지 놓아야 하는데 회수 대기(`DrainRetires`)는 그 뒤 단계라 계약과 부딪힌다.

**구현(개정 55, 2026-11-26).** 8항을 위 설계대로 구현했다.
- 파일: WorldIntegration `Textures/PlatformTextureSource.h`(Sandbox에서 옮김 — `GraphicsTextureDimension`), `Textures/TextureRenderInfo.h`(`TextureRenderState`·`TextureRenderInfo`), `Textures/TextureRenderCache.h`. 모듈 의존에 Texture·RenderBase. RenderBase 시험 기록 장치에 형식 능력·텍스처 생성 오류 주입(`SetPixelFormatCaps`·`SetCreateTextureError`). Sandbox `CookedTextureLibrary`(캐시를 가지고 `Acquire`·`Update`·`Release`), `ScreenHost::AddCachedTexture`·`AttachTextureCache`(거둔 통지를 캐시에 넘김, 캐시 handle은 Retire하지 않음)·`Device()`.
- 설계와 다르게 정한 것: (1) 캐시는 Sandbox `CookedTextureLibrary`가 가진다(엔진 호스트·쿠킹 self-test 둘 다 이 목록을 쓰므로). 목록 `Release`가 사용을 놓고 캐시 `Shutdown`을 부른다(종료 hook `BeginShutdown`). (2) 항목 표는 AssetId 해시 표, 통지 대조는 handle → AssetId 해시 표다(텍스처 수에 비례하지 않게).
- 시험(Debug):
  - EngineTests `WorldIntegration_PlatformTextureSource*` 셋·`WorldIntegration_TextureRenderCache*` 일곱이 모두 PASS다(위 8항 시험 목록). `RenderBase_*`·`RenderGraph*`·`MeshComponent_*`도 그대로 PASS다.
  - Sandbox `--texture-self-test`: 여덟 장치(D3D12·D3D12 WARP·D3D11·D3D11 WARP·OpenGL ES·GL core 위 ES·Vulkan·lavapipe) Thread·Inline 두 모드 0 failures. 쿠킹 장면은 캐시 경로로 13 텍스처·53 표본점이다. GL core 위 ES만 49 표본점이다: `RGBA16Unorm` 하나가 NOT RUN이고, 사유는 SM7과 같다.
  - Sandbox `--self-test`: 여덟 장치 모두 PASS이고 전체 0 failures다. 엔진 쿠킹 화면(`cooked screen`)은 worktree에 엔진 쿠킹(`asset-cook --engine`)이 없어 NOT RUN이다. 이 단계와 무관하다.

9. **UI overlay(UT5 — UiToolkit 18.6절 요청 2, 개정 69).** Sandbox 창 프레임 packet에 UI 프레임 packet 자리를 두고, 같은 스왑체인에 장면 위로 UI를 그린다.
   - **UE 5.8 대응.**
     - 창 스왑체인은 Slate 렌더러가 가진다(`FSlateRHIRenderer::WindowToViewportInfo`, `GetViewportResource` — `SlateRHIRenderer/Private/SlateRHIRenderer.cpp:1885–1896`).
     - 게임 viewport는 따로 렌더 타깃을 두지 않고 그 창 백버퍼에 바로 그린다(`SViewport::RenderDirectlyToWindow` — `Engine/Private/GameEngine.cpp:215–222`). 크기 변경도 Slate 렌더러에 맡긴다(`Engine/Private/Slate/SceneViewport.cpp:2195–2198`).
     - Slate는 그 백버퍼 위에 요소를 이어 그린다(지우지 않으면 `ELoad` — `SlateRHIRenderer.cpp:1072`).
   - **스왑체인 소유: 창 스왑체인은 UI 창 표면이다.**
     - 만들기: 게임 lane `ScreenHost::Start`가 lane을 시작한 뒤 `LaneUiRenderer::CreateWindowSurface`로 만든다(표면 작업 + 대기). `ScreenRenderer`는 스왑체인을 만들지도 갖지도 않는다. 프레임마다 packet의 창 표면 id로 `UiLaneRenderer::WindowSwapChain`을 찾는다. 이 조회는 UiRender에 더한 렌더 lane 함수 하나다.
     - 5.5절 시작 순서의 "스왑체인 생성"이 엔진 셰이더 집합 열기 뒤로 간다. 순서 의존은 없다. 셰이더·파이프라인·내장 자원 생성은 스왑체인을 요구하지 않는다(offscreen self-test가 창 없이 돈다). 생성 대기가 lane 시작(엔진 셰이더 준비)도 함께 기다리므로 시작 화면 Shaders 단계 안이다.
     - 크기 변경: 게임 lane이 `LaneUiRenderer::ResizeWindowSurface`를 부른다(표면 작업). 프레임 함수도 장면 pass를 선언하기 전에 `UiLaneRenderer::ResizeWindowSurface(id, packet 크기)`로 다시 맞춘다. 크기가 같으면 아무 일도 없고, 앞선 표면 작업이 실패했으면 여기서 다시 시도한다. 장면 pass보다 먼저여야 한다. UI pass가 Load라 앞 pass가 그린 백버퍼 크기를 바꿀 수 없기 때문이다(UiToolkit 18.4절). 실패하면 그 프레임을 그리지 않고 lane 실패로 남긴다(1항 resize 실패와 같다).
     - 표면 소실(Android): `LaneUiRenderer::DestroyWindowSurface`(대기)로 스왑체인을 Retire한다. 이어 장치 대기 표면 작업(`PostSurfaceAndWait`, `WaitIdle`)을 기다린 뒤 `AcknowledgeSurfaceLost`한다. 새 표면은 `CreateWindowSurface`로 다시 만든다.
     - 종료: `ScreenRenderer::OnLaneStop`은 파이프라인 캐시 → 그래프 풀 → `UiLaneRenderer::Close`(UI 파이프라인과 남은 창 표면을 Retire하고 셰이더 집합 lease를 놓는다) → 엔진 렌더 자원 순이다. UI가 lease를 먼저 놓아야 집합이 회수된다.
     - 버린 대안:
       - (가) `ScreenRenderer`가 스왑체인을 갖고 UI 표에 외부 스왑체인으로 등록한다. UI 계약에 창 id 발급과 비소유 표면을 더해야 하고, 한 창의 소유가 둘로 나뉜다.
       - (나) UI를 오프스크린 타깃에 그려 tone map 뒤에 합성한다. 타깃·pass가 하나씩 늘고, UiToolkit 18.6절 요청 1(스왑체인 공유)이 겨냥한 구조가 아니다.
   - **packet.** `ScreenPacket`에 세 가지를 더한다. `window`(UI 창 표면 id), `width`·`height`(게임 lane이 본 창 크기), `ui`(`UiFramePacket` — 대상이 없으면 UI를 그리지 않는다)다. 그래서 `ScreenPacket`은 이동 전용이다. UI 장면 packet은 프레임 packet 소멸 때 부서진다(5.3절 "프레임 packet 수명").
   - **프레임 순서.**
     - 장면: `BasePass` → `Tonemap`(스왑체인 Clear) → UI(`AddPasses(..., GraphLoadAction::Load)`) → `ScreenCapture`(capture를 요청했을 때).
     - 텍스처 표시: `TextureInspector`(스왑체인 Clear) → UI → `ScreenCapture`.
     - present는 그래프가 그 스왑체인의 마지막 pass 뒤에 한 번 한다(8절).
     - 그래프에 기록하기 전의 UI 실패(대상 창 id가 packet 창과 다름, 모르는 창 표면, Load인데 크기 다름)는 UI만 빠지고 장면은 그린다(Warning 한 번, 통계 `uiFailures`). 그래프가 거부한 pass 선언은 그래프 오류로 남아 그 프레임 `Execute`가 실패한다(lane 실패). 스왑체인 첫 pass(tone map·텍스처 표시)를 더하지 못하면 UI·capture를 더하지 않고 그 프레임을 끝낸다.
   - **capture.**
     - 화면 capture는 마지막 pass 뒤에 둔 같은 스왑체인의 Load pass에서 `CopyPassTarget`으로 capture 텍스처에 복사한다. 창에 보일 byte(방향 포함)를 그대로 읽는다(Graphics 계약).
     - capture 텍스처는 그래프에 선언하지 않은 장치 텍스처로 쓴다. 같은 pass 안 복사라서다(UiToolkit 18.4절 캡처 규칙 1). 그래프가 볼 수 없는 부작용이라 pass는 `HasSideEffects`다. capture 크기가 프레임 크기와 다르면 복사를 건너뛴다.
     - 이전의 두 번 그리기(`TonemapCapture`·`TextureInspectorCapture`)는 없앤다. 그대로 두면 UI가 빠진 capture가 된다.
     - capture 크기는 요청 때의 창 크기다(`ScreenHost::RequestCapture()` — 인자 없음).
   - **셰이더 교체.** `UiLaneRenderer`를 `ShaderSet` 판 `Open`으로 연다. 자기 그래프에 `AddPasses`로 UI를 더하는 처리기의 방식이다(UiToolkit 18.4절). 프레임 처음의 `ApplyShaderUpdates`가 교체를 알리면 메시·tone map 요청을 다시 만들고 `ReloadShaders`를 부른다. 실패하면 교체마다 Error 한 번을 남기고, lease로 붙잡은 옛 집합의 UI 파이프라인으로 계속 그린다.
   - **UI 내용(상태 패널).**
     - 글꼴 에셋(Font FT3)이 아직 없어 글자 없는 패널이다. 글자는 FT3 뒤에 더한다. UiDemo의 시험 글꼴 경로를 복사하지 않는다.
     - Element 층(UiFramework `AnchorCanvas`·`Frame`·`VerticalStack`·`ProgressBar`)으로 만든다. 위젯 층·UiScreens는 UT5 화면 stack이 생기면 그것으로 바꾼다.
     - 모양: 왼쪽 아래 패널 하나에 진행 막대 셋이다. 막대 영역 뒤는 배경 흐림(`BackgroundBlur`, 2 픽셀 — 패널 여백 3보다 작아 장면을 섞지 않는다)이다. UI 흐림 셰이더와 pass 안 배경 복사가 장치마다 돈다. 위에서부터 표시 목록 위치((고른 항목 + 1)/항목 수), mip((mip + 1)/mip 수), 층((층 + 1)/층 수)이다. 장면이면 모두 0이다. 배율은 창 높이 360 픽셀마다 1(정수, 최소 1)이다.
     - 게임 lane: `ScreenOverlay`가 `ui::Application`(루트 `AnchorCanvas`)을 가진다. 프레임마다 막대 값을 넣고 `UpdatePaintCache` → `DrawBatch::Update` → draw buffer `AddWindow(창 id, 크기)` → `LaneUiRenderer::RecordWindows(그 프레임 arena)` 순으로 packet을 만든다. 글자·벡터 이미지가 없어 atlas 업로드는 없다.
     - 입력: 패널은 입력을 받지 않는다(Application에 입력을 넘기지 않는다 — hit test·초점 없음). 카메라·텍스처 표시 입력은 그대로다. F1이 패널을 켜고 끈다. 기본은 켬(`--engine --window`)이지만 월드 장면을 보는 동안은 그리지 않는다(개정 99 — 막대가 모두 0이라 뜻이 없다). 고른 텍스처를 보는 동안과 월드가 없는 내장 시험 장면에서만 그린다. 텍스처 self-test는 끈 채 돈다.
     - 수명: `ScreenOverlay` 소멸이 루트를 떼고 `Application::Shutdown`한다. `LaneUiRenderer`는 lane보다 먼저 부서진다(만든 텍스처가 없다).
   - **모듈.**
     - Sandbox에 `UiCore`·`UiFramework`·`UiRender`를 더한다.
     - 쿠커(Commandlet)에도 같은 셋을 더한다(정책 cooker-module-set). UiRender 모듈 수명 객체가 UI 셰이더 타입을 등록하므로 쿠킹 엔진 셰이더 라이브러리에 UI 셰이더가 들어가고, 실행 파일과 타입 집합 SHA가 같다.
     - 쿠킹 화면 self-test 호스트(`CookedSelfTestShaders`)도 `UiShaderTypes()`를 함께 등록한다.
   - **시험(Sandbox `--self-test` 화면 검사, 여덟 장치 Thread·Inline).** 5항 화면 검사를 패널을 켠 채 돈다. 더하는 단언:
     - (a) 프레임마다 그래프 present 1, 장치 `PresentCount` 1 증가(합이 프레임 수).
     - (b) 모든 프레임에 UI pass가 붙는다(`uiFrames` = 프레임 수, `uiFailures` 0).
     - (c) 장면 프레임의 패널 바탕 픽셀 = 패널 색 sRGB(±2), 막대 사이 흐림 영역 픽셀도 패널 색(고른 바탕의 흐림). 2D mip 1/3 프레임의 mip 막대는 채움 쪽과 바탕 쪽이 다르고 채움이 파란 쪽이다. 장면 프레임의 같은 자리는 바탕이다.
     - (d) 기존 장면·텍스처 표시 단언이 그대로 PASS다(패널 밖 픽셀).
     - (e) 두 모드 capture byte 동일, (f) 검증 오류 0.
     - `--texture-self-test`는 패널 없이 같은 창 표면·capture 경로로 돈다.
   - **사람 확인.** `Sandbox --engine --window`: 장면에서는 패널이 없고, 텍스처를 고르면 왼쪽 아래에 나온다. 숫자 1–6·`,`·`.`·`-`·`=`·`[`·`]`로 막대가 바뀌고, F1로 사라졌다 다시 나온다. 창 크기를 바꿔도 패널이 왼쪽 아래에 있고 장면이 늘어나지 않는다.

**구현(개정 70, 2026-11-28).** 9항을 위 설계대로 구현했다.
- 파일: UiRender `UiLaneRenderer::WindowSwapChain`(렌더 lane 조회 하나). Sandbox `ScreenOverlay.h/.cpp`(상태 패널), `ScreenRenderer`(스왑체인을 갖지 않음, `ScreenPacket`의 `window`·`width`·`height`·`ui`, pass 조립을 `AddScenePasses`·`AddInspectorPass`·`AddUiPasses`·`AddCapturePass`로 나눔, 통계 `presents`·`devicePresents`·`uiFrames`·`uiFailures`), `ScreenHost`(`LaneUiRenderer`·창 표면·`EnableOverlay`·F1), `EngineHost`(창 실행에 패널 켬), `CookedSelfTestShaders`(`UiShaderTypes()` 등록). Sandbox·Commandlet Build.cs에 `UiCore`·`UiFramework`·`UiRender`.
- 설계와 다르게 정한 것: 표면 작업 값 `SurfaceCreate`·`SurfaceResize`와 `SetInitialSurface`는 없앴다(UI 창 표면 작업이 대신한다). 표면 소실의 장치 대기는 `SurfaceReleaseWait`·`WaitSurfaceRelease`이고, 창 표면 파괴 대기가 실패해도 게시한다.
- 함께 고친 것(EngineModular 링크): UiCore `ElementChild`에 모듈 API 표지가 없어 DLL 빌드에서 UiFramework가 `ElementChild::AttachTo`를 찾지 못했다(UI 병합 뒤 EngineModular 링크 실패). `struct ROCKS_UICORE_API ElementChild`로 고쳤다.
- 리뷰(리뷰어 1명, 2026-11-28) 반영: 스왑체인 첫 pass 결과 확인, UI 실패 범위 문구, 흐림 패널로 흐림 셰이더 장치 시험, capture 크기를 창 크기로, 배율 1 가정 `static_assert`.
- 함께 고친 것(UI 셰이더 GLES): Sandbox가 UiRender를 링크하자 OpenGL ES 두 장치의 엔진 셰이더 집합이 `ProviderFailed`로 열리지 않았다. 원인은 `UiBackdropBlur.rsf`가 `UiBackdrop`을 샘플러 표본과 샘플러 없는 접근(`Load`·`GetDimensions`)으로 함께 읽은 것이다. GLES 결합 샘플러 계획(`ShaderGlesBindings`)은 샘플러 쓰임이 있는 텍스처에 dummy 샘플러를 만들지 않으므로, SPIRV-Cross가 "texelFetch without sampler"로 실패한다. UiDemo는 D3D11 전용이라 드러나지 않았다. 셰이더는 표본만 쓰게 고쳤다: texel 반 크기는 화면 변환(2 / 폭, −2 / 높이)에서 얻고(배경 = 패스 대상 크기), 흐림 없는 복사는 그 픽셀 texel 가운데 `SampleLevel`이다(같은 값). 같은 텍스처의 표본·Load 혼용을 GLES 계획이 받게 하는 것은 셰이더 시스템 후속이다.
- 시험(Debug, 엔진·TestContent 다시 쿠킹): Sandbox `--self-test` 여덟 장치(D3D12·D3D12 WARP·D3D11·D3D11 WARP·OpenGL ES·GL core 위 ES·Vulkan·lavapipe) 0 failures다. 화면 검사는 패널을 켠 채 Thread·Inline 두 모드 8 프레임이다. 프레임마다 present 1(그래프·장치), UI 프레임 8/8, 패널 바탕·mip 막대 픽셀, 기존 장면·텍스처 표시 픽셀, 두 모드 byte 동일, 검증 오류 0이다. 쿠킹 화면도 D3D·Vulkan 여섯 장치에서 UI 셰이더가 든 쿠킹 라이브러리로 PASS다(OpenGL ES는 쿠킹 형식이 없어 NOT RUN — 이전과 같다). `--texture-self-test`·`--shader-reload-self-test`도 0 failures다.

**시작 시간 측정(개정 71, 2026-11-28).** `Sandbox --engine --window --frames 30 --graphics=d3d12`(Debug, GTX 1060, 같은 기계 다른 세션 빌드 동시 진행)의 시작을 재고 느린 원인을 확정했다.
- 쿠킹 엔진 셰이더 경로: 프로세스 시작 → 장치 생성 0.45 s, 화면 그리기 시작 0.58 s(셰이더 단계 0개 job).
- Development 공급자 경로(쿠킹 라이브러리 없음): 장치 생성 뒤 화면 그리기 시작까지 3.0–3.4 s였다. 시작 단계 Shaders가 2.5–3.7 s로 거의 전부다. 원인은 공급자가 너겟 캐시를 쓰지 못해 매 시작마다 엔진 셰이더 118개를 다시 컴파일한 것이다(ShaderSystem 12.3.1절 SSD16 "너겟 캐시를 쓰지 못하던 결함과 처리", 개정 63). 수정 뒤 118개 모두 적중하고 만들기가 631–899 ms다.
- 스플래시 hand-off(주 창을 첫 프레임 제출 뒤 보임)는 원인이 아니다. 창을 보이는 시점이 셰이더 준비 뒤라 빈 창 구간은 셰이더 준비가 끝난 다음이다.
- 남은 것: 캐시가 빈 첫 실행의 병렬(워커 묶음 32개 고정 — ShaderSystem 11.2절 SC4 개선), Debug 전처리·키 계산 비용(631–899 ms의 대부분).

