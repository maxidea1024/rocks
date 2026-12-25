# 렌더러(Renderer) 설계 — 24. RS1 설계(Forward+ 직접광)

[목차](README.ko.md)

## 24. RS1 설계 — Forward+ 직접광

17절 RS1 행(광원 장면, light grid CS, `ForwardOpaque` DefaultLit, directional·point·spot, sky light)의 구현 설계다. 8절(Forward+)의 방향을 구현 단위로 내린다. UE 근거는 5.8 로컬 클론(비 Substrate 경로 — `r.Substrate` 기본 0, `RC/Private/RenderUtils.cpp:2069–2070`)이다. 경로 약어: `S/` = Engine/Source, `Sh/` = Engine/Shaders.

### 24.1 나눔

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| RS1a | 광원 데이터: `RenderData` 광원 기술·변경 목록, `RenderScene` 광원 표, CPU 단위 변환(`MakeLightShaderColor` 등) | 단위 변환·표 단위 시험 |
| RS1b | 게임 쪽: World `RenderLightScene` 접점, 광원 컴포넌트 Render 상태, `RenderSceneSubsystem` 광원 송신 | 월드 시험(가짜 자원) |
| RS1c | light grid: GPU 광원 데이터, 셀 판정 CS(셈 → prefix → 쓰기), 빈 grid | CPU 참조 판정 ⊆ GPU 셀 목록, 넘침 수, 광원 0개 생략 |
| RS1d | `ForwardOpaque` DefaultLit: BxDF·감쇠 셰이더, directional·local 순회, sky light 몫 | self-test CPU 참조 조명 대조 |
| RS1e | Sandbox 맵 광원, world screen 기준 영상 갱신(사람 확인) | 3 backend 영상 일치 |

### 24.2 광원 데이터(RS1a)

- **종류.** `RenderLightKind`: Directional·Point·Spot(Rect는 RS9 — 광원 컴포넌트는 있지만 Rect 광원은 RS9까지 보내지 않고 Info 한 번). UE light type 번호(0 dir·1 point·2 spot·3 rect, `Sh/Shared/LightDefinitions.h:5–8`)와 같은 값이다.
- **`RenderLightDesc`**(게임 lane이 보내는 값 — 단위 변환 뒤 셰이더 값):
  - `kind`, `position`(world, double), `direction`(광원이 비추는 방향의 반대 — UE `-GetDirection()`, `S/Runtime/Engine/Private/PointLightSceneProxy.cpp:52`), `tangent`.
  - `color`(선형, 단위 변환·온도·밝기 반영 — `MakeLightShaderColor`), `attenuationRadius`(cm, local), `falloffExponent`(역제곱이면 0 — UE `LightGridInjection.cpp:1310–1313`과 같이 역제곱 표지를 따로 두지 않는다).
  - spot `cosOuterCone`, `invCosConeDifference`(UE `SpotLightSceneProxy.cpp:20–23`; point는 (−2, 1) — 셰이더가 종류와 무관하게 원뿔 감쇠를 곱하므로 point의 다른 값은 거부한다).
  - `sourceRadius`, `softSourceRadius`, `sourceLength`(RS1은 0만 정확 — 0이 아니면 Info 한 번, 캡슐은 RS9), `specularScale`, `diffuseScale`, `lightingChannels`.
  - `lightingChannels`는 비트 0–2(`RenderLightChannelMask`), `forwardShadingPriority`(directional 순서 — 24.4절).
  - directional은 `sourceRadius = sin(0.5·LightSourceAngle)`, `softSourceRadius = sin(0.5·LightSourceSoftAngle)`(UE `DirectionalLightComponent.cpp:402–403` — 기본 0.5357°라 약 0.0047, 0이 아니다). 셰이더는 같은 구 광원 경로(InvDist = 1)로 태양 하이라이트를 넓힌다(교차 검증 반영).
- **변경 목록.** `SceneChangeList::lightAdds`·`lightUpdates`(값 교체 — id 유지: 색·세기·온도·반경·원뿔 등, UE `UpdateColorAndBrightness`·`UpdateLightTransform`은 proxy를 다시 만들지 않는다)·`lightTransforms`(위치·방향만)·`lightRemoves`. 렌더러 적용 순서(23.4절)의 인스턴스 다음이다. `RenderLightId`는 장면 안 id다(slot + generation).
- **장면 광원 표**(`RenderLightTable`, 장면마다 하나 — `RenderScene`이 소유). 행 = `RenderLightId.slot.index`. 적용은 제거 → 추가 → 값 교체 → 변환 → sky light다. 용량 확보는 장면 `Reserve` 안에서 세 열을 모두 `TryEnsureCapacity`한 뒤 크기를 바꾼다(부분 실패로 열 크기가 어긋나지 않는다). 원자성 범위는 인스턴스와 같다 — 할당 실패면 packet 전체를 다시 보낸다. 계약 위반(죽은 id, 살아 있는 index 추가, 옛 generation, 상한 index, 기술 검사 실패)은 그 명령만 무시하고 Log Error·계수한다(인스턴스 규칙과 같다).
- **기술 검사**(`RenderLightTable::ValidateDesc`): 종류(Rect 거부), 모든 값 유한, `direction`·`tangent` 단위이고 서로 수직, 색·크기·falloff 음수 금지, local 반경 > 0, spot 원뿔 `cosOuterCone ∈ [−1, 1]`·역차 > 0, point 원뿔 (−2, 1), directional `sourceRadius`·`softSourceRadius` ≤ 1(sin 값), `lightingChannels` 비트 0–2. sky light는 색이 유한·음수 아님이어야 한다(아니면 무시·계수).
- **view 가시 광원**(`GatherViewLights` → `RenderViewResult::lights`): directional은 전부 모아 우선순위 높은 순·같으면 행 순으로 정렬하고 `RendererMaxDirectionalLights`를 넘으면 뒤를 빼며 렌더러마다 Warning 한 번이다. 행 순서는 게임 쪽 id 할당 순서(컴포넌트 등록 순)를 따른다. local은 감쇠 구(translated world)를 view frustum과 `ClassifyContainment`로 보아 Outside만 뺀다 — 원근 frustum은 카메라에서 만나는 옆 평면 넷이라 뒤쪽 구는 걸러지고 카메라를 감싼 구는 남는다. 직교 frustum은 옆 평면 넷과 far 평면이라(near 없음 — 메시 컬링과 같은 frustum) 카메라 뒤 광원은 보수적으로 남고 far 너머 광원은 빠진다. UE local 광원 거리 컬링과 fade(`MaxDrawDistance`·`MaxDistanceFadeRange`)는 53.4절(FU4)이다.
- **sky light.** `SceneChangeList::skyLightChanged`·`skyLight`(있음·없음, `color` = 색 × 세기, lower hemisphere 표지·색 — 바뀐 packet만 덮는다). UE는 capture가 없으면 SH가 0이라 기여가 없다(`S/Runtime/Renderer/Private/ReflectionEnvironment.cpp:797–805` — 상수 색 대체 없음). RS1은 값만 받아 Scene 상수에 두고 SH 버퍼는 0이다. capture와 SH 계산은 RS7이다.
- **단위 변환**(`Renderer/LightUnits` 순수 함수, UE 표 그대로):
  | 광원 | 단위 | 셰이더 색 배율 |
  |---|---|---|
  | point·spot 역제곱 | Candelas | × 100·100 |
  | point 역제곱 | Lumens | × 100·100 / 4π |
  | spot 역제곱 | Lumens | × 1e4 / (2π(1 − cos(outer)))(`SpotLightComponent.cpp:97`) |
  | point·spot 역제곱 | Nits | × 4π·R·(R + 0.5·L) |
  | point·spot 역제곱 | EV | EV100ToLuminance(EV)·1e4 |
  | point·spot 역제곱 | Unitless | × 16 |
  | point·spot 지수 falloff(역제곱 아님) | (Unitless 강제) | × 1 |
  | directional | lux | × 1(sky atmosphere 투과는 RS5) |
  - 색 = `LightColor`(sRGB 8bit → 선형) × 밝기(World 광원 컴포넌트 `ComputeLightBrightness` — 위 표) × (useTemperature면 `LinearColor::FromColorTemperature(T)`) (`LightComponent.cpp:1623–1637`). 온도 색은 UE 5.8 `FColorSpace::GetWorking().MakeFromColorTemperature`(작업 색공간 sRGB 원색·D65의 계산 행렬 — `ColorSpace.cpp:230–288`)와 같다(교차 검증 반영 — 고정 sRGB 행렬 판과 소수 넷째 자리가 다르다).
  - 노출: UE `GetLightExposureScale`은 `InverseExposureBlend` 기본 0이면 1이다. RS1은 1로 두고(그 필드는 보존), 노출 연동은 RS6 노출과 함께다.
- **장면 표.** `RenderScene`이 광원 행(SoA — id·desc)과 변경 표지를 갖는다. 가시성: directional은 늘, local은 view frustum과 구(위치·반경) 판정(V1 인스턴스 판정과 같은 함수)이다. view마다 가시 local 목록을 만든다.

### 24.3 게임 쪽(RS1b)

- **World 접점.** World 모듈에 추상 `RenderLightScene`(`World/Lights/RenderLightScene.h`): `AddLight(component) → id`, `RemoveLight(id)`, `MarkLightTransformDirty(id)`, `MarkLightValuesDirty(id)`. `World::SetRenderLightScene`·`GetRenderLightScene`은 `SetPhysicsScene`과 같은 규칙이다(빌림, Initialized 상태에서만). WorldIntegration `RenderSceneSubsystem`이 구현해 `Initialize`에서 꽂고 `Deinitialize`에서 뗀다.
- **광원 컴포넌트 Render 상태**(World 모듈, UE `ULightComponent::CreateRenderState_Concurrent` → `Scene->AddLight`): `LightComponentBase::WantsSystemState(Render)`; `CreateSystemState(Render)`는 `affectsWorld`·`IsVisible()`·세기 > 0이고 접점이 있으면 `AddLight`(UE는 세기 0 이하를 `AddInvisibleLight`로 그리지 않는다); `DestroySystemState` → `RemoveLight`; `OnTransformUpdated` → `MarkLightTransformDirty`(23.7절 RS0b4b 변환 규칙과 같다). 값 setter(세기·색·온도·반경·원뿔·falloff·source 크기·scale)는 `MarkLightValuesDirty`(`lightUpdates` — id 유지, 프레임 끝 한 번)다. 다시 만들기(Render 상태 dirty)는 `affectsWorld`·가시성·세기 0 경계 넘나듦·종류 변경에만 둔다(교차 검증 반영 — 깜빡이는 광원이 매 프레임 id를 바꾸면 RS3 그림자 캐시가 무효화된다).
- **송신.** `RenderSceneSubsystem`이 광원 표(컴포넌트 handle → `RenderLightId`)를 갖고, `BuildChanges`에서 컴포넌트를 읽어 `RenderLightDesc`(단위 변환 포함)를 만든다. 변환 dirty는 프레임 끝 최종 변환 한 번이다. 받아들여질 때까지 쌓는 규칙(23.7절)도 같다. sky light는 UE `FScene::SetSkyLight`처럼 쌓아 두고 **가장 최근에 추가된 것**을 쓴다(UE `RendererScene.cpp:2412–2448` — 빼면 남은 것 중 마지막, 여럿이면 월드마다 Warning 한 번).
- **RS1b 구현 세부.**
  - World `RenderLightScene` 접점의 id는 `SlotHandle`이다(World는 RenderData에 의존하지 않는다). 연결이 없으면 `AddLight`가 null handle이다. `World::SetRenderLightScene`은 `RenderSceneSubsystem::Initialize`가 꽂고 `Deinitialize`가 뗀다(World 정리 끝에서 null로 되돌린다 — 물리 장면과 같다).
  - `LightComponentBase::ShouldAddToRenderScene()`: `affectsWorld`·`IsVisible()`, `LightComponent`는 더해 `intensity > 0` 또는 단위 EV(UE `LightComponent.cpp:971`), local 광원은 더해 `attenuationRadius > 0`(컴포넌트는 0을 받고 UE는 영향 없는 광원으로 넣지만 — GPU `1/max(1e-5, R)` — 렌더러 표는 반경 0을 계약 위반으로 보므로 게임 쪽이 넣지 않는다, 리뷰 반영). 단위를 바꾸는 setter는 값 대입 뒤 세기를 clamp하지만 다시 만들기·값 읽기가 모두 프레임 끝이라 최종 값으로 판정한다. sky light는 세기를 보지 않는다(UE `SkyLightComponent.cpp:438` — 지정 cubemap 유효성은 cubemap 필드가 생길 때).
  - 값 바뀜(`MarkLightDataChanged`): Render 상태가 있고 만들 때의 추가 조건과 지금 조건이 같으면 추가된 광원에 `MarkLightValuesDirty`, 다르면 Render 상태 dirty(다시 만들기)다. `affectsWorld`는 늘 다시 만들기다. 접점이 없어 추가되지 않은 광원은 setter마다 다시 만들지 않는다(조건이 그대로면 무동작).
  - 종류는 송신 때 정한다(컴포넌트를 빌린 채 `AddLight`가 다시 빌리지 않는다): Directional·Spot·Point·Sky, Rect는 RS9까지 보내지 않고 월드마다 Info 한 번이다.
  - 송신: 추가(전체 desc), 값 dirty면 `lightUpdates`(전체 desc — 같은 프레임 변환도 담는다), 변환만이면 `lightTransforms`, 제거는 추가가 받아들여진 광원만 `lightRemoves`다. 광원 id index는 제거 즉시 다시 쓴다(렌더러가 제거를 먼저 적용 — 인스턴스와 같다). 받아들여지지 않은 packet의 변경은 다음 packet에 다시 싣는다. dirty 표지는 실을 때 지우고 거부되면 되돌린다(BuildFrame~Commit 사이에 생긴 변경을 잃지 않는다 — 리뷰 반영). 인스턴스 변환도 같은 규칙이다(2026-12-24 — 그 사이에 옮긴 물체가 옛 자리에 남던 버그를 고침). `sourceLength`가 0이 아니면 월드마다 Info 한 번(캡슐은 RS9), 컴포넌트를 읽지 못한 광원은 Warning 한 번이다.
  - desc: `direction = −X축`(정규화), `tangent`는 Z축을 direction에 수직으로 정규화(Gram-Schmidt — 퇴화면 direction에 수직인 아무 단위 벡터), 색 = `LinearLightColor × ComputeLightBrightness × 온도 색`, spot 원뿔은 `ClampedConeAngles`(UE `SpotLightSceneProxy`), point는 원뿔 (−2, 1)·역제곱이면 falloff 0, directional source = `sin(0.5·angle)`. sky 색 = `LinearLightColor × intensity`.

### 24.4 light grid(RS1c)

- **GPU 광원 데이터**(typed buffer `RGBA32Float`, 광원당 float4 6개 — UE `FForwardLightData`의 항을 반정밀 묶음 없이 풀어 다시 배치했다. 칸 대응은 UE와 다르고 RS1이 쓰는 항은 모두 있다):
  | 칸 | xyz | w |
  |---|---|---|
  | 0 | translated world 위치 | 역반경 `1/max(1e-5, 반경)` |
  | 1 | 색(선형 × pre-exposure 전) | falloffExponent |
  | 2 | direction | 종류 + 4·lighting channel 비트(정수 값 float — 셰이더는 uint로 바꿔 bit 0–1 종류, bit 2–4 channel. UE asfloat 묶음은 denormal이라 GLES texel fetch·FTZ에서 0이 될 수 있어 쓰지 않는다, 리뷰 반영) |
  | 3 | cosOuter, invCosConeDiff, sourceRadius | softSourceRadius |
  | 4 | tangent | sourceLength |
  | 5 | specularScale, diffuseScale, 그림자 표지(1 — 동적 그림자 광원, UE `ShadowedBits`. 그림자 없는 광원은 Deferred 직접광에 화면 AO를 곱한다 — 30.4절 개정 121) | 예약(RS5 volumetric scattering·IES·light function index) |
  - directional은 앞쪽에 둔다(View 상수 `directionalLightCount` ≤ `RendererMaxDirectionalLights` = 4). 순서는 결정적이다: forward shading 우선순위(UE `UDirectionalLightComponent::ForwardShadingPriority`) 높은 순, 같으면 `RenderLightId` 순이다. 넘으면 뒤 것을 빼고 Warning 한 번. UE forward는 첫 directional 하나만 평가하지만(`Sh/Private/ForwardLightingCommon.ush:164–270`) 8.3절이 여럿을 정했다 — 해·달처럼 여럿 둔 UE 콘텐츠는 UE forward보다 밝게(UE deferred와는 같게) 보인다. RS3 CSM 비용이 directional 수만큼 늘고, RS5 대기 태양(최대 2개)은 그 중 앞 둘이다. local은 그 뒤 가시 목록 순이다.
- **셀.** XY 64 px(`render.light_grid_pixel_size`), Z 32단(`render.light_grid_size_z`), 셀 수 = ceil(view/64) × 32. Z 분포 = UE `CalculateGridZParams`(`RC/Public/RenderUtils.h:721–739`): `N = near + 9.5`, S = 4.05, 단 수 인자 = 크기 − 1, `O = (F − N·2^(단/S))/(F − N)`, `B = (1 − O)/N`, `slice = log2(z·B + O)·S`(clamp). F = `min(max(FurthestLight, 반사 capture), LightCullingMaxDistance) + 10`이고 `FurthestLight`는 하한 1000 cm에서 시작해 광원마다 view 공간 `z + 반경`의 최대다(UE `LightGridInjection.cpp:1147, 1431–1434, 1726–1730` — 하한 덕분에 F > N이라 퇴화가 없다, 교차 검증 반영). 반사 capture는 RS7, 상한은 UE `HALF_WORLD_MAX/5`와 같은 값의 CVar `render.light_culling_max_distance`. 마지막 단의 먼 깊이는 2,000,000, 첫 단은 near다(`Sh/Private/LightGridInjection.usf:91–113`).
- **셀 bounds.** 타일 네 모서리를 최소·최대 깊이에서 `clipToView`로 되돌려 view 공간 AABB(xy)와 z 범위(UE `ComputeCellBounds`, :153–207). HZB 좁힘은 RS4다.
- **판정**(UE `OverlapsLight`, :252–333): 구 vs AABB(`거리² < R²`), spot은 추가로 원뿔 분리 평면 근사(`IsAabbOutsideInfiniteAcuteConeApprox`, :239–250 — `tan(outer)`, 각이 π/2.001 이상이면 0 = 판정 없음, `LightGridInjection.cpp:616–623`). CPU 참조는 같은 식의 C++ 함수다(시험: GPU 셀 목록 ⊇ CPU 판정 — float 경계 차이를 위해 CPU 쪽은 반경을 ε만큼 줄여 판정한다).
- **목록 생성**(8.1절 — UE 연결 목록 대신 두 단계, 같은 효과): CS1 셀마다 개수(`R32Uint` 셀 개수 버퍼, atomic 없음 — 셀당 스레드 하나가 광원을 순회), CS2 prefix sum(다단계 — 그룹 합 → 그룹 합의 합 → 더하기, 셀 수 상한 없음: 4K·64 px·32단이 65,280이라 한 그룹 가정은 8K나 32 px에서 깨진다), CS3 셀마다 시작 위치에 index를 쓴다. 셀 머리 = (시작, 개수) `R32Uint` 2칸, index 목록 `R32Uint`. 목록 용량은 `texelBufferElements` 이하이고 넘치면 넘친 셀에 넘침 표지(개수 최상위 bit)와 계측, 셰이더는 그 셀에서 가시 local 전체를 순회한다(보수 대체 — 8.1절). 넘침은 view마다 처음 한 번 Info로 알린다(GLES는 texel buffer 최소 크기가 작아 흔하다 — 성능 절벽 진단). 셀 index = `(z·SizeY + y)·SizeX + x`(UE `LightGridCommon.ush:51`).
- **빈 grid.** 가시 local이 0이면 CS를 건너뛰고 1×1×1 내장 빈 grid를 묶는다(17절 RS1 (b)). directional만 있는 장면이 그렇다.
- **설정의 호스트 연결(RS-T6 후속)**: `render.light_grid.*`·`render.light_culling_max_distance`(와 기존 `render.depth_prepass`, RS7d4의 `render.dbuffer`, RS8의 `render.msaa_count`, HO2의 `render.deferred.support_primitive_alpha_holdout`)는 등록만 되고 호스트(Sandbox ScreenRenderer)는 기본값을 쓴다 — 렌더러를 만드는 스레드에 CVar 스냅샷 바인딩이 없어 읽으면 Fatal이다(self-test에서 확인). 바인딩이 있는 자리(엔진 시작 설정 읽기)에서 `LightGridSettingsFromCVars`·`DepthPrepassSetting`·`DBufferDecalsSetting`·`MsaaCountSetting`·`SupportPrimitiveAlphaHoldoutSetting`을 읽어 넘기는 일을 RS-T6으로 둔다. **개정 647: [53.1절](53-FollowupStages/53.01-FU1-HostSettings.ko.md) FU1이 이 일과 다른 장이 RS-T6으로 미룬 CVar를 모두 끝냈다.**
- **RS1c 구현 나눔.** c1 CPU(이 절의 식 — `Renderer/LightGrid.h`: Z 분포·셀 크기·셀 bounds·판정·GPU 광원 데이터 묶기·CPU 참조 grid, view 결과에 담기) → c2 셰이더·GPU pass(CS 셋과 다단계 prefix, 빈 grid, 넘침 Info) → c3 self-test(GPU readback ⊇ CPU 참조, 넘침 수).
- **설정**(Boot CVar — UE r.Forward.*): `render.light_grid.pixel_size`(8–256, 기본 64 — UE와 달리 2의 거듭제곱이 아니어도 된다: 셰이더는 shift 대신 나눗셈), `render.light_grid.size_z`(2–256, 기본 32), `render.light_grid.max_lights_per_cell`(1–1024, 기본 32 — UE `r.Forward.MaxCulledLightsPerCell`: 목록 용량 = 셀 수 × 이 값, 장치 `texelBufferElements`로 줄인다), `render.light_culling_max_distance`(cm, 기본 209,715.2 = UE `UE_OLD_HALF_WORLD_MAX/5`).
- **판정용 광원 데이터**(UE `LightViewSpacePositionAndRadius`·`LightViewSpaceDirAndPreprocAngle`): local마다 float4 둘 — (view 공간 위치, 반경), (view 공간 원뿔 축 = −direction, `tan(outer)` 또는 0). 셀 목록의 index는 local 목록 안 번호(0부터)이고 셰이더는 `(directionalCount + index)·6`에서 광원 데이터를 읽는다.
- **CPU 참조 여유**(리뷰 반영): GPU float와 CPU double의 경계 차이를 덮도록 참조 판정은 상대 여유 `ε = 2⁻¹⁶·max(|광원 위치|, 반경, |셀 중심| + |셀 반 크기|)`만큼 엄격하다 — 구 반경을 ε 줄이고, 원뿔은 `dot(D, N) > dot(e, |N|) − ε`면 밖이다. 그래서 GPU 목록 ⊇ CPU 참조가 성립한다.
- **먼 평면 하한**: near가 커서 F ≤ N + 1이면 F = N + `LightGridFurthestLightMinimum`으로 둔다(UE는 같은 가정을 두지만 막지 않는다 — Z 분포 퇴화 방지).
- **장치 상한**: 목록 용량과 셀 수 버퍼는 장치 `texelBufferElements` 안이어야 한다 — RendererGpu가 Open에서 렌더러에 장치 값을 넘긴다(c2).
- **RS1c2 구현 세부.**
  - **grid 버퍼 하나**(R32Uint): 앞 `2·셀 수`는 셀 머리 (시작, 개수 | 넘침 bit 31), 뒤는 index 목록이다. 머리와 목록을 합쳐 base pass 버퍼 view 이름 slot 넷(`MaxPipelineNamedSlots` — 장면 자원 둘 + 광원 데이터 + grid)에 맞춘다. 목록 용량 = `min(셀 수 × maxLightsPerCell, texelBufferElements − 2·셀 수)`. `3·셀 수`(셀당 최소 1)가 상한을 넘으면 pixel size를 두 배씩 올려 맞추고 렌더러마다 Warning 한 번이다.
  - **셰이더 타입 넷**(`/Engine/Private/Lighting/LightGrid.rsf`): `LightGridCountCompute`(셀당 스레드, 그룹 64), `LightGridScanGroupCompute`·`LightGridScanAddCompute`(그룹 128 — GLES `computeGroupInvocations` 최소 128; 단계마다 그룹 안 배타 prefix와 그룹 합 → 위 단계에서 같은 일 → 위에서부터 그룹 합을 더함, 그룹이 하나가 될 때까지), `LightGridWriteCompute`(셀당 스레드 — 다시 판정해 시작 위치부터 쓴다. 시작 + 개수 > 용량이면 넘침 bit만 쓰고 목록은 쓰지 않는다 — 시작이 단조라 그 뒤 셀도 넘친다).
  - **root 상수**: `LightGridConstants`(grid 크기·pixel, Z params·near, 투영 계수, local 수·용량·셀 수), `LightGridScanConstants`(원소 수·단계).
  - **GPU 셀 bounds**는 축마다 투영 계수 넷으로 한다: x = ndc·(z·a + b) + (z·c + d), a = P23/P00, b = P33/P00, c = −P20/P00, d = −P30/P00(행 벡터 viewToClip — y는 P11·P21·P31). off-center·jitter(RS6)·직교 이동 항까지 CPU 참조의 clipToView와 float 오차 안에서 같다(투영에 x·y 섞임 항 P10·P01·P03·P13이 없다는 전제 — 리뷰 반영). 셀 중심이 원뿔 축 위면(`length² ≤ ε`) 겹친다고 본다(NaN 비교에 기대지 않는다).
  - **머리 개수**는 쓰기 CS가 실제로 쓴 수다(개수 CS와 쓰기 CS의 판정이 컴파일 차이로 하나라도 어긋나도 목록 끝 쓰레기 index를 읽지 않는다 — 리뷰 반영). 시작은 개수 CS의 prefix 그대로라 어긋나면 셀 사이에 빈 칸이 남을 뿐이다(self-test는 시작 = 앞 셀 시작 + 머리 개수로 어긋남을 잡는다).
  - **local 광원 수 상한**: 광원 데이터(×6)·판정 데이터(×2) typed buffer가 장치 상한 안이고 셀 × local 합이 2³² 미만이 되게 local 목록 뒤를 자른다(`ViewLightGrid::droppedLocal`, 렌더러마다 Warning 한 번 — UE NumIndexableLights 경고와 같은 성격).
  - **RS1d 계약**: local 수 0이면 셰이딩은 grid를 읽지 않는다(빈 grid는 원소 둘). 셀 좌표는 pixel size 나눗셈(shift 아님)이다. base pass 버퍼 view 이름 slot은 넷을 다 쓴다(장면 자원 둘 + 광원 데이터 + grid) — RS3 그림자·RS7 반사 자원은 slot 상한 확장(`MaxPipelineNamedSlots`) 또는 자원 묶음과 함께 들인다.
  - **넘침 진단**: 실행 중 Warning은 53.4절(FU4)이다. self-test는 grid를 readback해 넘침 bit를 센다.
  - **광원 0개 view**: CS를 건너뛰고 grid는 1×1×1(머리 0, 0)로 올린다.
  - **장치 상한**: `RendererLaneScenes::Record`가 장치 `texelBufferElements`를 렌더러에 넘긴다(그 전·시험은 `RendererDesc::maxLightGridEntries`, 최소 보장 65,536).
  - **출력**: `RendererSceneOutput::lightData`·`lightGrid`(그래프 버퍼) — RS1d base pass가 묶고 self-test가 export해 읽는다.
- **셀 bounds 계산**은 view 행렬로 한다: 깊이 z의 device z = `(0, 0, z, 1)·viewToClip`의 z/w, 모서리 = `(ndc.x, ndc.y, deviceZ, 1)·clipToView`의 xy/w(UE `ConvertToDeviceZ`·`ClipToView`와 같은 뜻 — 원근·직교 모두). 타일 ndc 크기 = `(2, −2)·pixelSize/renderSize`, 시작 (−1, 1).

### 24.5 DefaultLit 셰이딩(RS1d)

- **지원 shading model.** `RendererSupportedShadingModels`에 DefaultLit을 더한다(Unlit·DefaultLit). 엔진 기본 머티리얼은 그대로 Unlit이다(21.4절 — RS2에서 DefaultLit).
- **표면 → 조명 입력**(UE `GBuffer` 규칙): `DiffuseColor = BaseColor·(1 − Metallic)`, `SpecularColor = lerp(0.08·Specular, BaseColor, Metallic)`, Roughness, 법선(머티리얼 출력 — tangent 공간이면 tangentToWorld).
- **BxDF**(UE `DefaultLitBxDF`, `Sh/Private/ShadingModels.ush:212–293`, `BRDF.ush`):
  - 확산 `Lambert = DiffuseColor/π`(Burley·rough diffuse는 UE 기본 꺼짐 — `RenderUtils.cpp:2147–2151`).
  - 반사 `a = Roughness²`, `a2 = Roughness⁴`, `D_GGX = a2/(π·((NoH·a2 − NoH)·NoH + 1)²)`, `Vis_SmithJointApprox = 0.5/(NoL(NoV(1−a)+a) + NoV(NoL(1−a)+a))`, `F_Schlick = saturate(50·Spec.g)·Fc + (1 − Fc)·Spec`, `Fc = (1−VoH)⁵`, `NoV = saturate(|NoV| + 1e-5)`.
  - 구 광원: `SphereSinAlpha = saturate(R·InvDist·(1 − Roughness²))`, `SphereMaxNoH`(BRDF.ush:63–137), `EnergyNormalization`(ShadingModels.ush:122–161), 확산 수평선 wrap(`CapsuleLight.ush:74–104`). sourceRadius 0이면 점 광원과 같다.
  - 에너지 보존 항(`USE_ENERGY_CONSERVATION`)은 UE 기본 꺼짐 — RS1도 끈다(설정이 생기면 그때).
- **감쇠**(UE `DeferredLightingCommon.ush:260`, `CapsuleLightIntegrate.ush:55–70`, `DynamicLightingCommon.ush:20–66`):
  - 역제곱: `mask = (saturate(1 − (d²·invR²)²))²`, `falloff = 1/(d² + 1)`(d cm).
  - 지수: `pow(1 − saturate(|ToLight·invR|²), exponent)`, falloff 1.
  - spot: `(saturate((dot(L, direction) − cosOuter)·invCosConeDiff))²`. L은 **표면에서 광원으로** 가는 단위 벡터, direction은 desc 값(광원이 비추는 방향의 반대 — UE 저장값 `-GetDirection()`)이다. UE는 `SpotAttenuation(L, -Direction, …)` 안에서 다시 `-SpotDirection`을 써서 결국 `dot(L, Direction)`이다(교차 검증 반영 — 시험이 원뿔 안·밖 한 점씩 본다).
- **양면 머티리얼**은 뒷면에서 법선을 뒤집는다(UE `TwoSidedSign` — 문맥 `twoSidedSign`).
- **합**: `color = emissive + Σ_directional + Σ_local(grid 셀)`, 광원마다 `Diffuse·diffuseScale + Specular·specularScale`에 `color·mask`를 곱하고 lighting channel 마스크(기본 채널 0)를 본다. sky light 확산은 `SH(N)·skyLightColor·DiffuseColor`이고 RS1은 SH 0이라 0이다(24.2절). UE sky light는 기본 `SLS_CapturedScene`이라 레벨 로드 때 capture해 실제 UE 장면에는 거의 늘 값이 있다 — RS1e 기준 영상은 UE보다 그늘이 어둡고 RS7에서 바뀐다. 결과 × pre-exposure.
- **그림자**는 RS3이다(그림자 항 1).
- **RS1d 구현 세부.**
  - **자원**: 장면 공유 자원 구조체 `ForwardLightResources`(멤버 `lightData` Buffer<float4>, `lightGrid` Buffer<uint>)를 `MeshPassParameters::forwardLight`로 넣는다(HLSL `forwardLight_lightData`·`forwardLight_lightGrid`, 버퍼 view 이름 slot 2·3). base pass만 view마다 파라미터 사본에 그 view의 광원 데이터·grid view를 넣는다(depth·velocity는 쓰지 않는다 — 자리 없는 항목).
  - **View 상수**(`ViewConstants` 끝): `forwardLightCounts`(directional 수, local 수, grid pixel size, 예약), `lightGridSize`(x, y, z, 예약), `lightGridZParams`(b, o, s, 예약). 셀 좌표 = ((svPosition.xy − viewRectMin) / pixel size, view z의 단), 셀 index = UE `ComputeLightGridCellIndex`.
  - **셰이딩**(`/Engine/Private/Lighting/ForwardLighting.rsh`): UE `DefaultLitBxDF`·`SpecularGGX`·`EnergyNormalization`·`New_a2`·`SphereMaxNoH`(Newton 한 번)·`SphereHorizonCosWrap`(Hermite)·`GetCapsule`(DistBiasSqr 1)·`GetLocalLightAttenuation`·`RadialAttenuation`·`SpotAttenuation`을 그대로 옮긴다. 기존 엔진 셰이더 항을 쓴다: `DistributionGgx`(α = roughness², UE `D_GGX(a2)`와 같은 식), `VisibilitySmithJointGgxApprox`(UE `Vis_SmithJointApprox`와 같은 식), Schlick은 UE `F_Schlick`(F90 = saturate(50·F0.g)). roughness 하한 0.02(UE `View.MinRoughness` 기본 — `MinimumGgxRoughness`). 에너지 보존 항은 UE 기본처럼 끈다. directional은 ToLight = direction(단위, falloff 1), local은 ToLight = 광원 − 표면.
  - **입력**: 법선 = `pixelNormal`(정규화 world — 양면 부호는 머티리얼 쪽 MSR21), V = `cameraVector`(표면 → 카메라), 위치 = `translatedWorldPosition`, DiffuseColor·SpecularColor = UE ComputeF0(`MakeShadingParameters`와 같은 식). shading model이 DefaultLit인 픽셀만 조명하고 Unlit은 emissive만이다(픽셀마다 고르는 머티리얼은 `surface.shadingModel`).
  - **lighting channel**: 프리미티브 채널은 아직 없어 채널 0으로 본다 — 광원 채널 bit 0이 없으면 건너뛴다(프리미티브 채널은 GPU Scene 항목이 생길 때).
  - **넘친 셀**은 가시 local 전체를 순회한다(8.1절). local 수 0이면 grid를 읽지 않는다.
  - **slice 인자**: 셀 단 = `arg > 0 ? log2(arg)·s : 0`(arg = z·b + o — near + 9.5 cm 앞은 0 이하라 NaN의 max·uint 변환이 SPIR-V·GLSL에서 정의되지 않는다, 리뷰 반영 — CPU `LightGridSliceFromDepth`와 같다).
  - **검증**: renderer self-test 5부 — TestContent `M_LitConstant`(DefaultLit, 상수 baseColor·roughness·metallic·specular) 메시를 directional·point·spot 광원 장면에서 그려 CPU 참조 조명(같은 식의 C++ — Sandbox)과 채널 ±2/255·2% 안에서 대조한다. 장면에 near 바로 뒤 plane(0단 경로)·soft source 반경 광원을 두고, depth prepass를 끈 실행은 셀당 목록 1로 넘친 셀을 만들어 같은 색인지 본다. CPU 참조는 닫힌 꼴(roughness 1·수직 입사: 확산 DiffuseColor/π, 반사 F0/(4π))로 따로 확인한다(리뷰 반영).

### 24.6 시험과 확인(RS1 전체)

- 단위 시험: 단위 변환 표(지수 falloff ×1 포함)·온도 색(1000·3200·6500·15000 K, UE 작업 색공간 값), Z 분포 왕복과 퇴화 입력(광원이 카메라 뒤·near 안에만, F가 N 부근), 셀 bounds, 판정(구·원뿔 경계 안팎, 90°에 가까운 원뿔, 마지막 단 너머 광원), spot 원뿔 부호(안·밖 한 점씩), directional 5개 이상의 결정적 순서·Warning, 장면 광원 표 적용 순서, 가시 목록, 송신 누적·세기만 바꾼 광원의 id 유지(가짜 자원), lighting channel 마스크.
- Sandbox `--renderer-self-test` 5부: 광원 장면(directional 하나, point·spot 몇 개, DefaultLit 상수 머티리얼 plane·cube — TestContent 시험 머티리얼 `M_LitConstant`)을 그려 장면 색을 CPU 참조(같은 BxDF·감쇠 C++)와 대조(허용 오차 — 반정밀 장면 색), directional source angle 하이라이트(기본 0.5357°)도 CPU 참조에 넣는다. light grid readback ⊇ CPU 판정, 넘침(작은 용량 CVar로 강제) 수 정확과 넘침 셀의 장면 색이 넘침 없는 경우와 같음, 원점에서 먼 광원(translated world 정밀도), 양면 머티리얼 뒷면 조명, 분할 화면 view별 grid, 가시 local 0이면 grid pass 없음. 장치 6개, GLES는 Windows 쿠킹에 형식이 없어 NOT RUN(17절 (d) GLES texel buffer 대조는 GLES 쿠킹이 생길 때).
- RS1e: Sandbox 맵에 directional·point·spot과 DefaultLit 머티리얼을 둔 장면의 world screen 기준 영상을 갱신한다(사람 확인). 구현: 기본 맵 cube 슬롯 0을 `M_LitConstant`로 덮고(바닥은 엔진 기본 Unlit 격자 그대로), 광원 액터 셋을 기본 세기로 둔다 — `DirectionalLight`(액터 기본 pitch −46°에 스폰 yaw 25° — 스폰 transform은 UE처럼 루트 상대 회전과 합쳐진다), `PointLight`(300, −150, 80), `SpotLight`(250, 150, 150 → cube). 기준 영상 `Programs/Sandbox/TestContent/Reference/WorldScene.png`는 D3D12 캡처로 다시 만들고 D3D11·Vulkan은 D3D12와 대조한다(엔진 호스트 world screen 시험).
