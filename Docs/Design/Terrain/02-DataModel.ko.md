# 지형 — 2. 데이터 모델

[목차](README.ko.md)

## 2. 데이터 모델

### 2.1 UE 5.8 구조(확인한 사실)

1. **Actor 셋.** `ALandscapeProxy`(추상)가 component 목록(`LandscapeComponents` — `L/Classes/LandscapeProxy.h:681`, `CollisionComponents` — `:685`)과 공유 속성을 갖는다. `ALandscape`가 지형 하나의 주인이고 edit layer 목록(`LandscapeEditLayers` — `L/Classes/Landscape.h:722`)을 갖는다. `ALandscapeStreamingProxy`는 World Partition 격자 한 칸의 component를 갖고 주인을 `LandscapeActorRef`(soft 참조)로 가리킨다(`L/Classes/LandscapeStreamingProxy.h:36`).
2. **GUID.** 같은 지형의 모든 proxy는 `LandscapeGuid`(`LandscapeProxy.h:480`)가 같다. `ULandscapeInfo`가 GUID마다 proxy·component·칠 layer를 모으는 World 안 색인이다(`L/Classes/LandscapeInfo.h` — `XYtoComponentMap`, `Layers`, `SortedStreamingProxies`).
3. **공유 속성.** 리플렉션 meta `LandscapeInherited`(proxy는 주인 값을 그대로 받고 고칠 수 없다)와 `LandscapeOverridable`(proxy가 덮어쓸 수 있다, 덮어쓴 이름은 `OverriddenSharedProperties` — `LandscapeStreamingProxy.h:39`)가 있다(`LandscapeProxy.h:1743–1744`, `CopySharedProperties`·`SynchronizeSharedProperties` — `:1277`·`:1285`).
4. **크기 규칙.** subsection 한 변 quad 수는 {7, 15, 31, 63, 127, 255}, component당 subsection은 1×1 또는 2×2다(`L/Private/LandscapeConfigHelper.cpp:24–25`). `ComponentSizeQuads = NumSubsections × SubsectionSizeQuads`. `SubsectionSizeQuads + 1`은 2의 거듭제곱이다(`LandscapeProxy.h:926`). 새 지형 기본은 63 quad·1 subsection·8×8 component다(`LE/Private/LandscapeEditorObject.cpp` 생성자). 지형 한 변 상한은 `MaxComponents` 256 component(`L/Public/LandscapeSettings.h:105`)다. 해상도 상한 `SideResolutionLimit` 2048(`:122`)은 restrictive mode에서만 적용된다(`LandscapeSettings.h:51–63`, `LE/Private/LandscapeEdMode.cpp:376`).
5. **component 위치.** `SectionBaseX`·`SectionBaseY`(`L/Classes/LandscapeComponent.h:437`·`:441`)는 지형 전체 quad 좌표에서 그 component의 시작점이다. component는 정점 한 줄을 이웃과 겹쳐 갖는다(`ComponentSizeQuads + 1` 정점).
6. **높이.** 16 bit 부호 없는 값 h. 로컬 높이(cm, Actor scale 전) = (h − 32768) / 128(`L/Public/LandscapeDataAccess.h:13`·`26–33`). 쓰기는 round·clamp(`:35–38`). Actor scale Z 100이면 높이 범위 ±256 m, 간격 0.78 cm다. 정점 (x, y)의 로컬 위치 = (x, y, (h − 32768)/128), world 위치 = Actor transform(scale 기본 100, 100, 100) 적용.
7. **heightmap 텍스처.** BGRA8: R = h 상위 8 bit, G = 하위 8 bit, B·A = 법선 X·Y(×127.5 + 127.5)(`LandscapeDataAccess.h:40–71`). 복원은 X·Y를 float 식(2 × byte / 255 − 1)으로 구한 뒤 double `FVector`에 담아 Z = sqrt(max(1 − X² − Y², 0))를 double로 계산한다(`:64–71`) — Rocks `UnpackNormal`도 `Vec3d`로 같은 순서를 따른다. 기본 texel은 (32768, 법선 127·127 — `static_cast<uint8>(127.5f)`)이다(`:73–78`). subsection마다 `SubsectionSizeQuads + 1` texel을 두므로 subsection 경계 정점은 두 번 저장된다(`:180–220`). 여러 component가 한 텍스처를 나눠 쓴다: 한 변 component 수 = min(512 / ComponentSizeVerts, 2^(최소 상주 mip − 2)), 크기는 2의 거듭제곱으로 올린다(`L/Private/LandscapeEdit.cpp:3204–3239`). `HeightmapScaleBias`가 텍스처 안 자리다(`LandscapeComponent.h:497`). sRGB 끔·clamp·mip은 지형 코드가 만든다(`LandscapeEdit.cpp` `CreateLandscapeTexture` — `TMGS_LeaveExistingMips`).
8. **heightmap mip = LOD.** mip n의 subsection 한 변 정점 수는 `(SubsectionSizeQuads + 1) >> n`이다. 그래서 mip n이 그대로 LOD n의 정점 높이다(3장). mip 값은 5.7 이후 GPU 병합의 mip 생성(2×2 평균 + 경계 규칙 — 5.1절 6)이 만든다. CPU 함수 `GenerateHeightmapMips`(`LandscapeEdit.cpp:2300–2440`)는 비례 위치 bilinear로 다르고, 편집 결과의 원천이 아니다. Rocks는 GPU 규칙(5.1절 6) 하나를 쓴다.
9. **weightmap.** component 크기(`(SubsectionSizeQuads + 1) × NumSubsections`) BGRA8 텍스처이고 channel 하나가 칠 layer 하나다(`LandscapeEdit.cpp:3416`·`:3497`). component마다 `WeightmapLayerAllocations`(layer → 텍스처 번호·channel — `LandscapeComponent.h:141–152`·`576`)와 `WeightmapTextures`(`:580`). 텍스처 하나의 channel 넷을 이웃 component가 나눠 쓸 수 있다(`ULandscapeWeightmapUsage::ChannelUsage[4]` — `L/Classes/LandscapeWeightmapUsage.h:17–24`). component당 칠 layer 수 상한 `MaxPaintedLayersPerComponent`(0 = 없음 — `LandscapeProxy.h:948`).
10. **edit layer 데이터.** component의 `LayersData`(edit layer GUID → 그 layer의 heightmap·weightmap — `LandscapeComponent.h:330–353`·`541`). 최종(병합) 데이터는 `HeightmapTexture`·`WeightmapTextures`다.
11. **칠 layer 정의.** `ULandscapeLayerInfoObject`(`L/Classes/LandscapeLayerInfoObject.h`): `LayerName`(64), `PhysMaterial`(68), `Hardness`(72 — erosion), `MinimumCollisionRelevanceWeight`(77), spline 감쇠 변조(85–101), 디버그 색(112), `BlendMethod`(None·FinalWeightBlending·PremultipliedAlphaBlending — `L/Public/LandscapeEditTypes.h:32–38`)·`BlendGroup`(259–262). 구멍은 특별한 칠 layer(`ALandscapeProxy::VisibilityLayer` — `LandscapeEdit.cpp:135`)이고 렌더에서는 weight ≥ 2/3이면 구멍이다(`LANDSCAPE_VISIBILITY_THRESHOLD` — `LandscapeDataAccess.h:19`). 충돌의 구멍 규칙은 4.1절 4.
12. **proxy의 칠 layer 목록.** `TargetLayers`(이름 → 설정 — `LandscapeProxy.h:1682`)는 상속 속성이다.
13. **LOD 그룹.** `LODGroupKey`(상속, 0 = 그룹 없음 — `LandscapeProxy.h:549–550`)가 같은 지형들은 LOD를 함께 계산해 경계 이음매를 막는다(`LandscapeProxy.cpp:39–42` `ComputeLandscapeKey`, `L/Private/LandscapeGroup.h`).

### 2.2 Rocks 구조

```text
Terrain (Actor, TerrainProxy)            지형 하나. GUID·공유 속성 원본·edit layer 목록·칠 layer 목록
 ├─ TerrainComponent × n                 (region 없는 작은 지형은 주인이 직접 갖는다)
 ├─ TerrainCollisionComponent × n
 └─ TerrainSplinesComponent (0–1)
TerrainRegion (Actor, TerrainProxy) × m  격자 한 칸(regionSizeComponents² component). 주인을 SoftEntityId로 가리킨다
 ├─ TerrainComponent × k
 ├─ TerrainCollisionComponent × k
 └─ TerrainSplinesComponent (0–1)        (다른 region에 걸친 spline 메시)
TerrainInfo (World 안 색인, 저장 안 함) GUID → 주인·region·(x, y) → component, 칠 layer 사용 표
TerrainLayerInfo (에셋)                   칠 layer 정의
TerrainGrassType (에셋)                   grass 종류 목록
```

- **Actor 둘과 공통 바탕.** UE와 같다(TND3). `TerrainProxy`가 component 목록·공유 속성·칠 layer 표를 갖는다. edit layer 목록은 `Terrain`만 갖는다.
- **공유 속성 규칙.** 리플렉션 meta `TerrainInherited`·`TerrainOverridable`을 둔다(UE 태그와 같은 뜻). region의 상속 속성은 Inspector에서 읽기 전용이고, 주인 값이 바뀌면 열린 region 모두에 복사된다(편집 Transaction 하나). 덮어쓴 속성 이름은 region의 `overriddenSharedProperties`(이름 집합)에 남는다. 이 meta 해석은 `Terrain` 모듈의 `TerrainSharedProperties`가 하고, Inspector 표시 규칙은 EditorMetadata에 meta 두 개를 더한다(요청 TNR6).
- **크기 규칙은 UE와 같다(TND4).** UE 데이터 교환·가져오기 크기·LOD 수가 같아야 한다. `TerrainSizing`(값)이 검사한다: subsection quad ∈ {7, 15, 31, 63, 127, 255}, subsection 수 ∈ {1, 2}, component 수 1–256(한 변), 그 밖은 `InvalidArgument`.
- **좌표.** 지형 quad 좌표(정수)에 scale X·Y를 곱한 값이 주인 Actor 로컬 X·Y다. region Actor의 transform은 (주인 로컬에서 region `sectionBase` quad 좌표만큼 옮김) × 주인 transform이다. 어긋나 있으면 `TerrainInfo`가 이 값으로 고치고 Info 로그를 남긴다(UE `ULandscapeInfo`가 proxy를 `FTransform(SectionBase) * LandscapeTM`로 옮기는 것과 같다 — `L/Private/Landscape.cpp:6170–6186`). region을 따로 회전·확대할 수 없다(TND5).

### 2.3 편집 원천 데이터

UE는 편집 데이터도 GPU 텍스처 객체(`UTexture2D` 하위 객체)로 둔다. Rocks는 편집 원천을 정점 배열로 두고 GPU 텍스처 배치는 만들어 쓴다(TND6).

**메모리 형태와 저장 형태를 나눈다.** 편집 중 원천은 `TerrainComponent`가 소유하는 메모리 객체 `TerrainComponentEditData`(리플렉션 밖 — `#if ROCKS_WITH_EDITOR_DATA`)다. 리플렉션 필드가 아니므로 Transaction 필드 상자로 기록하지 않고 사각형 차이 단계(5.7절)로 기록한다. 저장할 때 이 객체를 지형 편집 데이터 byte 형식(아래 표, 형식 판 번호 포함)으로 직렬화해 레벨 패키지의 component별 bulk로 staging하고, 열 때 그 bulk에서 읽는다. 레벨 본문 안 component의 `BulkDataRef`는 패키지 writer가 재번호·수집하지 않으므로(`AssetRuntime/PackageWriter.h:155–157` — writer는 패키지 객체 리플렉션의 `BulkDataRef`만 돈다), component별 bulk는 `LevelAsset` 옆 표(entity·component 경로 → bulk — Navigation의 `LevelAsset::navigationData`와 같은 자리)로 둔다. 이 표와 쿠킹 sidecar 배치는 레벨 패키지 요청 TNR13이다.

`TerrainComponentEditData`(component 하나의 편집 원천, CSQ = `componentSizeQuads`):

| 필드 | 형식 | 내용 |
|---|---|---|
| `layers` | 배열(edit layer마다 한 칸) | `layerGuid`(`Guid`)와 아래 평면들 |
| `layers[i].heights` | `uint16[(CSQ + 1)²]` | 그 layer의 높이. 표준 layer는 32768 = 변화 없음(5.2절 상대 높이) |
| `layers[i].heightAlpha` | `uint16[(CSQ + 1)²]` 또는 없음 | alpha 섞기 layer만: 상위 14 bit alpha·하위 2 bit 섞기 표지(5.1절 3, UE `PackHeightAlpha`·`UnpackHeightAlpha` — `SH/Landscape/LandscapeCommon.ush:43–60`) |
| `layers[i].weights` | 칠 layer마다 (`TerrainLayerInfo` 에셋 id, `uint8[(CSQ + 1)²]`, alpha 섞기면 alpha 평면) | |
| `merged` | 높이 `uint16[(CSQ + 1)²]`·법선 `uint8[2][(CSQ + 1)²]`·칠 layer마다 `uint8` 평면 | 병합 결과(5.3절). 열 때 다시 병합하지 않도록 함께 저장한다(UE도 최종 텍스처를 저장한다) |
| `neighborEdges` | 8방향 이웃의 가장자리 한 줄 높이 | 이웃 region이 로드되지 않았을 때 법선 계산(9.3절) |

weight alpha 평면은 height alpha와 같은 `uint16`(상위 14 bit alpha·하위 2 bit 표지 — UE `PackWeightAlpha`·`UnpackWeightAlpha`, `LandscapeCommon.ush:79–93`)이다. 정점 순서는 행 우선(y 바깥, x 안)이다.

**byte 형식(판 1).** 모두 little-endian이고 V = (CSQ + 1)²다.

1. 머리: 표지 `"TNED"`(4 byte), 판 `uint16` = 1, 예약 `uint16` = 0, CSQ `int32`(`TerrainSizing`이 허용하는 component 크기).
2. edit layer 수 `uint32`, layer마다: `layerGuid`(`high`·`low` `uint64`), 표지 `uint8`(bit 0 = height alpha 있음), heights `uint16 × V`, (있으면) heightAlpha `uint16 × V`, 칠 layer 수 `uint32`, 칠 layer마다: `layerInfo`(`AssetId` — `uint64` 둘), 표지 `uint8`(bit 0 = alpha 있음), weights `uint8 × V`, (있으면) alpha `uint16 × V`.
3. 병합 결과: heights `uint16 × V`, 법선 X 평면 `uint8 × V`, 법선 Y 평면 `uint8 × V`, 칠 layer 수 `uint32`, 칠 layer마다 `layerInfo`와 weights `uint8 × V`.
4. 이웃 가장자리: 있음 표지 `uint8`(bit i = 방향 i), 있는 방향마다 높이. 방향 순서는 (−1, −1)·(0, −1)·(+1, −1)·(−1, 0)·(+1, 0)·(−1, +1)·(0, +1)·(+1, +1)이고, 변 방향은 경계 바깥 한 줄 `uint16 × (CSQ + 1)`(x 또는 y 증가 순), 모서리 방향은 `uint16` 하나다.

읽기 오류: 표지 다름·잘림·남는 byte·판 0·null `layerGuid` 또는 null `layerInfo`·같은 `layerGuid` 두 번·같은 layer 안 또는 병합 결과 안 같은 `layerInfo` 두 번·알 수 없는 표지 bit·허용 밖 CSQ는 `CorruptData`, 판이 이 코드보다 새로우면 `Unsupported`다. 0이 아닌 예약 값도 `CorruptData`다. 다른 layer끼리 같은 `layerInfo`는 정상이다. 겹침 검사는 정렬로 해서 항목 수 n에 O(n log n)이다(손상된 bulk의 큰 n이 시간을 끌지 않게).

`TerrainComponent`의 리플렉션 필드(런타임에도 있음):

| 필드 | 형식 | 내용 |
|---|---|---|
| `sectionBase` | `IntVec2` | UE `SectionBaseX/Y` |
| `componentSizeQuads`·`subsectionSizeQuads`·`numSubsections` | `int32` | 주인과 같아야 한다(검사) |
| `weightmapLayerAllocations` | `Array<TerrainWeightmapAllocation>`(`layerInfo` soft 참조·`textureIndex`·`channel`) | 렌더 데이터 배치(UE와 같은 뜻) |
| `cachedLocalBox` | `Box<double>` | 높이 범위 + `negative/positiveZBoundsExtension` |
| `mipToMipMaxDeltas` | `Array<double>` | LOD 오차(UE `MipToMipMaxDeltas` — `LandscapeComponent.h:512`, 그림자 무효화·LOD 진단) |
| 렌더·충돌 설정 | 2.5절 | |

- 바뀐 component만 다시 staging한다. 쿠킹 패키지에는 편집 원천이 없다(에디터 데이터). 쿠킹 렌더 데이터는 2.4절.
- 정점 배열은 component 경계 줄을 이웃과 겹쳐 갖는다(UE와 같다). 겹친 정점은 늘 같은 값이어야 한다. 편집 쓰기(`TerrainEditData` — 5.5절)가 영역을 쓸 때 걸친 component 모두에 같은 값을 쓴다. 열기 검사가 다른 값을 찾으면 계약 위반이므로 Error 로그(지형·component 이름·첫 어긋난 정점)와 함께 sectionBase가 작은 쪽 값으로 맞추고, 다음 저장에 맞춘 값이 들어간다. bulk가 빠졌거나 잘렸으면 그 component 열기가 `CorruptData`다(12.1절).

### 2.4 런타임 렌더 데이터(쿠킹 결과)

쿠킹(TerrainTools)이 병합 결과에서 만든다. 에디터는 같은 함수로 메모리에 만들어 바로 렌더러에 보낸다.

- **heightmap 텍스처.** UE 배치와 같다: BGRA8, subsection 경계 texel 중복, 2.1절 7의 공유 규칙(한 텍스처 최대 512 texel), mip = LOD(mip 값은 5.1절 6의 GPU 규칙). 텍스처 하나는 region 안 component만 묶는다(region 단위로 스트리밍하므로).
- **weightmap 텍스처.** BGRA8, component 크기, channel 공유는 UE `WeightmapUsage` 규칙과 같다. 구멍 layer도 weight channel 하나를 쓴다. mip은 UE 5.8 병합 경로의 GPU 셰이더 `GenerateMipsPS`(`SH/Landscape/LandscapeEditLayersWeightmaps.usf:426–488` — 높이 mip과 같은 subsection 경계 표본 규칙, channel 넷을 그대로 평균, 결과는 unorm 8 bit)와 같은 방식으로 만든다. CPU 함수 `GenerateMipsTempl`(`L/Private/LandscapeEdit.cpp:2584`)은 병합 결과의 원천이 아니다.
- **저장 자리.** 레벨 패키지(region이 있으면 region이 든 패키지)의 쿠킹 bulk(sidecar — TNR13)다. 텍스처 에셋으로 따로 두지 않는다(UE도 proxy 하위 객체다). 렌더러에는 "삽입 텍스처"로 올린다. 텍스처 스트리밍이 생기기 전에는 mip 전체가 상주한다(9.5절 — TNR3).
- **충돌 데이터.** 4장(쿠킹한 heightfield).
- **grass map.** 6.6절.

### 2.5 공유 속성

UE 공유 속성 중 들이는 것(근거 `LandscapeProxy.h` 줄 번호, 기본값은 UE와 같다).

| Rocks 필드 | UE | 규칙 | 기본 |
|---|---|---|---|
| `terrainGuid` | `LandscapeGuid`(480) | 상속 | |
| `componentSizeQuads`·`subsectionSizeQuads`·`numSubsections` | (923–929) | 상속 | 63·63·1 |
| `maxLodLevel` | `MaxLODLevel`(531) | 상속 | −1(제한 없음) |
| `lod0ScreenSize`·`lod0DistributionSetting`·`lodDistributionSetting` | (545·553·557) | 상속 | 0.5·1.25·3.0 |
| `lodGroupKey` | `LODGroupKey`(549–550) | 상속 | 0(그룹 없음 — TND16) |
| `useScalableLodSettings`·품질별 세 값 | (561–573) | 상속 | 끔 |
| `lodBlendRange` | `LODBlendRange`(577) | 상속 | 0.1(0.01–1) |
| `terrainMaterial`·`terrainHoleMaterial` | (603·607) | 덮어쓰기 가능 | `TerrainSettings::defaultTerrainMaterial`·비움(비면 지형 머티리얼을 쓰고 Opaque면 Masked로 바꿔 쓴다 — UE 주석 `:606`) |
| `useDynamicMaterialInstance` | `bUseDynamicMaterialInstance`(945) | 덮어쓰기 가능 | 끔(켜면 component마다 런타임 머티리얼 instance — 3.4절) |
| `perLodOverrideMaterials` | (494) | 덮어쓰기 가능 | 비움 |
| `negativeZBoundsExtension`·`positiveZBoundsExtension` | (671·677) | 덮어쓰기 가능 | 0 |
| 그림자 표지(`castShadow`·`castDynamicShadow`·`castContactShadow`·`castFarShadow`·`castHiddenShadow`·`castShadowAsTwoSided`) | (742–770) | 덮어쓰기 가능 | 켬·켬·켬·켬·끔·끔(UE 생성자 — `L/Private/Landscape.cpp` `ALandscapeProxy` 생성자) |
| `lightingChannels` | (789) | 덮어쓰기 가능 | |
| `renderCustomDepth`·`customDepthStencilWriteMask`·`customDepthStencilValue` | (822–830) | 덮어쓰기 가능 | 끔 |
| `maxDrawDistance` | `LDMaxDrawDistance`(834) | 덮어쓰기 가능 | 0(무한) |
| `defaultPhysicalMaterial` | `DefaultPhysMaterial`(591) | 덮어쓰기 가능 | 없음 |
| `collisionMipLevel`·`simpleCollisionMipLevel` | (846·850) | 덮어쓰기 가능 | 0·0 |
| 충돌 body 설정(채널·응답·프로필) | `BodyInstance`(854) | 덮어쓰기 가능 | 프로필 `BlockAll` |
| `generateOverlapEvents` | (864) | 덮어쓰기 가능 | 끔 |
| `usedForNavigation`·`fillCollisionUnderTerrainForNavmesh` | (933·937) | 덮어쓰기 가능 | 켬·끔 |
| `navigationGeometryGatheringMode` | `NavigationGeometryGatheringMode`(941) | 덮어쓰기 가능 | Default(4.5절) |
| `maxPaintedLayersPerComponent` | (948) | 덮어쓰기 가능 | 0 |
| `grassTypeOverrides` | `GrassTypesOverrides`(842) | 덮어쓰기 가능 | 비움 |
| `streamingDistanceMultiplier` | (599) | 덮어쓰기 가능 | 1 |
| `stripPhysicsWhenCookedClient/Server`·`stripGrassWhenCookedClient/Server` | (986–998) | 덮어쓰기 가능 | 끔 |
| `targetLayers` | `TargetLayers`(1682) | 상속 | 칠 layer 이름 → `TerrainLayerInfo` |

component 단위 덮어쓰기(UE `ULandscapeComponent` — `LandscapeComponent.h`): `overrideMaterial`(456)·`overrideHoleMaterial`(459)·`perLodOverrideMaterials`(583)·`collisionMipLevel`(621)·`simpleCollisionMipLevel`(625)·`negative/positiveZBoundsExtension`(630·635)·`forcedLod`(643, −1)·`lodBias`(647)·`layerAllowList`(670).

뒤로 미루는 공유 속성: Nanite 묶음(490–511 — TN15), RVT 묶음(625–662 — TN15), HLOD 묶음(953–974 — TN14), lightmap 묶음(587·738·838 — 1.3절), VSM 묶음(798–814)·distance field·간접 조명·holdout 표지(1.3절 — 렌더러에 그 기능이 생길 때).

### 2.6 칠 layer 정의 `TerrainLayerInfo`

UE `ULandscapeLayerInfoObject`와 같은 필드: `layerName`, `physicalMaterial`, `hardness`(0–1), `minimumCollisionRelevanceWeight`(0–1), spline 감쇠 변조(`texture`·`colorMask`·`tiling`·`bias`·`scale` — 6.4절), `layerUsageDebugColor`, `blendMethod`(`None`·`FinalWeightBlending`·`PremultipliedAlphaBlending`), `blendGroup`(Name). 새 layer info의 기본은 `TerrainSettings::defaultLayerInfoObject`가 있으면 그 사본이고, 없으면 `blendMethod` = `TerrainSettings::targetLayerDefaultBlendMethod`(None)다(UE `LandscapeSettings.h:128·165`). 구멍 layer는 엔진 콘텐츠 `/Engine/Terrain/HoleLayer`(이름 `Hole`)다(UE `VisibilityLayer` 대응).

섞기 값(리플렉션 enum `TerrainLayerBlendMethod`와 병합 입력 값 `TerrainPaintLayerBlend` — `layerInfo` 에셋 id·`blendMethod`·`blendGroup`·`hole`)은 TN1a에, 에셋 타입(나머지 필드 포함)·구멍 layer 엔진 콘텐츠는 TN2에 둔다. 병합(TN1)·우세 layer(TN3)·구멍 렌더(TN4)가 앞서 쓰기 때문이다. TN8은 TargetLayers 패널과 "Create Layer Info" 화면만 더한다(10.1절).

### 2.7 `TerrainInfo`와 `TerrainWorldSubsystem`

- `TerrainWorldSubsystem`(World subsystem)이 GUID → `TerrainInfo`와 LOD 그룹 키 → 지형 목록(TND16)을 갖는다. proxy가 World에 등록·해제될 때 갱신된다(UE `ULandscapeInfo::RegisterActor`·`RegisterActorComponent`).
- `TerrainInfo`: 주인(`Terrain`, 없을 수 있음 — region만 로드된 경우), region 목록(정렬), `(componentX, componentY) → TerrainComponent`, 칠 layer 사용 표, 선택 영역 mask(편집 — 8.1절).
- subsystem Tick: 에디터 병합 갱신(5.4절), grass 갱신(6.6절), 에디터에서 이웃 region이 로드·내림될 때 가장자리 법선 재계산과 `neighborEdges` 갱신(9.3절). 런타임 가장자리 보정은 없다(TND15).

### 2.8 크기 계산 예

63 quad × 1 subsection, 8×8 component, scale 100: 정점 505×505, 한 변 504 quad = 504 m. heightmap 텍스처 한 변 component 수 = min(512 / 64, …) = 8 → 한 장 512×512(mip 0 = 64 texel × 8). weightmap = 64×64 BGRA8 × (칠 layer 수 / 4 올림).
