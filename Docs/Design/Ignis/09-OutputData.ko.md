# Ignis — 9. 출력 데이터

[목차](README.ko.md)

## 9. 출력 데이터

런타임 데이터 형식은 **UE 5.8과 같다**(결정 IGD4). 렌더러 RS7e가 UE 표본 식(`SH/LightmapCommon.ush`, `SH/VolumetricLightmapShared.ush`)을 그대로 옮길 수 있고, 나중에 UE에서 구운 결과를 교환 묶음으로 가져올 길도 남는다. 형식 정의는 런타임 모듈 `StaticLighting`에 두고, 인코딩은 `IgnisCore`, 디코딩 CPU 짝은 `StaticLighting`에 둔다(13.2절 왕복 시험).

### 9.1 방향성 라이트맵

**texel 값(인코딩 전).** 누적(7.6절)에서 HQ·LQ 각각 다음을 만든다. UE `ConvertToLightSampleHelper`(`LM/Lighting/LightingSystem.cpp:33–61`)와 같다.

- 입력: RGB SH L1 입사 휘도 `sh[c][0..3]`, 법선 방향 입사 조도 `incident[c]`, 법선으로 표본한 SH 값 `shCorrection`.
- `dirLuma[i] = (0.30 sh[R][i] + 0.59 sh[G][i] + 0.11 sh[B][i]) / max(1e-4, shCorrection) / π`
- 계수 0(색): `incident[c] × dirLuma[0]`
- 계수 1(방향): `(−0.325735 dirLuma[1], 0.325735 dirLuma[2], −0.325735 dirLuma[3]) / max(1e-4, dirLuma[0])` — 상수 항은 0.282095로 고정된다.
- HQ와 LQ의 차이: LQ는 Stationary sky light 조명을 포함하고 HQ는 포함하지 않는다(HQ는 런타임 sky light + 하늘 가림을 쓴다 — `LM/Lighting/GatheredLightingSample.h:171–174`).

**양자화.** UE `QuantizeLightSamples`(`LM/Lighting/LightmapData.cpp:98–337`)와 같다.

- 휘도 L = 0.3R + 0.59G + 0.11B, 색 UVW = RGB / L.
- HQ: `LogL = log2(L + 2^-5.75)`, 범위 scale·add는 할당마다 계수·채널별 최소·최대에서 정한다. coef0.rgb = √UVW × 255, coef0.a = LogL × 255, LogL 양자화 나머지는 coef1.a. 방향성은 clamp(L × 100)로 약하게 한다(`:161`).
- LQ: `LogL = log2(L + 2^-8) / 16 + 0.5`, LogRGB, alpha 255. LQ add 최소 1e-2(`:240`).
- 덮음: 덮인 texel 255, 아니면 0(`:264`).

**런타임 디코딩.** `SH/LightmapCommon.ush:78–190` 그대로다(HQ: `L = exp2(LogL × scale + add) − 0.01858136`, 색 = L × max(0, dot(SH, (N.yzx, 1))) × UVW. 비방향 상수 0.6). 할당마다 HQ·LQ 둘의 상수 `ScaleVectors[4]`·`AddVectors[4]`(HQ 0·1, LQ 2·3 — UE `FLightMap2D`, `EN/Private/LightMap.cpp:1689–1697, 3116`)를 인스턴스 표(9.6절)에 저장하고, 적재 때 쓰는 쪽 둘을 그리기 상수 `LightMapScale[2]`·`LightMapAdd[2]`로 고른다. LQ add는 적재 때 0.01 이상으로 맞춘다(`:3218–3219`).

**텍스처.** atlas 한 장 = 너비 X × 높이 2Y의 RGBA8, 위 절반 계수 0, 아래 절반 계수 1(UE `EncodeCoefficientTexture` — `EN/Private/LightMap.cpp:1626–1752`, 크기 `:1892`). HQ·LQ가 각각 한 장이다. 쿠킹은 TargetProfile `lowQualityLightmaps`(UE `r.SupportLowQualityLightmaps`)에 따라 쓰지 않는 쪽을 뺀다(UE `:3072–3079`). 텍스처 LOD 그룹은 `Lightmap`(이미 있음), mip은 Ignis가 만든다(10.4절 — 텍스처 파이프라인의 mip 생성을 쓰지 않음, UE `TMGS_LeaveExistingMips`).

### 9.2 atlas 배치

UE `FLightMapPendingTexture`·`FTextureLayout`(`EN/Private/LightMap.cpp:491, 678–720, 854–937, 2471–2578`)과 같다.

- atlas 크기: X = World `LightBakeSettings.packedLightAndShadowMapTextureSize`(기본 1024, 512–4096의 2의 거듭제곱 — UE `EN/Private/WorldSettings.cpp:138, 890`), Y = X / 2.
- 할당을 texel 수 내림차순으로 넣는다. 4 texel 정렬. 같은 레벨 결과끼리만 같은 atlas에 넣는다. 스트리밍 레벨은 같은 셀의 결과끼리만 넣는다(14.17.3절). UE의 경계 구 반경 제한(`GMaxLightmapRadius` 5000 cm — `EN/Private/LightMap.cpp:889`)은 스트리밍하는 라이트맵에만 걸리고 기본은 꺼져 있어 쓰지 않는다(14.15.9절). 라이트맵과 그림자는 같은 자리를 쓴다.
- padding: 할당마다 테두리 1 texel(크기 −2, 시작 +1). 좌표 scale = 패딩 뺀 크기 / atlas 크기, bias = 시작 / atlas 크기. 한 변이 2 이하인 할당은 테두리가 없다(14.15.9절).
- 인스턴스 메시(IG10)는 인스턴스마다 UV bias를 갖고, 같은 컴포넌트의 인스턴스를 공통 scale·add로 다시 양자화한다(UE `:2208, 2252–2360`).

### 9.3 정적 그림자 mask

**채널 배정.** UE `ReassignStationaryLightChannels`(`EN/Private/Components/LightComponent.cpp:1781–1939`)와 같다.

- 후보: Stationary, world에 영향, 그림자 켬(또는 광원 함수), `castStaticShadows`.
- 두 광원이 서로의 영향 범위에 들면 겹친다. 겹침 수 내림차순, directional 먼저로 정렬하고, 겹친 이미 배정된 광원이 안 쓴 가장 낮은 채널(0–3)을 준다.
- 넘친 광원은 채널 없음이다. 그 광원은 동적 그림자로 그려지고, Warning "Failed to allocate shadowmap channel for stationary light due to overlap — light falls back to dynamic shadows"와 광원 링크를 남긴다(UE `:1929–1934`). 조용히 넘기지 않는다.
- 배정은 굽기 때 확정해 `LevelLightingData` 광원 표에 저장한다. 편집 중 미리보기 채널(UE `PreviewShadowMapChannel`)은 광원을 놓거나 옮길 때 같은 함수로 다시 계산하고, Stationary Light Overlap 보기(12.6절)가 보여 준다.

**값.** 광원 채널마다 signed distance field: 0.5가 그림자 경계, 반그림자 폭으로 정규화한 거리(UE `FSignedDistanceFieldShadowSample` — `EN/Public/ShadowMap.h:16–52`). texel 값 = trunc(x × 255)(`LM/Lighting/LightmapData.cpp:390–412`). 거리 계산은 7.5절.

**텍스처.** 라이트맵과 같은 할당 위치를 쓰는 StaticShadow 텍스처: 채널 하나면 G8, 여럿이면 RGBA8, 압축 없음, sRGB 아님(UE `EN/Private/LightMap.cpp:1589, 1611–1618`). 텍스처 LOD 그룹 `Shadowmap`.

**런타임 디코딩.** `SH/LightmapCommon.ush:230–291`: `bias = −0.5 × invPenumbra + 0.5`, `mask = saturate(df × invPenumbra + bias)`, 결과 `channelMask × mask²`. 결과는 GBufferE(Deferred) 또는 Forward 조명의 정적 그림자 인자로 간다(Renderer 7·8장 — RS7e).

### 9.4 하늘 가림

Stationary sky light가 있으면 texel마다 bent normal과 가림을 굽는다. RGBA8: rgb = n × 0.5 + 0.5, a = √가림(UE `LM/Lighting/LightmapData.cpp:266–274`), 디코딩 `SH/LightmapCommon.ush:198–212`. AO material mask(UE `bUseAmbientOcclusion`)는 후속(IG11)이다.

### 9.5 볼륨 라이트맵

UE Precomputed Volumetric Lightmap과 같은 형식이다(`EN/Public/PrecomputedVolumetricLightmap.h:80–236`).

| 층 | 형식 | 내용 |
| --- | --- | --- |
| 색인 | 3D RGBA8 uint | 셀마다 (벽돌 x, y, z, 하위 벽돌 수) |
| AmbientVector | 3D R11G11B10F | SH 상수 항(색) |
| SHCoefficients0–5 | 3D RGBA8 | 색 채널마다 두 층, ambient로 정규화 × 0.5 + 0.5(UE `LM/Lighting/AdaptiveVolumetricLightmap.cpp:877–946`) |
| SkyBentNormal | 3D RGBA8 | Stationary sky light용 |
| DirectionalLightShadowing | 3D R8 | Stationary directional 광원 가림 |

- 벽돌 4³(패딩 포함 5³), atlas 한 축 최대 256 벽돌, 세분 단계 3, 가장 고운 셀 `volumeLightmapDetailCellSize` 200 cm, 최소 벽돌 오차 0.01(UE `Config/BaseLightmass.ini:91–102`, `WorldSettings.h:159`).
- 범위: `LightBakeImportanceVolume`들의 합(없으면 그림자를 드리우는 기하의 경계를 넓힌 상자 + Warning). 격자는 14.18.3절이 정한다. 세분은 기하 근처에서 일어난다(9.5.1).
- 런타임은 UE처럼 픽셀마다(불투명 이동 객체·투명) 표본한다(`SH/VolumetricLightmapShared.ush:25–134`, `SH/BasePassPixelShader.usf:603–608`).

#### 9.5.1 벽돌 배치

UE 적응 세분을 따른다: 가장 거친 격자에서 시작해 Static 기하·광원 경계와 겹치는(확장 비 0.1–0.25 — `BaseLightmass.ini`) 셀을 세분하고, 세분한 결과가 부모 보간과 차이(오차)가 `minBrickError`보다 작으면 거둔다. 벽 안(기하 내부)에 든 표본점은 무효로 표시하고(7.7절 뒷면 비율) 이웃 유효 값으로 채운다.

#### 9.5.2 레벨 나누기

굽기는 World에 편입된 Level 전부를 한 장면으로 계산하고, 볼륨 라이트맵은 UE와 같이 레벨별로 나눠 저장한다(`ED/Lightmass/ImportVolumetricLightmap.cpp:1300–1370`).

- 가장 고운 단계의 벽돌은 그 벽돌의 세분을 일으킨 기하가 속한 Level에 간다(UE `IntersectingLevelGuid`). 거친 단계 벽돌과 색인 전체는 주 Level(맵 — `LevelAdoptOptions::main`, WorldSettings 2.4절)에 간다. UE persistent Level에 해당하는 것이 Rocks에서는 주 Level이다(Rocks `World::PersistentLevel`은 World가 만드는 패키지 없는 Level이라 결과를 가질 수 없다 — 14.6.8절).
- Level마다 벽돌 atlas는 따로이고 한 축 최대 256 벽돌 규칙도 Level마다 적용한다.
- 쿠킹이 색인에서 벽돌을 되찾으므로(14.17.7절) 다음 둘은 자료의 규칙이다. 벽돌의 번호(atlas를 x, y, z 순으로 편 자리)는 단계 내림차순이고 같은 단계 안에서는 칸 z, y, x 순이다. 벽돌이 있으면 그 자리를 덮는 한 단계 거친 벽돌이 주 Level에 반드시 있다.
- 런타임은 주 Level 데이터를 기준으로 두고, 다른 Level이 편입될 때 그 벽돌을 전역 벽돌 atlas에 더하고 색인을 고친다. 빠질 때 되돌린다(UE `FPrecomputedVolumetricLightmapData::AddToSceneData`·`RemoveFromSceneData`, `R/RendererScene.cpp:3071–3093`). 이 합치기는 런타임 필수 기능이고 렌더 RS7e 범위다(11장).
- 주 Level만 굽고 다른 Level을 나중에 편입하면 그 Level 벽돌이 없으니 색인은 주 Level 값 그대로다(stale 표시는 12.5절).

### 9.6 `LevelLightingData` 에셋

UE `UMapBuildDataRegistry`(`EN/Classes/Engine/MapBuildDataRegistry.h:293–449`, `_BuiltData` 패키지 — `EN/Private/Level.cpp:3960–3967`)에 해당한다.

- **패키지**: 레벨 패키지 `/Game/Maps/Foo`면 `/Game/Maps/Foo_LightingData`. 레벨 에셋(`LevelAsset`)에 `lightingData` 필드(Soft 참조 — 자료가 없거나 손상돼도 레벨 적재는 실패하지 않는다, IGD25)를 더한다(레벨 패키지 문서 개정 — 14.3·14.6.7절).
- **저장할 Level**: 단독 편입한 Level의 결과는 그 Level의 `LevelLightingData`에 둔다. Level 인스턴스(`levelInstanceGuid`가 있는 편입)로 들어온 Level의 결과는 그 인스턴스를 가진 Level(1차는 주 Level)의 `LevelLightingData`에 둔다(볼륨은 인스턴스마다 따로 — 14.6.3절 `VolumeLightmapEntry`, UE는 소유 Level 볼륨에 합침 — IGD27). 같은 레벨 본문이 인스턴스마다 다른 조명을 받기 때문이다(UE `ULevelInstanceSubsystem::GetOwningLevel` — `EN/Private/StaticLightingBuildContext.cpp:270–293`).
- **내용**:
  - 머리: 형식 판, `BakeScene` revision, 입력 지문(12.5절), 설정 snapshot, 백엔드·판·seed, checksum, 품질 등급.
  - 라이트맵 atlas: 별도 `Texture2D` 패키지들(HQ·LQ 계수, StaticShadow, SkyOcclusion — `<레벨>_LightingData_<종류><n>_<A|B>` — 다시 구울 때마다 끝 글자를 바꾼다(14.16.2절), ImportOwner = 이 에셋, Hard 참조 — IGD24, 14.6.4절). 텍스처 파이프라인으로 쿠킹된다(압축 10.4절).
  - 인스턴스 표: (굽기 키, LOD) → (atlas 번호, 라이트맵 좌표 scale·bias, 그림자 좌표 scale·bias, `ScaleVectors[4]`·`AddVectors[4]`(9.1절), 채널 유효 bit, `invUniformPenumbraSize[4]`, 무관 광원 목록, 관련 Static 광원 키 목록(영향 범위가 이 primitive 경계와 겹친 Static 광원 — 11.3절 무효 판정용), 입력 지문(11.3.1절), 주인(Actor의 Entity Guid나 배치의 Guid — 에디터 데이터, 14.17.3절)). LOD를 공유하는 메시는 LOD 0 항목 하나다. UE `FMeshMapBuildData`(`:55–85`)와 `FPrecomputedLightingUniformParameters`(`EN/Public/LightmapUniformShaderParameters.h:16–25`)의 값이다.
  - 라이트맵 없는 항목: 할당이 없어도 정적 그림자를 드리우는 메시는 atlas 번호 −1과 빈 광원 목록, 입력 지문만 가진 항목을 둔다. 렌더러는 이 항목으로 구운 그림자에 이미 들어 있는 물체를 가른다(렌더러 30.6.6절). 정적 그림자도 할당도 없는 메시, 하늘 메시, ISM 인스턴스(CM6까지)에는 항목이 없다.
  - 광원 표: 굽기 키 → (shadow mask 채널 또는 없음, 정적 조명 포함 여부, 입력 지문).
  - 볼륨 라이트맵: 이 Level과 이 Level이 가진 Level 인스턴스마다 9.5절 층들의 원본 byte(bulk)와 포함된 Static 광원 키 목록(11.3절). 런타임이 GPU 3D 텍스처를 만든다(UE도 텍스처 에셋이 아니다).
  - 광원 정적 그림자 깊이 맵(UE `FStaticShadowDepthMapData` — 이동 객체의 정적 그림자, 14.6.3절. 채우기는 IG6).
- **굽기 키**: 컴포넌트의 (World 안 Entity Guid, 컴포넌트 경로) 해시 128 bit. Level 인스턴스의 Entity Guid는 World가 `DeriveGuid(LevelInstanceEntityDomain, levelInstanceGuid, …)`로 이미 인스턴스마다 다르게 만든다(`World/World.h`). UE `MapBuildDataId = Combine(OriginalId, ActorInstanceGuid)`(`EN/Private/Components/StaticMeshComponent.cpp:3612–3631`)와 같은 역할이다. 복제로 Entity Guid가 다시 매겨지면 키가 달라지고 그 인스턴스는 stale이다.

### 9.7 쿠킹·스트리밍

- 라이트맵 텍스처는 일반 텍스처 스트리밍을 탄다(LOD 그룹 `Lightmap`·`Shadowmap` — 텍스처 스트리밍 문서의 그룹 규칙). UE는 lightmap 스트리밍을 끄는 쪽이 기본이다(`GAllowStreamingLightmaps=false` — `EN/Private/LightMap.cpp:53`). Rocks는 그룹 규칙(크기 계수)대로 스트리밍한다(결정 IGD12).
- 볼륨 라이트맵은 Level 단위로 스트리밍된다: Level을 편입하면 적재해 합치고, 해제하면 빼고 놓는다(9.5.2절). 그 byte(벽돌 atlas·색인)는 텍스처 스트리밍과 같은 예산 회계에 Level 상주량으로 들어간다(계획 14.10절 "lightmap mip·probe cell을 streaming budget에 포함"). 벽돌 양은 굽기 때 `volumeLightmapMaximumBrickMemoryMiB`(10.5절)로 이미 제한된다.
- 쿠킹은 HQ·LQ 중 TargetProfile이 쓰는 쪽만 남긴다.
- 스트리밍 레벨의 쿠킹은 자료를 셀마다 나눠 레벨 패키지에 싣는다(14.17.4절). 셀을 읽을 때 그 셀의 결과와 텍스처만 읽는다. 볼륨 라이트맵도 가장 고운 벽돌은 셀에 실린다(14.17.7절).
