# 렌더러(Renderer) 설계 — 26. RS3 설계(그림자)

[목차](README.ko.md)

## 26. RS3 설계 — 그림자

17절 RS3 행(CSM·spot atlas·point 6면·PCF·caster 판정 V5)의 구현 설계다. 9장의 결정(screen shadow mask 없음 — 조명 함수가 atlas를 직접 표본, atlas 하나, point 6면 각각 그리기, 그림자 depth 보통 Z·`D16Unorm`)을 구현 단위로 내린다. UE 근거는 5.8 로컬 클론이다(약어 `DLC` = `Engine/Source/Runtime/Engine/Private/Components/DirectionalLightComponent.cpp`, `SS` = `Engine/Source/Runtime/Renderer/Private/ShadowSetup.cpp`, `SR` = `…/ShadowRendering.cpp`, `SDR` = `…/ShadowDepthRendering.cpp`, `SDVS`·`SDPS` = `Engine/Shaders/Private/ShadowDepthVertexShader.usf`·`ShadowDepthPixelShader.usf`, `SFC` = `Engine/Shaders/Private/ShadowFilteringCommon.ush`). 교차 검증(중요 5·중간 9) 반영본이다.

### 26.1 나눔

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| RS3a | 광원 그림자 데이터(`RenderLightDesc` 그림자 칸·컴포넌트 연결), 그림자 광원 선택(directional 하나·local 상한·가시 광원만), CPU 그림자 설정(CSM 분할·단 구·texel snap·subject 깊이 범위, spot·point 투영, 해상도·fade), atlas 배치(border·강등·생략 계수), caster 판정(그림자 view마다 — V5) | CPU 단위 시험(26.8절 RS3a 목록) |
| RS3b | 그림자 depth pass: atlas, 엔진 타입 `ShadowDepthPositionNormalVertex`·`ShadowDepthLinearPixel`, 머티리얼 pass 타입 `ShadowDepthVertex`·`ShadowDepthPixel`(WPO·마스크), UE 식 bias·선형 깊이·근평면 pancaking, 타일마다 viewport | 타입 등록·거르기·컴파일 시험, renderer self-test 통과 유지 |
| RS3c | 그림자 표본: `ForwardLightResources`에 atlas·그림자 view 버퍼, 광원 데이터 7번째 float4, `DirectLighting.rsh` 그림자 항(단 선택·전환·마지막 단 fade, spot·point 투영, UE manual PCF — Gather + 전이), 두 경로 공용, SRV 예산 표 갱신 | 셰이더 컴파일 시험, CPU PCF 참조 함수 단위 시험, 기존 TestContent 쿠킹(SRV 예산) |
| RS3d | self-test: 장면 E에 caster를 더해 그림자 픽셀을 CPU 참조와 대조, 두 경로 대조, 분할 화면 두 view, atlas overflow 장면 | 장치 8개(GLES는 쿠킹 형식 없음 NOT RUN) |

### 26.2 광원 그림자 데이터와 선택(RS3a)

- `RenderLightDesc`에 칸을 더한다(UE 컴포넌트 값 그대로):
  - `castShadows`(UE `CastShadows && CastDynamicShadows` — 정적 그림자는 bake 단계), `shadowBias`·`shadowSlopeBias`(기본 0.5 — `GetUserShadowBias`·`GetUserShadowSlopeBias`), `shadowResolutionScale`, `shadowSharpen`.
  - directional만: `dynamicShadowDistance`(UE `DynamicShadowDistanceMovableLight` 기본 40000 — Movable는 `IsPrecomputedLightingValid`가 늘 참이라 컴포넌트 값 그대로, `LightSceneInfo.cpp:267–270`), `dynamicShadowCascades`(4), `cascadeDistributionExponent`(3), `cascadeTransitionFraction`, `shadowCascadeBiasDistribution`(UE 기본 1 — `DLC:1036`. 컴포넌트에 없으므로 `DirectionalLightComponent`에 더한다 — 엔진 런타임 컴포넌트 카탈로그 몫, 새 필드 `ids add --field`). `shadowDistanceFadeoutFraction`은 동적→정적 그림자 fade(UE `DistanceFadeMAD` — `DLC:510–531`, 기준 거리 max(CSM 거리, FarShadowDistance 300000))라 bake 단계에서 쓴다 — RS3은 읽지 않는다.
- `RenderLightReader`가 채우고 `ValidateDesc`가 값 범위(UE ClampMin·Max)를 검사한다. 이동성(UE `ComputeWholeSceneDynamicShadowRadius` — `DLC:198–208`): Static 광원은 동적 그림자가 없고(`castShadows` 거짓), Stationary directional은 `DynamicShadowDistanceStationaryLight`(기본 0 — CSM 없음), Movable은 Movable 거리다.
- **그림자 광원 선택**(교차 검증 반영): 가시 광원(`GatherViewLights` — light grid와 같은 view 가시 집합)만 그림자를 갖는다.
  - directional은 장면 광원 표 전체(view의 directional 상한 4와 무관)에서 그림자를 켠 것 하나만(Rocks 결정 — UE Deferred는 광원마다 CSM, forward만 하나): `forwardShadingPriority` 큰 것 → 밝기(색 휘도) 큰 것 → id 작은 것. 나머지 그림자 directional은 그림자 없이 그리고 Warning 한 번.
  - local은 `render.shadow.max_local_lights`(기본 64) 상한 — 넘으면 화면 반지름 작은 것부터 그림자 없이(계수·Warning 한 번).

### 26.3 CPU 그림자 설정(RS3a — `Renderer/ShadowSetup.h`)

- **CSM은 view마다**(UE `SS:5700–5770` view 루프의 `GetViewDependentWholeSceneProjectedShadowInitializer`), **local은 view들이 공유**하고 해상도는 view들 중 최댓값(UE `SS:4300–4344`).
- **CSM 분할**(UE `GetSplitDistance` — `DLC:786–818`): 단 수 n = min(`dynamicShadowCascades`, `render.shadow.csm.max_cascades` 기본 4), 거리 d = `dynamicShadowDistance` × clamp(`render.shadow.distance_scale`, 0, 2). 분할 k = near + A(k)·(d − near), A(k) = Σ_{i<k} e^i / Σ_{i<n} e^i, near는 view near.
- **전환·마지막 단 fade**(UE `GetShadowSplitBounds` — `DLC:944–967`): FadeExtension = (far − near) × `cascadeTransitionFraction` × clamp(`render.shadow.csm.transition_scale` 기본 1, 0, 2). 마지막 단이 아니면 far += FadeExtension, 마지막 단이면 FadePlane = far − FadeExtension(그 구간에서 그림자가 1로 사라진다). 단마다 (splitNear, splitFar, fadePlane, fadeLength)을 둔다.
- **단 경계 구**(UE `GetShadowSplitBoundsDepthRange` 원근 분기): 단 frustum 꼭짓점 8개(view x·y 축·tan 반화각·비대칭 계수 `M[2][0]`·`M[2][1]`), 중심 z = clamp(far − ((near대각² − far대각²)/(2·길이) + 길이/2), near, far), 반지름 = 꼭짓점까지 최대 거리를 정수로 올림(UE `CeilToFloat` — `DLC:485`, 최소 1). 직교 view는 CSM 없음(UE는 π/4 근사로 만든다 — `DLC:850–851`. Rocks는 후속, 그림자 없음 + Warning 한 번).
- **광원 투영과 subject 깊이 범위**(UE `SS:1052–1131`): directional 단은 광원 방향 직교 투영, 폭 2R. subject 깊이 범위 = [중심 z − r, 중심 z + r], r = max(R, 5000 cm)(UE `DepthRangeClamp`). caster 판정만 광원 쪽으로 무한히 늘린다(UE `MinLightW = min(−HALF_WORLD_MAX, −R)` — `DLC:499–503`). 범위 앞 caster는 VS가 근평면에 붙인다(pancaking — 26.6절). texel snap: 중심을 [−1, 1] 투영 공간에서 4 texel 단위(2·4/해상도)로 내린다(UE `SS:1084–1095`).
- **spot**(UE `SpotLightSceneProxy.cpp:86–105`): 원근(화각 = 바깥 원뿔 × 2), 원뿔 경계 구(중심 z, R)로 near = max(중심 z − R, 0.1), far = min(중심 z + R, 감쇠 반경)(UE MaxSubjectZ = min(·, MaxDistanceToCastInLightW = Radius) — `SS:1071`). **point**: 면 6개 순서 −X, +X, −Y, +Y, −Z, +Z(UE `CubeDirections` — `SS:1145–1153`), near 1·far 감쇠 반경(UE `FReversedZPerspectiveMatrix(π/4, 1, 1, 1, Radius)`). Rocks는 2D 타일이라 타일 border가 같은 투영의 바깥을 담아 guard band가 된다(화각을 따로 넓히지 않는다 — 26.4절·구현 세부).
- **해상도**(UE `SS:276–298, 3387–3405, 4310–4453`): CSM 단 = `render.shadow.csm.resolution`(기본 2048 — `r.Shadow.MaxCSMResolution`) − 2·border(`shadowResolutionScale`을 곱하지 않는다 — UE와 같다). local = `GetEffectiveScreenRadius`(spot은 원뿔 끝 내접 구, point는 반경 구) × `render.shadow.texels_per_pixel_point`(1.27324)(spot은 `render.shadow.texels_per_pixel_spot` 2 × 1.27324), 배율이 1보다 크면 상한 clamp 전에, 아니면 뒤에 곱하고(UE `ClampShadowResolution`), max(값, `render.shadow.min_resolution` 32)가 상한 `render.shadow.max_resolution`(2048) − 2·border 이상이면 그 상한, 아니면 그 값 이하의 가장 큰 2의 거듭제곱 − 2·border(UE `SS:4456–4457` — 해상도 변화가 늘 두 배·반이라 배치·필터가 안정된다). 화면 반지름의 투영 배율은 view 투영 M[0][0]·M[1][1]이고 직교 view는 1이다(UE `ProjectionScale`).
- **해상도 fade**(UE `CalculateShadowFadeAlpha` — `SS:534–560, 4353`): fade는 배율·상한을 거친 해상도로 계산하고(UE `r.Shadow.DoesFadeUseResolutionScale` 기본 1), fade 해상도 `render.shadow.fade_resolution` 64·min 32 사이에서 그림자 세기를 줄이고 alpha ≤ 1/256이면 그림자를 만들지 않는다(생략 계수에 넣지 않는다 — 의도된 fade). 그림자 view 데이터에 fade alpha를 둔다. UE는 view마다 alpha를 두지만 Rocks는 공유 local 그림자에 하나(최대 화면 반지름 기준)다 — 분할 화면의 먼 view도 같은 세기다(단순화, RS-T8).
- **bias**(UE `UpdateShaderDepthBias` — `SR:1957–2055`, CVar 기본값):

  | 종류 | depthBias | slope |
  |---|---|---|
  | CSM | `csm_depth_bias`(10)/(maxZ − minZ)를 world texel(R/해상도) 쪽으로 `shadowCascadeBiasDistribution`만큼 보간 × userBias | `csm_slope_scale_depth_bias`(3) × userSlopeBias |
  | spot | `spot_depth_bias`(3) × 512/((maxZ − minZ)·해상도) × 2 × userBias, 0.1 상한 | `spot_slope_scale_depth_bias`(3) × userSlopeBias |
  | point 면 | spot 식(Rocks는 6면을 spot처럼 원근 + 선형 깊이로 그린다 — UE point는 reversed-Z cube라 상수 단위 0.02가 다르다) | spot과 같다 |

  최종 = max(depthBias, 0), slope 몫 = max(depthBias × slope, 0), 최대 slope = `render.shadow.max_slope_scale_depth_bias`(UE `r.Shadow.MaxSlopeScaleDepthBias` 기본값 — 구현 세부에 적는다). 설정 이름은 `render.shadow.*`(CVar 시스템, 호스트 연결은 RS-T6).

- **구현 세부(RS3a 1차 — `Renderer/ShadowSetup.h`)**: 투영은 광원 기저(axisZ = 빛이 나아가는 방향, axisY = 광원 tangent, axisX = Y × Z)와 원점으로 둔다. 행렬(`TranslatedWorldToShadowClip` — view 카메라 기준 translated, 행 벡터)은 **타일 전체**(안쪽 + border)에 그리는 clip이고 xy에 inner/tile 배율을 곱해 안쪽이 ±inner/tile에 온다 — border texel은 같은 투영의 바깥 깊이를 담아 PCF가 이웃 타일을 읽지 않고 point 면에서는 이것이 guard band다(화각을 따로 넓히지 않는다). directional clip z = (axisZ 거리 + D)/(2D), local은 보통 Z 원근(w = axisZ 거리)이고 저장 선형 깊이는 `ShadowLinearDepth`다. point 면 위 축: ±X·±Y 면은 +Z, ±Z 면은 +X. `RenderLightDesc::castShadows` 기본은 거짓이다(컴포넌트 읽기가 채운다 — 손으로 만든 desc·기존 시험 장면은 그림자가 없다). atlas 강등 대상은 목록 뒤(낮은 우선)의 살아 있는 그림자 하나씩이다.

### 26.4 atlas 배치(RS3a)

- **장면마다 atlas 하나**(`AddScenePasses` 호출 하나 — 그 장면의 모든 view CSM과 공유 local). 크기는 그 프레임 요청 넓이를 담는 2의 거듭제곱 정사각(최소 1024) — 상한 `render.shadow.atlas_max_size`(기본 8192, GLES 장치 4096, 장치 텍스처 한도로 clamp). 형식 `D16Unorm`(설정 `render.shadow.atlas_32bit`면 `D32Float`). 그래프 일시 텍스처라 풀이 재사용한다.
- **border**: 모든 타일 둘레 4 texel(UE `SHADOW_BORDER` — `SS:877`), 투영은 안쪽 해상도에 맞추고 표본 uv는 안쪽 사각형으로 clamp한다. point 면은 화각을 border만큼 넓혀(guard band) 면 경계에서 PCF가 이웃 면 대신 자기 타일의 넓힌 영역을 읽는다.
- 배치 순서(우선순위): view 0의 CSM 단(가까운 단 먼저) → 다음 view의 CSM → local(화면 반지름 큰 것 먼저, 같으면 id). 줄 단위 선반(shelf) 배치, 큰 것부터(결정적).
- 자리가 없으면 내릴 수 있는 그림자 가운데 가장 낮은 우선의 해상도를 반으로 내려 다시 시도하고(min 32까지), 모두 최소면 가장 낮은 우선 그림자를 그림자 없이 그린다. 내린 그림자의 bias·snap은 `ApplyShadowResolution`으로 새 해상도에 맞춰 다시 계산한다. 통계 demoted는 내린 그림자 수(point 광원은 하나, 생략된 것 제외)다. 정렬은 비교 정렬(결정적 — 같으면 목록 순서)이다. 강등 수·생략 수를 프레임 통계(`RenderViewResult`)와 Warning(상태가 바뀔 때 한 번)으로 낸다(9.2절 — 조용히 빠뜨리지 않는다). point 6면은 같은 해상도로 함께 배치한다(하나라도 안 되면 6면 함께 강등·생략).

### 26.5 caster 판정(RS3a — V5)

- 인스턴스 플래그는 월드 쪽 `RenderSceneSubsystem`이 인스턴스 추가 때 컴포넌트에서 채운다: `CastShadow` = `castShadow` ∧ `castDynamicShadow`(UE `FPrimitiveSceneProxy` 동적 그림자 — 메시 컴포넌트 기본 참, UE `UMeshComponent`), `Movable` = 이동성 Movable, `Visible`은 늘 켠다. 플래그를 바꾸는 setter는 render state를 다시 만들어(제거 + 추가 — UE `MarkRenderStateDirty`) 새 플래그가 간다.
- **섹션의 그림자(개정 926).** 쿠킹한 섹션의 `castShadow`(UE `FStaticMeshSection::bCastShadow`·`FSkelMeshRenderSection::bCastShadow`, 기본 참)는 `RenderMeshSection::castShadow`로 온다. 물체가 그림자를 드리우고 섹션도 켜져 있어야 그 섹션이 드리운다(UE `MeshBatch.CastShadow = bCastShadow && Section.bCastShadow`). 화면에는 그대로 보인다. 메시의 값이라 인스턴스 갱신이 바꾸지 않고, LOD 목록(55.6절)은 LOD마다 자기 메시의 값을 쓴다.
  - 보통 메시: 끈 섹션은 `ShadowDepth`·`ShadowMaterial` 항목이 없다. 그림자 atlas, 가상 그림자, voxel 태양 그림자, 물체별 그림자가 모두 이 항목을 쓰므로 함께 빠진다. 물체별 반투명 그림자(52.12절)는 `Translucent` 항목을 쓰므로 묶을 때 거른다(UE `TranslucentLighting.cpp:682`).
  - Polyte: 섹션 상태 표의 bit와 후보의 bit로 거른다(Polyte 6.3절). 광선: 구획의 `RayGeometryCastShadow`를 끈다(RayScene 4.11절).
  - 어느 LOD에도 드리우는 섹션이 없으면 물체가 그림자를 드리우지 않는 것과 같다(UE `StaticMeshSceneProxy.cpp:427`, `SkeletalMeshSceneProxy.cpp:315`): `RenderScene::Flags`가 `RenderInstanceCastShadow`와 `RenderInstanceCastVolumetricTranslucentShadow`를 뺀 값을 준다. 그래서 거리장 그림자와 contact shadow도 드리우지 않는다. 드리우는 섹션이 하나라도 있으면 거리장과 contact shadow는 물체 전체의 값을 쓴다(UE와 같다. 거리장은 섹션을 나누지 않는다).
  - 메시 입자는 Plume이 섹션의 값을 묶음마다 넣는다(53.13절).
- 그림자 view마다 판정이다. caster는 `RenderInstanceCastShadow`·`RenderInstanceVisible` 인스턴스이고 그 후보 행 목록은 프레임마다 한 번 모은다. point 광원은 반경 구로 한 번 거른 집합을 면 여섯이 같이 쓴다. **RS-T8(후속)**: 공간 색인 컬링 — 메인 view 가시성은 `FlatBoundsSet`(UE 기본 `PrimitiveBounds` 평면 전수 판정의 자리, `r.Visibility.FrustumCull.UseOctree` 기본 false — 22.6절 RA5의 "측정 뒤"를 여기서 끝낸다), 그림자 caster 수집(UE `GatherShadowPrimitives`의 `PrimitiveOctree` 순회)과 광원–인스턴스 상호작용(UE `LightSceneInfo.cpp`·`RendererScene.cpp`의 광원 bounds 검색)은 `LooseOctree`다(지금은 그림자 view × 후보 행 — 100만 인스턴스 규모에 필요, 2026-12-12 사용자 확인: 계획 순서대로), view별 fade alpha.
- directional 단: 단 구를 광원 쪽으로 무한히 늘린 원기둥(sweep)과 인스턴스 bounds 구의 교차. spot: 원뿔 frustum, point: 반경 구 → 면 frustum으로 다시 거른다.
- **받는 곳으로 좁히기(개정 938).** directional 단의 타일은 단 구를 덮는 정사각형이라, 카메라가 보지 않는 곳까지 넓게 담는다. 그래서 단이 덮는 카메라 절두체 구간을 광원 쪽으로 늘린 볼록 영역과도 겹쳐야 caster다(UE `ComputeShadowCullingVolume`, `DirectionalLightComponent.cpp:108`, `ShadowBoundsAccurate`). 인스턴스 묶음의 chunk와 지형도 같은 판정을 쓴다.
  - 영역은 빛이 나가는 절두체 면과, 빛 방향으로 늘린 윤곽선 면이다(`SetCascadeReceiverPlanes`). 구름이나 대기가 마지막 단을 읽으면 그 단의 구간은 카메라 near부터다.
  - 필터가 읽는 이웃 texel까지 `ShadowBorder`만큼 넓게 남긴다. UE에는 없는 여유다.
  - 빛과 거의 나란한 모서리(각의 sin이 1e-5 이하)로는 면을 만들지 않는다(개정 941). 카메라가 수평이고 해가 수직이면 절두체의 세로 모서리가 빛과 나란하고, 그 외적은 반올림 오차뿐이라 면이 아무 방향이나 본다. 따로 만든 계산에서 꼭짓점 좌표마다 ±1e-9 cm의 오차를 넣으면 cascade 4,000개 가운데 2,638개에서 카메라가 보는 곳이 최대 382 m 잘렸고, 문턱을 두면 하나도 잘리지 않았다. 오차를 넣지 않으면 위아래 꼭짓점의 x와 y가 정확히 같아 문제가 드러나지 않으므로 시험도 같은 오차를 넣는다. 면을 빼면 판정이 느슨해질 뿐이다.
  - `render.shadow.csm_caching`을 켠 단은 좁히지 않는다. 저장한 그림자를 카메라가 조금 돈 뒤에도 다시 쓰기 때문이다.
  - 이종 볼륨의 그림자 맵도 단의 view로 볼륨을 고르므로 함께 좁혀진다. 빛을 받는 곳이 카메라 안인 것은 같다. 물체별 그림자와 voxel 태양 그림자는 그대로다.
- **작은 물체 빼기(개정 940).** 경계 구 반지름이 `render.shadow.caster_radius_threshold` × 카메라까지의 거리 × `lodDistanceFactor` 이하인 물체는 그림자를 드리우지 않는다(UE `r.Shadow.RadiusThreshold`, `ShadowSetup.cpp:2138`·`:2358`). 기본은 0.01이고 0이면 빼지 않는다. 품질 묶음의 값은 등급 0부터 0.06, 0.05, 0.04, 0.01, 0이다(UE와 같다).
  - 단 그림자는 자기 view로, local 그림자는 묶음의 view 가운데 하나라도 크게 보이면 남긴다. 직교 view는 거리로 작아지지 않으므로 빼지 않는다. UE는 직교도 뺀다.
  - 캐시하는 정적 몫은 빼지 않는다. 카메라가 다가간 뒤에도 저장한 깊이를 다시 쓰기 때문이다(UE `SDCM_StaticPrimitivesOnly`). 정적 물체가 잠깐 움직임 몫에 있는 동안(LOD가 바뀌는 중이거나 GPU 행을 기다리는 중)에도 빼지 않는다(`ShadowCasterSizeThreshold`, 개정 941). 빼면 정적 몫으로 옮길 때 그림자가 생겼다 사라진다.
  - 인스턴스 묶음은 chunk마다 본다. 가장 큰 인스턴스가 chunk에서 카메라에 가장 가까운 자리에 있다고 보고, 그래도 작으면 chunk를 뺀다. 문턱에 걸친 chunk에는 작은 인스턴스가 남는다. **보통 메시는 UE와 일부러 다르다.** UE의 보통 메시는 ISM 컴포넌트 전체의 경계 하나로 판정하므로(`ShadowSetup.cpp:2138`·`:2358`) 넓은 숲은 거의 빠지지 않는다. Nanite만 GPU에서 인스턴스마다 뺀다(`NANITE_VIEW_MIN_SCREEN_RADIUS_CULL`, `:2631`). Rocks는 둘 다 chunk마다 빼서 먼 나무의 작은 그림자를 줄인다. 데모의 활공 140–190초에서 문턱 0과 0.01의 화면은 차이가 없었다.
  - 물체별 그림자, voxel 태양 그림자, 입자, 지형은 빼지 않는다. 가상 그림자도 빼지 않는다. UE도 캐시를 쓰는 가상 그림자에서는 빼지 않는다.
- 결과는 그림자 view마다 위치+법선 묶음과 머티리얼 shadow depth 묶음이다. 머티리얼 그림자 셰이더 선택 조건은 UE와 같다(`SDR:2190–2193` — 위치를 바꾸는 머티리얼 `MaterialModifiesMeshPosition` = WPO·PDO(`HLSLMaterialTranslator.cpp:1730`, displacement·first person 출력은 traits에 아직 없다) 또는 모든 화소를 쓰지 않는 머티리얼 = 마스크 — 머티리얼 세션 확인 반영, 개정 66). 그림자 depth 값에 PDO는 적용하지 않는다(UE `ShadowDepthPixelShader.usf`도 적용하지 않는다 — 카메라 기준 PDO는 광원 view에 뜻이 없다).
- CPU 참조 시험: 무작위 인스턴스·광원에서 판정 결과 ⊇ 볼륨-구 엄격 교차(빠진 caster 0).

- **구현 세부(RS3a 2차)**: `MeshPass`에 `ShadowDepth`(4)·`ShadowMaterial`(5)를 더하고(MeshPassCount 6) 장면 그리기 항목 키는 Draw section마다 그림자 키 하나를 늘 만든다(머티리얼 그림자 판정 `ShadowDepthMaterialNeeded` = WPO ∨ 마스크 — 플래그와 무관해 키 캐시가 플래그 변경에 다시 만들 필요가 없다). caster 판정이 `RenderInstanceCastShadow`·`RenderInstanceVisible` 행만 넣는다. `Renderer::ApplyFrame`이 view 결과 뒤에 장면 그림자 프레임(`Renderer::Shadows()` — `ShadowFrame`: 우선순위 순 그림자 view, 그림자 view별 묶음 범위, atlas 통계, directional·local 계수)을 만든다(`RendererShadows.cpp`). 그림자 묶음의 인스턴스 번호도 `InstanceIndices` 안이다. 설정은 `RendererDesc::shadows`(`ShadowSettings`), 생략·강등·계수는 값이 바뀔 때 Warning 한 번이다. atlas 한 변의 장치 한도 clamp는 RS3b(GPU 쪽)다.

### 26.6 그림자 depth pass(RS3b)

- **그래프 위치**: 장면마다 view pass들 앞에 그림자 pass 하나다(base pass·Deferred 조명보다 앞 — 의존만 맞으면 된다). atlas는 그 pass가 지운다(1.0).
- **엔진 타입**: `ShadowDepthPositionOnlyVertex`·`ShadowDepthLinearPixel`(구현 세부(RS3b) — UE는 위치 + 법선 stream과 directional VS 깊이·null PS, Rocks 1차는 위치 전용 + 모든 종류 PS `SV_Depth`).
- **머티리얼 pass 타입**: `ShadowDepthVertex`(WPO)·`ShadowDepthPixel`(마스크 clip, spot·point면 선형 깊이도) — `renderPaths` 0, 거르기 = 지원 머티리얼 ∧ (WPO 또는 마스크)(엔진 기본 머티리얼은 늘).
- **깊이 식**(UE `SDVS:97–139`): NoL = |광원 z축·법선|, slope = clamp(√(1 − NoL²)/NoL, 0, maxSlope), bias = 상수 + slope·slopeBias. directional: VS가 선형 정규화 깊이 + bias를 쓰고 근평면 앞 정점은 근평면에 붙인다(pancaking — UE `bClampToNearPlane`, 깊이 clamp 능력과 무관). spot: PS가 `saturate((z − minZ)/(maxZ − minZ) + bias)`. point 면은 bias 없이 선형 깊이를 쓰고 bias는 투영 때 수신 쪽에 건다(UE와 같다 — 32.7.6절 정정, 개정 198). 비교는 `LessEqual`·clear 1(9.2절 — UE 저장값과 같은 near 0 선형 깊이).
- **상수**: 그림자 view 상수 블록 `ShadowDepthConstants`(translatedWorldToShadowClip·광원 z축·(bias, slopeBias, maxSlope, invMaxSubjectDepth)·(minZ, pancake 여부))를 그림자 view마다 하나.

- **구현 세부(RS3b)**:
  - 엔진 타입은 `ShadowDepthPositionOnlyVertex`·`ShadowDepthLinearPixel`(위 `PositionNormal` 이름을 바꿈 — 위치 전용 정점 입력, VS·PS 모두 정점 입력 축 메시 pass 타입, velocity와 같다)이고 원문은 `/Engine/Private/Shadow/ShadowDepthPositionOnly.rsf`, 머티리얼 타입 원문은 `/Engine/Private/Shadow/ShadowDepthMaterial.rsf`, 공통 식은 `Shadow/ShadowDepthCommon.rsh`다. **slope bias의 법선은 PS가 화면 미분으로 구한 면 법선**이다(정점 법선을 읽으려면 위치 전용이 아닌 엔진 정점 입력 조합이 필요하다 — UE는 PositionAndNormalOnly 정점 법선. 평면에서 같고 곡면에서 면 단위로 다르다). 모든 종류가 PS에서 `SV_Depth` = saturate(선형 깊이 + bias + slope·slopeBias)를 쓰고, 머티리얼 PS는 VS 위치 varying으로 같은 값을 계산한다.
  - 그림자 view 상수는 공유 상수 slot `ShadowDepth`(`ShadowDepthConstants` — 타일 clip 행렬, 광원 축과 directional 표지, (bias, slope bias, slope 상한), local (near, 1/(far − near)))이고 그림자 view마다 블록 하나(장면 버퍼 `shadowConstants`)다. 메시 pass 파라미터 넷 + ShadowDepth가 그림자 타입의 레이아웃이다.
  - 머티리얼 묶음 판정(`MaterialBundlePasses`)은 그림자 머티리얼 타입 둘도 요구한다(WPO·마스크·엔진 기본). 머티리얼 GPU 자원에 `shadow` pass 셰이더를 연다.
  - **성능 편차(리뷰 반영)**: directional도 PS `SV_Depth`라 early-Z·HiZ가 없다(UE는 VS 깊이·null PS). MR1 측정 항목이고, **RS-T9(후속)**: 위치 + 법선 엔진 정점 입력 조합을 만들어 directional을 UE처럼 VS 깊이로 되돌린다.
  - 머티리얼 그림자 pass의 머티리얼 문맥(View 상수)은 view 0이다 — 카메라 거리 WPO·Fresnel 마스크·화면 디더가 그림자에서 view 0 기준으로 평가된다(UE는 그림자 depth view를 따로 만든다 — RS-T9, 개정 650에서 그림자 view마다 View 상수를 둔다: 53.3절).
  - 그림자 타입이 생겨 모든 쿠킹을 다시 해야 하고(묶음 판정이 요구한다), 마스크·WPO 머티리얼마다 셰이더 job이 둘 는다(셰이더 컴파일 시간 측정 대상).
  - 그래프: 장면 그림자는 render pass 하나다(UE atlas 렌더처럼 한 번 열고 그리기마다 타일 viewport·scissor와 그 그림자 view의 상수 묶음을 붙인다 — `DrawBatch` viewport·scissor·bindings 칸). 그 pass가 atlas를 1로 지운다. view 0 View 블록은 그림자 pass가 채우면 view 루프가 다시 Commit하지 않는다.
  - atlas 배치 상한은 min(`atlasMaxSize`, 장치 `textureSize2D`)다(`Renderer::SetShadowAtlasDeviceLimit` — 렌더 lane이 장치 값을 넘긴다, 넘치면 낮은 우선부터 강등). 그래도 넘는 결과(설정 오류)는 그림자 없이 Error 한 번이다.
  - 그림자가 없을 때 `shadowAtlas`는 비어 있다 — RS3c가 표본할 때 1×1 clear-1 대체 텍스처를 묶는다. D32Float atlas 설정(`render.shadow.atlas_32bit`)은 후속이다. 그림자 pass의 View 상수는 view 0이고 행렬도 view 0 카메라 기준 translated world다. atlas가 장치 2D 텍스처 한도(`textureSize2D`)를 넘으면 그림자 없이 Error 한 번이다. `RendererSceneOutput::shadowAtlas`로 내보낸다(장면의 view들이 같다). cull은 caster 묶음의 cull 그대로다(광원 기저가 카메라와 같은 손잡이 — X × Y = Z).

### 26.7 그림자 표본(RS3c)

- **자원**(교차 검증 반영): `ForwardLightResources`에 `shadowAtlas`(그래프 텍스처 SRV `Texture2D<float>`, 점 표본 Gather — 비교 샘플러가 아니다)와 `shadowData`(typed `Buffer<float4>`)를 더한다. 이 구조체는 `MeshPassParameters`·`DeferredLightingParameters`가 같이 쓰므로 두 바인딩 이름 표(`MeshPassBindingNames`·`DeferredLightingBindingNames`)에 shadowData slot을 더한다. 7.4절 SRV 예산 표를 +2(atlas·shadowData)로 고치고 머티리얼 텍스처 상한이 줄어든 형식에서 기존 TestContent가 쿠킹되는지 본다.
- **광원 데이터**: `ForwardLightFloat4Count` 6 → 7(C++ `LightGrid.h`·셰이더 상수 함께). 7번째 float4 = (첫 그림자 view 번호, 그림자 view 수(0이면 그림자 없음), fade alpha, sharpen).
- **그림자 view 데이터**(그림자 view마다 float4 6): translatedWorldToShadow 행렬 4행(타일 clip — 26.3절 구현 세부), atlas 사상 = (타일 크기/atlas 크기, 타일 왼쪽 위/atlas 크기)로 uv = 타일 왼쪽 위 + (clip.xy·(0.5, −0.5) + 0.5)·타일 크기(타일 clip에 inner/tile을 다시 곱하지 않는다), 표본 uv는 안쪽 사각형(± border)으로 clamp, (bias 관련, invMaxSubjectDepth, transitionScale, 해상도). CSM 단은 여기에 (splitNear, splitFar, fadePlane, fadeLength)을 더한다(단 전용 float4 하나 — 단은 float4 7).
- **그림자 항**(`ForwardLightContribution`이 곱한다 — UE `GetDynamicLightingSplit` SurfaceShadow): directional은 view 깊이로 단을 고르고 전환 구간은 다음 단과 선형 보간, 마지막 단은 FadePlane부터 1로 fade. spot은 원근 투영, point는 주축으로 면 선택. **PCF는 UE manual PCF**(`SFC:160–176, 353–363`): 원시 깊이 Gather + 부드러운 전이 `saturate((stored − receiver)·transitionScale + 1)`, 커널은 `render.shadow.quality`(UE `r.ShadowQuality` 기본 5 → Manual5x5PCF 6×6 texel, 3 → Manual3x3PCF 4×4 texel). transitionScale은 UE `ComputeTransitionSize`(`r.Shadow.TransitionScale` 60, CSM은 depth bias·texel 크기). `shadowSharpen`은 UE 투영 식대로 적용한다.
- **CPU 참조**(`Renderer/ShadowReference.h` — 시험용): 같은 투영·PCF 식.

- **구현 세부(RS3c)**:
  - 그림자 view 데이터는 별도 버퍼가 아니라 **view 광원 데이터 버퍼 뒤에 붙는다**(버퍼 view 이름 slot 상한 4와 SRV 예산을 늘리지 않는다). 렌더러가 그림자 프레임을 만든 뒤 view마다 그 view 광원들이 쓰는 그림자 view 데이터(그 view 카메라 기준 행렬)를 `forwardLightData` 뒤에 쓰고, 광원 칸 6 = (첫 데이터의 float4 위치, 그림자 view 수, fade alpha, sharpen 배율 = UE ShadowSharpen·7 + 1)이다(`ForwardLightFloat4Count` 7). 광원 데이터가 장치 typed buffer 상한을 넘으면 그 광원은 그림자 없이 그린다(값이 바뀔 때 Warning).
  - 그림자 view 데이터는 view당 float4 9(`ShadowViewFloat4Count`): 행렬 4행, uv 사상, 안쪽 clamp 사각형, (directional 표지, near, 1/(far − near), 전이 배율), 단 분할, (atlas 한 변, 역수, 0, 0) — atlas 크기를 셰이더가 `GetDimensions`로 묻지 않는다(GLES 결합 샘플러 계획이 같은 텍스처의 Gather·크기 조회를 함께 못 만든다). 배치되지 않은 그림자 view는 전이 배율 0이라 가시도 1이다.
  - PCF는 UE Manual5x5PCF 하나(Gather 아홉 + `HorizontalPCF5x2`)다. 품질 설정(`render.shadow.quality`)은 53.3절이다(개정 650). 전이 배율은 UE `ComputeTransitionSize`의 역수(`ShadowTransitionScale` — CSM은 CSMDepthBias/(2·깊이 범위)×world texel×userBias, local은 2·userBias/60, 최소 1e-5)다. sharpen 뒤 해상도 fade다(UE ShadowProjectionPixelShader 순서).
  - `ForwardLightResources::shadowAtlas`(그래프 텍스처 SRV `Texture2D<float>` — 짝 샘플러로 Gather)이고 그림자가 없으면 1×1 clear-1 대체 atlas다(모든 표본이 빛). Forward+ base pass와 Deferred 조명이 같은 `DirectLighting.rsh` 그림자 항을 쓴다.
  - CPU PCF 참조 함수는 두지 않는다 — RS3d가 표면 → 광원 ray 가림 참조와 반그림자 밖 픽셀을 대조한다.
- **RS3c 리뷰 반영(개정 69)**:
  - 그림자 view 하나의 값은 UE `ShadowProjectionPixelShader` 순서로 만든다: 수신자 깊이를 0.99999로 자른다(clear 1로 남은 atlas 영역은 늘 빛) → PCF → sharpen(`saturate((s − 0.5)·k + 0.5)`) → 과블러 보정 제곱(`ApplyPCFOverBlurCorrection` — `CORRECT_SHADOW_PCF_BLUR`는 일반 경로에서 늘 켜짐) → 해상도 fade. CSM 전환은 두 단을 각각 이 순서로 끝낸 뒤 섞는다(UE는 단마다 투영해 `BlendFactor`로 mask에 섞는다).
  - Deferred 조명은 UE Deferred 수신자 bias를 쓴다: 전이 배율 × lerp(z, 1, NoL), z = 1 − clamp(수신자 bias, 0, 1)이고 수신자 bias는 directional `render.shadow.csm_receiver_bias`(UE `r.Shadow.CSMReceiverBias` 0.9), spot `render.shadow.spot_receiver_bias`(UE `r.Shadow.SpotLightReceiverBias` 0.5), point는 그 그림자 view의 slope bias다(UE `GetShaderReceiverDepthBias`). Forward+는 쓰지 않는다(UE `!FORWARD_SHADING`과 같다). z는 그림자 view 데이터 칸 8의 z다.
  - atlas와 대체 atlas는 점 표본·Clamp 샘플러로 묶는다(UE `TStaticSamplerState<SF_Point, AM_Clamp>`). Gather는 필터를 무시하고, GLES 깊이 형식은 비교 없이 선형 필터면 불완전 텍스처다.
  - 배치되지 않은 그림자 view도 단 분할 칸(7)은 채우고 전이 배율 0으로 가시도 1(그림자 없음)이다 — 빠진 단 때문에 단 선택이 다음 단으로 넘어가지 않는다.
  - 그림자 local 후보는 view light grid에 실린 local(`localCount`까지)만이다(잘린 광원은 그림자 데이터를 읽지 않는다).
  - 숨은 caster: 메시 컴포넌트가 숨었어도 `castHiddenShadow` ∧ caster면 장면에 넣고 `Visible` 없이 `CastShadow`만 준다(UE `ShouldComponentAddToScene`). caster 판정은 `Visible`을 보지 않는다. 그리는 pass(깊이·base·velocity)는 `Visible`만 본다.
  - **RS-T10**: `castShadowAsTwoSided`(그림자 pass cull 끔)·`castInsetShadow`·`selfShadowOnly` 인스턴스 플래그는 53.3절이다(개정 650).

### 26.8 시험

- **RS3a(CPU 단위)**: UE 분할 식 값(Movable 기본 — 4단·exponent 3·40000), 전환·FadePlane, 단 구가 단 frustum 꼭짓점을 담음, subject 범위 ±max(R, 5000), 4 texel snap(카메라 sub-texel 이동에 투영 불변), 해상도 식(2의 거듭제곱·border·배율 앞뒤), 해상도 fade·생략, directional 선택 규칙(priority → 밝기 → id), local 상한·Warning, 분할 화면 두 view의 CSM 배치·우선순위, atlas 겹침 없음·border, 강등·overflow 계수, point 6면 함께 배치, caster ⊇ CPU 참조, 머티리얼 shadow 판정(WPO·마스크, PDO 제외).
- **RS3c**: CPU PCF 참조 단위 시험(평평한 caster 위 전이 값), 타일 가장자리 표본이 이웃 타일을 읽지 않음(안쪽 clamp), point 면 경계 연속.
- **RS3d(self-test)**: 장면 E에 caster(cube)를 광원과 벽 사이에 더해 그림자 영역을 만든다. 픽셀마다 CPU ray(표면 → 광원)가 caster에 가리면 그림자, 아니면 빛 — PCF 반그림자 폭 안 픽셀은 뺀다. 두 경로 대조(25.5절 허용 오차), 두 view가 각자 CSM(분할 화면 viewRect offset의 GPU 확인은 RS-T7), 근평면 pancaking(광원 쪽 먼 caster가 그림자를 만듦), atlas overflow(작은 atlas 실행 — 강등 경로, 생략 경로와 Warning은 CPU 단위 시험 `RendererShadows_AtlasDropsLowestPriorityAndWarnsOnce`), 해상도 fade.
- **구현 세부(RS3d — `MaterialSceneSelfTest.cpp` 장면 E)**:
  - 장면 E 인스턴스는 모두 `CastShadow`이고 광원 0–3(directional·역제곱 point·spot·지수 point)이 `castShadows`다(채널 1 point는 그대로). 역제곱 point는 cube 그림자가 화면 안 벽에 떨어지고 cube 뒤에 가리지 않는 자리(250, 0, −120 — 그림자가 cube 위 벽)로 옮기고 감쇠 반경을 800 cm로 늘린다(벽의 그림자 자리에서 기여가 덮임 기준을 넘게). 렌더러 그림자 설정은 시험용이다: CSM 1024, local 상한 1024, fade 해상도 2048(local은 **해상도 fade alpha < 1** — fade 경로), local texel 배율(UE TexelsPerPixel) 2배(256 픽셀 장면에서 local 그림자가 대조할 만한 해상도). 장면을 두 번 그리는 실행 가운데 depth prepass 실행은 atlas 상한 4096(강등 없음 — 그림자 덮임 확인), prepass 없는 실행은 2048(두 view CSM 여덟만으로 넘쳐 **강등이 늘 일어남** — atlas overflow 경로, 생략 없이 모두 배치)이고 대조 기준은 같다.
  - pancaking caster: 벽 위 한 점에서 directional 쪽으로 6000 cm 떨어진 cube(80 cm — 카메라 뒤라 화면에 안 보임)다. 단 깊이 범위 ±max(R, 5000) 밖이라 깊이 0으로 눌려도 벽에 그림자를 만들어야 한다.
  - CPU 참조: 픽셀 표면 점에서 광원마다 ray(directional은 광원 방향 무한, local은 광원 위치까지 — 시작은 법선·ray 쪽으로 0.5 cm 띄움)가 장면 E 인스턴스(양면)에 가리면 그 광원 기여 × (1 − fade alpha), 아니면 기여 그대로다(그림자 값 0이 sharpen·제곱 뒤에도 0 — fade alpha는 렌더러 그림자 프레임의 그 광원 값). 반그림자 픽셀은 뺀다: (가) 화면 가림 경계(그 광원 기여가 있는 이웃 두 픽셀의 가림이 다름)마다 그 픽셀의 r을 픽셀 수(r ÷ 그 깊이 정면 픽셀 크기 2·깊이/(M00·폭) — 비스듬한 면에서는 보수적)로 바꾼 원 안의 기여 픽셀, (나) 표면 접평면에서 반경 r/cos(π/8)의 여덟 점이 중심과 가림이 다른 픽셀(화면 밖·가려진 경계 — 점 사이 호로 경계가 빠지지 않게)이다. 장면 조건: 한면 plane caster는 광원 쪽이 앞면이다(CPU 가림은 양면 교차, GPU 그림자 depth는 section cull). r = 6 × 그 그림자의 world texel ÷ max(n·L, 0.25)(수신면 기울기 — cascade는 2·halfWidth/inner — 픽셀 view 깊이의 단, 전환 구간이면 다음 단과 큰 값, 경로마다 그 view의 CSM(Forward+ view 0, Deferred view 1 — 반그림자 표지도 경로마다), local은 2·거리/(cot 반화각·inner)의 광원 면 최소 inner) + 1 cm.
  - 대조는 지금 장면 E 대조와 같다(Forward+·Deferred 각자 참조 — 각자 반그림자 표지, 두 경로 차이는 두 표지 모두 밖, 허용 오차 그대로). 인스턴스별 대조 수와 그림자 덮임은 Forward+ 대조 픽셀로 센다(작은 atlas 실행은 cube를 비추는 local 그림자가 64 타일까지 강등되어 cube 대조 수를 요구하지 않는다). spot 세기는 4배(36만·36만·48만)다 — 그림자를 빼먹으면 허용 오차를 넘게. 덮임으로 세는 픽셀은 그 광원 그림자를 빼먹었을 때의 차이(기여 × fade)가 어느 채널에서 허용 오차의 2배를 넘는 곳이다(덮임 확인 = "그림자를 빼먹으면 불일치"). 두 view의 광원 데이터는 CPU로도 본다: directional 그림자 칸이 그 view의 cascade 데이터(`PackShadowViewData` 그대로)를 가리키고 local 칸은 두 view가 같다. 작은 atlas 실행은 강등이 64 타일까지 내려간 그림자(Deferred view CSM 등)의 반그림자가 넓어 그 경로 대조 픽셀이 적다 — 강등 경로의 확인은 배치·통계와 남는 픽셀 대조다. 그림자 덮임 확인: 광원 0–2마다 가린 대조 픽셀이 100 넘게 있고, pancaking cube가 가린 대조 픽셀도 100 넘게 있다(작은 atlas 실행은 강등된 local을 빼고 directional·pancaking만 — view 0 CSM은 강등되지 않는다).
  - 분할 화면(같은 버퍼 다른 viewRect)의 GPU 확인은 RS-T7(view rect offset)과 같이 한다 — 여기서는 두 view가 각자 CSM을 갖고 각자 표본하는 것을 본다.
- 직교 깊이 clamp: 셰이더 pancaking이 기본이라 backend 대체가 없다 — 지원표에 "셰이더 clamp(UE와 같다)"로 적는다(17절 RS3 (d)).

### 26.9 남는 것

- far cascade·거리장 그림자·직교 view CSM·정적 그림자(bake — `shadowDistanceFadeoutFraction` 포함)·투명 그림자·point 한 번 그리기(viewport index — 결정 RN10)·그림자 캐시(UE `r.Shadow.CacheWholeSceneShadows`)·여러 directional CSM은 후속이다.
