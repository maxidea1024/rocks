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
- 법선은 6개 삼각형 평균(5.1절)이고, 가장자리 정점의 이웃 삼각형은 옆 component 높이를 쓴다. 이 계산은 **에디터 병합이 하고, 쿠커는 저장된 병합 결과를 그대로 쓴다**(개정 207 정정 — TND20). 쿠커가 이웃을 따로 읽어 법선을 다시 구하면 에디터 화면과 쿠킹한 게임이 다를 수 있고, 같은 계산이 두 곳에 생긴다. UE snapshot이 자기 쪽 삼각형만으로 법선을 만들고 런타임에 이웃과 섞는 것(`LandscapeEdgeFixup.h:140–196`)을 병합이 미리 하는 셈이다. 다른 레벨 패키지에 있어 함께 로드되지 않은 이웃은 TN12b가 저장된 이웃 가장자리 줄로 다룬다(아래 "에디터").
- **LOD 그룹(TND16).** `lodGroupKey`가 같은 다른 지형도 이웃이다. 같은 그룹의 지형은 component 크기, scale(Z 포함), 회전, 기준 높이가 같고 component 격자가 맞물릴 때만 이웃으로 친다(Rocks 규칙 — 어긋나면 에디터가 Warning을 남긴다). 병합은 같은 World의 그룹 이웃 가장자리 줄도 읽는다(9.3.1절).
- mip은 "가장자리 texel은 가장자리 표본만으로 평균" 규칙(5.1절 6)이라 같은 원본이면 양쪽 mip 가장자리가 같다. 저장 압축이 무손실이므로(TND17 — 9.4절) 풀어도 같다. 그래서 UE `landscape.PatchStreamingMipEdges`의 몫도 필요 없다.
- 그러므로 로드 순서와 상관없이 가장자리 높이·법선이 같다. 남는 차이는 **로드되지 않은 이웃 쪽 정점 LOD**뿐이고, 이것은 3장 LOD 규칙(이웃 LOD 없으면 자기 LOD — UE와 같다)으로 처리한다.
- **에디터.** 이웃 region이 로드되지 않은 채 가장자리 component를 고치면 법선 계산에 이웃 줄이 없다. 이때는 저장된 이웃 가장자리 줄(`TerrainComponentEditData::neighborEdges` — 2.3절, UE snapshot과 같은 몫)을 쓰고, 이웃이 로드되면 둘 다 다시 계산한다(subsystem Tick — 2.7절).
- **UE와의 차이.** UE는 쿠킹 단위가 proxy별이고, LOD 그룹으로 묶인 다른 지형과 스트리밍 mip 가장자리, 압축 저장 복원까지 런타임 보정이 맡는다. Rocks는 병합이 같은 지형과 같은 LOD 그룹의 이웃 가장자리를 읽고, 저장 압축은 무손실이라 그 단계가 없다. 이웃이 바뀌면 병합 결과(이 component의 편집 byte)가 바뀌므로 증분 키에 이웃을 따로 넣지 않는다. component 단위 증분 쿠킹 hook은 레벨 패키지 요청 TNR13이다(`LevelComponentDataCooker::WriteComponentKey`). 키와 의존은 9.7절이다.

#### 9.3.1 그룹 이웃의 가장자리(TN12a5)

UE 근거: `L/Private/LandscapeGroup.cpp:149–220`(등록하면 자기와 여덟 이웃을 다시 맞춤), `:237–295`(해제는 이웃을 건드리지 않음), `:470–530`(그룹 격자·scale·겹침 Warning).

**이웃 찾기(`TerrainGroupNeighbors`, TerrainTools).** 지형 A의 `lodGroupKey`가 0이면 이웃이 없다. 아니면 같은 키의 다른 지형 B를 GUID 순으로 본다. 두 지형의 frame(`TerrainWorldSubsystem::TerrainToWorld`)으로 다음을 모두 확인한다.

| 확인 | 허용 차이 |
| --- | --- |
| component 크기(quad) | 같음 |
| scale(세 축) | 가장 큰 축 scale의 1/100000 |
| 회전 | 세 축 방향의 차이 0.00001 |
| B 원점의 A 정점 좌표 (x, y)가 component 크기의 배수 | 0.01 quad |
| B 원점의 A 로컬 높이 | 높이 한 단계(1/128) |

모두 맞으면 칸 차이 `keyOffset`(A의 칸 = B의 칸 + `keyOffset`)을 얻는다. 높이까지 같아야 하는 까닭은 `uint16` 값을 그대로 견주기 때문이다. UE도 heightmap texel을 그대로 옮긴다. A의 빈 칸에 B의 component가 있으면 그것이 그룹 이웃이다. 두 지형이 같은 칸을 가지면 자기 component가 앞서고, 여러 지형이 같은 칸을 가지면 GUID가 작은 쪽이다.

**법선.** `TerrainWorldMergeNormals`는 격자(둘레 두 줄)에서 자기 지형에 없는 정점을 그룹 이웃의 병합 높이로 채운다. 자기 이웃 칸의 첫 줄도 함께 쓰므로 둘레 3×3 칸을 모두 본다. 경계 정점의 높이는 바꾸지 않는다. 두 지형의 경계 높이가 다르면 틈이 보이고, 이것은 사용자가 높이를 맞출 일이다(UE는 런타임에 한쪽을 덮는다). 두 지형의 높이가 이어지면 경계 법선은 한 지형일 때와 같다. 법선 계산의 정점 위치는 지형마다 원점이 달라 scale에 따라 float 반올림이 다를 수 있고, 그때의 차이는 법선 한 단계(1/255)를 넘지 않는다.

**저장하는 줄.** 높이를 병합한 component는 여덟 방향의 `neighborEdges`를 다시 적는다.

| 그 방향의 칸 | 적는 것 |
| --- | --- |
| 자기 지형의 component | 비움(TN12b가 로드되지 않은 region을 위해 적는다) |
| 그룹 이웃 | 이웃 높이에서 경계 바깥 한 줄 |
| 없음, 그룹 키 0 | 비움 |
| 없음, 그룹 키 있음 | 줄의 소스 지형에 따라 둔다(아래) |

줄마다 그 높이를 준 지형의 GUID를 함께 적는다. 이웃 칸에 지금 아무 component도 없을 때 줄을 어떻게 할지는 이 GUID로 정한다(`TerrainGroupNeighbors::KeepsRow`).

| 줄의 소스 지형 | 뜻 | 줄 |
| --- | --- | --- |
| World에 등록돼 있음 | 옮겼거나, 그룹을 바꿨거나, 그 칸의 component를 지웠다 | 버린다 |
| World에 없음 | 레벨이 내려가 있다 | 두고, 병합이 이웃 높이로 쓴다 |
| 모름(null — 앞 판의 byte) | 판단할 수 없다 | 버린다 |

UE도 이웃이 해제될 때 가장자리를 되돌리지 않는다. 이 규칙은 저장된 줄만 보고 정하므로, 이 지형의 레벨이 내려가 있는 동안 이웃이 바뀌었어도 다시 연 때에 맞춰진다. 로드된 지형의 region만 내려간 경우는 TN12b가 가른다.

**다시 병합할 때.** 저장된 줄이 지금 이웃의 높이와 다르면 그 component는 낡았다. 줄을 견주므로 편집, undo, 이동, 레벨 열기를 따로 다루지 않는다.

1. **이웃의 높이가 바뀜.** 병합 처리(`TerrainWorldMerge::Process`)는 끝에, 높이를 병합한 component마다 맞댈 수 있는 지형들이 저장한 줄을 자기 새 높이와 견준다. 다르면 그 지형의 Heightmap 병합을 예약하고 그 proxy를 재저장 목록에 넣는다(`TerrainMergeOutcome::groupNeighbors`가 그 수다).
   - 세 지형 이상이 겹치면 한 칸을 여러 지형이 본다. 그래서 이 지형이 고른 이웃 하나가 아니라 맞댈 수 있는 지형을 모두 보고, 그 지형이 고른 이웃이 정말 이 component일 때만 예약한다.
   - 주인 Terrain이 없는 지형(region만 로드됨)은 병합할 수 없으므로 예약하지 않는다. 주인이 로드되면 2번이 견준다.
   - 이웃을 병합해도 이웃의 높이는 그대로라 예약이 되돌아오지 않는다.
   - `TerrainEditorMerge::ProcessPending`은 예약된 지형(`TerrainWorldMergeOptions::groupTerrains`가 모은 GUID)만 한 번 더 처리한다. 다른 지형의 병합 실패는 이 처리를 막지 않고, 방금 실패한 지형은 되풀이하지 않는다.
2. **이웃 관계가 바뀜.** `TerrainEditorGroupWatch`(TerrainEditor)가 지형의 목록(GUID, 색인 번호, 그룹 키, 주인 유무, 그룹에 든 지형은 칸 번호와 frame도)을 처리 지점마다 앞의 것과 견준다. 그룹 키가 0인 지형도 목록에 둔다. 이웃은 아니지만, 줄의 소스 지형이 그룹을 떠난 채 열리거나 지워진 것을 알아야 한다. 같으면 바로 돌아온다. 다르면 다음 지형의 바깥 component마다 저장된 줄을 견준다.
   - 바뀌었거나 처음 보는 지형. 이웃 없이 저장된 레벨을 이웃과 함께 열면 맞춰지고 재저장 목록에 든다.
   - 바뀌었거나 빠진 지형과 앞에 맞닿았거나 지금 맞닿은 지형.
   - 바뀌었거나 빠진 지형의 줄을 저장한 지형.
3. **이웃이 없어짐.** 위 `KeepsRow`가 버리는 줄은 다시 병합할 때 비워진다. 병합이 스스로 알 수 없는 두 경우는 감시자가 예약한 뒤 비운다.
   - 이웃을 지움: 색인에서 빠졌는데 그 레벨이 World에 남아 있으면 지운 것이다. 감시자가 지운 지형의 GUID를 기억해, 나중에 열리는 지형의 줄도 비운다. 다시 등록되면(undo) 잊는다.
   - 이 지형 자신이 옮겨지거나 그룹을 바꿈: 로드되지 않은 이웃의 줄은 앞 자리의 것이라 비운다. 옮김은 위 "이웃 찾기"의 허용 차이로 판단한다. undo가 남기는 반올림 차이로 줄을 버리지 않는다.
   - 그룹 키가 0이 된 지형과 줄을 가진 채 열린 그룹 밖의 지형은 줄이 있는 component를 다시 병합한다.

견주기나 예약이 실패한 지형은 Warning을 남기고, 다음에 관계가 바뀔 때와 저장 전에 다시 견준다. 프레임마다 되풀이하지 않는다. 지형의 목록을 만들지 못하면 Warning을 한 번 남기고, 앞 목록을 그대로 둔 채 다음 처리 지점에서 다시 만든다.

**끄는 동안.** Interactive 편집이 열려 있으면 관계를 견주지 않고 놓은 뒤 처리 지점이 한다. 높이 편집의 1번은 끄는 동안에도 한다. 다만 지형의 목록이 감시자의 것과 다르면(지형의 위치를 끄는 때가 그렇고, 그 밖에 끄는 동안 지형이 더해지거나 component 칸이 바뀐 때도 같다) 그동안의 병합은 이웃을 보지 않는다(`TerrainWorldMergeOptions::holdGroups`): 저장된 줄로 법선을 구하고, 줄을 바꾸지 않고, 이웃을 예약하지 않는다. 지나가던 자리의 지형에 줄이 남지 않게 하려는 것이다. 그런 병합이 있었으면 놓은 뒤 모든 그룹 지형을 견준다.

**알려진 한계.**

- 이웃의 레벨이 내려가 있을 때 이 지형을 옮기거나 그룹 키를 바꾸면 줄을 비우고, undo해도 줄은 돌아오지 않는다. 이웃을 다시 열면 맞춰진다. 줄은 편집 값이 아니라 Transaction에 넣지 않는다.
- 이 지형이 로드되지 않은 때에 지워진 이웃은, 지운 것을 본 World가 아니면 내려간 이웃과 구별할 수 없다. 줄이 남아 경계 법선이 지운 지형 쪽으로 기운다. 그룹 키를 0으로 바꿨다가 되돌리면 비워진다.

**알림.** 같은 그룹의 두 지형이 위 테이블에 맞지 않으면 까닭과 함께 Warning을 한 번 남긴다. 같은 칸을 둘 다 가질 때도 같다. 맞게 고쳤다가 다시 어긋나면 다시 알린다. 바뀐 지형이 든 짝만 다시 견준다.

**쿠킹.** 쿠커는 병합 결과만 읽는다. 줄은 편집 byte에 있으므로 이웃이 바뀌어 다시 병합하면 증분 키가 바뀐다.

**시험.** 한 지형을 둘로 나눈 것의 경계 법선이 한 지형과 같음(변, 모서리, 자기 이웃 칸의 첫 줄), 그룹 키 0과 맞지 않는 짝(테이블의 줄마다)은 이웃 아님, 이웃 높이 편집이 이웃의 법선을 바꾸고 예약이 되돌아오지 않음, 저장·읽기 뒤 줄이 같음, 이웃 옮기기·그룹 바꾸기·지우기·undo, 레벨이 내려가면 줄과 법선이 그대로, 낡은 줄로 연 레벨, 이 지형이 내려가 있는 동안 옮긴 이웃과 지운 이웃, 그룹 키 0으로 열린 소스 지형, 세 지형 겹침, 다른 지형의 병합 실패, 지형을 끌어 맞는 자리를 지나감, Warning 한 번.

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
- **압축(TND17).** GPU 텍스처는 압축하지 않는다(높이·법선·weight 정밀도 — UE도 지형 텍스처를 `CompressionNone`·sRGB 끔·Clamp·mip 사슬 그대로로 만든다 — `L/Private/LandscapeEdit.cpp:8003–8024`, 기본 `bCompress = false` — `L/Classes/LandscapeProxy.h:1547`). 디스크 저장은 UE처럼 줄인다: 레벨 패키지 bulk의 공용 무손실 codec(압축은 공용 모듈 — 자체 구현하지 않는다)으로 저장하고 읽을 때 푼다. TN12 측정(12.5절)에서 높이는 delta 전처리가 크게 줄였고(원본의 86.5% → 47.6%) weight는 전처리가 오히려 늘렸다(19.5% → 24.8%). 그래서 heightmap만 전처리를 거친다(9.7.2절).
- **대상별로 빼기.** 서버 대상은 렌더 데이터·grass를 빼고 충돌만 남긴다(UE `bStripGrassWhenCookedServer`와 렌더 없는 서버). 클라이언트 grass 빼기는 `stripGrassWhenCookedClient`.
- **조합 머티리얼 인스턴스**(3.4절)는 쿠킹에서 모두 만든다(런타임 생성 없음 — `useDynamicMaterialInstance`의 런타임 instance는 쿠킹한 조합 instance를 부모로 런타임에 만든다).
- **결정성.** 같은 입력이면 같은 byte(쿠킹 시험). 지금은 레벨 쿠킹이 행을 차례로 부르므로 component를 하나씩 쿠킹한다. 쿠커는 행 사이에 상태를 두지 않아 레벨 쿠킹이 행을 나눠 돌리게 되어도 결과가 같다.

### 9.5 스트리밍

- **텍스처 스트리밍이 생기기 전**(지금): heightmap·weightmap은 mip 전체를 상주시킨다(component LOD bias 0 — 3.6절). 큰 지형의 메모리는 region 로드(CR22 뒤)로만 줄어든다.
- **텍스처 스트리밍이 생긴 뒤**: mip 스트리밍은 텍스처 스트리밍 시스템이 한다(TNR3 — 에셋이 아닌 삽입 텍스처, heightmap·weightmap 그룹 둘). LOD 하한은 UE 5 식 그대로이고 component LOD bias(3.1절 4)로 렌더러에 준다.
- **CR22 뒤** region Actor 로드·내림에 따라 component Render 상태·충돌·grass가 생기고 사라진다. 이웃 LOD 정보(3장)는 LOD 그룹의 component 격자에서 매 프레임 다시 읽는다(빠진 이웃 = 자기 LOD).
- grass는 region 로드와 따로 카메라 거리로 만든다(6.6절).

### 9.6 HLOD

HLOD(CR36)에서 지형은 낮은 LOD 메시로 구워 `TerrainMeshProxyComponent`가 그린다(UE `ULandscapeMeshProxyComponent` — 카탈로그 CM19). TN14다.

### 9.7 TN12a 세부 — 지형 하나를 쿠킹해 게임에서 쓰기

레벨에 저장한 지형이 쿠킹한 게임에서 에디터와 같은 화면, 충돌, 질의 값을 낸다. region 공간 로드와 격자 바꾸기는 TN12b, grass는 TN11이다.

#### 9.7.1 흐름

1. 레벨 쿠킹(`LevelCookProcessor`)이 `TerrainComponent`와 `TerrainCollisionComponent` 행마다 `TerrainTools`의 쿠커를 부른다. 두 쿠커는 저장된 편집 byte(2.3절, 4.6절)를 읽어 쿠킹 byte 하나를 낸다. 편집 byte 자체는 쿠킹 패키지에 들어가지 않는다.
2. 게임은 레벨을 올릴 때 component의 `ReadCookedLevelData`에 그 byte를 준다. World에 붙이기 전이고 byte는 그 함수 안에서만 유효하다. component는 필요한 만큼 복사해 쥔다.
3. 등록하면 `TerrainComponent`는 텍스처를 올리고, `TerrainCollisionComponent`는 쿠킹한 형상으로 body를 만든다.

에디터 데이터가 있는 빌드에서 편집 행을 읽었으면 지금처럼 편집 데이터로 만든다. 두 길은 같은 component 값(`TerrainRenderData`, heightmap 자리, weightmap 묶음, `TerrainCollisionData`)으로 모이므로 렌더러와 물리는 어느 길인지 모른다.

**병합이 남은 component**(편집 데이터가 없는 0 byte 행, 또는 남은 병합이 None이 아닌 행 — 5.4절)와 읽을 수 없는 byte(`CorruptData`, 새 판 `Unsupported`)는 Error이고 레벨 쿠킹이 실패한다. 로그는 component 좌표와 고치는 방법(레벨을 열어 지형 갱신이 끝난 뒤 다시 저장)을 적는다. Warning으로 두고 행을 빼면 너겟이 적중한 다음 쿠킹부터는 아무 말 없이 빈 지형이 나온다.

쿠킹한 byte가 저장된 뒤에 깨지는 것은 패키지 bulk의 무결성 검사가 맡는다(레벨 패키지 7.2절). 지형 쪽 읽기는 구조(크기, 수, 이름 자리)만 본다.

#### 9.7.2 텍스처의 저장 형식과 올리기(TN12a1)

`TerrainTextureCodec`이 mip 사슬 하나(BGRA8)를 압축하고 푼다. 쓰기와 읽기가 한 파일에 있어야 형식이 어긋나지 않으므로 둘 다 `Terrain` 모듈에 둔다. 쿠킹한 게임은 읽기만 부른다. 압축은 공용 `Compression` 모듈의 Zstd(level 3)를 쓴다.

- **Heightmap.** 높이(16 bit)의 상위 byte와 하위 byte, 법선 X, 법선 Y를 평면 넷으로 나눈다. 평면 하나는 모든 mip을 이은 것이고 예측은 mip마다 따로 한다. 각 값은 왼쪽 + 위 − 왼쪽 위로 예측하고 차이만 적는다(텍스처 밖은 0으로 본다). 높이의 차이는 mod 2¹⁶을 부호 있는 값으로 보아 zigzag로 바꾸고 상위 byte와 하위 byte를 나눠 적는다. 법선의 차이는 mod 2⁸의 zigzag다. 예측은 subsection 경계에서 끊지 않는다(겹친 정점은 차이가 0이라 잘 줄어든다).
- **Weightmap.** 전처리 없이 BGRA8을 압축한다.
- 헤더에 적는 값은 종류, 크기, mip 수, 풀었을 때 byte 수다. 읽을 때 이 값을 component의 크기와 맞춰 보고, 다르면 압축을 풀기 전에 `CorruptData`다. 압축 결과가 원본보다 크면 원본을 적는다.
- 레벨 쿠킹은 행 전체를 bulk Zstd로 한 번 더 감싼다(레벨 패키지 7.4절). 이미 압축한 byte라 크기는 거의 그대로고 푸는 시간만 든다. TN12a6에서 두 번째 압축의 시간과 줄어든 양을 함께 재고, 이득이 없으면 그 행의 bulk 압축을 끄는 길을 더한다.

`TerrainRenderTexture`에 **압축한 소스** 방식을 더한다. 지금은 CPU mip 사슬을 늘 쥐고 있다가 렌더러에 올린다. 압축한 소스는 압축 byte만 쥐고, `Acquire`가 렌더러에 새로 올려야 할 때 임시 버퍼에 풀어 올린 뒤 버퍼를 버린다. UE는 디스크에서 다시 읽지만(텍스처 스트리밍) Rocks에는 아직 그 길이 없다. 압축 byte를 쥐면 숨겼다 보이기, 렌더러 다시 연결하기가 디스크 없이 된다. 64개 component 산맥에서 쥐는 양은 사슬 그대로의 약 34%다(높이 47.6%, weight 19.5%).

- 올린 뒤에 압축을 풀지 못하면(메모리 부족, 구조는 맞고 내용만 깨진 byte) `Acquire`가 오류를 돌려주고 부른 쪽이 Error를 남긴다. 그 component는 그리지 않고, 다음 등록이나 다시 연결할 때 다시 시도한다. 레벨은 내리지 않는다.
- `UpdateRegion`(편집 중 부분 갱신)은 압축한 소스에 `Unsupported`다. 쿠킹 지형에는 고칠 편집 데이터가 없다.
- 푸는 일은 등록하는 게임 스레드에서 한다. component 하나(63×2)를 푸는 시간을 TN12a6에서 Development로 잰다. 0.5 ms를 넘으면 푸는 일만 worker로 옮긴다(올리는 순서는 그대로 두어 결과가 시간에 따라 달라지지 않게).

#### 9.7.3 `TerrainComponent` 쿠킹(TN12a2)

쿠킹 byte("TNCR", 판 1, little-endian)에 적는 것:

| 값 | 소스 |
| --- | --- |
| `componentSizeQuads`, `subsectionSizeQuads`, `numSubsections` | component의 값. 읽을 때 패키지의 리플렉션 값과 다르면 `CorruptData` |
| 로컬 상자, `mipToMipMaxDeltas`, 높이 블록 | 2.4절 규칙 7, 8과 3.10.3절. 에디터와 같은 함수로 만든다 |
| heightmap 하나 | 저장된 병합 높이와 법선에서 2.4절 규칙 1–3으로 만든 사슬 |
| weightmap 0개 이상 | `weightmapLayerAllocations`의 텍스처 번호 순서. 자기 channel만 채우고 나머지는 0이다. 배치는 있는데 병합 weight가 없는 layer의 channel은 0이다(에디터 렌더와 같다). 병합 weight는 있는데 배치가 없는 layer는 머티리얼이 읽을 자리가 없으므로 적지 않는다(에디터와 같다) |

- **텍스처를 이웃과 나눠 쓰지 않는다**(TND19). 에디터는 2.4절 규칙 4와 6으로 이웃 component와 한 텍스처를 나눠 쓰지만, 쿠킹 결과는 component마다 자기 텍스처를 갖는다. 행 하나가 다른 행의 결과에 기대면 이웃만 바뀌어도 다시 쿠킹해야 하고, region이 따로 올라오고 내려갈 때 텍스처 주인을 정할 수 없다. 화면 값은 같다(2.4절 규칙 3 — mip 값은 나눠 쓰기와 상관없다). 다른 component의 channel을 0으로 적으므로 디스크에서는 거의 자리를 쓰지 않는다. GPU에서 노는 channel의 비율은 TN12a6에서 재고, 20%를 넘으면 레벨을 올릴 때 묶는 방법을 다시 정한다.
- **칠 layer 이름.** 칠 layer의 이름이 바뀐 뒤 지형을 다시 저장하지 않으면 머티리얼이 옛 이름으로 weight를 찾는다. 쿠커는 `weightmapLayerAllocations`의 `layerName`을 그 `TerrainLayerInfo`의 색인 tag `layerName`과 비교해 다르면 Warning을 남긴다(지형을 열어 다시 저장하라고 알린다). 결과는 저장된 이름 그대로다. 색인에 없는 layer info도 Warning이다. 저장된 weight로 그릴 수는 있어서 이 행은 쿠킹하지만, 같은 component의 충돌 행은 물리 재질을 정할 수 없어 `NotFound`로 레벨 쿠킹을 멈춘다(9.7.4절). tag가 없는 layer info(tag가 생기기 전에 저장한 것)는 이름이 바뀌었는지 알 수 없으므로 그 에셋을 다시 저장하라는 다른 Warning이다. 구멍 layer는 이름이 코드에 정해져 있어 색인을 보지 않는다. Warning은 로그와 쿠킹 진단(`CookContext::warnings`)에 함께 남긴다. 너겟이 적중한 행은 다시 알리지 않는다(같은 상태를 이미 알렸다).
- **증분 키.** 편집 byte는 레벨 쿠킹이 이미 넣는다. 쿠커는 형식 판과 텍스처 압축의 판(`TerrainTextureCodec::Version`), 크기 셋, 배치 목록(layer info id, 이름, 텍스처, channel)과 각 layer info의 `layerName` tag를 더한다. 머티리얼은 넣지 않는다(결과 byte에 들어가지 않는다 — 머티리얼은 그 에셋의 쿠킹이 맡는다).
- **읽기.** `TerrainComponent::ReadCookedLevelData`가 모든 값을 확인한 다음 한 번에 넣는다. weightmap 수가 배치가 쓰는 텍스처 수와 다르거나 두 layer가 같은 텍스처의 같은 channel을 쓰면 `CorruptData`다. 실패하면 component는 렌더 데이터가 없는 상태로 남고, 레벨 올리기 전체가 그 오류로 실패한다(레벨 패키지 LP-D23).

#### 9.7.4 `TerrainCollisionComponent` 쿠킹(TN12a3)

쿠킹 byte("TNCC", 판 1)에 적는 것은 4.6절의 `TerrainCollisionData`에서 우세 layer와 layer info 목록을 뺀 값, 그리고 복잡 형상과 단순 형상(있으면)의 쿠킹한 물리 형상(`CookHeightfieldShape`)이다. Release는 실행 중에 heightfield를 만들 수 없으므로 쿠킹한 형상만으로 body를 만든다(`BodyShapeElement::CookedHeightfield`).

- 높이를 형상과 따로 한 번 더 적는다. 게임의 높이 질의(`CollisionHeightAtLocation`)와 내비게이션(TN13)이 물리 형상을 풀지 않고 읽는다. 63 quad component 하나에 8 KB다. 높이 배열은 9.7.2절의 예측과 압축을 함께 쓴다.
- **물리 재질은 쿠킹할 때 에셋에서 다시 읽는다.** 저장된 `materials`는 저장한 순간의 마찰 값이라 물리 재질 에셋을 고친 뒤 레벨을 다시 저장하지 않으면 낡는다. 칸과 재질의 짝(`cellMaterials`)도 저장한 순간의 layer info를 따른 값이라, layer info의 물리 재질을 바꾸면 낡는다. 그래서 쿠커는 저장된 `componentLayerInfos`와 `dominantLayers`에서 짝과 테이블을 다시 만든다. 에디터가 쓰는 `TerrainCollisionBuild`의 같은 함수에 지금의 layer info와 proxy의 기본 물리 재질을 준다. 물리 재질 에셋이 없거나 물리 재질이 아니면 에디터와 같은 규칙(엔진 기본 재질과 Warning)이다. 그 밖의 읽기 실패(손상, 파일 오류, 할당 실패)는 그 행의 실패다. 기본 재질로 덮으면 너겟에 남아, 다시 읽을 수 있게 된 뒤에도 틀린 마찰 값이 나온다. 칠 layer의 layer info가 없으면 `NotFound`다.
- **에셋 열기.** 쿠커에는 에디터 패키지 집합이 없고 `CookContext::dependencies`(의존 열기)만 있다. `TerrainCollisionSource`를 그 위에 하나 더 만들고, 에디터 registry의 문맥(`ObjectAccessScope(context.access)`) 안에서 읽는다. 의존 열기가 없는 호스트(null)는 layer info나 물리 재질을 읽어야 하는 행에서 `NotReady`로 실패한다. 낡은 값으로 대신하지 않는다.
- **증분.** 따로 적을 의존은 없다. 레벨 본문의 layer info 참조(`weightmapLayerAllocations`)와 proxy의 기본 물리 재질은 레벨의 Hard 의존이고, layer info는 물리 재질을 Hard로 참조한다. 쿠킹 키가 Hard 의존을 따라 전파되므로 어느 것을 고쳐도 레벨을 다시 쿠킹한다. 레벨 안에서 그 행만 다시 만들도록 `WriteComponentKey`에 layer info마다 자기와 그 물리 재질의 지문, 기본 물리 재질의 id와 지문, 물리 설정과 형상 형식을 넣는다.
- 형상을 만드는 물리 설정은 메시 쿠킹과 같은 프로젝트 설정이다. 메시 쿠커가 받는 방식(`ConfigureStaticMeshCookPhysics`)처럼 등록하는 `ProductCookProcessors`가 설정과 형상 형식을 쿠커에 넣는다. `MeshTools`의 private 함수를 부르지 않는다.
- 게임의 원소 구성은 에디터와 같다(복잡 하나, 또는 복잡과 단순). 읽기 hook은 구조만 본다. 형상의 형식이 실행 중인 물리와 맞는지는 다른 쿠킹 형상과 같이 물리 모듈이 body를 만들 때 보고 알린다. hook이 형식까지 보면 형상 하나 때문에 레벨 전체를 올리지 못한다.

#### 9.7.5 대상별로 빼기와 질의(TN12a4)

- 그래픽 backend가 없는 profile(전용 서버)은 `TerrainComponent` 행을 내지 않는다. 저장된 편집 데이터는 그래도 읽어, 비었거나 손상됐거나 병합이 남았으면 화면 있는 profile과 같은 오류로 멈춘다. 충돌 데이터도 같은 병합에서 나오므로, 보지 않으면 서버가 편집 소스보다 낡은 땅을 조용히 갖는다. `stripPhysicsWhenCookedServer`가 켜진 지형은 그 profile에서 충돌 행을 내지 않는다(UE와 같다). 이 필드는 이 단계에서 `TerrainProxy`에 더한다(2.5절 테이블, 덮어쓰기 가능).
- `stripPhysicsWhenCookedClient`는 아직 더하지 않는다. `TargetProfile`에는 client 전용이라는 역할이 없어서, 지금 더하면 아무것도 읽지 않는 필드가 된다. 네트워킹이 client 전용 profile을 더할 때 함께 넣는다.
- 뺄지는 proxy의 값이라 component의 행에는 없다. 필드의 값을 `WriteComponentKey`에 넣어, 필드만 바꿔도 너겟이 낡은 행을 돌려주지 않게 한다. profile은 레벨 쿠킹이 행의 키에 이미 넣는다.
- 게임에서 쓰는 질의는 `CollisionHeightAtLocation`과 `CollisionPhysicalMaterialAtLocation`(4.6절 6)이다. UE도 게임의 `GetHeightAtLocation`은 충돌 데이터를 읽는다. `SampleHeight`와 `RayCast`는 편집 높이를 읽는 도구용이라 에디터 데이터 빌드에만 남긴다. 게임의 ray는 물리 질의를 쓴다.
- 쿠커 등록은 제품 쿠킹이 다른 쿠커를 등록하는 `ProductCookProcessors`에서 한다. 게임만 따로 도는 길을 만들지 않는다.

#### 9.7.6 단계

| 단계 | 내용 | 끝내는 조건 |
| --- | --- | --- |
| TN12a1 | `TerrainTextureCodec`, `TerrainRenderTexture`의 압축한 소스 | 여러 크기의 왕복이 byte까지 같다. 잘린 byte, 바꾼 byte, 크기가 다른 헤더는 `CorruptData`다. 내렸다 다시 올린 텍스처가 같다 |
| TN12a2 | `TerrainComponent` 쿠커와 읽기 | 쿠킹한 값으로 만든 렌더 데이터가 에디터와 같다(텍스처 나눠 쓰기를 뺀 값). 같은 입력은 같은 byte다. 병합하지 않은 component는 두 번 쿠킹해도 두 번 다 실패한다 |
| TN12a3 | `TerrainCollisionComponent` 쿠커와 읽기 | 질의와 body ray가 에디터와 같다. 물리 재질을 고치거나 layer info의 물리 재질을 바꾸면 너겟이 있어도 그 행이 다시 쿠킹되고 새 값이 나온다 |
| TN12a4 | 제품 등록(`MeshTools`·`TerrainTools` 모듈 의존 더하기), 대상별로 빼기, 쿠킹한 게임 장면 | 저장한 지형 레벨을 쿠킹해 에디터 데이터가 없는 게임 target에서 띄운 화면이 에디터 데이터 장면과 같다(9.7.7절). 서버 profile로 쿠킹한 레벨이 화면 없이 충돌 질의에 답한다. 빼기 필드를 너겟이 있는 상태에서 껐다 켜면 결과가 따라 바뀐다. 에디터 데이터가 없는 빌드에서 충돌 profile, overlap, 그림자 값이 에디터와 같다 |
| TN12a5 | LOD 그룹 이웃의 가장자리를 병합 법선에 넣기 | 맞붙은 두 지형의 가장자리 법선이 한 지형일 때와 같다. 그룹을 풀면 다시 병합한다 |
| TN12a6 | 측정 | 쿠킹 크기, 올리는 시간, 쥐는 메모리, 노는 weight channel을 12.5절에 적는다 |

#### 9.7.7 쿠킹한 게임 장면(TN12a4)

산맥 장면(14.7.5절)을 레벨로 저장하고 쿠킹한 다음, 에디터 데이터가 없는 게임 target에서 연다. 새 길을 만들지 않고 제품이 쓰는 저장, 쿠킹, 맵 열기를 그대로 지나게 한다.

- **저장.** `SandboxSource --showcase terrain-mountain --editor-source=<프로젝트> --save-level=<경로>`는 화면을 열지 않는다. 에디터 World에 장면을 만들고 `SaveLevel`로 그 경로에 저장한 뒤 끝낸다. 저장하지 못하면 종료 코드 1이다. 이미 있는 레벨은 같은 에셋에 다시 저장한다(AssetId가 그대로다). World는 게임 실행과 같은 설정(엔진 층 파일, `--config`, `--set`)과 프로젝트 `WorldSettings` 클래스로 연다. 장면은 persistent Level에 만들고 그 Level을 저장한다. 에디터가 여는 레벨은 따로 연 Level이지만, 여기서는 World에 이 장면뿐이고 저장이 끝나면 World를 버리므로 일부러 그렇게 한다.
- **쿠킹.** `asset-cook --project=<프로젝트> --profile=Windows`로 프로젝트 전체를 쿠킹한 다음 `asset-cook <경로> --project=<프로젝트> --profile=Windows`로 이 레벨을 더한다. 경로를 준 쿠킹은 이미 있는 쿠킹에만 더하고, 쿠킹이 없으면 경로를 빼고 전체를 쿠킹하기 때문이다. 지형 쿠커는 `ProductCookProcessors`가 건다(9.7.5절).
- **열기.** 게임 target `Sandbox --level=<경로>`가 `LevelPackageMap`(EngineRuntime 40장 ERD197)으로 연다. 쿠킹한 콘텐츠의 자리는 다른 게임처럼 `asset.cooked_root`가 정한다. `--view-tag=<태그>`는 레벨에서 그 태그를 가진 첫 Actor를 화면의 시점으로 삼는다. 장면의 세 카메라는 화면 이름(`Overview`, `Middle`, `Ground`)을 태그로 갖는다.
- **비교.** 세 화면을 소스 쇼케이스의 화면과 견준다. 두 실행 모두 고정 프레임 시간으로 돌고, 정해 둔 프레임 번호가 아니라 지형이 다 그려진 때를 기준으로 그 240 프레임 뒤에 찍는다. 게임 쪽은 `--capture-after-terrain-ready 240`이다. 컴포넌트가 기다리는 에셋이 없고, 그 뒤에 넘긴 프레임에서 렌더러가 머티리얼을 기다리지 않고 지형을 그렸으면 다 그려진 것이다. `--frames` 상한까지 그렇게 되지 않으면 종료 코드 1이다. BC로 압축한 색 텍스처처럼 쿠킹이 바꾸는 것이 있어 byte가 같지는 않다. 화면마다 평균 차이와 크게 다른 화소의 비율을 재고, 눈으로도 본다. 기준값은 처음 잰 값으로 12.5절에 적는다. 저장부터 비교까지 `Sources/Terrain/check_cooked_level.sh`가 한다. 저장한 레벨은 만든 결과라 저장소에 넣지 않는다.
- **Development로 본다.** Release는 서명한 매니페스트만 열고, 믿을 키 목록을 빌드가 만드는 일(ContentSigning CS3)이 아직 없다. 지형 코드에서 Release와 Development의 차이는 에디터 데이터의 유무뿐이고 그것은 게임 target에서도 없다. CS3가 되면 같은 스크립트를 Release로도 돌린다.
- 서버 조건은 `TerrainTools_LevelCookLoadsInAGame`이 서버 profile로 확인한다.
