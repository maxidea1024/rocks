# 지형 — 9. region·스트리밍·쿠킹

[목차](README.ko.md)

## 9. region·스트리밍·쿠킹

### 9.1 UE 5.8 방식(확인한 사실)

1. **World Partition 지형.** `ALandscape`(공유 속성·edit layer 목록)는 공간 로드되지 않는다(`L/Private/Landscape.cpp:1855`, 바꿀 수 없음 — `L/Classes/Landscape.h:325`). component는 `ALandscapeStreamingProxy`(partition Actor — `GetDefaultGridSize` 1 — `L/Classes/LandscapeProxy.h:1073`)에 격자로 묶인다. 격자 한 칸 = `GridSizeInComponents`개 component의 정사각(`FLandscapeConfig` — `L/Public/LandscapeConfigHelper.h:30–45`), 새 지형 기본 2(에디터 설정 `WorldPartitionGridSize` — 7.5절). 격자 크기 바꾸기는 `ULandscapeSubsystem::ChangeGridSize`(`L/Public/LandscapeSubsystem.h:153`)다. 새 proxy·spline Actor의 공간 로드 여부는 `bAreNewLandscapeActorsSpatiallyLoaded`(기본 참 — `Landscape.h:654`)다.
2. **편집 영역(UE "landscape region").** 큰 가져오기에서 에디터가 한 번에 다 올리지 않도록 `RegionSize`(기본 16 component) 단위 `ALocationVolume`을 만들어 영역마다 로드·처리·저장한다(`LE/Private/LandscapeRegionUtils.h:20–29`). 이것은 편집 도구용 묶음이고 스트리밍 단위가 아니다.
3. **World Partition이 아닐 때**는 proxy를 하위 레벨에 두고 레벨 스트리밍을 쓴다(MoveToLevel 도구).
4. **가장자리 보정.** proxy마다 따로 쿠킹·스트리밍되므로 이웃이 로드될 때 heightmap 가장자리 texel(높이·법선)이 맞지 않을 수 있다. heightmap 텍스처마다 붙은 `ULandscapeHeightmapTextureEdgeFixup`(`L/Classes/LandscapeEdgeFixup.h:198–227`)이 가장자리·모서리 8방향의 mip별 snapshot(`FHeightmapTextureEdgeSnapshot` — :146–196, 자기 쪽 삼각형만으로 만든 법선, 해시로 바뀜 판정)을 갖고, 이웃이 붙으면 GPU 텍스처 가장자리를 섞어 고친다(그룹 좌표 `FLandscapeGroup` — `L/Private/LandscapeGroup.h`). 이 그룹은 `LODGroupKey`로 묶인 다른 지형도 포함한다(2.1절 13). 스트리밍된 mip 가장자리도 고친다(`landscape.PatchStreamingMipEdges` 기본 1 — `L/Private/LandscapeGroup.cpp:45`).
5. **스트리밍과 LOD.** heightmap은 일반 텍스처 mip 스트리밍을 탄다. 렌더는 상주하지 않은 mip보다 높은 LOD를 쓰지 않는다(`MinStreamedLOD = min(전체 mip − 상주 mip, log2(subsection 정점) − 1)` — `L/Private/LandscapeRender.cpp:1575`).
6. **쿠킹 heightmap 저장 압축.** GPU 텍스처는 무압축(`CompressionNone`·sRGB 끔·Clamp — `L/Private/LandscapeEdit.cpp:8003–8024`)이지만, 쿠킹 저장은 따로 압축한다: `landscape.HeightmapCompressionMode` 기본 1(`L/Private/Landscape.cpp:245–253`, 플랫폼별 값·쿠킹 의존성 `:4264–4270`)이면 `ULandscapeTextureStorageProviderFactory`가 mip마다 중복 행·열(subsection 경계)을 없애고 높이를 delta로 부호화해 bulk에 둔다(`LandscapeTextureStorageProvider.cpp:842–`, `landscape.HeightmapCompressionMipThreshold` 32 이상 mip만 — `Landscape.cpp:2470–2478`). 읽을 때 풀어 GPU 텍스처를 만든다.
7. **쿠킹에서 빼는 것.** edit layer 원본, 편집기 전용 충돌, 칠 layer info 썸네일 등 편집 데이터. grass map은 `bStripGrassWhenCookedClient`·`bStripGrassWhenCookedServer`(`LandscapeProxy.h:995–999`)로 대상별로 뺀다.

### 9.2 Rocks region

- `Terrain`은 공간 로드되지 않는다(UE 1과 같다). `TerrainRegion`은 component를 격자로 묶는다. 격자 크기는 `gridSizeInComponents`(새 지형 기본 2)다.
- **CR22(World Partition) 전.** region은 같은 레벨에 있는 보통 Actor이고 레벨과 함께 모두 로드된다. 스트리밍은 없다. component 데이터는 레벨 패키지의 component별 bulk(TNR13)로 나눠 두므로 저장 단위는 component별로 나뉜다.
- **CR22 뒤(TN12b).** region은 World Partition 셀에 놓이는 공간 로드 Actor다(UE partition Actor와 같은 뜻 — 격자 크기는 지형이 정하고 셀 크기와 따로다). 격자 크기 바꾸기(`TerrainEditData::ChangeGridSize` — 5.5절)는 region을 다시 만들고 component를 옮긴다(Transaction 하나).
  - 월드 스트리밍 스펙(WorldStreaming 개정 2 — d9dfd02bc)과 맞춘 규칙이다.
    - `TerrainRegion`은 공간 로드 Actor이고, 지형 격자 이름을 Actor `runtimeGrid`에 적는다(WorldStreaming 2.3절·3.4절). 맵의 `streaming.mainGrid`와 `additionalGrids`에 그 이름이 없으면 기본 격자로 가고 Warning이 난다. 맵에 격자를 더하는 일은 TN12b 도구 스펙이 정한다.
    - 공유 속성을 가진 `Terrain`은 `CanBeSpatiallyLoaded()`가 거짓이다(WorldStreaming 2.3절).
    - 조합 머티리얼(14.3절)은 지금 주 레벨이 모두 참조하므로 셀이 내려가도 메모리에 남는다. TN12b가 셀마다 그 셀의 조합만 참조하게 나눈다.
    - 이웃 region 조회는 같은 레벨 안에서 끝난다. 쿠커가 행을 셀로 나누는 것은 행 쿠킹 뒤다(WorldStreaming 3.1절 4·3.7절).
- **격자 바꾸기는 edit layer를 복제하지 않는다**(개정 43 — 개정 42 정정): UE `ChangeConfiguration`(`L/Private/LandscapeConfigHelper.cpp:478–493`)은 격자 크기만 바뀌면 `ChangeGridSize`로 component만 옮긴다. `DuplicateLayerAndMoveBrushes`(`L/Private/LandscapeEditLayers.cpp:8834`)는 component·subsection 크기를 바꿔 새 지형을 만드는 경로가 부르고, Rocks에서는 8.5절 Resize 도구 몫이다(5.5절 TN2d2 세부).
- **편집 영역**(UE 2)은 TN12b의 가져오기 도구가 쓴다. 이름은 `TerrainEditArea`(편집 전용, 쿠킹하지 않음)다.
- **하위 레벨 방식**(UE 3)은 만들지 않는다. Rocks 레벨 스트리밍·World Partition은 CR22와 함께 정하도록 레벨 패키지가 미뤄 두었다([레벨 패키지](../LevelPackage/01-ScopeUe.ko.md) 1장 `:9`, [결정](../LevelPackage/05-DecisionsStages.ko.md) LP-D12 `:22`).

### 9.3 가장자리 일치(TND15)

UE는 런타임에 가장자리를 고친다. Rocks는 **쿠킹이 가장자리를 맞춰 내보내고 런타임 보정을 두지 않는다**:

- component 렌더 데이터의 높이는 공유 가장자리 정점을 양쪽이 같은 값으로 갖는다(2.3절 — 겹침 정점 일치 검사).
- 법선은 6개 삼각형 평균(5.1절)이고, 가장자리 정점의 이웃 삼각형은 옆 component 높이를 쓴다. 쿠커는 component마다 **8방향 이웃의 가장자리 한 줄**을 함께 읽어 법선을 계산한다. CR22 전 TN12 한계(LevelPackage LP-D24 — 개정 39): 쿠커는 같은 레벨 테이블의 행만 `Find`로 보므로, 다른 레벨 패키지에 있는 이웃(같은 LOD 그룹의 다른 지형 포함)은 "없음"으로 계산한다 — 그 가장자리는 자기 쪽 삼각형만 쓴다. 이웃이 없다는 사실도 방향마다 증분 키에 넣는다(이웃이 생기면 다시 쿠킹되게). CR22 뒤 TN12b가 다른 패키지 이웃을 읽는다. UE snapshot이 자기 쪽 삼각형만으로 법선을 만들고 런타임에 이웃과 섞는 것(`LandscapeEdgeFixup.h:140–196`)을 쿠커가 미리 하는 셈이다.
- **LOD 그룹(TND16).** `lodGroupKey`가 같은 다른 지형도 이웃이다. 같은 그룹의 지형은 component 크기·XY scale·회전이 같고 component 격자가 맞물릴 때만 이웃으로 친다(Rocks 규칙 — 어긋나면 에디터가 그룹 설정 때 Warning). 쿠커는 그룹 이웃의 가장자리 줄도 읽는다.
- mip은 "가장자리 texel은 가장자리 표본만으로 평균" 규칙(5.1절 6)이라 같은 원본이면 양쪽 mip 가장자리가 같다. 저장 압축이 무손실이므로(TND17 — 9.4절) 풀어도 같다. 그래서 UE `landscape.PatchStreamingMipEdges`의 몫도 필요 없다.
- 그러므로 로드 순서와 상관없이 가장자리 높이·법선이 같다. 남는 차이는 **로드되지 않은 이웃 쪽 정점 LOD**뿐이고, 이것은 3장 LOD 규칙(이웃 LOD 없으면 자기 LOD — UE와 같다)으로 처리한다.
- **에디터.** 이웃 region이 로드되지 않은 채 가장자리 component를 고치면 법선 계산에 이웃 줄이 없다. 이때는 저장된 이웃 가장자리 줄(`TerrainComponentEditData::neighborEdges` — 2.3절, UE snapshot과 같은 몫)을 쓰고, 이웃이 로드되면 둘 다 다시 계산한다(subsystem Tick — 2.7절).
- **UE와의 차이.** UE는 쿠킹 단위가 proxy별이고, LOD 그룹으로 묶인 다른 지형과 스트리밍 mip 가장자리, 압축 저장 복원까지 런타임 보정이 맡는다. Rocks 쿠커는 같은 지형과 같은 LOD 그룹의 이웃 가장자리를 읽고, 저장 압축은 무손실이라 그 단계가 없다. 쿠킹 결과가 이웃 변경에 의존하게 되므로, 증분 쿠킹 키(`TerrainCookKey`)에 8방향 이웃(그룹 이웃 포함) 가장자리 해시를 넣는다. component 단위 증분 쿠킹 hook은 레벨 패키지 요청 TNR13이다(`LevelComponentDataCooker::WriteComponentKey`). 쿠커가 읽는 에셋(머티리얼·`TerrainLayerInfo`)은 리플렉션 참조(`weightmapLayerAllocations` 등)로 레벨의 Hard 의존이어야 하고, 그 에셋의 cookKey·콘텐츠 해시를 `WriteComponentKey`에 넣는다(의존이 바뀐 행만 다시 쿠킹). native 편집 byte 안의 `AssetId`는 의존을 만들지 않으므로 쿠커는 그 id로 에셋을 열지 않는다.

### 9.4 렌더 데이터 쿠킹

`TerrainTools`의 쿠커가 component마다 낸다(Asset 쿠킹 단계 — 레벨 패키지 쿠킹에서 부름). 렌더 데이터 생성은 에디터 병합과 같은 함수다(5.3절 5).

| 산출 | 내용 | 근거 |
| --- | --- | --- |
| heightmap | 2.4절 배치(높이 16 bit·법선 XY), mip 전체 | UE heightmap 텍스처 |
| weightmap | component 할당(`weightmapLayerAllocations`) 순서의 BGRA8, mip 전체 | UE weightmap 텍스처 |
| 렌더 기술 | LOD 설정·LOD 그룹 키·bounds·mip별 최대 높이 차(`mipToMipMaxDeltas`)·머티리얼 조합 키 | 3장 |
| 충돌 | `TerrainCollisionComponent` 데이터(높이·칸 마커·물리 머티리얼 테이블) | 4장 |
| grass map | 6.6절(머티리얼에 grass 출력이 있을 때 — TN11이 더한다) | UE grass data |

- 산출은 레벨 패키지 쿠킹 bulk(sidecar — TNR13)에 둔다. 쿠킹 텍스처는 텍스처 에셋이 아니라 component의 **삽입 텍스처**다.
- **압축(TND17).** GPU 텍스처는 압축하지 않는다(높이·법선·weight 정밀도 — UE도 지형 텍스처를 `CompressionNone`·sRGB 끔·Clamp·mip 사슬 그대로로 만든다 — `L/Private/LandscapeEdit.cpp:8003–8024`, 기본 `bCompress = false` — `L/Classes/LandscapeProxy.h:1547`). 디스크 저장은 UE처럼 줄인다: 레벨 패키지 bulk의 공용 무손실 codec(압축은 공용 모듈 — 자체 구현하지 않는다)으로 저장하고 읽을 때 푼다. UE의 중복 행 제거·delta 부호화(9.1절 6)는 TN12에서 쿠킹 크기를 재어(공용 codec만 vs delta 전처리 + 공용 codec) 줄어드는 만큼이 크면 같은 전처리를 더한다(측정 결과를 이 문서에 적는다).
- **대상별로 빼기.** 서버 대상은 렌더 데이터·grass를 빼고 충돌만 남긴다(UE `bStripGrassWhenCookedServer`와 렌더 없는 서버). 클라이언트 grass 빼기는 `stripGrassWhenCookedClient`.
- **조합 머티리얼 인스턴스**(3.4절)는 쿠킹에서 모두 만든다(런타임 생성 없음 — `useDynamicMaterialInstance`의 런타임 instance는 쿠킹한 조합 instance를 부모로 런타임에 만든다).
- **결정성.** 같은 입력이면 같은 byte(쿠킹 시험). 병렬 쿠킹은 component 단위 Task이고 결과 순서는 component 좌표 순서다.

### 9.5 스트리밍

- **텍스처 스트리밍이 생기기 전**(지금): heightmap·weightmap은 mip 전체를 상주시킨다(component LOD bias 0 — 3.6절). 큰 지형의 메모리는 region 로드(CR22 뒤)로만 줄어든다.
- **텍스처 스트리밍이 생긴 뒤**: mip 스트리밍은 텍스처 스트리밍 시스템이 한다(TNR3 — 에셋이 아닌 삽입 텍스처, heightmap·weightmap 그룹 둘). LOD 하한은 UE 5 식 그대로이고 component LOD bias(3.1절 4)로 렌더러에 준다.
- **CR22 뒤** region Actor 로드·내림에 따라 component Render 상태·충돌·grass가 생기고 사라진다. 이웃 LOD 정보(3장)는 LOD 그룹의 component 격자에서 매 프레임 다시 읽는다(빠진 이웃 = 자기 LOD).
- grass는 region 로드와 따로 카메라 거리로 만든다(6.6절).

### 9.6 HLOD

HLOD(CR36)에서 지형은 낮은 LOD 메시로 구워 `TerrainMeshProxyComponent`가 그린다(UE `ULandscapeMeshProxyComponent` — 카탈로그 CM19). TN14다.
