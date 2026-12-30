# 렌더러(Renderer) 설계 — 43. BW 설계(breakwater 렌더러 변경 반입)

[목차](README.ko.md)

## 43. BW 설계(2026-12-14, 개정 365)

데모 브랜치 `feature/breakwater`(1a770a3a0까지)가 Breakwater 프로그램(관측소 투어·실내 GI 비교실·오피스 쇼룸)을 만들면서 렌더러 엔진을 직접 고쳤다. 엔진 코드를 바꾼 커밋은 30개 남짓, 37개 파일 약 1,500줄이다. 스펙 기록과 Sandbox 대조는 없다. 사용자 결정(2026-12-14 "권장안대로")에 따라 RN6a 뒤, RN6b 앞에서 이 변경을 렌더러 규칙대로 들인다.

- breakwater의 엔진 커밋은 그대로 병합하지 않는다. 이 장의 단계가 engine-runtime에 같은 기능을 넣고, breakwater는 그 뒤 rebase하면서 자기 엔진 커밋을 버린다(프로그램 쪽 설정 이름은 이 장의 API에 맞춘다).
- 경로 약어: **UE/** = `Engine`(UE 5.8 로컬 클론). **BW/** = breakwater 커밋(짧은 hash). Rocks 이름과 UE 이름 대응은 43.2절 표에만 둔다.

### 43.1 분류

| 분류 | 뜻 | 처리 |
|---|---|---|
| A | 데모 전용 스위치로 넣은 최적화 | UE 방식으로 다시 만든다(스위치는 들이지 않는다) |
| B | 결과가 같은 순수 최적화 | 스펙 기록·대조 시험과 함께 들인다 |
| C | 화질을 바꾸는 변경 | UE와 대조해 하나씩 정한다(UE와 다르면 기본은 들이지 않음) |

#### 43.1.1 A — 다시 만든다

| 항목 | BW 방식 | 문제 | Rocks 설계 |
|---|---|---|---|
| A1 그림자 깊이 캐시 | `ShadowSettings::fixedCenter`·`fixedRadius`(BW/1a4d6d64a·e28ebfc8c): 단일 고정 영역의 CSM 한 단, 그림자 local 광원은 시야와 무관하게 전부, 깊이 atlas 전체를 export해 다음 프레임 재사용 | 고정 영역 하나·단일 view(+반사 capture)만 된다. 장면 변경 번호(`PathTracingInvalidation`)가 바뀌면 전체 무효화다. 움직이는 물체 하나가 있어도 캐시를 못 쓴다 | UE whole-scene 그림자 캐시(43.3.1). 광원별(CSM은 단별) 정적 깊이 캐시 + 매 프레임 복사 뒤 움직이는 물체만 그림. 무효화는 광원 변경·정적 시전 물체 추가·제거·이동 |
| A2 하늘 capture 재사용 | `RendererGpuDesc::reuseUnchangedSkyCapture`(BW/8cba48c72): 실시간 capture를 장면 변경 번호가 같으면 건너뜀 | UE에 없는 방식이다. 하늘·대기·구름의 시간 변화가 장면 변경 번호에 안 잡힌다 | UE 실시간 capture 시간 분할(43.3.2) — 12 상태를 프레임에 나눠 처리하고 이중 버퍼로 교대 |
| A3 DefaultLit 전용 Deferred 조명 PS | `DeferredDefaultLitPixel`(BW/8cba48c72): view의 shading model 마스크가 DefaultLit·Unlit뿐이고 GBuffer D가 없으면 이 PS | 방식 자체는 UE 모바일 Deferred의 "DefaultLit만" 경로와 같은 성격이라 들인다. 단 "옛 쿠킹에 진입점이 없으면 범용 PS 유지"는 조용한 대체·하위호환이라 들이지 않는다 | 43.3.3 — 같은 원문의 진입점이라 함께 쿠킹된다. 없으면 Deferred 열기 실패다 |
| A4 VoxelConeTracing 구조 | `VoxelConeTracingSettings::fixedVolume`·`volumeCenter`·`directional`·`relightBudget`(BW/a9e474219·653e20bb1·3db5aab1c·19de157bd·b8c4ac4a3·1a770a3a0 등): 고정 볼륨, 정적·동적 층, 여섯 방향 방사휘도·차폐, 그림자 순환 재계산, 방향별 다중 반사 전파, 태양 그림자 깊이로 입사광 | 36장 설계(CRYENGINE SVOTI 기반)에 없는 큰 구조 변경이다. 고정 볼륨은 데모 장면 전용이다 | 36장을 개정한다(43.3.4). 범용인 것(정적·동적 층, 방향 방사휘도, 시간 분할 재조명, 그림자 맵 주입)은 SVOTI 근거와 함께 단계로 들이고, 고정 볼륨은 들이지 않는다(클립맵 중심이 카메라를 따르는 것이 계약) |

#### 43.1.2 B — 그대로 들인다

| 항목 | BW | 확인 |
|---|---|---|
| B1 직접광 DefaultLit 조기 종료 | BW/25725141d — `ForwardLightContribution`에서 DefaultLit이고 NoL ≤ 0이면 그림자 표본 전에, 그림자 x = 0이면 BxDF 전에 끝낸다 | DefaultLit은 투과가 없어 결과가 같다. 기존 장면 대조 byte 동일. BW1 세부에서 rect 광원(LTC 반사가 대표 NoL과 무관할 수 있다)과 contact shadow 순서를 확인한다 |
| B2 볼륨 안개 보수 깊이 병렬 최소 | BW/19a704a99 — 셀 하나를 8×8 그룹 하나가 맡아 groupshared 축약 | 40.5c절 VF3 결과와 같다. 장면 Y byte 동일(보수 깊이 run) |
| B3 VCT 단계별 재주입 | BW/05b9fd84f — 직접광 재주입을 창이 움직이거나 페이지가 바뀐 클립맵 단계에만 | 장면 V 대조 동일(변경 없는 프레임은 직전 radiance 유지) |
| B4 VCT 추적 주소 | BW/f820b7ae4(페이지·brick 주소의 정수 나눗셈 제거), BW/2b6fd081e(brick 경계를 넘는 축만 나누고 안쪽은 하드웨어 삼선형) | 장면 V CPU 추적 대조 허용차 안 |
| B5 빈 atlas 크기 | BW/3d25df756 — 빈 점유·방사휘도 atlas를 1×1로 | 할당 크기만 바뀜 |

#### 43.1.3 C — 하나씩 정한다

| 항목 | BW | 기본 판단 |
|---|---|---|
| C1 SSR | BW/9f0639994(원본 깊이 추적·교차·이력 보간), aa8d17215(뒷면 교차·카메라 방향 오검출), 4c3a9e8da(반사 신뢰도·화면 밖 광택), d296090f2(월드 거리 기여도), 71ecf47a1(반경) | UE SSR(ScreenSpaceReflections.usf)과 대조한다. UE와 같은 규칙이면 들이고, 다르면 증상을 UE 방식으로 고칠 수 있는지 본다 |
| C2 Deferred 반사 필터 | BW/4c3a9e8da `DeferredFilteredReflection` — 같은 면 안에서 이력 오차 평균 | UE 반사 합성에 없음 — 기본은 들이지 않는다 |
| C3 TAA 속도 | BW/4566f90a9 — 정적 경계에 이웃 이동 물체 속도를 섞지 않음 | UE TemporalAA.usf의 velocity dilation과 대조 |
| C4 볼륨 안개 | BW/7e7845ad4(적분 결과 화면 축 2차 B-스플라인), fa99a76ec(깊이 보간 시 벽 너머 표본) | UE 적용(VolumetricFog 적용 셰이더)과 대조 — UE도 같은 한계면 주의만(UE와 같은 한계 규칙) |
| C5 TAA 뒤 FXAA | BW/900ced338 `PostSettings::fxaaAfterTemporal` | UE는 view마다 AA 하나이고 FXAA는 AAM_FXAA일 때만(UE/Source/Runtime/Renderer/Private/PostProcess/PostProcessing.cpp:770·818) — 들이지 않는다 |

입력 변경 BW/3088ef2c1(포인터 잠금 중 상대 이동 누적)과 머티리얼 쿠킹 BW/78c593929(스킨 전용 머티리얼의 기본 pass 정점 입력)는 렌더러 밖이라 각 담당 세션 일이다(43.6절).

### 43.2 UE 대응

| Rocks | UE |
|---|---|
| 그림자 캐시 항목 `ShadowCacheEntry` | `FCachedShadowMapData` |
| 캐시 방식 `ShadowCacheMode`(Uncached·StaticOnly·MovableOnly) | `EShadowDepthCacheMode`(SDCM_Uncached·StaticPrimitivesOnly·MovablePrimitivesOnly) |
| 하늘 capture 시간 분할 | `r.SkyLight.RealTimeReflectionCapture.TimeSlice` |
| DefaultLit 전용 조명 PS | 모바일 Deferred "DefaultLit만" 경로(`ShadingModelMaskInView`) |

### 43.3 Rocks 설계(결정 — 권장안)

#### 43.3.1 그림자 캐시(A1)

UE 근거(UE/Source/Runtime/Renderer/Private/ShadowSetup.cpp, Shadows/CSMSceneExtension.h·.cpp, ShadowDepthRendering.cpp):

- local 광원 캐시는 기본 켬(`r.Shadow.CacheWholeSceneShadows` 1, :125–131)이고 예산은 MB(`r.Shadow.WholeSceneShadowCacheMb` 150, :151–157)다. 항목이 없으면 정적 pass + 움직임 pass 둘을 만들고 항목을 넣는다(`TryToCacheShadowMap` :495–514). 항목이 유효하고 크기가 같으면 움직임 pass 하나만 그린다(:3876–3883). 광원 투영이 다르면 캐시하지 않고 항목을 버린다(:3936–3941).
- "자주 움직이는" 물체는 Mobility Movable이거나 캐시 후보가 아닌 것이다(Engine/Public/PrimitiveSceneProxy.h:771–774). 매 프레임 캐시 깊이를 새 대상에 복사한 뒤 움직이는 물체만 그린다(ShadowDepthRendering.cpp:1225–1231).
- 무효화: 광원-물체 관계가 생기거나 없어질 때(물체 추가·제거·변환), 그 물체가 그림자를 드리우고 자주 움직이지 않을 때만 그 광원 항목 전체를 버린다(SceneCore.cpp:288·338·369–386). 광원 제거, 2초 미사용 LRU도 버린다(CSMSceneExtension.cpp:27–43·140–146).
- CSM 캐시는 `r.Shadow.CSMCaching` 코드 기본 0(:441–446)이고, 켜면 단별 항목·카메라 이동 시 겹침 0.75 이상이면 scrolling이다(:3979–4133).

Rocks 결정:

- **BW3a local 광원 캐시.** 이동성은 기존 `RenderInstanceMovable` 플래그다(RenderSceneSubsystem이 컴포넌트 Mobility Movable로 채운다). 렌더러는 광원별 항목(정적 깊이 텍스처·투영·크기·마지막 사용 프레임)을 두고 위 UE 규칙대로 정한다. CVar `render.shadow.cache_whole_scene`(기본 1)·`render.shadow.whole_scene_cache_mb`(기본 150).
- **BW3b CSM 캐시.** UE처럼 CVar `render.shadow.csm_caching` 기본 0으로 넣고 단별 항목·완전 일치 재사용까지만 한다. scrolling은 후속(주의).
- BW 고정 영역(`fixedCenter`·`fixedRadius`)은 들이지 않는다. Breakwater 비교실은 BW3a(local)와 BW3b(CSM 캐시 켬, 카메라 정지 구간 재사용)로 같은 이득을 얻는다.

#### 43.3.2 하늘 capture 시간 분할(A2)

UE 근거(UE/Source/Runtime/Renderer/Private/ReflectionEnvironmentRealTimeCapture.cpp, Engine/Private/Components/SkyLightComponent.cpp): 실시간 capture는 매 프레임 돌고(`.TimeSlice` 1 :40–43), 12 상태(하늘·구름 면 나눔 → mip → 면별 convolve → irradiance)를 프레임에 나눠 처리한 뒤 ready·work 버퍼를 바꾼다(:1302–1440). 첫 프레임·해상도 변경은 한 프레임에 전부 찍는다(:1259–1294). 비실시간은 dirty 표시 때만 찍는다(SkyLightComponent.cpp:354–369·920–953).

Rocks 결정(BW4): 실시간 capture에 시간 분할 CVar `render.sky_light.real_time_capture.time_slice`(기본 1)를 넣고 UE 상태 순서를 따른다. `reuseUnchangedSkyCapture`는 들이지 않는다.

#### 43.3.3 DefaultLit 전용 조명 PS(A3)

UE 근거: 비 Substrate Deferred는 shading model로 PS를 나누지 않고 셰이더 안에서 분기한다(UE/Shaders/Private/DeferredLightPixelShaders.usf:417–450). `ShadingModelMaskInView`(SceneVisibility.cpp:1408)는 모바일 Deferred "DefaultLit만" 경로(MobileDeferredShadingPass.cpp:636·775·1083)에 쓴다. 타일 분류는 Substrate 쪽이다(Substrate.cpp:1025–1084 — layered surface 단계에서).

Rocks 결정(BW2): BW 방식(view 마스크가 DefaultLit·Unlit뿐이고 GBuffer D가 없으면 `DeferredDefaultLitPixel`)을 들인다. 같은 원문의 진입점이라 Deferred 쿠킹에 늘 함께 있다 — 없으면 `Open`이 실패한다(옛 쿠킹 대체 없음). 대조: DefaultLit만 있는 장면에서 범용 PS와 byte 동일.

#### 43.3.4 VoxelConeTracing 개정(A4)

BW4 뒤 36장 개정 절을 따로 쓴다(BW5 설계 — 36.6절, 개정 380: BW5a–BW5e). 들일 후보는 정적·동적 층 분리, 여섯 방향 방사휘도·차폐, 변경 voxel 즉시 조명과 주변 그림자 순환 재계산(프레임 예산), 그림자 맵 깊이로 입사광, 방향별 다중 반사 전파다. 각 후보는 SVOTI·Crassin 2011 근거와 장면 V CPU 대조를 갖춰야 한다. 고정 볼륨은 들이지 않는다.

### 43.4 나눔

| 단계 | 내용 | 시험 |
|---|---|---|
| BW1 | B1–B5 | 기존 장면 대조 그대로(직접광·장면 Y·장면 V), 형식 넷 |
| BW2 | A3 DefaultLit 전용 조명 PS | DefaultLit 장면 범용 PS와 byte 동일, 진입점 없는 쿠킹은 Open 실패(단위) |
| BW3a | A1 local 광원 캐시·이동성 | 단위: 캐시 방식 판정 표. Sandbox: 캐시 재사용 프레임 = 캐시 없는 프레임(byte), 정적 물체 이동 시 무효화, 움직이는 물체만 바뀌면 재사용 |
| BW3b | A1 CSM 캐시(기본 끔) | 켬/끔 같은 결과(카메라 정지), 광원 방향 변경 시 무효화 |
| BW4 | A2 하늘 capture 시간 분할 | 시간 분할 끝난 cube = 한 프레임 capture(허용차), 첫 프레임은 즉시 |
| BW5 | A4 VCT 개정(설계 먼저, 여러 단계) | 장면 V CPU 대조 |
| BW6 | C1–C5 결정과 들일 것 구현 | 항목별 UE 대조 |

### 43.5 단계 세부

#### 43.5a BW1 세부(개정 366)

- **B1 직접광 조기 종료(BW/25725141d).** `ForwardLightContribution`에서 DefaultLit이면 두 곳에서 끝낸다: area NoL ≤ 0이면 그림자 표본 전에, 그림자 x = 0이면 contact shadow·BxDF 전에.
  - 근거: `ForwardDefaultLitBxDF`는 NoL ≤ 0이면 확산·반사 모두 0을 돌려준다(rect의 LTC 반사도 같은 조건 안이다). 투과 항은 늘 0이고, contact shadow는 그림자 x에 곱할 뿐이다. 그래서 유한한 입력에서는 결과가 같다(NaN 입력은 0이 된다 — 주의).
- **B2 볼륨 안개 보수 깊이(BW/19a704a99).** `VolumetricFogConservativeDepthCompute`는 셀 하나를 그룹 하나(8×8 스레드)가 맡는다. 스레드마다 셀 사각형을 8칸 간격으로 훑어 최소 깊이를 구하고, groupshared 축약(64 → 1)으로 합친다. 사각형이 비면(화면 밖) 0이다. dispatch는 격자 x × y 그룹이다. 그룹 크기·축약 칸 수는 이름 있는 상수다.
- **B3 바뀐 단계만 재주입(BW/05b9fd84f).** 반사 1회(`bounces` 1)일 때만 쓴다. view 상태가 단계별 유효 비트(`validRadianceLevels`)와 마지막 주입 광원 목록을 갖는다.
  - 무효화(전 단계): 다시 만듦, 반사 횟수·주입·발광 배율 변경, 주입 결속 실패, radiance atlas가 Ready가 아님, 광원 목록(주입 값 — 비교 연산자)이 바뀜.
  - 무효화(그 단계): 창 이동, 점유가 풀린 페이지(`VoxelClipmap::ChangedLevels`), 이번 프레임 voxel화 갱신 페이지. 직접광 가시성 광선은 같은 단계만 읽어 한 페이지가 바뀌면 그 단계 전체 그림자가 바뀔 수 있기 때문이다.
  - 모두 유효하면 직전 atlas를 import만 한다. 일부만 무효면 직전 atlas에 그 단계 brick만 다시 주입한다.
- **B4 추적 주소(BW/f820b7ae4·2b6fd081e).**
  - brick 좌표는 정수 나눗셈 대신 비트 연산이다. 이를 위해 atlas 한 변의 brick 수가 2의 거듭제곱이어야 한다(설정 검사가 거부 — 셰이더 static_assert 대신 C++ `ValidateVoxelConeTracingSettings`). 페이지 감기는 `min(page, page − pages)`이다(두 항이 [0, pages)라 한 번).
  - brick 안쪽은 하드웨어 삼선형 표본(`SampleLevel` — 샘플러 이름 규칙 `voxelBrickAtlasReadSampler`·`voxelRadianceReadSampler`)이다. brick 경계를 넘는 축만 꼭짓점을 따로 읽어 섞는다. 창 끝은 앞의 `v ≤ extent` 검사로 이웃이 창 안이다.
  - 하드웨어 보간 가중치 정밀도(D3D 8 bit 이상) 때문에 CPU 참조와의 차가 생길 수 있다. 장면 V 대조 허용차 안인지 확인하고, 넘으면 이 항목만 C로 옮긴다.
- **B5 빈 atlas(BW/3d25df756).** 빈 점유·radiance 3D 대체 텍스처의 너비·높이를 1로 준다(이전에는 0 — 장치마다 다르게 처리).
- **BW1 구현 기록(개정 367).**
  - B4 비트 수는 `firstbithigh(pool ÷ brick 크기)`로 구한다(BW의 `pool == 128 ? 3 : 4` 대신 — 셰이더 쪽 숫자 가정 없음). 샘플러는 텍스처 이름 규칙의 자동 샘플러(선형·clamp)다.
  - B3 무효화에 `coneMaxLength`(directional 가시성 길이 — 주입 셰이더가 읽는다)를 더했다(BW에는 없었다). 다시 주입한 단계 비트 `VoxelConeTracingInfo::injectedLevels`(시험·진단)를 둔다.
  - 주의: 주입 상수의 페이지 위치는 카메라 상대(translated world)다. 창이 그대로인 채 카메라만 움직이면 이어 쓴 radiance는 새 카메라 기준 재계산과 부동소수 반올림만큼 다를 수 있다(값은 같은 world 위치의 같은 식).
  - 형식 넷 PASS다: 장면 V radiance 최대 차 0.0041(Vulkan 0.0010 — B4 하드웨어 삼선형 뒤에도 기존 허용 안), 반사 1회 run의 직접광 프레임 재주입 단계 0x0이고 이어 쓴 radiance가 CPU 주입 참조와 맞는다. 장면 Y 보수 깊이 끔 첫 프레임 차 0(병렬 최소가 기존과 같다).
- **시험.** 기존 대조가 그대로다(직접광 장면들, 장면 Y 보수 깊이, 장면 V). B3 단위 시험: `ChangedLevels`(같은 입력 0, 점유 해제·창 이동 시 그 단계). B3 Sandbox: 장면 V의 변경 없는 둘째 프레임 radiance = 전체 재주입 결과(byte).

#### 43.5b BW2 세부(개정 368)

- **셰이더.** `DeferredLighting.rsf`에 셋째 진입점 `DeferredDefaultLitPixel`을 둔다(BW/8cba48c72). 범용 `DeferredLightingPixel`과 같은 해독 뒤 shading model을 상수 DefaultLit으로 두어, 컴파일러가 다른 모델 분기(투과·hair·clear coat 등)와 그 레지스터를 지운다. 출력 알파(산란 휘도)는 0이다. Unlit 픽셀은 두 진입점 모두 `DeferredPixelSkipped`가 먼저 거른다.
- **타입.** `DeferredDefaultLitPixelType`("DeferredDefaultLitPixel") — 경로 Deferred, 퍼뮤테이션은 범용 조명 PS와 같다(ClearCoat 아래 법선·Eye 홍채 법선 — 넷). 엔진 타입 수 110 → 111, Deferred 전용 조합 +4.
- **열기.** 같은 원문이라 Deferred 쿠킹에 늘 함께 있다. 범용 PS가 열렸는데 이 PS가 없으면 옛 쿠킹이다. 그러면 반사 합성 PS와 같은 규칙으로 Error 로그를 남기고 `Open`이 Unsupported로 실패한다(BW의 "범용 PS 유지" 대체는 들이지 않는다).
- **선택.** 공개 순수 함수 `DeferredLightingUsesDefaultLitPixel(shadingModelMask, hasGBufferD)`(DeferredLightingGpu.h)다. mask가 0이 아니고 DefaultLit·Unlit 비트만 있으며 GBuffer D가 없으면 참이다. mask는 view base pass 묶음의 shading model OR(32.6.13절 — UE `ShadingModelMaskInView`)이다. 근거는 UE 모바일 Deferred "DefaultLit만" 경로다(43.3.3절). 진단으로 `RendererSceneOutput::deferredLightingDefaultLit`을 둔다.
- **시험.** 단위: 선택 함수 표(0·DefaultLit·DefaultLit|Unlit·Unlit만·DefaultLit|Subsurface·GBuffer D 있음). 타입 시험의 수 갱신. Sandbox: 장면 G의 DefaultLit만 보는 Deferred view(`ShadingModelLoneView`)가 전용 PS를 쓰고(진단 참) 기존 대조가 그대로이고, 여러 모델을 보는 Deferred view는 범용 PS(진단 거짓)다.

- **BW2 구현 기록(개정 369).** 설계대로다. 전용 PS가 없는 옛 쿠킹은 Error 로그 뒤 `Open`이 Unsupported로 실패한다. 단위 `RendererGBuffer_DefaultLitLightingSelection`(7경우)과 타입 수 시험이 통과한다. 장면 G에서 DefaultLit만 보는 Deferred view는 전용 PS를 쓰고, D 모델을 그린 Deferred view는 범용 PS를 쓴다. GLES는 렌더 타깃이 5 미만이라 D 모델을 Deferred에서 그리지 않으므로 그 view도 전용 PS다(맞는 동작 — 시험 기대값을 형식 능력에 맞춤). 기존 픽셀 대조가 그대로다(형식 넷 PASS).

#### 43.5c BW3a 세부(개정 370)

- **캐시 단위.** local 그림자 view 하나(spot 하나, point 면 여섯 — `ShadowViewSetup`)마다 항목 하나를 둔다. 키는 (광원 행, 면 번호)다. 항목은 다음을 갖는다.
  - 정적 깊이 텍스처(타일 한 변 `tileResolution`², atlas 형식 — export handle)
  - 투영 서명(origin·축 셋·cotHalfFov·near·far·안쪽·타일 해상도·깊이 bias 셋)
  - 정적 시전 서명(아래), 마지막 사용 시각(초 — view 0 realTime)
- **자주 움직이는 물체.** UE "often moving"(Movable ∨ 캐시 후보 아님 — WPO 머티리얼은 후보 아님)이다. Rocks는 `RenderInstanceMovable`, skinned 인스턴스, WPO 머티리얼 section이 있는 행(`RenderScene::OcclusionExempt`)이 자주 움직이는 물체다. 나머지 그림자 시전 물체가 정적이다.
  - `Renderer::BuildShadows`는 local view마다 시전 행을 정적 먼저, 움직임 뒤로 이어 붙여 묶음을 만든다. 범위(`ShadowViewBatches`)에 정적 depth·material 묶음 수를 더한다. 캐시를 쓰지 않으면 지금처럼 범위 전체를 그린다.
  - CSM 단은 나누지 않는다(BW3b).
- **정적 시전 서명.** local view마다 정적 시전 행과 그 행의 `RenderScene::ShapeFrame`(모양 변경 프레임 — 아래) 쌍의 목록(행 순)을 `ShadowFrame`에 둔다. 항목은 만들 때의 목록을 그대로 저장하고 다음 프레임에 정확히 비교한다(해시 아님 — 충돌 없음).
  - 목록이 다르면 정적 시전 물체가 추가·제거·이동됐거나, 메시·플래그·section 머티리얼이 바뀌었거나, 광원 영향 밖으로 나갔다는 뜻이다. UE 광원-물체 interaction 생성·파괴의 flush와 같은 범위다.
  - 머티리얼 내용 변경은 행 변경 프레임을 바꾸지 않는다. 그래서 caster마다 머티리얼 번호(`RenderScene::MaterialRevision`)를 서명에 함께 둔다. 그림자 깊이에 닿는 변화에서만 오른다(45.2.11 — 개정 640, 그 전에는 렌더러 전역 revision이었다).
  - 자주 움직이는 물체의 변화는 목록에 없으니 캐시를 깨지 않는다(UE와 같다).
  - **모양 변경 프레임(개정 372).** `DirtyFrame`(GPU 항목을 다시 올릴 기준)은 서명에 맞지 않는다.
    - 직전 이동 행의 이전 = 현재 맞춤(velocity만 바뀐다)에도 올라, 정적 물체를 옮긴 다음 프레임에 한 번 더 정적 그림을 그리게 된다.
    - section 머티리얼 배정에는 오르지 않아, masked 머티리얼로 바꿔 깊이가 달라져도 옛 깊이를 재사용하게 된다.
    - 그래서 `RenderScene::ShapeFrame`을 따로 둔다. 추가·변환·skin pose·플래그·section 머티리얼 배정에서 오르고 이전 = 현재 맞춤에는 오르지 않는다. UE도 물체 이동 때 한 번 무효화한다.
- **프레임 판정.** UE `ComputeWholeSceneShadowCacheModes`와 같다. 순수 함수 `ChooseShadowCacheMode`가 정한다. CVar `render.shadow.cache_whole_scene`이 끔이면 전부 캐시 없음이다.
  - 항목 없음: 예산(`render.shadow.whole_scene_cache_mb`, 기본 150) 안이면 "정적 그림 + 복사 + 움직임"(항목을 만든다)이다. 넘으면 캐시 없음(범위 전체)이다.
  - 항목 있음 + 투영 서명·정적 시전 서명 같음 + 텍스처 Ready: "복사 + 움직임"이다.
  - 투영 서명이 다름(광원 이동·회전·반경, 해상도 변경): 항목을 버리고 같은 프레임에 다시 만든다(예산 안이면 — 위 "항목 없음"과 같다).
    - 주의: UE는 해상도만 줄어든 경우 0.5 guard band 안이면 옛 맵을 쓴다. Rocks는 atlas 타일 크기가 맞아야 해서 다시 만든다.
  - 정적 시전 서명만 다름: 다시 정적 그림이다.
- **그리기.**
  - 정적 그림: 그 항목 텍스처를 깊이 대상(지우기 1)으로 정적 범위를 그린다(항목마다 pass 하나 — atlas pass 앞).
  - 복사: atlas pass 안에서 타일 viewport에 새 엔진 PS `ShadowCacheCopyPixel`을 그린다. 전체 화면 삼각형으로 캐시 텍스처를 Load해 `SV_Depth`로 쓴다(UE `CopyCachedShadowMap`). 그 뒤 움직임 범위를 그린다.
  - 같은 프레임에 만든 항목도 같은 경로로 복사한다(atlas 결과가 캐시 없음과 같다).
- **해제.** 다음 경우 항목을 retire한다(UE `CSMSceneExtension`).
  - 그 광원의 그림자 view가 이번 프레임에 없음이 2초(`ShadowCacheUnusedSeconds`) 이어짐
  - 광원 행 제거
  - 장면 해제
  - CVar 끔
- **시험.**
  - 단위(EngineTests):
    - 판정 함수 표: 없음·예산 초과·유효·투영 다름·시전 다름·revision 다름·텍스처 미준비·CVar 끔
    - 모양 변경 프레임: 추가·변환·머티리얼 배정에서 오르고, 이전 = 현재 맞춤에서는 오르지 않는다
    - 정적·움직임 분류: Movable·skinned·WPO는 움직임
    - `BuildShadows` 범위: 정적 먼저, 정적 묶음 수, 서명 목록
  - Sandbox 장면 SC(그림자 캐시 — 수신 벽·정적 상자·Movable 상자·spot과 point 하나씩, 프레임 다섯), 캐시 켬 run과 끔 run:
    - (1) 첫 프레임: 정적 그림
    - (2) 변경 없음: 복사 + 움직임
    - (3) Movable 상자 이동: 복사 + 움직임
    - (4) 정적 상자 이동: spot만 정적 그림(상자는 point 반경 밖 — point 면은 복사 + 움직임)
    - (5) 변경 없음(정적 상자 이동 다음 프레임): 복사 + 움직임
  - 프레임마다 장면 색 byte와 그림자 atlas byte가 두 run에서 같다. 캐시 방식은 진단 `RendererGpu::LastFrameShadowCacheModes`로 단언한다.
- **나눔.** BW3a1(CPU — 분류·범위·서명·머티리얼 revision, GPU 동작 그대로)과 BW3a2(GPU 캐시·복사 PS·판정·설정·장면 SC)로 나눈다.
- **BW3a1 구현 기록(개정 371).** `ShadowCasterOftenMoving`·`ShadowStaticCaster`·`ShadowFrame::staticCasters`·`ShadowViewBatches` 정적 몫·`Renderer::MaterialRevision`을 넣었다.
  - local view의 묶음은 정적 몫 → 움직임 몫 순이다. 그리기는 아직 범위 전체다. 깊이만 쓰는 pass라 묶음 순서가 바뀌어도 atlas가 같다(D3D12 self-test 그대로).
  - 단위 `RenderScene_ShadowCasterOftenMoving`이 통과한다. 범위·서명은 BW3a2 장면 SC가 GPU 결과로 본다.
- **설정.** `ShadowSettings::cacheWholeScene`(기본 참)·`wholeSceneCacheMb`(기본 150 — UE 기본)다. CVar `render.shadow.cache_whole_scene`·`render.shadow.whole_scene_cache_mb`와 `ShadowCacheSettingsFromCVars`를 둔다. 게임 lane이 이것으로 만든 값을 렌더러 실행 설정(`RendererSystemSettings::shadows.cache`)에 싣고 렌더 lane이 `Renderer::SetSystemSettings`로 넘긴다(53.1절). 그 전에는 읽는 호스트가 없어 세 CVar가 아무 효과가 없었다. 지형 구멍 장면(지형 14.7.4절)의 판정이 찾았다.
- **BW3a2 구현 기록(개정 372).** 설계대로다.
  - `ShadowSetup`: `ShadowCacheSettings`(`ShadowSettings::cache`)·`ShadowCacheMode`·`ShadowCacheQuery`·`ChooseShadowCacheMode`·`SameShadowCacheProjection`·`ShadowCacheUnusedSeconds`. `ShadowStaticCaster`는 (행, 모양 변경 프레임)이다.
  - `RendererGpu`(RendererShadowCache.cpp): 장면별 항목 목록 `SceneBuffers::shadowCache`, `PrepareShadowCache`(해제·예산·판정·텍스처), 정적 pass `ShadowCacheStatic`, `ExportShadowCacheEntry`, `AddShadowCacheCopyPass`, `ReleaseShadowCache`(장면 해제·CVar 끔). 진단 `LastFrameShadowCacheModes`.
  - 예산의 항목 크기는 타일 한 변² × atlas 형식 block byte다.
  - 엔진 PS `ShadowCacheCopyPixel`(Shadow/ShadowCacheCopy.rsf — 타입 112)은 색 대상 없이 깊이 비교 Always·쓰기로 그린다. 복사가 있는 프레임은 atlas pass가 깊이를 지우지 않고 읽는다(Load).
  - `RenderScene::ShapeFrame`(위 "모양 변경 프레임").
  - 단위 `ShadowSetup_ShadowCacheModeTable`·`ShadowSetup_ShadowCacheProjection`·`RenderScene_ShapeFrameSkipsPreviousTransformSync`와 셰이더 타입 수 시험이 통과한다.
  - 장면 SC는 형식 넷에서 다섯 프레임 모두 캐시 켬·끔 run의 atlas·화면 byte가 같고, 방식이 위 기대와 같다.

#### 43.5d BW3b 세부(개정 373)

- **범위.** UE `r.Shadow.CSMCaching`(코드 기본 0 — ShadowSetup.cpp:441–446)의 완전 일치 재사용까지다. scrolling은 들이지 않는다. UE scrolling은 겹침이 0.75를 넘으면 깊이를 remap 복사하고 새로 드러난 띠만 그린다(:4051–4054, ShadowDepthRendering.cpp:1080–1105).
  - 주의: 그래서 카메라가 움직이는 동안 켜면 매 프레임 정적 그림 + 복사 + 움직임이라 캐시 없음보다 비싸다. 카메라가 멈춘 구간(Breakwater 비교실)에서만 이득이다. 기본이 끔인 까닭이다.
- **설정.** `ShadowCacheSettings::csmCaching`(기본 거짓)과 CVar `render.shadow.csm_caching`(기본 0)이다. 예산은 local 항목과 같은 `render.shadow.whole_scene_cache_mb`를 나눠 쓴다(UE `GetCachedShadowMapsSize` — 종류 구분 없음).
- **키.** 항목 키를 (종류, 광원 행, view 번호, 단·면 번호)로 넓힌다. UE는 (광원, 단)이라 view가 여럿이면 서로 덮는다. Rocks는 view 번호를 넣어 view마다 따로 둔다. local view의 view 번호는 0이다.
- **분류.** 켜면 cascade도 시전 행을 정적 몫 → 움직임 몫으로 나누고 정적 시전 서명을 둔다(43.5c절과 같은 규칙). 끄면 지금처럼 나누지 않는다.
- **판정.** `ShadowCacheQuery`의 `local`을 지우고 `projectionCompatible`을 둔다. `enabled`는 호출자가 종류별 설정(local은 `cacheWholeScene`, cascade는 `csmCaching`)으로 채운다.
  - 항목이 있고 호환이 아니면 Uncached다. 그 프레임에 항목 텍스처를 버리고 투영을 새 값으로 둔다. 그래서 다음 프레임은 Refresh다(UE `bIsValidCachedViewDependentWholeSceneShadow` 거짓 → `SDCM_Uncached` + `InvalidateCachedShadow`, :4085–4091).
  - cascade 호환은 축 셋·반폭·종류·광원 행·view·단 번호가 같다는 뜻이다(UE WorldToLight·WAxis·SubjectBounds.SphereRadius — :4004–4008). 광원 방향이나 단 반경이 바뀌면 호환이 아니다. local은 언제나 호환이다(43.5c절 그대로 — 투영이 바뀌면 같은 프레임 Refresh).
  - 호환이고 완전 일치(`SameShadowCacheProjection` — origin·반폭·깊이 범위·해상도·bias), 정적 시전 서명 같음, 텍스처 Ready면 Reuse다(UE `bExactlyEqual` → `SDCM_MovablePrimitivesOnly`, :4021–4025).
  - 그 밖은 예산 안이면 Refresh, 넘으면 Uncached다(UE 겹침 0.75 이하 재캐시 경로 — scrolling이 없으니 위치가 다르면 언제나 이 경로).
  - `SameShadowCacheProjection`에 view 번호·반폭·깊이 범위를 더한다.
- **slope bias.** UE는 CSM 캐시를 켜면 모든 그림자 깊이 pass의 slope bias를 0으로 둔다(ShadowDepthRendering.cpp:205–214). scrolling의 깊이 remap이 slope bias를 되돌리지 못해서다. Rocks는 scrolling이 없어 그대로 둔다. scrolling을 들일 때 다시 본다.
- **해제.** CVar로 끈 종류의 항목만 버린다(local은 `cache_whole_scene`, cascade는 `csm_caching` — UE는 CSMCaching이 0이면 그 광원 항목을 지운다, :4116–4119). 2초 미사용·장면 해제는 43.5c절 그대로다.
- **시험.**
  - 단위: 판정 표에 호환 아님 행(Uncached)과 종류별 `enabled`, 투영 서명에 view 번호·반폭·깊이 범위, CVar 기본값.
  - 장면 SC에 그림자 directional 하나를 더한다. 캐시 켬 run은 두 설정 모두 켬, 끔 run은 모두 끔이다. 카메라는 멈춰 있다. 프레임 여덟이다.
    - (1) 추가, (2) 변경 없음, (3) Movable 상자 이동, (4) 정적 상자 이동, (5) 변경 없음, (6) directional 방향 변경, (7)·(8) 변경 없음
  - 기대 방식:
    - (1)은 전부 Refresh다.
    - (4)는 정적 상자가 직전 또는 이번 프레임의 정적 시전 목록에 있는 view만 Refresh다. Sandbox가 `Renderer::Shadows`로 view마다 기록해 판정한다(spot과 상자를 덮는 단).
    - (6)은 cascade Uncached·local Reuse, (7)은 cascade Refresh다.
    - 나머지는 Reuse다.
  - 프레임마다 두 run의 atlas·화면 byte가 같다.
- **BW3b 구현 기록(개정 374).** 설계대로다.
  - `ShadowCacheSettings::csmCaching`과 CVar `render.shadow.csm_caching`을 두었다. `ShadowCacheQuery::local`은 `projectionCompatible`로 바뀌었다.
  - `ShadowCacheProjectionCompatible`을 새로 두었다. `SameShadowCacheProjection`은 view 번호·반폭·깊이 범위도 본다. 항목 찾기 키에 view 번호를 넣었다.
  - `BuildShadows`는 CSM 캐시를 켜면 cascade도 정적·움직임 몫으로 나눈다. `PrepareShadowCache`는 끈 종류의 항목만 버리고, 비호환 투영이면 항목 텍스처를 버리고 새 투영을 둔다.
  - 단위 `ShadowSetup_ShadowCacheModeTable`(호환 아님 행)·`ShadowSetup_ShadowCacheProjection`(view 번호·local 호환)·`ShadowSetup_CsmCacheProjection`·`RendererSettings_ShadowCacheDefaultsAndCsmCaching`이 통과한다.
  - 장면 SC(directional 단 넷 포함, 프레임 여덟)는 형식 넷에서 방식이 기대와 같고 켬·끔 화면 byte가 같다. atlas는 D3D12·D3D11·GLES에서 byte가 같다.
  - 주의: Vulkan software(lavapipe)에서는 atlas의 1,700–1,900 texel이 D16 한 단계 다르다. 캐시는 정적 깊이를 캐시 텍스처 원점에 그려 타일로 복사한다. 이 래스터라이저는 깊이 보간 반올림이 화면 위치에 따라 달라 같은 삼각형이 한 단계 갈린다(directional 방향을 바꿔 단을 캐시 없이 그린 프레임에도 local 타일에서 남는다). UE도 캐시 깊이를 따로 그려 복사하는 같은 구조다. 그래서 장면 SC는 atlas를 한 단계 안으로 보고(`SceneScAtlasToleranceSteps`), 캐시 오류(상자 이동 40 cm)는 큰 차이로 잡는다.

#### 43.5e BW4 세부(개정 375)

UE 근거는 UE/Source/Runtime/Renderer/Private/ReflectionEnvironmentRealTimeCapture.cpp다.

- **범위.** 실시간 capture sky(`RenderSkyLightDesc::realTimeCapture`)만 나눈다. 지정 cube·장면 capture sky·비실시간 다시 찍기(값이 바뀔 때)는 지금처럼 한 프레임에 찍는다(UE도 비실시간은 dirty 때 한 번).
- **설정.** CVar `render.sky_light.real_time_capture.time_slice`(기본 1 — UE `r.SkyLight.RealTimeReflectionCapture.TimeSlice` :40–43)와 `render.sky_light.real_time_capture.faces_per_frame`(기본 2, 범위 1–6 — UE `.TimeSlice.SkyCloudCubeFacePerFrame` :45)다. `SkyLightTimeSliceSettings`와 `SkyLightTimeSliceSettingsFromCVars`로 `RendererGpuDesc`에 준다.
- **자원(장면별).** capture cube(mip 사슬 — 상태 사이에 남는다), convolved cube 둘(ready·work — UE `ConvolvedSkyRenderTarget[2]`), irradiance 텍스처 하나다. 셰이딩은 ready cube와 irradiance를 읽는다.
- **상태 기계.** 순수 함수 `AdvanceSkyLightTimeSlice(state, settings)`가 이번 프레임의 일을 정한다(UE :1227–1350).
  - 첫 프레임(상태 Init), 시간 분할 끔, cube 크기 변경, 실시간 capture를 새로 켬: 한 프레임에 전부 찍어 ready(0)에 쓴다. 그 뒤 상태 −1, 면 단계 0이다.
    - 주의: UE는 크기 변경 때 첫 프레임 상태를 되돌리지 않는다(:419 TODO). Rocks는 되돌린다(새 크기의 빈 cube를 읽지 않게).
  - 그 밖(시간 분할): 상태 0·1은 면을 `faces_per_frame`개씩 처리하고 여섯 면이 끝나야 다음 상태로 간다. 상태가 12에 이르면 ready·work를 바꾸고 0부터 다시 한다.
  - 상태별 일은 UE와 같다.
    - 0: 하늘 면 [s, e) → capture cube mip 0
    - 1: 구름 면 — Rocks에는 부피 구름이 없어 일이 없다(면 단계만 센다. 구름 장에서 채운다)
    - 2: capture cube mip 1..
    - 3·4·5: work cube mip 0의 면 (0,1)·(2,3)·(4,5) 필터
    - 6·7·8: work cube mip 1·2·3(여섯 면)
    - 9: mip 4–5(마지막 mip이 4면 4만)
    - 10: mip 6..마지막
    - 11: work cube에서 irradiance
  - 주의(UE와 같음): irradiance는 상태 11에 바로 바뀌고 specular cube는 다음 프레임에 바뀐다(한 프레임 차이). 면마다 찍힌 프레임이 달라 해가 빨리 움직이면 면 사이 밝기가 어긋날 수 있다. 기본 2면은 UE 60 Hz 권장값이다.
- **셰이더.** `SkyLightPass` 상수에 면 범위(첫 면, 면 수)를 더한다. capture·필터 CS는 면 = 첫 면 + id.z로 방향과 쓰기 면을 정하고, dispatch z는 면 수다. 다른 sky CS는 첫 면 0·면 수 6이다.
- **시험.**
  - 단위: 상태 기계 표 — 첫 프레임 전체, 면 단계(2면이면 상태 0·1이 각 3프레임), 한 바퀴 16프레임 뒤 ready 교대, 끔·크기 변경 때 전체, `faces_per_frame` 1·6.
  - Sandbox 장면 SK(하늘 시간 분할): 대기와 대기 광원이 있는 실시간 sky를 시간 분할 켬 렌더러와 끔 렌더러로 그린다. 둘째 프레임에 해 방향을 바꾼다.
    - 켬 run의 ready cube는 교대 전까지 첫 프레임 cube와 byte가 같다.
    - 교대한 프레임의 ready cube는 끔 run(같은 해 — 한 프레임 전부)의 cube와 같다. 같은 셰이더·같은 입력이라 허용차는 0이다.
    - 교대 전 irradiance는 상태 11 프레임에 끔 run의 irradiance와 같아진다.
- **나눔.** BW4a(CPU — `SkyLightTimeSlice.h`의 설정·상태·`AdvanceSkyLightTimeSlice`, CVar 둘, `RendererGpuDesc::skyLightTimeSlice`, 단위 시험)와 BW4b(GPU — 면 범위 상수, 장면별 cube 셋, 상태별 pass, 장면 SK)로 나눈다.
  - 면 범위 상수는 `SkyLightPass.target`의 빈 칸 y(첫 면)를 쓴다(상수 크기 그대로). 면 수는 dispatch z다.
- **BW4a 구현 기록(개정 376).** 설계대로다. 상태 기계는 상태 번호 −1·0–11과 면 단계를 UE 순서로 나아가고, 일을 `SkyLightTimeSliceTask`(Full·Idle·Sky·CaptureMips·Filter·Irradiance)로 돌려준다.
  - 개정 454(44.5f절 VC6d1): 구름 상태(상태 1)는 Idle 대신 `Cloud`(하늘 상태와 같은 면 범위)다. 그 면의 구름을 추적하고 합성 PS가 구름·아래 반구를 capture cube에 섞는다.
  - 단위 `SkyLightTimeSlice_CycleFollowsTheUnrealStateOrder`(16프레임 한 바퀴·둘째 바퀴 첫 프레임 교대)·`_FacesPerFrameClamps`·`_DisabledAndResizedCaptureFully`·`_SmallCubeSkipsMissingMips`와 `RendererSettings_SkyLightTimeSliceDefaultsAndAssignment`가 통과한다. GPU 동작은 BW4b까지 그대로다.
- **BW4b 구현 기록(개정 377).** 설계대로다.
  - 셰이더: capture·필터 CS의 면은 `SkyLightPass.target.y`(첫 면) + id.z다. `SkyWriteCube`도 y를 더한다(다른 CS는 0).
  - `SkyLightCaptureInputs`에 `captureTarget`·`firstFace`·`faceCount`를 더했고, `AddSkyCubeFilterRange`(mip·면 범위)를 새로 두었다. `AddSkyCubeFilterPasses`는 이것을 전체 범위로 부른다.
  - `SceneBuffers`에 `skyTimeSlice`·`skyCaptureCube`·`skyWorkCube`를 두었다. `PrepareSkyLight`는 실시간 capture sky(지정 cube 아님)만 시간 분할한다.
    - Full이면 지금처럼 찍고, capture cube를 export해 이어 쓴다.
    - 그 밖은 `RendererGpu::AddSkyLightTimeSlicePasses`(RendererSkyLightTimeSlice.cpp)가 상태별 pass를 넣는다. 교대, 하늘 면 capture, capture mip, work cube 필터(첫 필터가 만들어 export), irradiance(바로 셰이딩)다.
    - 시간 분할이 아닌 sky가 되면 두 cube를 놓고 상태를 처음으로 둔다.
    - 이어 쓸 cube가 없으면(장치 자원 끊김 — 교대·irradiance 때 work cube 없음 포함) Warning 뒤 그 프레임에 모두 찍는다.
  - 장면 SK(32 cube, 해 회전, 프레임 열여덟)는 형식 넷에서 통과한다. 켬 run은 한 바퀴 동안 cube 16프레임·irradiance 15프레임을 그대로 두고, 상태 11 프레임의 irradiance와 교대 프레임의 cube가 끔 run과 byte가 같다.

#### 43.5f BW6 결정(개정 379 — C1–C5)

BW 커밋을 각 부모와 비교하고 UE 5.8과 대조했다. 현재 Rocks의 SSR·SSR 시간 pass·TAA·볼륨 안개는 UE와 같고 BW 변경은 하나도 들어와 있지 않다. 그대로 들이는 것은 없다.

| 항목 | 결정 | UE 근거 |
|---|---|---|
| C1 BW/9f0639994 원본 깊이 추적·교차 뒤 이분 탐색 | 주의만(34장) — HZB 셀 단위 교차는 UE가 일부러 둔 한계다 | 추적은 furthest HZB·시작 mip 1(ScreenSpaceRayTracing.cpp:1185, SSRTRayCast.ush:660), 이분 탐색 코드는 꺼짐(SSRTRayCast.ush:511 `#elif 0`·:572 `#if 0`) |
| C1 9f0639994 Medium jitter 0 | 들이지 않음 — TAA가 풀 jitter를 없애면 계단 띠가 생긴다 | Medium 16 step·IGN jitter(SSRTReflections.usf:202–209·348–353) |
| C1 9f0639994 이전 색 bilinear | 들이지 않음 — UE는 `r.SSR.HalfResSceneColor`(기본 0)일 때만 bilinear다. 34장 후속 선택지로 적는다 | ScreenSpaceRayTracing.cpp:57–62·1183 |
| C1 9f0639994 시간 필터 전부 0 조기 종료 | 들이지 않음 — 결과가 원래 0이라 성능만 바뀐다 | TemporalAA 계열에 없음 |
| C1 BW/aa8d17215 뒷면 교차·카메라 쪽 광선 fade | 주의만(34장) — 깊이 한 겹의 한계는 UE도 같고 UE는 뒷면 검사를 껐다. 보이는 문제는 반사 capture 배치로 다룬다 | SSRTReflections.usf:298–306 `#if 0 // Backface check`, 카메라 쪽은 끝 거리 0.95만(SSRTRayCast.ush:83) |
| C1 BW/4c3a9e8da·d296090f2·71ecf47a1 반사 신뢰도(화면·월드 거리 감쇠, 경험 상수) | 들이지 않음 — 증상(Medium 거울 광선 하나가 거친 면에 날카로운 반사)은 UE 방식대로 데모 설정에서 고친다: SSR 품질 High(4광선 GGX) 또는 MaxRoughness를 낮춤 | 거칠기 감쇠는 `GetRoughnessFade` 하나(SSRTReflections.usf:45–49), 거친 면은 품질 3·4의 GGX 다광선(:210–218) |
| C2 BW/4c3a9e8da `DeferredFilteredReflection` | 들이지 않음 — 반사 합성 PS 안 공간 필터는 UE 구조가 아니다. 필요해지면 SSR denoiser(`r.SSR.ExperimentalDenoiser` 대응, 기본 끔)로 넣는다 | 합성은 SSR 한 번 읽기(ReflectionEnvironmentPixelShader.usf:466), denoiser는 IndirectLightRendering.cpp:125–128·2273–2300 |
| C3 BW/4566f90a9 정적 경계 속도 | 들이지 않음 + 주의 — UE TAA는 전경 윤곽을 위해 대각 넷 중 가장 가까운 깊이의 속도를 늘 쓴다. 경계를 더 다듬는 곳은 TSR의 재투영 field(54.4절 TS4a)다 | TemporalAA.usf:2062–2103(주석 :2064–2066), TSRDilateVelocity.usf:84–88·139 |
| C4 BW/7e7845ad4 적분 결과 2차 B-스플라인 | UE 방식으로 들인다(BW6a) — `render.volumetric_fog.filtering_quality` 0 삼선형(기본)·1 bicubic·2 tricubic, UE 3차 B-스플라인 가중과 bilinear 4탭 위치. 높이 안개 pass만, 반사 capture는 0. BW의 2차 3×3은 쓰지 않는다 | `r.VolumetricFog.Filtering.Quality`(FogRendering.cpp:77–83·593–594), HeightFogCommon.ush:473–527 |
| C4 BW/fa99a76ec 깊이 제약 문턱 1 → 1.5 | UE 방식으로 들인다(BW6a) — 상수 둘(`VolumetricFogGridCenterOffsetFromDepth` 0.5, `VolumetricFogDepthOffsetThreshold` 1.0)을 UE와 같은 CVar로 바꾼다. 식은 그대로다. froxel 해상도로 벽 너머가 새는 것은 UE와 같은 한계라 40장에 주의로 적는다 | VolumetricFog.usf:90–113, VolumetricFog.cpp:221–233(툴팁: 첫 층만 당긴다) |
| C5 BW/900ced338 TAA 뒤 FXAA | 들이지 않음(43.1.3) | PostProcessing.cpp:770·818 |

- **BW6a(구현 — 볼륨 안개 CVar 셋).**
  - `render.volumetric_fog.grid_center_offset_from_depth`(0.5), `render.volumetric_fog.offset_threshold_to_accept_depth_offset`(1.0), `render.volumetric_fog.filtering_quality`(0–2, 기본 0)를 `VolumetricFogSettings`에 둔다.
  - 품질 1·2는 UE HeightFogCommon.ush의 bicubic·tricubic 표본 함수를 Rocks `Load` 기반 `LoadTrilinear3D` 위에 같은 가중·위치로 둔다. tricubic의 z 특이점(`h0.z = VolumeUV.z`)도 UE 그대로다. UE는 품질을 permutation(`PERMUTATION_VOLUMETRIC_FOG_FILTERING_QUALITY`)으로 나누지만 Rocks는 permutation을 늘리지 않으려고 상수 분기로 고른다(결과 같음).
  - 시험: 단위 — CVar 기본값, 문턱 1.5에서 offset을 당기는 CPU 단언, 3차 B-스플라인 가중 합 1·균일 볼륨 불변. Sandbox 장면 Y — 품질 1 run을 CPU 참조(같은 가중)와 대조한다. 품질 0은 지금과 byte가 같다.
- **문서 주의.** 34장(SSR)에 C1 주의 둘(HZB 교차·뒷면)과 HalfResSceneColor 후속을, 40장에 froxel 누수 주의를, TAA 절에 C3 주의를 적는다(BW6a와 같은 커밋).

#### 43.5g BW6a 세부(개정 394 — 볼륨 안개 CVar 셋)

- **설정.** `VolumetricFogSettings`에 `gridCenterOffsetFromDepth`(0.5), `offsetThresholdToAcceptDepthOffset`(1.0), `filteringQuality`(0)를 둔다. CVar는 `render.volumetric_fog.grid_center_offset_from_depth`(음수면 깊이 제약 끔 — UE와 같다), `render.volumetric_fog.offset_threshold_to_accept_depth_offset`(0 이상), `render.volumetric_fog.filtering_quality`(0 삼선형·1 bicubic·2 tricubic)다. 상수 `VolumetricFogGridCenterOffsetFromDepth`·`VolumetricFogDepthOffsetThreshold`는 기본값 이름으로 남긴다.
- **깊이 제약.** `ApplyVolumetricFogTemporalConstants`가 설정 값을 `volumetricFogHistory.zw`에 넣는다(셰이더 식 그대로). CPU 짝 `VolumetricFogConstrainDepthOffset(cell z, offset z, 장면 깊이 slice, 설정)`을 공개해 단위 시험이 문턱을 본다.
- **적분 결과 필터.**
  - 품질은 `volumetricFogTemporal.w`에 넣는다(UE처럼 반사·sky capture view는 0 — RendererGpu가 capture view면 0으로 둔다).
  - `VolumetricFogCommon.rsh`에 `SampleVolumetricFogFiltered(uvw, 품질)`을 둔다: UE `SampleVolumetricFogFiltered`의 3차 B-스플라인 가중(w0–w3), g0·g1, h0·h1(`+ 0.5` 위치·h1.xy 상한·`h0.z = uvw.z` 그대로)을 `LoadTrilinear3D` 위에 둔다. 품질 1은 4탭, 2는 8탭이다.
  - 높이 안개 pass(`HeightFogPass.rsf`)만 `VOLUMETRIC_FOG_FILTERED`를 정의해 이 함수를 쓴다. 반투명 pass는 삼선형 그대로다(UE Forward shading과 같다).
  - CPU 짝 `SampleVolumetricFogFilteredReference(값 배열, 격자, uvw, UV 상한, 품질)`을 공개한다.
- **시험.**
  - 단위: CVar 기본값과 범위, 깊이 제약 문턱(1.0에서 당기지 않는 −1.2 slice 차를 1.5는 당긴다, offset 음수면 끔), 필터 참조(품질 0 = 삼선형, 균일 볼륨 불변, x 선형 경사 볼륨은 안쪽에서 경사 그대로 — 3차 B-스플라인은 1차식을 보존한다, 품질 2의 z는 품질 1과 다르다).
  - 장면 Y: 품질 1·2 run의 그림자 밖 하늘·투명 판 픽셀이 CPU 열 참조와 허용 안(필터는 매끄러운 영역을 보존한다)이고, 품질 1·2는 품질 0과 다른 픽셀이 있다(그림자 경계 — 필터가 실제로 돈다). 품질 0은 지금과 byte가 같다(기존 run).
  - 적분 볼륨 readback이 없어 GPU 필터 가중의 칸별 대조는 단위 시험의 CPU 참조와 셰이더 원문 대응으로 갈음한다(주의 — 적분 볼륨 export가 생기면 칸별 대조를 더한다).

- **BW6a 구현 기록(개정 395).** 설계대로다.
  - 설정 셋·CVar 셋, `VolumetricFogConstrainDepthOffset`·`SampleVolumetricFogFilteredReference`, 셰이더 `SampleVolumetricFogFiltered`(값을 돌려주는 함수는 결과 하나로 — FXC X4000), 높이 안개 pass만 `VOLUMETRIC_FOG_FILTERED`, capture view 품질 0. 기본값 상수는 `VolumetricFogGrid.h`로 옮겼다.
  - 단위 `VolumetricFog_FilteringSettingsReachConstants`·`VolumetricFog_DepthConstraintThreshold`·`VolumetricFog_FilteredSampleReference`가 통과한다.
  - 장면 Y 품질 1·2 run: 그림자 밖 하늘(0.1186 — CPU 0.1178)·투명 판이 허용 안이고, 삼선형 run과 다른 픽셀이 bicubic 57,749·tricubic 58,180개다. 품질 0 run의 값은 전과 같다.
- **BW6 끝.** BW1–BW6을 모두 들였다(43.4절).

### 43.6 완료 기준과 알림

- (a) 형식 넷 PASS. (b) BW 스위치 셋(`fixedCenter`·`fixedRadius`, `reuseUnchangedSkyCapture`, `fixedVolume`)과 `fxaaAfterTemporal`은 엔진에 없다. (c) breakwater가 rebase 뒤 엔진 커밋 없이 같은 장면을 그린다.
- breakwater 세션에 단계 push마다 바뀐 API를 알린다. 입력(BW/3088ef2c1)과 머티리얼 쿠킹(BW/78c593929)은 각 담당 세션에 넘긴다.

#### 43.5h 움직이지 않는 Movable 진단

- **목적.** 움직이지 않는데 Mobility가 Movable인 메시는 local 그림자 캐시(43.5c절)의 정적 그림에 들지 못해 매 프레임 다시 그려진다. 화면은 똑같아서 알아채기 어렵다. 라이팅 룸 데모가 그랬다. 엔진이 이런 물체를 찾아 이름과 함께 알려 준다. UE에는 같은 진단이 없다.
- **대상.** 아래를 모두 만족하는 (행, 그림자 view) 쌍이다.
  - 자주 움직이는 까닭이 `RenderInstanceMovable` 하나뿐이다. `ShadowCasterOftenMoving`에서 그 플래그를 보지 않는 부분을 함수로 나눠 판정한다. 스킨드 메시, 켜진 WPO, 거리에 따라 달라지는 묶음은 Mobility를 바꿔도 캐시에 들지 않으므로 대상이 아니다.
  - GPU 행이 모두 있다(`HasAllGpuRows`). 기다리는 행은 Static이어도 움직임 목록에 간다.
  - 그 view가 이번 프레임에 캐시를 다시 쓴다(`ShadowCacheMode`가 "복사 + 움직임"). 캐시가 꺼졌거나, 예산을 넘었거나, 광원이 매 프레임 움직이는 view는 바꿔도 이득이 없다. 방식은 `PrepareShadowCache`가 정하므로 거기서 센다.
  - `ShapeFrame(row)` 뒤로 흐른 게임 시간이 `render.shadow.idle_movable_seconds` 이상이다. 새로 넣은 물체도 추가 때부터 센다.
- **directional은 세지 않는다.** CSM 캐시(43.5d절)는 기본이 끔이고, 카메라가 움직이면 정적 물체도 다시 그린다.
- **시간.** 프레임 수가 아니라 게임 시간으로 잰다. 장면이 멈춘 동안에도 렌더 프레임 번호는 오르므로, 프레임 수로 재면 일시정지한 게임의 모든 물체가 걸린다. 장면마다 "게임 시간 → 렌더 프레임 번호"를 기준 시간만큼 기억해, 기준 시간 전의 프레임 번호와 `ShapeFrame`을 견준다. 게임 시간이 흐르지 않은 프레임에는 세지 않는다. 게임 장면(광원 desc의 `inGameScene`)만 센다. 표시는 기준 시간의 1/32마다 남기므로 그만큼과 세는 간격(1초)만큼 늦게 알 수 있고, 일찍 알지는 않는다. 시간이 거꾸로 가거나 기준 시간을 바꾸면 처음부터 다시 잰다.
- **결과.** 장면마다 크기를 정한 목록 하나다. 물체마다 `RenderInstanceId`와 view 수를 담고, view 수가 많은 것부터 64개까지다. 전체 물체 수와 쌍의 수도 담는다. 장면마다 1초(게임 시간)에 한 번 만든다.
- **알림.** 쌍의 수가 `render.shadow.idle_movable_draws` 이상이면 장면마다 Warning을 한 번 남긴다. 알렸다는 표지는 `RenderScene`이 갖는다.
  - `{Objects} Movable meshes have not moved for {Seconds} seconds but are redrawn into cached local shadows every frame ({Draws} caster and shadow view pairs). If they never move, use Static or Stationary mobility; render.shadow.list_idle_movables prints them.`
- **이름.** 콘솔 명령 `render.shadow.list_idle_movables`가 마지막 결과를 적는다. 렌더 lane이 고른 `RenderInstanceId`를 게임 lane으로 돌려주고, `RenderSceneSubsystem::FindComponent`로 component를 찾아 actor·component 이름, view 수, 부모의 Mobility를 적는다. 게임 lane은 따로 세지 않으므로 경고와 목록이 어긋나지 않는다. 그 사이에 없어진 물체는 이름 없이 수만 적고, 64개를 넘은 나머지도 수를 적는다. 아직 세지 않았으면 그렇게 말한다. World가 여럿이면 마지막에 시작한 World다(`SmartObjectCommands`와 같다). 에셋 미리보기 World는 명령을 받지 않는다.
- **설정.** 렌더러 실행 설정(`RendererSystemSettings::shadows`)으로 렌더 lane에 간다.
  - `render.shadow.idle_movable_seconds`(0–3600, 기본 10, 0 = 끔)
  - `render.shadow.idle_movable_draws`(1 이상, 기본 64)
- **빌드 구성.** `ROCKS_BUILD_RELEASE`에서는 세지 않고, 두 CVar와 명령을 등록하지 않는다.
- **한계.**
  - 가끔 움직이는 물체(문, 물리 상자)도 오래 서 있으면 알린다. 그래서 문구가 "If they never move"라고 말하고, 엔진이 Mobility를 스스로 바꾸지 않는다.
  - 매 틱 같은 변환을 다시 적는 물체는 `ShapeFrame`이 계속 올라 찾지 못한다.
  - Static은 부모도 Static이어야 한다. 부모가 Movable이면 Stationary가 맞다. 라이트맵을 굽는 레벨에서는 바꾼 뒤 다시 구워야 할 수 있다.
  - Movable이 다른 데 드는 비용(라이트맵 없음, VCT 동적 층, 거리장의 자주 움직이는 묶음)은 세지 않는다.
- **시험.**
  - 단위(세기): Movable 정적 메시는 기준 시간부터 세고 바로 앞에서는 세지 않는다. 움직이면 처음부터 다시 센다. 스킨드·WPO·거리 의존 묶음·Static·GPU 행을 기다리는 행은 세지 않는다. 캐시 끔, 예산 초과, 움직이는 광원, directional만 있는 장면은 0이다. 게임 시간이 멈추면 아무리 많은 프레임이 지나도 세지 않는다. point 면 셋에 든 물체는 물체 1, 쌍 3이다.
  - 단위(알림): 경고는 장면마다 한 번이고 문턱 아래에서는 없다. 명령은 이름·순서·64개를 넘을 때의 나머지 수를 적고, 없어진 물체를 건너뛴다.
  - 데모: 라이팅 룸의 메시를 Movable로 되돌린 실행에서는 경고가 나오고, 지금 판에서는 나오지 않는다. 기본 문턱은 이때 잰 값으로 확인한다.
- **코드.** `IdleMovableShadows`(Renderer, 장면마다 하나)가 시간 표시, 세기, 결과, 경고를 갖는다. `Renderer::BuildShadows`가 local 그림자 view마다 대상인 행을 `ShadowFrame::idleMovables`에 적고(세는 프레임만), `PrepareShadowCache` 뒤에 `Count`가 캐시를 다시 쓴 view의 것만 센다. 결과는 `RenderIdleMovableReport`(RenderData)로 돌아간다. World마다 하나를 `RenderSceneConnection`이 갖고 packet이 가리킨다. 렌더러는 새로 센 다음 프레임에 결과를 적고, 처음부터 다시 재기 시작했으면 "세지 않음"을 적는다. 명령은 `IdleMovableCommands`(WorldIntegration)다.
- **나눔.** IM1(세기·경고·CVar)과 IM2(결과를 게임 lane으로 돌려주기·명령)로 나눈다.
