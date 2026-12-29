# Ignis — 11. 런타임 계약

[목차](README.ko.md)

## 11. 런타임 계약

이 장은 구운 결과를 게임과 에디터가 어떻게 적재하고, 렌더러가 무엇을 받는지 정한다. 렌더러 쪽 구현은 RS7e(Renderer 30장 표)이고, 이 장이 RS7e의 선행 스펙이다. 셰이더 식은 9장의 UE 디코딩 그대로다.

### 11.1 나눔

| 쪽 | 하는 일 |
| --- | --- |
| `StaticLighting` 모듈(Runtime) | `LevelLightingData` 타입·적재·검색, 인스턴스·광원 연결, 유효성 판정, 볼륨 라이트맵 CPU 짝(표본·합치기 자료) |
| 렌더러(RS7e) | 정책 선택, `PrecomputedLighting` 그리기별 바인딩, base pass 표본, GBufferE, 볼륨 라이트맵 GPU 자원·합치기, 광원 렌더 규칙, 배율 |
| Ignis(Developer) | 결과를 만든다. 런타임에는 없다(1.1절 6) |

### 11.2 적재와 연결

- `LevelAsset.lightingData`(Soft 참조, 9.6절)는 게임 레벨 로더가 레벨과 함께 읽는다. Level을 편입하면 `StaticLightingWorld`가 World별 등록부(`LevelLightingRegistry`, World subsystem)에 그 Level의 데이터를 올리고, 해제하면 내린다. 상주가 아니면(편집 열기) 요청해 준비되면 올린다. Level 인스턴스로 편입한 Level은 그 인스턴스를 가진 Level(1차는 주 Level)의 데이터를 쓴다(9.6절). 통로·규칙은 14.6.6–14.6.8절.
- **인스턴스 연결**: 렌더 proxy를 만들 때 컴포넌트의 굽기 키(9.6절)와 LOD로 등록부를 찾는다(LOD를 공유하는 메시는 LOD 0 항목). 찾으면 그 항목(atlas·scale·bias·상수)을 proxy의 정적 조명 자료로 둔다. UE `UStaticMeshComponent::GetMeshMapBuildData`와 같은 자리다. 컴포넌트에 새 저장 필드는 없다(키는 Entity Guid와 경로로 만든다).
- **셀의 몫**: 쿠킹한 스트리밍 레벨은 주 본문과 셀이 저마다 `LightingPart`를 가지고 편입한다(14.17.6절). 컴포넌트의 자료는 그 컴포넌트가 든 Level의 몫, 주 Level, 셀이 아닌 나머지 순서로 찾는다. 셀의 광원 항목은 늘 주 Level의 것이다. 볼륨은 셀의 몫에 있으면 그것이고, 없으면 주 Level의 것이다(14.17.7절).
- **광원 연결**: 광원 proxy를 만들 때 같은 방식으로 광원 표(그림자 채널·정적 조명 포함 여부)를 찾는다.
- 데이터가 늦게 적재되거나 다시 게시되면(12.4절) 등록부가 바뀐 Level의 proxy를 다시 만든다(Renderer의 proxy 재생성 경로).
- **미리보기 층**(에디터만): 진행 중 미리보기(12.7절) 동안 Ignis가 등록부에 저장하지 않는 층을 얹는다. 미리보기 항목이 있는 primitive는 그 항목을 쓰고, 굽기가 끝나거나 취소되면 층을 내린다.

### 11.3 유효성

UE 규칙을 그대로 쓴다(`EN/Private/StaticMeshLight.cpp:453–471`, `EN/Private/Components/LightComponent.cpp:1561`, `R/LightSceneInfo.cpp:246–270`).

| 대상 | 유효 조건 | 유효하지 않을 때 |
| --- | --- | --- |
| Static·Stationary 위 primitive | 등록부에 항목이 있음. 에디터에서는 11.3.1절 지문이 같고 관련 Static 광원(9.6절)이 모두 유효함 | "미구움 미리보기": 볼륨 라이트맵이 있으면 그 정책(11.4절), 없으면 정적 조명 없음 |
| `lightmapType` = `ForceVolumetric` | 늘 유효(UE도 추적하지 않음) | — |
| Static 광원 | 광원 표에 항목이 있음(에디터는 지문도 같음) | 동적 광원으로 그린다(직접광·그림자 — UE `ShouldRenderLightViewIndependent`) |
| Stationary 광원 | 광원 표에 항목이 있고 그림자 채널이 있음 | 전체 장면 동적 그림자로 그린다(UE `bCreateShadowToPreviewStaticLight`). 채널 넘침(9.3절)도 같다 |
| 볼륨 라이트맵(Level 몫) | 등록부에 있음. 에디터에서는 포함된 Static 광원이 모두 유효함 | 그 Level 벽돌을 합치지 않는다(9.5.2절). 이동 객체·미구움 primitive는 그 자리에서 정적 조명이 없다 |
| 라이트맵 UV가 없는 Static 메시(IGD13) | 정적 그림자를 드리우면 라이트맵 없는 항목이 있다(9.6절). 유효하면 구운 가림이라 구운 그림자에 이미 들어 있다 | 조명은 어느 쪽이든 볼륨 라이트맵 정책이다. 유효하지 않으면 그림자를 실시간으로 그린다(렌더러 30.6.6절) |

- **Static 광원 편집**: 계획 14.10절 "같은 광원의 같은 항을 이중 가산하지 않는다"를 따른다. UE는 광원 Guid만 바꿔 광원을 동적으로 그리고 primitive 라이트맵은 그대로 두므로(`EN/Private/Components/LightComponent.cpp:1483–1519`) 옛 구운 직접광과 동적 직접광이 겹친다. Ignis는 바뀌거나 지워진 Static 광원을 관련 광원으로 가진 primitive 항목과 그 광원을 포함한 볼륨 라이트맵을 미구움으로 본다(결정 IGD20). 그 광원의 직접광은 동적 광원(위 표)만 낸다. 영향 범위 밖 primitive의 옛 간접광은 남지만 동적 광원이 간접광을 내지 않으므로 겹치지 않는다(stale 표시는 남는다). 새로 더한 Static 광원은 어떤 결과에도 없으므로 동적으로만 그린다. Stationary 광원 편집은 UE와 같다(간접광은 옛 결과, 직접광은 동적 — 항이 달라 겹치지 않는다).
- 미구움 판정은 게임에서도 같다. 쿠킹한 게임에서 항목이 없는 인스턴스는 볼륨 라이트맵을 받는다.
- Strata는 유효하지 않은 primitive·광원 수를 세어 "LIGHTING NEEDS TO BE REBUILT (n unbuilt object(s))"를 viewport에 낸다(12.5절, UE와 같은 문구).

#### 11.3.1 에디터 지문

UE는 편집으로 조명이 무효가 되면 컴포넌트의 `MapBuildDataId`·광원 `LightGuid`를 새 Guid로 바꿔 데이터와의 연결을 끊는다. Rocks는 키를 Entity Guid에서 만들므로 대신 **입력 지문**을 쓴다.

- 인스턴스 표·광원 표 항목마다 굽기 때의 **항목 지문**(64 bit)을 저장한다. UE가 라이트맵을 떼는 값만 넣는다: primitive는 world transform, 메시 모양(원본·빌드 설정·라이트맵 해상도와 채널), 해상도 override, 광원은 UE가 무효로 보는 필드(Stationary의 세기·색과 광원 크기는 뺀다). 정확한 항목은 [14.9.10절](14-Stages/14.9.10-IG4bFingerprints.ko.md)이다(IGD62).
- 머티리얼·그림자 설정·하늘·portal·굽기 볼륨과 답을 바꾸는 설정은 **레벨 지문**에 든다. 다르면 다시 구워야 한다고 알리지만 라이트맵은 계속 그린다(UE도 떼지 않는다).
- 에디터(`ROCKS_WITH_EDITOR_DATA`)는 proxy를 만들 때 현재 지문을 계산해 비교하고, 다르면 미구움으로 본다. 쿠킹한 게임은 비교하지 않는다(편집이 없다).
- 메시 모양은 에디터 패키지에서 읽으므로 비교는 Ignis가 한다. `StaticLightingWorld` 등록부는 에디터 전용 판정 hook(`LightingValidityProvider`)을 두고 편집기 셸이 Ignis의 provider를 건다. 저장된 지문과 관련 광원은 쿠킹한 꼴에 없으므로 provider가 조명 자료의 에디터 패키지에서 읽어 준다(IGD67). 답이 달라지면 등록부가 `ValidityChanged`를 알린다. 렌더러는 transform 갱신에서도 다시 묻는다(14.9.10절 "받는 쪽의 약속"). Tryout은 시작할 때의 답을 끝까지 쓴다(IGD76). hook이 없는 실행(쿠킹한 게임)은 비교하지 않는다.
- 굽기 추출과 판정이 같은 항목 지문 함수를 부르고, 레벨 지문은 추출만 만든다(IGD63).

### 11.4 정책 선택

UE `FBasePassMeshProcessor::GetUniformLightMapPolicyType`(`R/BasePassRendering.cpp:2164–2255`)과 같다. 조명을 받는 머티리얼(unlit 아님)이고 프로젝트가 정적 조명을 허용할 때만 정책이 붙는다.

| 조건 | 정책(UE) |
| --- | --- |
| 라이트맵 있음, HQ 허용, 그림자 mask 있음 | HQ 라이트맵 + 거리장 그림자(`LMP_DISTANCE_FIELD_SHADOWS_AND_HQ_LIGHTMAP`) |
| 라이트맵 있음, HQ 허용 | HQ 라이트맵(`LMP_HQ_LIGHTMAP`) |
| 라이트맵 있음, HQ 불허, LQ 허용 | LQ 라이트맵(`LMP_LQ_LIGHTMAP`). 모바일 경로는 그림자 mask를 같이 쓰는 UE 모바일 정책(`LMP_MOBILE_DISTANCE_FIELD_SHADOWS_AND_LQ_LIGHTMAP`) |
| 라이트맵 없음, 볼륨 라이트맵 있음, (이동 객체·미구움·`ForceVolumetric`) | 볼륨 라이트맵(`LMP_PRECOMPUTED_IRRADIANCE_VOLUME_INDIRECT_LIGHTING`) |
| 그 밖 | 없음(`LMP_NO_LIGHTMAP`) |

- HQ 허용은 TargetProfile(`highQualityLightmaps`, UE `AllowHighQualityLightmaps` — SM5 이상)이 정한다. GLES 프로파일은 LQ다.
- 렌더러 퍼뮤테이션 차원은 지금 {없음, 라이트맵, 프로브}다(Renderer 12.1·14.3절). Renderer 30.6.4절이 {없음, 라이트맵, 볼륨} 셋으로 정했다(RQ-IG2). HQ·LQ와 그림자는 라이트맵 자료의 bit로 가른다.
- UE의 옛 방식 indirect lighting cache(`LMP_CACHED_*`, `VLM_SparseVolumeLightingSamples`)는 두지 않는다. UE 5.8 기본(`VLM_VolumetricLightmap`)만 한다(IGD16).

### 11.5 상수와 자원

- **그리기별 `PrecomputedLighting`**(Renderer 15장, UE `FPrecomputedLightingUniformParameters` — `EN/Public/LightmapUniformShaderParameters.h:16–25`): `StaticShadowMapMasks`, `InvUniformPenumbraSizes`, `LightMapCoordinateScaleBias`, `ShadowMapCoordinateScaleBias`, `LightMapScale[2]`, `LightMapAdd[2]`, `LightmapVTPackedPageTableUniform`(없음 — VT 라이트맵은 범위 밖), `LightmapVTPackedUniform`(없음). 자원: 계수 atlas, 그림자 atlas, 하늘 가림 atlas, AO mask(IG11). 값은 인스턴스 표(9.6절) 그대로다.
- **GPU Scene 칸**: primitive 데이터에 라이트맵 자료 번호(UE `LightmapDataIndex`·`LightmapUVIndex` — `EN/Public/PrimitiveUniformShaderParameters.h:38–40`) 둘을 더하고, 라이트맵 자료 버퍼(UE `FLightmapSceneShaderData`)를 둔다. Renderer GPU Scene 개정 요청(RQ-IG3)이다.
- **볼륨 라이트맵**: GPU Scene의 행 하나(Renderer 30.6.10절 — UE는 View 상수 `VolumetricLightmapWorldToUVScale`·`…Add`·`IndirectionTextureSize`·`BrickSize`·`BrickTexelSize`)와 3D 텍스처 자원(9.5절 층). Level 편입·해제 때 9.5.2절대로 합친다.
- **Stationary 광원**: 광원 상수에 shadow mask 채널(UE `ShadowMapChannelMask`)을 둔다. Deferred는 GBufferE에 mask를 쓰고(Renderer 7장), Forward+는 base pass에서 직접 표본한다.

### 11.6 광원 렌더 규칙과 배율(이중 가산 금지)

- **Static 광원**(유효): 직접광·간접광이 라이트맵에 들어 있다. 동적으로 그리지 않는다. specular가 없다(UE와 같다).
- **Stationary 광원**(유효): 직접광은 동적으로 그리고, 정적 caster 그림자는 mask, 이동 caster 그림자는 동적 그림자다(Renderer 9장). 간접광은 라이트맵에 있다. 동적 그림자 거리 밖은 mask만 쓴다(`shadowDistanceFadeoutFraction`, Renderer 26장).
- **Movable 광원**: 굽기에 들어가지 않는다.
- **Sky light**: Static이면 라이트맵에 들어 있어 실행 중 sky diffuse를 더하지 않는다. Stationary면 HQ 라이트맵에 없고(9.1절) 실행 중 sky light × 하늘 가림(bent normal·가림)으로 더한다. 불투명은 base pass에서 더한다(UE `R/RendererScene.cpp:6868–6884`). Movable sky light는 지금 규칙(RS7a) 그대로다.
- **배율**: view 상수 `precomputedIndirectLightingColorScale` = `indirectLightingColor` × `indirectLightingIntensity`(후처리 설정), `precomputedIndirectSpecularColorScale`도 같은 값이다. 동적 GI(Radia·VoxelConeTracing·RayTraced)가 diffuse GI를 내는 view는 앞의 값을 0, 동적 반사를 내는 view는 뒤의 값을 0으로 둔다. UE와 같이 Static 광원 직접광도 함께 사라진다(`R/SceneRendering.cpp:2049–2067`). 렌더러가 이미 둔 두 배율(Renderer 12.1절)이 이 값이다.
- **이동 수신자와 Stationary 광원 그림자**(계획 14.10절 movable receiver 정책, UE와 같다): 라이트맵이 있고 그림자 mask가 없는 primitive는 Stationary 광원 mask를 0(완전 그림자)으로 본다 — 굽기에서 그 광원에 완전히 가려졌다고 판정된 경우다(`SH/LightmapCommon.ush:255–259`). 라이트맵이 없는 primitive(이동 객체·미구움)는 정적 caster 그림자를 동적 그림자로 받는다(Renderer 9장). 그 primitive의 `singleSampleShadowFromStationaryLights`(이미 있음, UE `bSingleSampleShadowFromStationaryLights`)가 참이면 Stationary directional 광원 가림을 볼륨 라이트맵 `DirectionalLightShadowing`에서 한 점 표본한다(`:272–283`, primitive 플래그 `USE_VOLUMETRIC_LM_SHADOW_SL`). Rocks는 라이트맵이 없는 정적 물체도 그렇게 한다(Renderer 30.6.10절 RL13).
- **AO**: `ambientOcclusionStaticFraction`(UE)은 라이트맵 정책일 때 화면 AO를 정적 조명 몫에 곱하는 비율이다. Renderer RS7c 설정 칸에 더한다(RQ-IG2에 포함).

### 11.7 반사 capture

Rocks는 반사 capture를 실행 중에 찍는다(Renderer 30.3절). 라이트맵이 있으면 capture view의 base pass가 라이트맵을 표본하므로 capture에 정적 조명이 들어간다. UE의 라이트맵-반사 밝기 섞기(`ComputeAverageBrightness`·`ComputeMixingWeight`)는 RS7e가 구현한다(Renderer 30장이 이미 RS7e로 둔 항목). bake 때 capture를 찍어 저장하지 않는다(1.3절).
