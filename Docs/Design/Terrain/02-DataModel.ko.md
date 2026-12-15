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

**TN2b 세부.** 근거: `L/Classes/LandscapeProxy.h:480–1003·1682`, `L/Classes/LandscapeStreamingProxy.h:36–39`, `L/Classes/LandscapeComponent.h:437–670`, `L/Private/Landscape.cpp:302–347`(component 생성자), `:1327–1351`(component의 공유 값 받기 `UpdatedSharedPropertiesFromActor`), `:1353–1395`(component `PostLoad`의 값 받기·위치 검사 — `WITH_EDITOR`), `:1750–1767`(proxy 생성자), `L/Private/LandscapeEdit.cpp:150–162`(component `Init`의 값 받기·`SectionBase` 검사), `:6132–6160`(proxy 값 바뀜 → component).

- **TN2b1 — 클래스와 필드.** `Terrain` 모듈이 `World`에 공개 의존한다. 파일은 `Terrain/Actors/`(`TerrainProxy`·`Terrain`·`TerrainRegion`·`TerrainTargetLayerSettings`·`TerrainSharedRenderSettings` — component에 넣는 렌더 값 묶음, 리플렉션 밖 값)와 `Terrain/Components/`(`TerrainComponent`·`TerrainWeightmapAllocation`)다. 크기 기본은 `TerrainSizing`의 상수(`DefaultComponentSizeQuads` = `DefaultSubsectionSizeQuads` × `DefaultNumSubsections`)를 함께 쓴다.
  - `TerrainProxy`(추상 Actor — UE `ALandscapeProxy`): 선언 root `SceneComponent`(UE `RootComponent`, UE 생성자처럼 Mobility Static — `InitSubobjectDefaults`. UE root scale (128, 128, 256)은 생성자 주석대로 옛 기본이라 들이지 않는다 — scale 1, 새 지형의 scale은 만들기 화면이 정한다). 자기 필드 `sectionBase`(`IntVec2`, 지형 quad 좌표에서 이 Actor 원점 — UE `SectionBase`, 공유 속성 아님, 주인은 보통 (0, 0)).
  - component 목록은 따로 두지 않는다. UE `LandscapeComponents`(`LandscapeProxy.h:682`)는 UObject 그래프가 소유 목록을 따로 들고 있어야 해서 있는 배열이다. Rocks Actor는 소유 component 목록(`components`)이 이미 있으므로 `TerrainProxy::TerrainComponents(out)`가 그 목록에서 파괴 대기가 아닌 `TerrainComponent`만 고른다(목록 둘이 어긋날 일이 없다. 등록을 거부당한 component는 World가 파괴 대기로 두므로 빠진다 — UE 목록에도 지운 component는 남지 않는다).
  - TN2b가 들이는 2.5절 공유 속성(이름·기본은 2.5절 표): 상속 — `terrainGuid`, 크기 셋, `maxLodLevel`, LOD 거리 셋, `lodGroupKey`(`uint32`), `lodBlendRange`(0.01–1), `targetLayers`(`OrderedMap<Name, TerrainTargetLayerSettings>` — UE `TMap<FName, FLandscapeTargetLayerSettings>`, 값은 `layerInfo` `SoftObjectRef<TerrainLayerInfo>`. 세부 창에서는 보기만(`DisplayOnly`) — 칠 layer는 칠 도구·layer 패널이 고친다(TN8). UE 에디터 전용 `ReimportLayerFilePath`는 가져오기 단계 TN11이 더한다). 덮어쓰기 가능 — 그림자 표지 일곱(`castStaticShadow` 포함 — `castShadow` 아래 여섯은 `EnableIf = castShadow`), `affectDistanceFieldLighting`·`affectDynamicIndirectLighting`, `lightingChannels`, `renderCustomDepth`·`customDepthStencilWriteMask`·`customDepthStencilValue`, `holdout`, `maxDrawDistance`, `negativeZBoundsExtension`·`positiveZBoundsExtension`, `maxPaintedLayersPerComponent`(UE처럼 에디터 데이터 빌드만 — `WITH_EDITORONLY_DATA`). UE `UpdatedSharedPropertiesFromActor`가 넣는 값 중 `bAffectIndirectLightingWhileHidden`·`ShadowCacheInvalidationBehavior`는 Rocks `PrimitiveComponent`에 아직 없어 그 값이 생길 때 더한다.
  - 나머지 2.5절 공유 속성은 쓰는 단계가 더한다(필드만 먼저 두지 않는다): `useScalableLodSettings`·품질별 값·머티리얼 셋·`useDynamicMaterialInstance`·`streamingDistanceMultiplier`는 TN4·TN5, `defaultPhysicalMaterial`·충돌 mip 둘·충돌 body·`generateOverlapEvents`는 TN3, 내비게이션 셋은 TN13, `grassTypeOverrides`는 TN11, 쿠킹 빼기 넷은 TN12.
  - `Terrain`(주인 — UE `ALandscape`): `editLayers`(edit layer 하위 객체 목록, 아래가 0번 — 에디터 데이터 빌드만, 5.2절 TN2a 세부).
  - `TerrainRegion`(UE `ALandscapeStreamingProxy`): `terrain`(주인 `SoftEntityId` — UE `LandscapeActorRef`), `overriddenSharedProperties`(덮어쓴 공유 속성 이름 — UE `TSet<FName>`, 모든 빌드. Rocks는 이름 오름차순·중복 없는 `Array<Name>`).
  - `TerrainComponent`(`PrimitiveComponent` 하위 — UE `ULandscapeComponent`): `sectionBase`, 크기 셋, `weightmapLayerAllocations`(`TerrainWeightmapAllocation` — `layerInfo` `SoftObjectRef<TerrainLayerInfo>`·`textureIndex`·`channel`, TN1d2 도구 출력의 칠 layer 번호를 `layerInfo`로 바꾼 리플렉션 판), `cachedLocalBox`, `mipToMipMaxDeltas`, component 덮어쓰기 중 `forcedLod`(−1)·`lodBias`(0)·`negativeZBoundsExtension`·`positiveZBoundsExtension`(0). 생성 기본은 UE 생성자(`Landscape.cpp:302–347`)와 같다: Mobility Static, `useAsOccluder` 켬, `allowCullDistanceVolume` 끔, `translucencySortPriority` −1, `generateOverlapEvents` 끔(충돌 profile `NoCollision`은 충돌을 들이는 TN3이 정한다). 머티리얼 덮어쓰기 셋은 TN4·TN5, 충돌 mip 둘은 TN3, `layerAllowList`는 TN8이 더한다. 편집 원천 `TerrainComponentEditData`는 리플렉션 밖 소유 포인터(`ROCKS_NATIVE` — 리플렉션 선언은 조건 블록 안에 둘 수 없어(RMC2501) 자리는 모든 빌드에 있고, 넣고 읽는 API(`EditData`·`SetEditData`·`ResetEditData`)가 에디터 데이터 빌드만이라 다른 빌드에서는 늘 null)이고 component가 없어지면 함께 해제된다. 할당은 모듈 할당기 `TerrainAllocator`이고 `TerrainAllocatorStats`가 지금 할당 수·byte를 보인다(메모리 보고·누수 시험).
- **TN2b1 — 등록 규칙.** UE는 이 검사·값 받기를 component `PostLoad`(`Landscape.cpp:1353–1395`, `WITH_EDITOR`)와 `Init`(`LandscapeEdit.cpp:150–162`)에서 한다. Rocks는 열기·만들기·복제가 모두 지나는 `TerrainComponent::OnRegister` 한 곳에서 아래 순서로 하고, 모두 통과한 뒤 마지막에 `PrimitiveComponent::OnRegister`를 부른다(거부되면 시스템 상태를 만들지 않아 되돌릴 일이 없다):
  1. 주인 Actor가 `TerrainProxy`가 아니면(`TypeMismatch`) `InvalidArgument`와 Error 로그(UE는 `ensure` — Rocks는 등록을 거부한다). 주인을 빌리지 못한 그 밖의 오류는 오류 이름을 Error 로그에 남기고 그 오류를 돌려준다. 거부된 component의 정리는 World 규칙이다: 초기화된 Actor에 `AddComponent`하면 그 오류를 돌려주고, 지연 spawn이면 `FinishSpawning`이 그 component만 파괴 대기로 두고 Actor는 끝낸다.
  2. 크기 셋이 `TerrainSizing` 검사를 통과하고 주인과 같아야 한다. 어기면 `InvalidArgument`와 Error 로그(2.3절 표 "주인과 같아야 한다").
  3. 부모가 없으면 주인 root에 붙인다(UE는 만드는 쪽이 `SetupAttachment(RootComponent)`로 붙인다 — Rocks는 등록이 맡아 만드는 쪽마다 반복하지 않는다). 주인 root가 아닌 부모에 붙어 있으면 `sectionBase` 자리를 뜻할 수 없으므로 `InvalidArgument`와 Error 로그다. 붙이기 실패는 그 오류와 Error 로그다.
  4. 상대 위치는 (`sectionBase` − 주인 `sectionBase`) quad(X·Y, Z 0)이고 상대 회전 0·상대 scale 1이다. 회전은 항등과 −항등(같은 회전)을 모두 맞다고 본다. 다르면 이 값으로 고치고 Warning 로그를 남긴다(UE `:1383–1395` — UE는 앞서 위치에서 `SectionBase`를 거꾸로 고치는 검사도 하지만(`:1369–1380`), Rocks는 `sectionBase`를 원본으로 하는 한 방향만 둔다. UE 에디터는 상대 위치 X·Y만 허용 오차로 보지만 Rocks는 Z·회전·scale까지 정확히 맞춘다 — 2.2절 좌표 규칙이 region transform을 정확히 비교하는 것과 같은 까닭이다). 고치기 실패는 그 오류와 Error 로그다.
  5. 에디터 데이터 빌드에서는 주인의 덮어쓰기 가능 렌더 값(그림자 표지 일곱·distance field·동적 간접 조명·`lightingChannels`·custom depth 셋·`holdout`·`maxDrawDistance` → `PrimitiveComponent`의 같은 값, `maxDrawDistance` → `desiredMaxDrawDistance`)을 component에 넣는다(UE `UpdatedSharedPropertiesFromActor` — 게임 빌드는 저장된 component 값을 그대로 쓴다). 값 하나가 setter에 거부되면(예: stencil 값 255 초과) 나머지는 넣고 Error 로그만 남기며 등록은 계속한다(UE는 대입이라 실패가 없다 — 거부된 값만 component의 이전 값이 남는다).
- **TN2b1 — 주인 값이 바뀔 때.** 에디터 데이터 빌드에서 `TerrainProxy`의 편집 뒤 hook(`AfterEdit`)과 undo·redo 뒤 hook(`AfterUndo`)이 `PushSharedRenderSettings`로 그 proxy의 모든 `TerrainComponent`에 렌더 값을 다시 넣는다(UE `PostEditChangeProperty` — `LandscapeEdit.cpp:6132–6160`). `AfterEdit`는 편집 하나에 proxy마다 한 번 넣는다(항목 0번일 때 — `EditObjects`는 모든 객체를 쓴 뒤 객체 × 항목마다 `AfterEdit`를 부르므로 0번 때 이미 모든 값이 쓰였다. 항목마다 넣으면 공유 속성 복사 한 번에 같은 넣기가 표 길이만큼 되풀이된다). 취소된 편집과 값이 그대로인 편집에도 넣는다 — Interactive 편집(drag)의 `Update`가 넣은 미리보기 값을 `Cancel`이 되쓴 시작 값으로 되돌려야 하고, 같은 값 넣기는 아무것도 바꾸지 않는다. undo에서도 넣는 까닭은 component 값이 Transaction에 기록되지 않아서다(proxy 필드만 되쓰인다). 넣기가 실패하면(예: stencil 값 255 초과) Error 로그를 남기고, 함수를 직접 부른 쪽에는 첫 실패를 돌려준다.
- **TN2b2a — 공유 속성 규칙(`TerrainSharedProperties`).** TNR6 전에는 리플렉션에 자유 meta가 없으므로 `Terrain` 모듈이 표(필드 이름 → 상속·덮어쓰기 가능)를 갖고, 시험이 표의 이름이 모두 `TerrainProxy` 스키마에 있고 `TerrainProxy`의 공유 속성 필드가 모두 표에 있는지 본다. TNR6가 생기면 표를 meta `TerrainInherited`·`TerrainOverridable`로 옮긴다.
  - 복사(TN2b2a, 에디터 데이터 빌드만 — UE `ALandscapeProxy::SynchronizeSharedProperties`, 그 안의 필드 복사가 `CopySharedProperties`): 주인과 region 목록을 받아 region마다 상속 필드 모두, 덮어쓰기 가능 필드 중 `overriddenSharedProperties`에 없는 것을 주인 값으로 쓴다. 상속 필드는 표지가 있어도 쓴다(표지는 덮어쓰기 가능 필드에만 뜻이 있다). 표지 이름 비교는 `Name` 비교라 ASCII 대소문자를 가리지 않는다(UE `FName`과 같다). 값 비교는 리플렉션 값 비교(`detail::SameValue` — float는 bit, 지도는 원소마다)이고 쓰기는 깊은 복사(`detail::TryCopyValue` — 실패하면 그 필드는 그대로)다. 복사는 transform을 다루지 않으므로 부르는 쪽은 `AlignTerrainRegionTransform`도 부른다(UE `SynchronizeSharedProperties` 뒤 `FixupProxiesTransform`). `EditObjects` 한 번이라 Transaction 하나에 남는다. 항목은 표의 필드 모두이고(region마다 쓰는 필드가 달라도 항목은 같다 — 쓰지 않는 필드는 값이 그대로라 기록돼도 undo가 같은 값을 되쓴다), 쓰기는 주인 값 사본을 형 그대로 넣는다(경로 쓰기는 struct·지도를 통째로 쓰지 못한다 — `Unsupported(AggregateValue)`). origin은 `Propagation`이다(주인 → region 전파 — 원형 → 인스턴스 전파와 같은 뜻이고, 아래 덮어쓰기 표지가 복사를 사용자 편집과 가른다). 같은 값인 region은 빠진다(differs). 쓰인 region은 자기 `AfterEdit`로 component에 렌더 값을 다시 넣는다(TN2b1). undo·redo(`AfterUndo`)에서는 다시 복사하지 않는다.
  - 덮어쓰기 표지(TN2b2b — TNR17 뒤): region의 덮어쓰기 가능 필드가 복사가 아닌 편집(origin `User`·`Tool` — `Propagation`·`Undo`는 아님)으로 바뀌면 그 이름을 `overriddenSharedProperties`에 넣는다(같은 편집 안 — UE `ALandscapeStreamingProxy::PostEditChangeProperty`). 표지 쓰기도 그 편집의 undo에 함께 남아야 한다: UE는 `Modify`가 객체 전체를 기록하지만 Rocks Transaction은 편집 항목의 최상위 필드만 기록하므로(Strata 15.4절 — `TransactionHistory::RecordBefore`), hook이 함께 쓰는 필드를 편집 전에 알리는 기반(TNR17 편집 동반 필드)이 먼저다. hook 안에서 다시 `EditObjects`를 부르는 길은 Interactive 편집(drag) 중에 `Busy`라 쓰지 않는다. 이름을 빼는 일(덮어쓰기 되돌리기)은 Inspector override 표지와 함께 TNR6 뒤다.
  - region의 상속 필드를 직접 편집하지 못하게 막는 일은 Inspector 읽기 전용 표시와 함께 TNR6 뒤다. 그 전에 직접 고친 값은 다음 복사가 주인 값으로 되돌린다.
  - 언제 복사하는지(주인 편집 뒤 열린 region 모두)는 region 목록을 아는 `TerrainInfo`(TN2c)가 건다. TN2b2a·TN2b2b는 함수와 그 시험이다.
- **TN2b2a — region transform.** 주인 transform M, region `sectionBase` s, 주인 `sectionBase` s₀이면 region의 맞는 transform은 (로컬 이동 (s − s₀) quad) × M이다(위 좌표 항목). `AlignTerrainRegionTransform`이 어긋난 region을 이 값으로 고치고 Info 로그(지형·region 이름, 옛·새 위치)를 남긴다. 비교는 위치·회전·scale을 각각 정확히 한다(같은 계산이면 같은 double — UE는 허용 오차 `Equals`). M은 주인 root의 상대 transform이고 region도 root 상대 transform을 고친다. 그래서 지형 Actor의 root는 다른 component에 붙어 있으면 안 된다 — 붙어 있으면 `InvalidArgument`와 Error 로그다. 형이 다른 handle은 그 조회 오류(`TypeMismatch` 등)다. Info·Error 로그는 이름과 함께 handle slot을 적는다(이름이 같은 region을 가른다). 맞춤은 에디터 데이터 빌드만이다 — 지형 root는 Static이라 게임 World에서는 transform을 고칠 수 없고, 맞춤은 편집·등록 때 일이다. 고치기는 Transaction 밖 직접 쓰기다: 불러오기·등록 때 쓰는 것이고(UE `FixupProxiesTransform`도 등록 때 직접 고친다), 편집 중 주인을 옮겨 region을 따라 옮기는 일은 TN2c가 `EditObjects`(origin `Propagation`)로 해서 undo에 남긴다. 등록 때 부르는 일은 `TerrainInfo`(TN2c)다.
- **TN2b2a — API.** `Terrain/Actors/`의 `TerrainSharedPropertyKind`(enum)·`TerrainSharedProperty`(이름·종류)·`TerrainSharedProperties`(표 `TerrainSharedProperties()`·`FindTerrainSharedProperty(name)`, 에디터 데이터 빌드 `CopyTerrainSharedProperties(world, terrain, regions)` → `EditOutcome`, `AlignTerrainRegionTransform(world, terrain, region)` → 고쳤는지). 표의 이름은 `TerrainProxy` 선언 순서이고, 구현은 공개 표(이름·종류)와 비교·쓰기 표를 한 X-macro 목록에서 만든다(이름과 다른 필드를 잇는 일이 생기지 않는다 — 두 표 길이는 컴파일 때 검사). 복사 항목 경로는 `TerrainRegion` 스키마로 해석하고, 덮어쓰기 표지 이름은 Registry 이름 pool에서 찾는다. pool 찾기의 `NotFound`만 어느 region도 표시하지 않은 이름이고, 그 밖의 실패는 Error 로그와 함께 그 오류를 돌려준다(아무것도 쓰지 않음 — 조용히 표지 없음으로 보면 덮어쓴 값을 지운다). 복사 전에 주인과 모든 region의 형을 확인해 잘못된 형이면 아무것도 쓰지 않고 그 조회 오류다. 빈 region 목록도 주인 형은 확인한다.

### 2.3 편집 원천 데이터

UE는 편집 데이터도 GPU 텍스처 객체(`UTexture2D` 하위 객체)로 둔다. Rocks는 편집 원천을 정점 배열로 두고 GPU 텍스처 배치는 만들어 쓴다(TND6).

**메모리 형태와 저장 형태를 나눈다.** 편집 중 원천은 `TerrainComponent`가 소유하는 메모리 객체 `TerrainComponentEditData`(리플렉션 밖 — 채우는 API는 에디터 데이터 빌드만, 2.2절 TN2b1)다. 리플렉션 필드가 아니므로 Transaction 필드 상자로 기록하지 않고 사각형 차이 단계(5.7절)로 기록한다. 저장할 때 이 객체를 지형 편집 데이터 byte 형식(아래 표, 형식 판 번호 포함)으로 직렬화해 레벨 패키지의 component별 bulk로 staging하고, 열 때 그 bulk에서 읽는다. 레벨 본문 안 component의 `BulkDataRef`는 패키지 writer가 재번호·수집하지 않으므로(`AssetRuntime/PackageWriter.h:155–157` — writer는 패키지 객체 리플렉션의 `BulkDataRef`만 돈다), component별 bulk는 `LevelAsset` 옆 표(entity·component 경로 → bulk — Navigation의 `LevelAsset::navigationData`와 같은 자리)로 둔다. 이 표와 쿠킹 sidecar 배치는 레벨 패키지 요청 TNR13이다.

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
| `cachedLocalBox` | `Box<double>` | UE `CachedLocalBox`와 같은 높이 범위(2.4절 렌더 데이터 규칙 7). Z 확장은 넣지 않는다 |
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

**렌더 데이터 생성 규칙(TN1d).** S = `subsectionSizeQuads` + 1(2의 거듭제곱), N = `numSubsections`, T = N · S(component 텍스처 영역 한 변 texel 수), M = log2(S) + 1이다.

1. **component texel 배치.** texel 좌표 k · S + i(k = subsection 번호, 0 ≤ i < S)는 정점 k · `subsectionSizeQuads` + i다. subsection 경계 정점은 두 texel에 같은 값으로 들어간다(UE `VertexXYToTexelXY` — `L/Public/LandscapeDataAccess.h:177–208`). heightmap texel의 byte 순서는 B·G·R·A = 법선 X·높이 하위 8 bit·높이 상위 8 bit·법선 Y다(UE `FColor` 메모리 순서 — 2.1절 7). 법선 byte는 병합 결과(5.3절 4)를 그대로 쓴다.
2. **mip 수.** heightmap·weightmap 모두 M개다. mip m의 subsection 한 변 texel 수는 S >> m이고, 마지막 mip은 subsection마다 1 texel이다. UE 병합 경로가 만드는 mip 수와 같다(`NumMips = CeilLogTwo(SubsectionSizeQuads) + 1` — `L/Private/LandscapeEditLayers.cpp:4652`·`:6086`).
3. **mip 값.** mip m texel은 mip m − 1의 같은 subsection 2×2 texel 중 5.1절 6 규칙으로 고른 표본 n개(1·2·4)의 평균이다. subsection 안 좌표가 0이면 그 축의 +0 표본만, (S >> m) − 1이면 +1 표본만 쓰고, 마지막 mip은 넷 모두 쓴다(`SH/Landscape/LandscapeEditLayersHeightmaps.usf:244–311`, `…Weightmaps.usf:426–488`). 표본이 늘 같은 subsection 안에 있으므로 값은 component마다 따로 구해도, 텍스처 공유와 상관없이 같다. 높이는 정수로 읽어 RoundHalfToEven(Σh / n)이다(11.2절 정수 읽기). 법선 B·A와 weight channel 넷은 UE 식 그대로 float로 Σ(b / 255)를 표본 순서 (+0, +0)·(+1, +0)·(+0, +1)·(+1, +1)로 더해 n으로 나누고 unorm 8 bit(floor(clamp(v, 0, 1) · 255 + 0.5))로 쓴다.
4. **heightmap 텍스처 공유.** 한 묶음(region, region이 없으면 지형 전체)의 component를 묶음 원점(region 원점 component 좌표, region이 없으면 component 좌표 최소값)에서 센 격자 좌표 (cx, cy)에 놓는다. 한 변 component 수 K = min(512 / T, 32)이다(32 = 2^(7 − 2), UE 최소 상주 mip 수 7 — `Config/BaseEngine.ini` `MinTextureResidentMipCount`, `L/Private/LandscapeEdit.cpp:3203–3206`). component (cx, cy)는 텍스처 (cx / K, cy / K)의 texel ((cx mod K) · T, (cy mod K) · T)에 놓인다. 묶음 격자 W × H(좌표 최대값 + 1)에서 텍스처 열 수는 ceil(W / K)이고, 텍스처 한 변 크기는 그 열이 담는 component 수(마지막 열은 남은 수) · T를 2의 거듭제곱으로 올린 값이다(`:3207–3236`). 행도 같다. `heightmapScaleBias` = (1 / U, 1 / V, 오프셋 X / U, 오프셋 Y / V)(float — `:3412`)이고, 텍스처 mip m에서 component 영역은 오프셋 >> m에서 한 변 T >> m이다. component가 없는 자리 texel은 0이다(UE도 0으로 채운다 — `:3248`).
5. **weightmap 텍스처.** 한 변 T, mip M개, channel 0–3 = R·G·B·A다. byte 순서가 B·G·R·A이므로 channel 0–3의 byte 위치는 2·1·0·3이다(UE `ChannelOffsets` — `L/Private/LandscapeEditInterface.cpp:31`). 쓰지 않는 channel은 0이다. channel c의 mip 0은 그 주인 component의 칠 layer 평면을 규칙 1 배치(subsection 경계 정점은 두 texel)로 놓은 것이고, 나머지 mip은 규칙 3(channel 넷 모두 UE float 식)이다. 텍스처 한 장은 component 하나 크기이므로 주인이 여럿이어도 mip 값은 channel마다 따로 구한 것과 같다.
6. **weightmap channel 배치.** UE 가져오기 규칙(`L/Private/LandscapeEdit.cpp:3428–3530`)을 묶음 전체에 한 번에 적용한다. component를 행 우선(cy 바깥, cx 안)으로 돌고, component마다 병합 결과의 칠 layer 중 weight가 하나라도 0이 아닌 것(구멍 layer 포함)을 병합 결과 순서대로 놓는다(전부 0인 layer는 빠진다 — UE `IsLayerAllZero`, `:3317–3323`). 남은 layer 수 r이 4보다 작으면, 이미 만든 텍스처 중 (쓴 channel 수 + r ≤ 4)인 것 가운데 그 텍스처를 만든 component와의 격자 거리 제곱이 가장 작은 것(같으면 먼저 만든 것)에 r개를 다음 channel부터 이어 넣는다. 그런 텍스처가 없거나 r ≥ 4이면 새 텍스처를 만들고(만든 component = 지금 component) min(r, 4)개를 channel 0부터 넣는다. component의 `weightmapLayerAllocations`는 (`layerInfo`, component 자기 텍스처 목록 번호, channel)이고, 자기 텍스처 목록은 처음 쓴 순서다. 편집 중 칠 layer 집합이 바뀌면 묶음 배치를 다시 계산한다(11.2절). 도구 출력(`TerrainWeightmapLayout` — TN1d2)은 `layerInfo` 대신 component 입력의 칠 layer 번호를 쓰고, `TerrainComponent`가 생기는 TN2가 그 번호를 `layerInfo`로 바꿔 `weightmapLayerAllocations`에 넣는다. 텍스처마다 channel 넷의 주인(UE `ChannelUsage` — component 번호·layer 번호, 없으면 비어 있음)과 만든 component 좌표를 둔다. 입력 오류: 무효 component 크기·좌표가 0 – 255(`TerrainSizing::MaxComponentsPerSide` − 1) 밖·같은 좌표 두 번·평면 길이가 정점 수와 다름은 `InvalidArgument`다. 구현은 결과가 같은 범위에서 UE의 전체 선형 탐색을 쓰지 않는다. 다 차지 않은 텍스처는 component마다 많아야 하나(마지막 걸음에서 만든 것)이므로, 만든 좌표별 격자에 두고 지금 좌표에서 Chebyshev 고리 k를 넓혀 가며 찾는다. 고리 k의 거리 제곱은 k² 이상이므로 k² > 찾은 최소 거리 제곱이면 멈춘다. 같은 거리는 텍스처 번호로 가른다. 쓴 channel 수별 개수가 0이라 맞는 텍스처가 없으면 찾지 않는다. 편집 중 다시 계산하는 경로(11.2절)에서 component 256²개가 모두 layer 3개를 칠한 경우처럼 열린 텍스처가 많아도 대개 이웃 몇 칸에서 끝난다.
7. **bounds.** `cachedLocalBox`는 UE `UpdateCachedBounds`(`L/Private/LandscapeEdit.cpp:331–464`)와 같다. X·Y는 0–`componentSizeQuads`(component 로컬 quad 단위), Z는 mip 0 모든 정점 로컬 높이((h − 32768) / 128)의 최소·최대다. 둘이 같으면 Z만 ±1 넓힌다(`:453–457`). Z 확장(`negative/positiveZBoundsExtension`)은 넣지 않는다 — world bounds 계산이 component 값, proxy 값 순서로 더한다(UE `CalcBounds` — `L/Private/Landscape.cpp:2308–2320`, TN3).
8. **`mipToMipMaxDeltas`.** UE 식 그대로다(`L/Private/LandscapeEdit.cpp:172–328`·`:360–445`, 자리 번호 `L/Private/LandscapeUtilsPrivate.cpp:33–63`). 관련 mip 수 R = M − 1(UE `GetNumRelevantMips` — `L/Private/Landscape.cpp:2123–2132`, N = 2여도 같은 값)이다. mip m < R마다 component 텍스처 영역(한 변 T >> m)의 2×2 texel 묶음 q의 로컬 높이 최소·최대·평균(double)을 구한다(UE는 정점 좌표로 읽지만 경계 texel 두 개가 같은 값이라 같다 — `:411–421`). 결과는 R(R − 1) / 2개다. 원천 mip s(0 ≤ s < R − 1)와 대상 번호 k(s < k < R)의 값은 자리 Σ_{x<s}(R − 1 − x) + (k − s − 1)에 두고, mip s의 모든 q에 대한 max(|q.최소 − D.평균|, |q.최대 − D.평균|)의 최대값이다. D는 k = s + 1이면 q 자신, k ≥ s + 2이면 mip k의 묶음 (qx >> (k − s), qy >> (k − s))다(mip s + 1 묶음을 건너뛰는 것까지 UE와 같다 — `:296–310`). 값이 모두 1/512의 정수배라 double 계산이 정확하다.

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
| `terrainMaterial`·`terrainHoleMaterial` | (603·607) | 덮어쓰기 가능 | 비움(새 지형을 만들 때 `TerrainSettings::defaultTerrainMaterial`로 채운다 — UE `DefaultLandscapeMaterial`은 새 지형 화면에 미리 채우는 값)·비움(비면 지형 머티리얼을 쓰고 Opaque면 Masked로 바꿔 쓴다 — UE 주석 `:606`) |
| `useDynamicMaterialInstance` | `bUseDynamicMaterialInstance`(945) | 덮어쓰기 가능 | 끔(켜면 component마다 런타임 머티리얼 instance — 3.4절) |
| `perLodOverrideMaterials` | (494) | 덮어쓰기 가능 | 비움 |
| `negativeZBoundsExtension`·`positiveZBoundsExtension` | (671·677) | 덮어쓰기 가능 | 0 |
| 그림자 표지(`castShadow`·`castDynamicShadow`·`castStaticShadow`·`castContactShadow`·`castFarShadow`·`castHiddenShadow`·`castShadowAsTwoSided`) | (742–771) | 덮어쓰기 가능 | 켬·켬·켬·켬·켬·끔·끔(UE 생성자 — `L/Private/Landscape.cpp:1750–1767`) |
| `affectDistanceFieldLighting`·`affectDynamicIndirectLighting` | (775·779) | 덮어쓰기 가능 | 켬·켬 |
| `lightingChannels` | (789) | 덮어쓰기 가능 | |
| `renderCustomDepth`·`customDepthStencilWriteMask`·`customDepthStencilValue` | (822–830) | 덮어쓰기 가능 | 끔 |
| `holdout` | `bHoldout`(819) | 덮어쓰기 가능 | 끔 |
| `maxDrawDistance` | `LDMaxDrawDistance`(834) | 덮어쓰기 가능 | 0(무한) |
| `defaultPhysicalMaterial` | `DefaultPhysMaterial`(591) | 덮어쓰기 가능 | 없음 |
| `collisionMipLevel`·`simpleCollisionMipLevel` | (846·850) | 덮어쓰기 가능 | 0·0 |
| 충돌 body 설정(채널·응답·프로필) | `BodyInstance`(854) | 덮어쓰기 가능 | 프로필 `BlockAll` |
| `generateOverlapEvents` | (864) | 덮어쓰기 가능 | 끔 |
| `usedForNavigation`·`fillCollisionUnderTerrainForNavmesh` | (933·937) | 덮어쓰기 가능 | 켬·끔 |
| `navigationGeometryGatheringMode` | `NavigationGeometryGatheringMode`(941) | 덮어쓰기 가능 | Default(4.5절) |
| `maxPaintedLayersPerComponent` | (948, 에디터 전용) | 덮어쓰기 가능 | 0 |
| `grassTypeOverrides` | `GrassTypesOverrides`(842) | 덮어쓰기 가능 | 비움 |
| `streamingDistanceMultiplier` | (599) | 덮어쓰기 가능 | 1 |
| `stripPhysicsWhenCookedClient/Server`·`stripGrassWhenCookedClient/Server` | (986–998) | 덮어쓰기 가능 | 끔 |
| `targetLayers` | `TargetLayers`(1682) | 상속 | 칠 layer 이름 → `TerrainLayerInfo` |

component 단위 덮어쓰기(UE `ULandscapeComponent` — `LandscapeComponent.h`): `overrideMaterial`(456)·`overrideHoleMaterial`(459)·`perLodOverrideMaterials`(583)·`collisionMipLevel`(621)·`simpleCollisionMipLevel`(625)·`negative/positiveZBoundsExtension`(630·635)·`forcedLod`(643, −1)·`lodBias`(647)·`layerAllowList`(670).

뒤로 미루는 공유 속성: Nanite 묶음(490–511 — TN15), RVT 묶음(625–662 — TN15), HLOD 묶음(953–974 — TN14), lightmap 묶음(587·738·838 — 1.3절), VSM 묶음(798–814 — `ShadowCacheInvalidationBehavior`(755) 포함)·`affectIndirectLightingWhileHidden`(783)(1.3절 — `PrimitiveComponent`와 렌더러에 그 기능이 생길 때).

### 2.6 칠 layer 정의 `TerrainLayerInfo`

UE `ULandscapeLayerInfoObject`와 같은 필드: `layerName`, `physicalMaterial`, `hardness`(0–1), `minimumCollisionRelevanceWeight`(0–1), spline 감쇠 변조(`texture`·`colorMask`·`tiling`·`bias`·`scale` — 6.4절), `layerUsageDebugColor`, `blendMethod`(`None`·`FinalWeightBlending`·`PremultipliedAlphaBlending`), `blendGroup`(Name). 새 layer info의 기본은 `TerrainSettings::defaultLayerInfoObject`가 있으면 그 사본이고, 없으면 `blendMethod` = `TerrainSettings::targetLayerDefaultBlendMethod`(None)다(UE `LandscapeSettings.h:128·165`). 구멍 layer는 엔진 콘텐츠 `/Engine/Terrain/HoleLayer`(이름 `Hole`)다(UE `VisibilityLayer` 대응).

**TN2a 세부.**

- 필드 배치는 UE를 따른다(`L/Classes/LandscapeLayerInfoObject.h:64–113·259–263`): `layerName`·`physicalMaterial`(`ObjectRef<PhysicalMaterial>` — UE 강한 참조)·`hardness`·`layerUsageDebugColor`·`blendMethod`·`blendGroup`은 모든 빌드, `minimumCollisionRelevanceWeight`와 spline 감쇠 변조 다섯(`splineFalloffModulationTexture` — `ObjectRef<Texture2D>`, `…ColorMask` — enum `TerrainSplineModulationColorMask` Red·Green·Blue·Alpha, 기본 Red, `…Tiling` 1(0.01 이상)·`…Bias` 0.5(0 이상)·`…Scale` 1(0 이상))은 `#if ROCKS_WITH_EDITOR_DATA` 안이다(UE `WITH_EDITORONLY_DATA` — 충돌 우세 layer 굽기와 spline 래스터가 에디터에서만 읽는다).
- `Validate`: `hardness`·`minimumCollisionRelevanceWeight`는 유한한 [0, 1], spline 감쇠 변조 `tiling` ≥ 0.01·`bias` ≥ 0·`scale` ≥ 0(유한), `blendMethod`는 알려진 값. 어기면 `InvalidArgument`(UE는 편집기가 자른다 — Rocks는 PhysicalMaterial처럼 읽는 쪽이 거부한다).
- 병합 입력 값: `MakePaintLayerBlend(out)`이 `layerInfo` = 이 에셋 id, `blendMethod`, `blendGroup`(UE `GetBlendGroup`처럼 PremultipliedAlphaBlending일 때만 값 — 아니면 빈 이름, `LandscapeLayerInfoObject.cpp:56–59`), `hole` = 이 에셋이 구멍 layer(`EngineTerrainHoleLayerId`)인지로 채운다. 대표 에셋이 아니면(id가 null) `InvalidArgument`.
- 사용 표시 색: UE는 객체 경로 문자열(UTF-16) SHA-1의 앞 세 byte / 255, alpha 1로 만든다(`LandscapeLayerInfoObject.cpp:31–37` — 템플릿이 아닌 새 객체의 생성자). Rocks는 생성자에 경로가 없으므로 함수 `TerrainLayerInfo::MakeUsageDebugColor(path)`가 패키지 경로 UTF-8의 엔진 콘텐츠 해시(BLAKE3 `ContentHasher` — SHA-256은 정해진 쓰임만 허용, ContentHash CH5) 앞 세 byte / 255, alpha 1을 돌려준다(값은 UE와 다르다 — 해시 함수와 문자열 부호화가 다르고, 색을 고르는 규칙만 같다). 필드 기본은 (0, 0, 0, 0)이고(UE 템플릿 값과 구멍 layer 값 — `L/Private/Landscape.cpp:1807`), 새 layer info를 만드는 곳(TN8 Create Layer Info·새 지형 만들기 TN2d)이 기본 원본(`defaultLayerInfoObject`)이 없으면 `ApplyNewLayerInfoDefaults(settings, path)`로 이 색과 `blendMethod` 기본을, 기본 원본의 사본이면 `ApplyCopiedLayerInfoDefaults(path)`로 색만 새로 채운다(섞기 방식·묶음 등은 사본 값 — UE `CreateTargetLayerInfo`, `L/Private/LandscapeUtils.cpp:313–326`이 사본에도 `SetLayerUsageDebugColor`를 부른다). 색 규칙은 시험이 고정 기대 byte로 지킨다(엔진 해시 알고리즘이 바뀌면 새 layer info 색이 바뀌므로 시험이 알린다).
- 일반 에셋 만들기(`asset-new`·Strata 새 에셋)는 이 기본을 채우지 않는다(UE는 모든 새 객체의 생성자가 채운다 — Rocks 생성자에는 경로·설정이 없다). 구멍 layer가 그 값(색 (0, 0, 0, 0)·섞기 None)이다. Strata 콘텐츠 브라우저의 새 `TerrainLayerInfo`가 위 함수를 부르게 하는 만들기 hook은 TN8이 더한다.
- 에셋 찾기 태그: UE `LayerName`은 `AssetRegistrySearchable`이다(`LandscapeLayerInfoObject.h:64`). Rocks는 태그 hook(`AssetTypeHooks` Tags)으로 `layerName`을 내는 일을 TN8(TargetLayers 패널의 layer info 고르기)이 더한다.
- 구멍 layer 엔진 콘텐츠: `asset-new TerrainLayerInfo /Engine/Terrain/HoleLayer layerName=Hole`으로 만든 에디터 패키지를 커밋하고 그 id를 상수 `EngineTerrainHoleLayerId`(`Terrain/TerrainEngineAssetIds.h`)로 둔다. 다른 필드는 기본값이다(사용 표시 색 (0, 0, 0, 0)). 패키지 형식 판을 올릴 때는 TNR16(`asset-new --asset-id`)으로 같은 id에 다시 만든다.

섞기 값(리플렉션 enum `TerrainLayerBlendMethod`와 병합 입력 값 `TerrainPaintLayerBlend` — `layerInfo` 에셋 id·`blendMethod`·`blendGroup`·`hole`)은 TN1a에, 에셋 타입(나머지 필드 포함)·구멍 layer 엔진 콘텐츠는 TN2에 둔다. 병합(TN1)·우세 layer(TN3)·구멍 렌더(TN4)가 앞서 쓰기 때문이다. TN8은 TargetLayers 패널과 "Create Layer Info" 화면만 더한다(10.1절).

### 2.7 `TerrainInfo`와 `TerrainWorldSubsystem`

- `TerrainWorldSubsystem`(World subsystem)이 GUID → `TerrainInfo`를 갖고 LOD 그룹 키 → 지형 목록(TND16)을 답한다. proxy가 World에 등록·해제될 때 갱신된다(UE `ULandscapeInfo::RegisterActor`·`RegisterActorComponent`).
- `TerrainInfo`: 주인(`Terrain`, 없을 수 있음 — region만 로드된 경우), region 목록(정렬), `(componentX, componentY) → TerrainComponent`, 칠 layer 사용 표, 선택 영역 mask(편집 — 8.1절).
- subsystem은 에디터 병합 예약 표를 갖는다(`#if ROCKS_WITH_EDITOR_DATA` — 5.4절). 처리는 `TerrainEditor`가 정해진 시점에 동기로 한다(Tick이 아니다 — 편집 World 시계는 흐르지 않는다, Strata 37.7절 2. 병합은 Developer 모듈 `TerrainTools`라 게임 빌드의 런타임 모듈이 부르지 않는다). 편집 World에 이 subsystem이 생기려면 TNR14가 필요하다. subsystem Tick(게임 World): grass 갱신(6.6절), 에디터에서 이웃 region이 로드·내림될 때 가장자리 법선 재계산과 `neighborEdges` 갱신(9.3절). 런타임 가장자리 보정은 없다(TND15).

**TN2c 세부.** 근거: `L/Private/Landscape.cpp:1948–1958`(proxy의 info 찾기·만들기), `:3255–3330`(proxy `PostRegisterAllComponents`·`UnregisterAllComponents`), `:2490–2545`(component `OnRegister`·`OnUnregister`), `:5629–5700`(`FixupSharedData`), `:6434–6470`(주인이 생긴 뒤 region 맞추기), `:6570–6772`(`ULandscapeInfo::RegisterActor`·`UnregisterActor`), `:7036–7130`(`RegisterActorComponent`·`UnregisterActorComponent`), `L/Private/LandscapeUtils.cpp:613–633`(region 정렬). TN2c를 TN2c1(등록 색인)과 TN2c2(칠 layer 사용 표·병합 예약 표·World 질의)로 나눈다. TN2c2 세부는 TN2c1 뒤 이 절에 더한다.

- **TN2c1 — 등록 시점.** UE는 proxy를 `PostRegisterAllComponents`(편집 World 포함)에서 info에 등록한다. 그때 이미 등록된 component를 XY 표에 함께 넣고, 등록된 proxy에 나중에 붙는 component는 component `OnRegister`가 넣는다. Rocks 편집 World는 Actor를 깨우지 않아 `OnFrameworkPreAwake`가 불리지 않으므로, World에 Component 등록 hook 짝을 더한다(EngineRuntime 17.8절 — `OnFrameworkComponentsRegistered`·`OnFrameworkComponentsUnregistering`, 편집 World도). `TerrainProxy`가 이 둘을 재정의해 subsystem에 proxy를 등록·해제하고, `TerrainComponent`는 `OnRegister` 끝(기반 등록 뒤)·`OnUnregister` 처음에 자기 proxy가 등록돼 있을 때만 component를 넣고 뺀다. subsystem이 없는 World(지형 모듈이 시작되지 않은 World·생성 판정이 거른 World)에서는 아무것도 하지 않는다(navigation과 같다 — 오류 아님).
- **TN2c1 — subsystem.** `TerrainWorldSubsystem`(`Terrain/World/`)은 `Type()`(키·이름 "Terrain"·만들기)을 갖고, 모듈 객체가 `Startup`에서 `WorldSubsystemCatalog`에 올리고 `Shutdown`에서 내린다(Navigation 선례 — `Terrain`이 `ModuleLoader`에 private 의존). 생성 판정은 World 기본(Game·Editor·Tryout)이다. 갖는 것: GUID → `TerrainInfo`(소유 — 정렬된 표, 순회 순서가 GUID 순이라 결정적)와 등록된 proxy 표(proxy → GUID·넣은 component 수). LOD 그룹은 따로 표를 두지 않고 info마다 가진 키로 답한다(TND16 — 키 0은 그룹 없음이라 빈 목록). 공개 함수: `FindInfo(guid)` → `TerrainInfo*`(없으면 nullptr), `InfoCount()`·`InfoAt(index)`, `LodGroupMembers(key, out)`(GUID 순). 등록·해제 함수(`RegisterProxy`·`UnregisterProxy`·`RegisterComponent`·`UnregisterComponent`)는 `TerrainProxy`·`TerrainComponent`만 부른다(private, friend). 마지막 proxy가 빠진 info는 지운다(UE는 빈 info를 World 정리 때까지 둔다 — Rocks는 빈 info에 쓸 것이 없고, 다시 오면 새로 만든다). 선택 영역 mask(TN8)는 그때 info에 더한다.
- **TN2c1 — proxy 등록**(UE `RegisterActor`). `terrainGuid`가 null이면 등록하지 않는다(UE와 같다 — 새로 spawn한 지형은 만들기가 GUID를 정한 뒤 `FinishSpawning`한다, TN2d). 같은 GUID의 info를 찾거나 만든다. 첫 proxy가 info의 크기 셋(`componentSizeQuads`·`subsectionSizeQuads`·`numSubsections`)과 LOD 그룹 키를 정한다. 뒤 proxy의 크기가 다르면 Error 로그와 함께 등록하지 않는다(UE `check` — Rocks는 멈추지 않고 그 proxy·component를 색인에서 뺀다. 그래서 거부되는 쪽은 등록 순서에 따라 다르다 — 크기가 다른 지형은 오류 상태다). `Terrain`이면 info에 주인이 없을 때 주인이 되고 info의 LOD 그룹 키를 자기 값으로 둔다(region이 먼저 와 다른 키를 정했을 수 있다 — region 값은 맞추기가 복사한다). 앞 주인이 World API 밖 파괴로 정리 hook 없이 사라졌으면(EngineRuntime 7.4절 — 빌릴 수 없어 hook이 불리지 않는다) Warning과 함께 사라진 proxy·component를 info에서 빼고 이 Actor가 주인이 된다(UE는 약한 참조라 null이 된다). 이미 다른 주인이 있으면 Warning(UE "Multiple landscape actors with the same GUID")이고 주인을 바꾸지 않지만 그 component는 XY 표에 넣는다(UE와 같다). `TerrainRegion`이면 region 목록에 `sectionBase` (x, y) 사전 순으로 넣는다(UE `LandscapeProxySortPredicate`·`Algo::LowerBound` — 같은 자리 region은 나중에 온 것이 앞). 그다음 proxy의 `TerrainComponents`를 차례로 넣는다(아래 component 등록). 이미 등록된 proxy를 다시 등록하면 아무것도 하지 않는다.
- **TN2c1 — 주인과 region 맞추기**(에디터 데이터 빌드만 — UE `FixupSharedData`·`FixupProxiesTransform`, `WITH_EDITOR`). 주인과 region이 둘 다 등록되는 순간 region에 공유 속성 복사와 transform 맞춤을 한다. 등록 hook 안에서는 World가 그 proxy를 빌려 쓰는 중이라 handle로 다시 빌리는 `CopyTerrainSharedProperties`(2.2절 TN2b2a)·`AlignTerrainRegionTransform`을 부를 수 없어 같은 표·같은 맞춤을 참조로 하는 `SyncTerrainRegionWithOwner(world, owner, region)`(`TerrainSharedProperties.h`, 에디터 전용 — 결과 `TerrainRegionSync`: 쓴 공유 속성 수·옮겼는지)를 쓴다. 값을 쓰면 region component 렌더 값도 다시 넣는다(`PushSharedRenderSettings` — 직접 쓰기라 `AfterEdit`가 불리지 않는다). 맞추는 때: region이 등록될 때 주인이 있으면 그 region만, 주인이 등록될 때 region 목록 모두(목록 순서, 복사는 한 번). 그래서 region이 먼저 와도 결과가 같다. 복사가 값을 하나라도 쓰면 region 이름·slot과 함께 Warning("shared properties were out of sync with the terrain and were updated — save the level" — UE `DisplaySynchronizedPropertiesMapcheckWarning`)을 남긴다. 복사·맞춤 실패는 Error 로그이고 등록은 계속한다. 게임 World는 하지 않는다(쿠킹 데이터는 맞춰져 있다 — 맞춤이 에디터 전용인 까닭은 2.2절). 이 쓰기는 Transaction을 열지 않는다: 불러오기·등록 때 맞추는 것이다. 값을 쓰거나 옮긴 region은 info의 재저장 목록(`ModifiedProxyCount`·`ModifiedProxyAt` — UE `MarkObjectDirty(bInForceResave)`·`ModifiedPackages`)에 넣는다. 그 레벨을 수정됨으로 두고 저장 뒤 목록을 비우는 일은 에디터 TN2d가 한다(Transaction 밖 쓰기라 레벨 dirty 장부가 모른다). 편집 World의 등록 hook은 Spawn Transform 뒤라(EngineRuntime 17.8절) 맞춤은 옮긴 뒤 위치를 기준으로 한다. 편집 중 주인 값이 바뀔 때 열린 region에 복사하는 일(2.2절 TN2b2a "언제 복사하는지")은 편집 Transaction 안에서 TN2d가 건다.
- **TN2c1 — proxy 해제**(UE `UnregisterActor`). 주인이면 info 주인을 비운다(그 proxy가 주인일 때만 — 두 번째 주인의 해제는 주인을 바꾸지 않는다, UE와 같다). region이면 목록에서 뺀다. 그 proxy의 component를 XY 표에서 뺀다(그 component가 그 칸을 가졌을 때만). 남은 proxy가 없으면 info를 지운다(LOD 그룹 답에서도 빠진다).
- **TN2c1 — component 등록**(UE `RegisterActorComponent`). 키는 `sectionBase / componentSizeQuads`(정확한 나눗셈 — `sectionBase`가 크기의 배수가 아니면 Error 로그와 함께 넣지 않는다. `TerrainHeightQuery`와 같은 규칙). 칸이 비어 있으면 넣고, 다른 component가 있으면 Error 로그(두 component 이름·slot·`sectionBase` — UE는 맵 검사 Warning과 "Delete Duplicate" 동작)와 함께 넣지 않는다. 뒤에 온 것을 넣지 않으므로 겹친 지형은 등록 순서에 따라 남는 쪽이 다르다 — 겹침은 오류 상태이고 겹치지 않는 데이터는 순서와 관계없이 같은 표다. component 칸 범위(최소·최대 키 — UE `XYComponentBounds`)를 함께 갖고, 빼면 다시 구한다. 해제는 그 칸이 그 component일 때만 뺀다(남은 겹친 component를 끌어올리지 않는다 — UE와 같다). info는 component → 칸 키 역표를 갖고, 해제는 넣을 때의 칸 키로 찾는다(그 뒤 `sectionBase`가 바뀌어도). 이미 다른 칸에 있는 component가 다시 들어오면 Error 로그와 함께 넣지 않는다. 칸을 가진 component가 World API 밖 파괴로 `OnUnregister` 없이 사라졌으면 Warning과 함께 비우고 넣는다(주인 자리와 같은 규칙). proxy 해제 때는 World가 그 component를 이미 파괴 대기로 두므로 칸 표에서 그 proxy의 칸을 모두 뺀다.
- **TN2c1 — LOD 그룹.** info의 LOD 그룹 키는 등록 때 정한 값이다(상속 필드라 주인·region이 같다). `LodGroupMembers(key, out)`는 info를 GUID 순으로 돌며 키가 같은 것을 담는다(지형 수가 적어 따로 표를 두지 않는다). 주인의 `lodGroupKey`가 편집·undo로 바뀌면 `TerrainProxy::AfterEdit`·`AfterUndo`가 subsystem에 다시 알려 info의 키를 고친다(그 proxy가 info의 주인일 때만 — region 값은 복사가 맞춘다). component 단위 그룹 격자(UE `FLandscapeGroup`)는 렌더 단계 TN4다.
- **TN2c1 — `TerrainInfo` 공개 함수.** `TerrainGuid()`, `Owner()`(주인 handle — 없으면 null), `RegionCount()`·`RegionAt(index)`(정렬 순), `ComponentSizeQuads()`·`SubsectionSizeQuads()`·`NumSubsections()`, `LodGroupKey()`, `FindComponent(key)`(`IntVec2` 칸 키 → handle, 없으면 null), `ComponentCount()`, `ComponentBounds(out min, out max)`(component가 없으면 거짓), `ComponentsInRowMajorOrder(out)`(칸 키 y 다음 x 순 — 결정적), `IsRegistered(proxy)`. 에디터 데이터 빌드는 `ModifiedProxyCount()`·`ModifiedProxyAt(index)`(재저장 목록 — 위 맞추기). 수명: subsystem이 소유하고, 그 GUID의 마지막 proxy 해제나 World 종료 때 사라진다. 포인터는 그때까지 유효하다(다른 GUID의 등록·해제에 옮겨지지 않는다 — 소유 포인터 배열). 다시 등록되면 새 info이므로 오래 들고 있을 때는 GUID로 다시 찾는다.

**TN2c2 세부.** 근거: `L/Private/Landscape.cpp:4550–4622`(`ULandscapeInfo::UpdateLayerInfoMapInternal` — 칠 layer 표), `L/Classes/LandscapeInfo.h:66–100`(`FLandscapeInfoLayerSettings`), `L/Private/LandscapeEditLayers.cpp:6868`·`:6895`(`RequestHeightmapUpdate`·`RequestWeightmapUpdate`), `L/Private/LandscapeCollision.cpp:1260–1290`(구멍 칸 = 왼쪽 위 정점의 우세 layer가 구멍 layer). TN2c2를 TN2c2a(칠 layer 사용 표·병합 예약 표 — 에디터 데이터 빌드)와 TN2c2b(World 질의)로 나눈다.

- **TN2c2a — 칠 layer 사용 표**(에디터 데이터 빌드만 — UE `ULandscapeInfo::Layers`도 `WITH_EDITOR`). `TerrainInfo`가 `TerrainInfoLayer`(`layerName` — `Name`, `layerInfo` — `AssetId`, null이면 이름만 있는 자리 — UE placeholder) 목록을 갖는다. 순서는 주인 `targetLayers`(`OrderedMap`) 순서다(UE `GetTargetLayers()` 순회). 이름이 구멍 layer 이름(`EngineTerrainHoleLayerName` = "Hole" — 엔진 콘텐츠 `HoleLayer`의 `layerName`, 시험이 대조)이고 `layerInfo`가 null인 항목은 구멍 layer(`EngineTerrainHoleLayerId`)로 채운다(UE가 `VisibilityLayer`로 채우는 것과 같다). 다시 만드는 때: 주인이 등록될 때, 주인의 `targetLayers` 편집·undo 뒤(`TerrainProxy::AfterEdit`·`AfterUndo` — LOD 그룹 키와 같은 자리, 주인일 때만), 주인이 해제될 때(비운다 — UE는 주인 없이 갱신하지 않고 옛 표를 두지만 Rocks는 주인 없는 표를 두지 않는다). 공개 함수: `LayerCount()`·`LayerAt(index)`·`FindLayer(name)`(없으면 nullptr). UE 항목의 `Owner`(info 주인과 같다)·`ThumbnailMIC`(TargetLayers 패널 썸네일 — TN8)·`DebugColorChannel`(보기 모드 — TN6)은 그 단계가 필요하면 더한다. UE `TargetLayersForFixup`(옛 데이터 고치기)은 하위 호환이라 두지 않는다. 표가 바뀐 뒤의 병합 초기화(UE `RequestLayersInitialization`)는 TN2d가 예약 표로 한다.
- **TN2c2a — 병합 예약 표**(에디터 데이터 빌드만 — 5.4절). 종류 `TerrainMergeKind`(`uint8` 표지: `Heightmap` = 1 — 높이·법선, `Weightmap` = 2, 둘 다 = 3). `TerrainInfo`가 component → 종류 표와 지형 전체 종류를 갖는다. `TerrainWorldSubsystem` 공개 함수:
  - `RequestMerge(terrainGuid, component, kind)`: 그 component의 예약에 kind를 더한다(OR). 지형이 색인에 없거나 component가 그 지형 칸 표에 없으면 `NotFound`(World API 밖 파괴로 사라진 component도 — 그때 사라진 항목을 Warning과 함께 정리한다, TN2c1 규칙), kind가 0이거나 범위 밖이면 `InvalidArgument`(조용히 버리지 않는다 — 부르는 쪽이 로그를 남긴다). 할당 실패는 `OutOfMemory`.
  - `RequestFullMerge(terrainGuid, kind)`: 지형 전체 예약에 kind를 더한다. 오류는 위와 같다(component 없음).
  - `TakeMergeRequests(terrainGuid, out)`: `TerrainMergeBatch`(`full` 종류, `components` — `TerrainMergeRequest{component, kind}` 칸 키 행 우선 순서, y 다음 x — 결정적)로 꺼내고 표를 비운다. 지형이 없으면 `NotFound`. 할당 실패면 표를 그대로 두고 `OutOfMemory`(예약을 잃지 않는다).
  - `HasMergeRequests(terrainGuid)`: 남은 예약이 있는지다(없는 지형은 거짓).
  - UE의 다른 구분은 두지 않는다: `Update_*_Editing_NoCollision`(획 중 충돌 갱신 미루기)은 충돌 갱신 시점 규칙이라 TN3(편집 획 충돌 갱신)이 필요하면 표지를 더한다. `_All_Modes`(편집 갱신과 전체 갱신 — client·쿠킹 데이터 포함)는 Rocks 병합이 늘 최종 결과를 동기로 만들어 하나다. `bInUserTriggered`는 UE의 배경 자동 갱신 거르기인데 Rocks에는 배경 갱신이 없다(5.4절).
  - component가 칸 표에서 빠지면(해제·proxy 해제·World 밖 파괴 정리) 그 예약도 지운다. 짝 없는 예약은 계약 위반이라 꺼낼 때 Error 로그와 함께 버린다. info가 지워지면 예약도 사라진다(다시 열면 TN2e가 저장된 병합 결과를 쓴다).
  - 예약하는 쪽(edit layer 속성·순서 변경의 타입 hook, 도구 적용, `TerrainEditLayerOps`)과 처리 시점(5.4절 — 도구 적용 직후·Transaction 끝 전·undo/redo 뒤·저장 전)은 TN2d다. edit layer는 World를 모르는 하위 객체라 hook이 subsystem을 찾는 길도 TN2d가 정한다.
- **TN2c2b — World 질의.** 4.4절 표의 `TerrainInfo` 함수다. 세부(높이 원천 — 에디터 데이터 빌드는 component 편집 원천의 `merged.heights`, 구멍 칸 = 왼쪽 위 정점의 구멍 layer weight > 170(4.2절), 질의 묶음을 처음 질의 때 만들고 component 묶음·편집 원천이 바뀌면 다시 만들기, 높이가 바뀌면 `RefreshBounds`, world ↔ 지형 로컬 변환 — 주인 root transform, 주인이 없으면 첫 region에서 `sectionBase`만큼 되돌린 frame, 쿠킹 원천은 TN3)는 TN2c2a 뒤 이 절에 더한다. 스레드: World의 게임 스레드 전용이다.

### 2.8 크기 계산 예

63 quad × 1 subsection, 8×8 component, scale 100: 정점 505×505, 한 변 504 quad = 504 m. heightmap 텍스처 한 변 component 수 = min(512 / 64, …) = 8 → 한 장 512×512(mip 0 = 64 texel × 8). weightmap = 64×64 BGRA8 × (칠 layer 수 / 4 올림).
