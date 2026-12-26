# 지형 — 16. Polyte 지형(TN15f)

[목차](README.ko.md)

지형을 Polyte 메시로도 그린다(UE Nanite 지형). 높이와 weight 데이터, 편집, 충돌, grass는 그대로이고 화면에 그리는 삼각형만 바뀐다. Polyte로 그릴 수 없는 view와 장치에서는 지금의 heightmap 경로(3장)가 그린다.

## 16.1 UE 5.8 방식(확인한 사실)

1. **메시.** proxy마다 `ULandscapeNaniteComponent`(정적 메시 component의 하위 형)를 둔다. component 하나가 지형 component를 많아야 64개(`NaniteComponentMaxSide` 8의 제곱) 맡는다(`L/Classes/LandscapeProxy.h:1089–1091`). 메시는 레벨 패키지에 든다(`L/Private/LandscapeNaniteComponent.cpp` `PostLoad`가 패키지로 옮긴다).
2. **모양.** `ExportToRawMeshDataCopy`(`L/Private/LandscapeEdit.cpp:4120–`)가 LOD `NaniteLODIndex`(기본 0)의 높이로 quad마다 삼각형 둘을 만든다. 좌표는 proxy 기준이다. 지형 component 하나가 섹션(polygon group) 하나다. 법선과 tangent는 heightmap의 것이고 다시 계산하지 않는다.
3. **구멍.** weight 문턱(170/255)에서 marching squares로 삼각형을 자른다(`GenerateMarchingSquaresGeometry` — `:3938`, `:4444`). 구멍 모서리가 heightmap 경로의 픽셀 mask와 똑같지는 않다.
4. **UV.** 0은 지형 XY, 1은 XZ, 2는 lightmap, 3은 weightmap이다. subsection이 둘이면 weightmap UV가 갈라지므로 경계 정점을 나눈다.
5. **skirt.** `bNaniteSkirtEnabled`(기본 끔)이면 메시 묶음의 바깥 변에 한 줄을 더해 `NaniteSkirtDepth`(기본 0.1)만큼 내린다. 바깥으로 내려가는 비탈이면 그 기울기만큼 더 내린다.
6. **빌드 설정.** 대체 메시는 `FallbackPercentTriangles` 0.01·`FallbackRelativeError` 1을 적지만 `FallbackTarget`이 `Auto`로 남아 있어(`LandscapeNaniteComponent.cpp:319–320`) 1%가 실제로 쓰이는지는 확인하지 못했다. 위치 정밀도는 log2(가장 큰 축 scale) + `NanitePositionPrecision`, `MaxEdgeLengthFactor`는 16이다.
7. **머티리얼.** 섹션마다 그 지형 component의 머티리얼 instance를 그대로 쓴다. Nanite 사용 마커(`MATUSAGE_Nanite`)를 세우고, 하나라도 Nanite로 그릴 수 없으면(`AuditNaniteMaterials`) heightmap으로 그린다. 이 component는 WPO를 계산하지 않고 ray tracing에 보이지 않는다.
8. **낡음 판정.** `GetNaniteContentId`(`L/Private/Landscape.cpp:612–705`)가 높이 텍스처의 해시, 구멍 weight, 위 설정으로 id를 만들고 component의 id와 비교한다. 다르면 에디터는 heightmap으로 그린다(`UpdateRenderingMethod` — `:7990–8034`). 저장할 때 다시 만들고, 편집 중에 만들려면 콘솔 변수 `LiveRebuildNaniteOnModification`(기본 0)을 켠다. 상세 패널에 "Build Data" 단추가 있다.
9. **view마다의 전환.** Nanite가 켜진 지형 component는 `NaniteMeshes` show flag가 켜진 view에서 주 pass, 그림자, velocity, custom depth에 그려지지 않는다. 선택했거나 도구를 표시하는 component(`bDynamicRelevance`)는 dynamic으로 남고, `CustomRenderPass` view도 heightmap으로 그린다(`L/Private/LandscapeRender.cpp:2166–2187`).

## 16.2 구조

| 부분 | 자리 | 내용 |
| --- | --- | --- |
| 설정 | `TerrainProxy`의 공유 속성 | 16.3절 |
| 묶음 목록 | `TerrainProxy::polyteGroups`(저장) | 묶음마다 원본 레벨, 첫 component, 설정, 내용 해시 |
| 메시 | **파생 에셋** `StaticMesh` | 생성기 `TerrainPolyte`(모듈 TerrainTools). 원본은 레벨이다 |
| 실행 중 component | `TerrainPolyteComponent`(`StaticMeshComponent`의 하위 형, 저장하지 않음) | proxy가 등록될 때 묶음마다 하나 |
| 그리기 | 렌더러의 정적 메시와 Polyte 경로 | 새 셰이더가 없다. view마다의 전환만 더한다(16.6절) |

**파생 에셋으로 두는 까닭(TND43).** 렌더 메시 캐시, Polyte page 스트리밍, 정적 메시 쿠킹(계층, 인코딩, 너겟)이 모두 에셋 단위다. 메시를 레벨 패키지의 component 데이터로 두면 이 길을 하나씩 더 만들어야 한다. 조합 머티리얼(TND-M1)과 같은 판단이다.

**원본이 레벨인 파생 에셋.** 레벨은 파생 메시를 Hard로 쓰고, 메시는 레벨의 저장된 편집 데이터에서 만든다. 뒤의 관계를 Hard로 두면 순환이다. Build로 두면 순환은 없지만 레벨을 저장할 때마다 모든 묶음의 쿠킹 키가 바뀌어, 높이가 그대로여도 레벨을 열고 원본 메시를 다시 만든다. 그래서 **의존을 내지 않는다**(에셋 시스템 24.3절 개정).

- **레시피가 내용을 못박는다.** 값에 내용 해시가 있고 생성기가 만들면서 확인하므로, 같은 레시피는 레벨이 어떻게 바뀌어도 같은 메시다. `Describe`가 원본을 의존으로 내지 않으면 "내용이 레시피로 정해진다"는 뜻이다. 키는 생성기 판과 레시피뿐이다. 패키지를 만들 때 원본은 늘 연다(지금은 의존으로 낸 것만 연다). 원본이 없으면 전과 같은 진단이다.
- **원본은 저장된 필드다.** 묶음은 원본 레벨을 `SoftObjectRef`로 갖는다. 저장 전 처리가 자기 레벨로 채운다. 태그 hook은 레벨 id를 받지 않으므로 이 필드로 태그를 낸다. 레벨을 다른 레벨에 구워 넣어도 필드는 안쪽 레벨을 가리키므로, 안쪽 레벨이 선언한 파생 에셋과 바깥 본문에서 다시 모은 것, 게임이 계산한 것이 같다. 묶음 복제는 본문의 Soft 참조와 태그의 원본을 함께 사본 id로 바꾼다. 다른 이름으로 저장하면 저장 전 처리가 새 레벨을 적는다.
- 자기 레벨을 가리키는 의존은 패키지 writer가 이미 뺀다. 태그의 원본을 Hard로 더하는 규칙도 부딪치지 않는다: 본문의 참조를 나눌 때 자기 레벨은 의존이 아닌 것으로 센다.
- 태그 hook은 `TerrainProxy`에 하나 더 건다(`RegisterTerrainLevelTags`). `enablePolyte`가 켜져 있으면 묶음마다 태그 하나를 낸다. 레벨을 적지 않은 묶음은 저장을 막는다.
- 해시가 같아도 원본이 다르면 다른 파생 에셋이다. 복제한 레벨은 메시를 한 번 다시 만든다.

**참조만 하는 열기.** 레벨 쿠킹은 파생 에셋의 객체 참조를 적으려고 그것을 연다. 조합 머티리얼은 가볍지만 묶음의 원본 메시는 삼각형 200만 개라, 레벨을 쿠킹할 때마다 모두 만들면 안 된다. `EditorPackageSet::OpenForReference(id)`를 둔다. 파생 에셋이면 빈 대표 에셋만 만들어 돌려주고 생성기는 부르지 않는다. 나중에 같은 id를 `Open`하면 그때 채운다. 만들 수 없는 것은 파생 에셋 자신의 쿠킹이 알린다(레벨의 Hard 간선이라 대상에 늘 있다). `PlaceLevelDerivedAssets`가 이것을 쓴다.

**프로필마다 다른 선언.** 태그에는 profile이 없으므로 지금 규칙으로는 서버와 Polyte를 끈 대상도 메시를 쿠킹한다. `CookProcessorTable::AddDerivedGenerator`가 `bool isCooked(const TargetProfile&)`를 함께 받는다(없으면 늘 참). 거짓인 생성기의 간선은 없는 것으로 본다: 대상 계산, `ForEachHardCookEdge`(순서와 키), `CookContext::derivedAssets`, 구운 레벨의 선언, 본문에서 다시 모은 것이 모두 같은 함수 하나로 묻는다. 형식이 틀린 태그의 진단은 profile에 상관없이 낸다.

## 16.3 설정과 묶음

공유 속성(2.5절, 범주 "Polyte")이다. 이름과 기본값은 UE와 대응하고, UE와 같이 모두 상속이다(region은 주인을 따른다). `enablePolyte`만 게임에도 있고 나머지는 에디터 전용이다: 게임은 묶음에 적힌 값을 읽는다.

| Rocks | UE | 기본 |
| --- | --- | --- |
| `enablePolyte` | `bEnableNanite` | 끔 |
| `polyteLodIndex` | `NaniteLODIndex` | 0 |
| `polyteSkirtEnabled`, `polyteSkirtDepth` | `bNaniteSkirtEnabled`, `NaniteSkirtDepth` | 끔, 0.1 |
| `polytePositionPrecision` | `NanitePositionPrecision` | 0 |
| `polyteMaxEdgeLengthFactor` | `NaniteMaxEdgeLengthFactor` | 16 |

- **묶음 나누기**(`TerrainPolyteGroups`, 모듈 Terrain). 칸은 지형의 절대 칸 번호다: (x ÷ 8, y ÷ 8)을 내림한 값이 같은 component가 한 묶음이다. proxy마다 따로 자른다. 같은 지형의 region 둘이 같은 8 × 8칸에 걸쳐도 묶음은 둘이다(따로 스트리밍된다). proxy의 가장 작은 칸에서 자르면 작은 쪽에 component를 더할 때 모든 묶음이 밀린다. UE는 component 수만 64로 자른다(이름 있는 차이).
- component의 quad 수가 127을 넘으면 한 변을 4칸, 255를 넘으면 2칸으로 한다. 묶음의 삼각형은 LOD 0에서 많아야 약 208만 개다. 8칸 그대로면 254 quad component에서 830만 개가 되어 만들 때의 메모리가 네 배다.
- 구멍뿐인 묶음은 목록에 넣지 않는다. 그릴 삼각형이 없다.
- 한 묶음의 component끼리 그리기 설정(보임, 그림자, 그리기 거리, view 목록)이 다르면 메시 인스턴스 하나로 나타낼 수 없다. 그 묶음은 메시를 만들되 heightmap으로 그리고, 상세 패널의 상태 줄에 까닭을 적는다.
- **묶음의 내용 해시.** BLAKE3에 다음을 차례로 넣는다: 형식 번호, 레시피에 적는 설정, component 크기 셋, component마다 칸 번호, 병합된 높이와 법선, 구멍 plane. 속성 값이 아니라 `TerrainPolyteSettings::Decide`가 **정한 값**을 넣는다: 위치 정밀도는 Actor의 가장 큰 축 scale에서 `trunc(log2(scale) + 속성)`으로 정해 Polyte 빌드가 받는 범위(−20–43)로 자르고, LOD는 subsection이 허락하는 데까지(UE `MakeAsyncNaniteBuildData`의 clamp), skirt를 끄면 깊이는 0이다. 같은 메시가 되는 설정은 같은 해시다. weight와 머티리얼은 넣지 않는다. 모양이 바뀌지 않기 때문이다.
- **레시피 값.** `<지형 GUID>|<첫 component의 칸 x>,<y>|<subsection 수>,<LOD>,<위치 정밀도>,<모서리 길이 배수>,<skirt 깊이나 ->|<해시 64자>`다. 첫 component는 묶음에서 (y, x)가 가장 작은 것이다. 만드는 데 드는 설정이 모두 값에 있으므로 생성기는 proxy의 속성을 읽지 않는다. 생성기는 해시를 다시 구하고 다르면 `CorruptData`로 실패한다. 저장된 높이와 다른 메시가 조용히 나가지 않는다.
- **레벨에서 읽는 것은 편집 데이터 행뿐이다.** component의 칸과 지형 GUID는 레벨 본문의 리플렉션 값이라 지금 행에는 없다. 본문을 푸는 공개 함수가 없고 쿠커는 다른 본문을 열 수 없으므로, 행의 앞에 **지형 GUID와 `sectionBase`**를 적는다(`TerrainEditDataFormat` 판 7, `TryReadHeader`가 앞만 읽는다). 행마다 큰 byte를 풀지 않도록 레벨 행이 푼 byte의 앞 64 byte를 `head`에 함께 갖고(LevelPackage 7.2절), 생성기는 그것만 보고 고른 뒤 묶음의 component만 bulk에서 읽는다. 다른 행이 깨졌어도 묶음을 만든다. 저장이 component에서 받아 적고, 편집용으로 읽을 때는 쓰지 않는다. 생성기는 첫 component의 행에서 `entity`(주인 proxy)를 얻고, 같은 `entity`이면서 같은 묶음 자리의 행을 모두 읽는다. component 크기도 행의 앞부분에 있다. 병합이 남은 채 저장된 행이 있으면 `NotReady`다(component 쿠커와 같다). 지형의 행을 찾지 못하면, 주인이나 `head`를 적지 않은 옛 행이 있을 때는 `NotReady`(레벨을 다시 저장하라), 새 판의 행이 있을 때는 `Unsupported`, 없으면 `CorruptData`다. 묶음의 첫 component가 바뀌었거나 자리가 겹쳐도 `CorruptData`다. 까닭마다 Error 로그를 남긴다(`TerrainPolyteRows`).
- `polyteGroups`는 저장 전에 채운다(16.7절). 쿠킹한 게임은 이 목록만으로 파생 id를 계산한다.

## 16.4 메시 만들기

`TerrainPolyteMesh`(TerrainTools)가 묶음 하나의 편집 데이터에서 정적 메시의 원본 LOD 하나를 만든다. World 없이 저장된 byte만 읽는 순수 함수다.

- **정점.** 묶음의 첫 칸(내림한 자리)을 원점으로 하는 지형 로컬 좌표다. component가 그만큼 옮겨 놓인다. proxy의 원점이 바뀌어도 메시가 같다. 높이와 법선은 2.4절의 mip `polyteLodIndex`에서 읽는다. LOD n의 quad 수는 `((quad + 1) >> n) − 1`이고 정점 간격은 그만큼 넓다. 낮은 LOD의 정점은 quad의 정수배가 아니므로 수평 자리를 1/4096 quad로 맞춘다. 원점이 다른 묶음에서 센 float도 정확해서 맞닿은 변이 bit까지 같다(잘린 자리도 같다). tangent는 heightmap 경로와 같은 식(`TerrainTangentToWorld`)이다.
- **삼각형.** quad를 나누는 대각선은 heightmap 경로의 index 버퍼와 같다. 두 경로의 LOD 0 표면이 같은 삼각형이 된다.
- **섹션.** 지형 component 하나가 섹션 하나다. 섹션 번호는 묶음 안 component의 차례이고 슬롯 이름은 `Component_<x>_<y>`다. 구멍 때문에 삼각형이 없는 component도 빈 섹션으로 남는다.
- **UV.** 채널 0은 지형 XY, 1은 XZ, 2는 YZ, 3은 weightmap이다. `Terrain` 정점 입력의 채널과 같다. `Terrain.LayerCoords`의 `CustomUv2`가 채널 2를 그대로 읽으므로 비워 두면 안 된다. weightmap UV는 쿠킹한 배치(component마다 자기 텍스처 — TND19)와 에디터의 배치(이웃과 나눠 씀)가 다르다. 그래서 메시에는 **component 안의 정규 좌표**(0–1, subsection 이음매 포함)를 넣고, 배치의 scale과 bias는 머티리얼 instance가 준다(16.5절). `TextureCoordinate` 노드로 채널 3을 직접 읽는 머티리얼은 두 경로에서 값이 다르다(문서에 적는다).
- **용접.** 위치, 법선, UV가 모두 같은 정점만 합친다. subsection 경계에서는 채널 3이 달라 나뉜다. component 경계는 섹션이 달라 나뉘지만 위치가 bit까지 같으므로 틈이 없다.
- **구멍.** UE의 marching squares다(16.1절 3). 문턱은 충돌과 같은 170이고, 170인 정점은 남는 쪽이다. 자른 자리의 비율은 늘 변의 앞 끝(좌표가 작은 쪽)에서 센다. 변을 함께 쓰는 quad와 component가 같은 자리를 얻는다. 법선과 UV도 같은 비율로 섞는다. 다각형은 넓이 없는 삼각형이 없게 나눈다(UE는 만든 뒤에 뺀다). 구멍 weight도 LOD의 mip에서 읽으므로, 작은 조각은 낮은 LOD에서 없어질 수 있다. 묶음을 둘지는 그 LOD로 정한다(`TerrainPolyteMesh::HasSurface`).
- **skirt.** 16.1절 5의 규칙이다. 다른 묶음이나 다른 proxy와 맞닿은 변도 바깥 변이다.
- **메시 설정.** `virtualGeometry.enabled`는 참, `lerpUvs`는 참, 위치 정밀도와 모서리 길이는 16.1절 6이다. 대체 메시는 `PercentTriangles` 0.01로 줄인다. 그리지는 않지만 정적 메시에는 LOD 0이 있어야 한다. 모든 섹션의 `enableCollision`이 거짓이다: 단순 형상이 없는 메시는 그대로 두면 LOD 0 삼각형을 충돌로 굽고, 섹션이 32개를 넘으면 쿠킹이 실패한다. 내비게이션은 없다. UV는 float로 둔다(half는 layer 좌표를 담지 못한다). 섹션의 `affectDistanceFieldLighting`은 거짓이라 거리장과 카드가 비어 있다. 지형의 거리장과 간접광은 heightmap 경로가 이미 맡는다.

**UV 정밀도의 한계.** Polyte의 UV는 가수 14비트 실수다(Polyte 3.2절). 정수 좌표는 16384까지 정확하므로 줄이지 않은 cluster의 UV 0은 정확하다. 줄인 cluster에서 옮겨진 정점은 좌표 4096–8192에서 많아야 1/4 quad 어긋날 수 있다. UE와 같은 형식이고 같은 한계다. TN15f6에서 큰 지형으로 재고, 눈에 보이면 UV 0을 위치에서 구하는 길로 바꾼다.

## 16.5 머티리얼

**Polyte의 조합은 따로다(TND47).** 섹션마다 heightmap 경로와 같은 layer 배치로 만든 **다른 조합 instance**를 준다. 레시피의 앞에 `polyte,`를 붙인다(구멍 조합의 `holes,`와 같은 자리이고 둘 가운데 하나만 있다 — `TerrainCombinationKind`. 뒤에 붙이면 `|`가 든 layer 이름과 섞인다). 원본은 LOD 0의 머티리얼이다(구멍을 칠한 component는 구멍 머티리얼이 먼저다 — `TerrainCombinationSource::SurfaceMaterial`). 고르는 곳은 `TerrainPolyteCombination` 하나이고 레벨 태그와 게임이 함께 쓴다. 생성기의 판은 1 그대로다(앞의 글과 결과가 같다). heightmap 조합은 정점 입력 `Terrain`만, Polyte 조합은 `Polyte`만 갖는다. 셰이더의 수는 한 instance가 둘을 갖는 것과 같고, 아래의 차이 셋을 정점 입력마다 갈리는 코드 없이 나타낸다. Polyte를 쓰지 않는 지형의 조합과 키는 그대로다.

- **구멍 없음.** 구멍은 이미 삼각형으로 잘려 있으므로 구멍이 있는 component도 구멍 없는 조합이다. 구멍 layer의 배치는 레시피에서 빼고, 다른 layer의 weightmap 번호는 그대로 둔다(같은 텍스처를 쓴다). heightmap 경로의 조합 목록(`TerrainCombinations`)에는 이 조합이 없으므로 `enablePolyte`인 지형이 따로 선언한다. UE는 Masked instance를 그대로 써서 모서리를 두 번 자른다.
- **weightmap UV.** weight를 읽는 lowering(`LowerLayerWeights`)과 `Terrain.LayerCoords`의 `WeightmapUv`는 채널 3을 그대로 쓴다. Polyte 조합에서는 채널 3이 정규 좌표이므로 벡터 파라미터 `TerrainWeightmapUvScaleBias`를 곱하고 더한다. 이 식은 정적 스위치가 켜진 조합에서만 IR에 들어간다. 다른 조합의 IR에는 파라미터도 없다.
  - 스위치는 같은 이름에서 만든 고정 id의 `StaticSwitchOverride`다(노드가 없다). 벡터의 xy가 scale, zw가 bias이고 기본값은 (1, 1, 0, 0)이다.
  - 쿠킹은 노드 기본값과 같은 정적 값을 번역 키에서 뺀다. 노드가 없는 값도 뺐으므로, 만들어진 스위치(`IsGeneratedStaticSwitch`)는 켜져 있으면 남긴다.
  - 두 lowering은 같은 함수(`WeightmapTextureCoordinate`)로 좌표를 얻는다. 도달 판정 모드에서도 스위치를 따른다.
- **LOD.** LOD 0의 머티리얼을 쓴다. UE와 같이 `perLodOverrideMaterials`는 듣지 않는다.
- **Polyte만 갖는 머티리얼.** 지금 렌더러는 `StaticMesh` 셰이더가 없으면 섹션을 엔진 기본 머티리얼로 바꾸고, Polyte 셰이더의 준비도 `StaticMesh`가 있을 때만 참이다. 그대로 두면 지형이 기본 머티리얼로 그려지고 16.6절의 조건도 통과한다. `RenderMaterialTable`은 `polyteShaders`를 `StaticMesh`와 따로 보고, 셋(`StaticMesh`, `Terrain`, `Polyte`)이 모두 없을 때만 미완성으로 본다. 엔진 기본 머티리얼은 지금처럼 `StaticMesh`가 있어야 한다. `RenderScene`은 `RenderInstancePolyteOnly` 행이면 `meshReady` 대신 `polyteShaders`로 고르고, 없으면 이유가 `NoPolyteShaders`인 기본 머티리얼이다(16.6절의 조건 2가 heightmap으로 돌린다). 이 플래그가 바뀌면 행의 섹션을 다시 고른다. Polyte 6.2.5절의 "`StaticMesh`와 함께만 더한다"를 고친다.
- **Polyte를 끈 프로필.** 조합의 레시피와 id는 그대로다. 쿠킹이 정점 입력을 정한 뒤 profile이 Polyte를 끄면 `Polyte`를 뺀다(지금은 더하기만 profile을 본다). 남은 정점 입력이 없으면 셰이더가 없고 오류가 아니다. 생성기의 `isCooked`(16.2절)는 이름만 보므로 조합에는 쓰지 못한다. 셰이더 없는 작은 instance가 남는 것은 받아들인다.
- **WPO.** `TerrainPolyteComponent`는 `evaluateWorldPositionOffset`을 끈다(UE 16.1절 7). 머티리얼에 WPO가 있으면 heightmap 경로와 모양이 달라지므로 켤 때 Warning을 한 번 남긴다.

## 16.6 그리기 — 두 경로의 전환

전환을 게임 쪽 상태 하나로 하면(UE `bNaniteActive`) 메시의 루트 page가 아직 올라오지 않았거나 머티리얼 셰이더가 준비되지 않은 동안 지형이 비거나 두 번 그려진다. Rocks는 렌더러가 **view마다, 묶음마다** 정한다(TND44).

- `TerrainRenderDesc`에 `polyteInstance`(그 묶음의 정적 메시 인스턴스, 없으면 null)를 더한다. 정적 메시 인스턴스에는 플래그 `RenderInstancePolyteOnly`를 더한다. 이 플래그가 선 행은 보통 메시로 그리지 않는다.
- **판정.** 묶음을 Polyte로 그리는 조건은 셋이다.
  1. view가 Polyte를 그린다(Polyte 1.3절 1과 2).
  2. 메시 행이 살아 있고 `RenderInstancePolyteOnly`와 `RenderInstanceVisible`이 서 있으며, `PolyteRowSource::FallbackReasonOf(행)`이 `None`이고, **엔진 기본 머티리얼로 바뀐 섹션이 없다**(메시, 루트 page, 머티리얼, 셰이더). 바뀐 섹션은 그릴 수 있는 것으로 보이므로 따로 센다. 컴파일 중인 머티리얼도 여기서 걸린다. 머티리얼이 null인 섹션은 heightmap 경로도 엔진 기본으로 그리므로 바뀐 것이 아니다.
  3. 묶음의 어느 component에도 편집 표시(3.9절)가 없다. 덧그리는 도구 표시는 heightmap 경로의 삼각형과 깊이가 같아야 하므로, 지형 편집 모드에서 표시를 받는 묶음은 heightmap으로 그린다.
- 셋이 참이면 그 view에서 묶음의 지형 component를 뺀다. 아니면 메시를 빼고 지형 component를 그린다. 조건 2와 3은 view와 무관하므로 프레임에 한 번 묶음마다 정하고(`TerrainPolyteChoice`, GPU Scene 갱신 바로 뒤), 조건 1은 view와 그림자 view마다 본다. 그래서 빠지거나 겹치는 프레임이 없다.
- 메시를 그리는 것은 그 메시를 가리키는 지형 행이 하나라도 있을 때뿐이다. 지형이 먼저 빠지면 메시도 그 프레임에 빠진다. 가리키는 메시가 살아 있지 않으면 heightmap으로 그린다. 살아 있는데 `RenderInstancePolyteOnly`가 없으면 부르는 쪽의 잘못이다. 둘 다 그려지므로 Error를 남긴다(그런 지형 행의 수가 바뀔 때 한 번).
- **거르는 자리.** 지형을 읽는 곳(주 목록, 덧그리기, 반투명, 볼륨, 집기·선택, GPU culling 항목, 반투명 그림자)은 모두 view의 `visibleTerrain`을, 메시를 읽는 곳은 모두 `visibleRows`를 읽는다. 그래서 두 목록을 만든 직후(`Renderer::AddViewResult`와 `AddViewTerrain`)에 한 번씩 거른다. view가 Polyte를 그리지 않으면 `RenderInstancePolyteOnly` 행을 모두 뺀다. 뒤의 pass는 이 전환을 모른다.
- **그림자.** 그림자는 보이는 행이 아니라 테이블의 모든 행을 돌므로 그림자 view마다 따로 정한다. 메시 caster가 Polyte를 쓰는지(`usePolyte`: 묶음마다 `MaxPolyteShadowViews`까지, 그리고 Polyte를 그리는 view가 하나라도 있음)를 `AddShadowTerrain`에도 넘기고, 조건 2와 3을 더해 묶음마다 하나만 넣는다. 주 view의 판정을 그대로 쓰면 상한을 넘은 그림자 view에서 둘 다 빠진다. 판정이 바뀌면 정적 caster 서명이 바뀌므로 그림자 캐시가 다시 그린다(시험).
- **물체별 그림자**(렌더러 53.3절)는 heightmap 지형이 받지 않으므로 `RenderInstancePolyteOnly` 행도 받지 않는다.
- **voxel 태양 그림자**는 voxel과 같은 표면이 드리워야 하므로 늘 heightmap이다. 같은 caster 순회를 쓰므로 `RenderInstancePolyteOnly` 행을 뺀다.
- **계속 heightmap인 것.** 거리장, Radia의 카드, voxel, grass map, 충돌 굽기, 내비게이션이다. 화면에 보이는 삼각형이 아니다. 거리장, 카드, voxel 목록은 `RenderInstancePolyteOnly` 행을 받지 않는다(`IsDistanceFieldRow`, `IsRadiaRow`, `IsVoxelizedMeshRow`).
- **집기.** 메시의 집기 결과는 `TerrainPolyteComponent`이고 에디터는 주인 proxy를 고른다. 지형 도구는 물리 질의를 쓰므로 영향이 없다.
- 콘솔 변수 `terrain.render_polyte`(기본 1, UE `landscape.RenderNanite`)가 0이면 어느 묶음도 Polyte로 그리지 않는다.

## 16.7 에디터

- **낡음.** 병합이 높이, 법선, 구멍을 바꾼 component의 묶음은 낡은 것이 된다. 낡은 묶음은 `TerrainPolyteComponent`를 내리고 heightmap으로 그린다. undo로 되돌아오면 해시를 다시 구해 저장된 값과 같을 때 다시 쓴다.
- **만들기.** 파생 에셋은 저장된 레벨에서 만들어지므로 메시는 **저장할 때** 새로 생긴다. 저장 전 처리(6.8절의 grass와 같은 자리)가 원본 레벨을 맞추고 낡은 묶음의 해시를 다시 구해 `polyteGroups`에 적고, 저장이 태그를 낸다. 저장이 끝나면 에셋 소스가 새 메시를 뒤에서 쿠킹하고, 준비되면 화면이 바뀐다. UE도 저장이 기본 시점이다.
- UE의 `LiveRebuildNaniteOnModification`과 "Build Data" 단추는 두지 않는다. 앞은 기본이 꺼진 실험이고, 뒤가 할 일은 저장이 한다(TND45). 지형 상세 패널에는 상태 한 줄(묶음 수, 낡은 묶음 수, 만드는 중)을 보인다.
- 저장하지 않은 레벨(이름 없는 새 레벨)에는 메시가 없다. 저장하면 생긴다.
- Tryout World는 에디터 World의 `polyteGroups`를 그대로 쓴다. 원본 레벨이 필드에 있으므로 구워 넣은 레벨도 맞다. 낡은 묶음은 heightmap이다.

## 16.8 쿠킹과 게임

- 레벨 쿠킹은 파생 메시를 조합 머티리얼과 같은 길로 싣는다. 셀로 나눈 레벨은 셀의 region이 쓰는 메시를 그 셀의 에셋 목록에 둔다(TND25).
- 대상 프로필이 Polyte를 끄거나(`polyte` 거짓) 그래픽 backend가 없으면 `TerrainPolyte`의 `isCooked`(`TerrainPolyteGenerator::IsCookedFor`)가 거짓이라 메시를 쿠킹하지 않는다(16.2절). `polyteGroups`는 본문에 남는다.
- 게임에서 proxy가 등록되면 묶음마다 매니페스트에 그 id가 있는지 묻고, 있으면 `TerrainPolyteComponent`를 만들어 메시를 요청한다. 레벨의 참조가 이미 메시를 올려 두었으므로 요청은 바로 끝난다. 없으면 heightmap으로 그리고 지형마다 Info 로그 한 줄을 남긴다: Polyte를 끈 대상에서는 정해진 그리기 방법이다. 렌더 연결이 없는 World(서버)는 묻지도 만들지도 않는다.
- 높이 텍스처는 Polyte 지형에서도 싣는다. heightmap 경로가 대신 그릴 수 있어야 하고, 간접광과 grass가 읽는다. UE도 둘 다 싣는다.

## 16.9 결정

| 번호 | 결정 | 버린 안 | 상태 |
| --- | --- | --- | --- |
| TND43 | 묶음의 메시는 레벨을 원본으로 하는 파생 `StaticMesh`다. 의존을 내지 않고 레시피의 해시가 내용을 정한다 | 레벨 component 데이터에 page를 직접 싣기(렌더 메시 캐시, 스트리밍, 쿠킹의 길을 다시 만들어야 한다). 레벨 옆에 메시 에셋을 저장하기(묶음마다 수십 MB의 소스 파일이 생기고, 버려진 파일을 치워야 한다) | 확정(권장안) |
| TND44 | 두 경로의 전환은 렌더러가 view와 묶음마다 정한다 | 게임 쪽 상태 하나(UE) — 메시나 셰이더가 준비되기 전에 비거나 겹친다 | 확정(권장안) |
| TND45 | 메시는 저장할 때 만든다. 편집 중 다시 만들기와 단추는 두지 않는다 | 편집 중 뒤에서 만들기 — 저장하지 않은 레벨을 원본으로 읽을 수 없다 | 확정(권장안) |
| TND46 | 묶음은 절대 자리(8 × 8칸, 큰 component는 4 × 4칸)로 자른다 | component 수로 자르기(UE) — 하나를 지우면 뒤 묶음이 모두 바뀐다 | 확정(권장안) |
| TND47 | Polyte의 조합 머티리얼은 heightmap 조합과 다른 instance다 | instance 하나가 두 정점 입력을 갖기 — 구멍, weightmap UV가 정점 입력마다 달라 공유 IR로 나타낼 수 없다 | 확정(권장안) |

## 16.10 단계와 시험

| 단계 | 내용 | 완료 기준 |
| --- | --- | --- |
| TN15f1 | 공유 속성, 묶음 나누기, 해시, 레시피 글, `polyteGroups`, 편집 데이터 판 7 | 단위: 필드 복사와 덮어쓰기, 음수 칸과 빈 칸이 있는 묶음, 큰 component, 한 자리에 region 둘, 작은 쪽에 component를 더해도 다른 묶음이 그대로, 해시가 값마다 바뀜(scale로 바뀐 정밀도 포함, weight는 바뀌지 않음), 레시피 왕복과 거부, 옛 판 읽기 |
| TN15f2 | 메시 만들기, 생성기, 원본을 의존으로 내지 않는 레시피, 참조만 하는 열기, 프로필마다의 선언 | 단위: LOD 0 표면이 heightmap 경로의 정점과 bit까지 같음, LOD 1, subsection 1과 2, 구멍(가장자리, 모두 구멍), skirt, 섹션 순서, 할당 실패. 쿠킹: 해시가 다르면 실패, 병합이 남은 행이면 실패, 다른 Actor만 고친 레벨은 메시를 다시 쿠킹하지 않고 열지도 않음, 높이를 바꾸면 그 묶음만, 순환 없음, 복제한 레벨, 구워 넣은 레벨과 셀, 충돌 없음, Polyte를 끈 프로필과 서버에 없음(경고도 없음) |
| TN15f3 | Polyte 조합, weightmap UV, Polyte만 갖는 머티리얼 | 단위: 레시피와 정점 입력 집합, 구멍이 있는 component의 조합, `\|`와 쉼표가 든 layer 이름, Polyte를 쓰지 않는 지형의 조합과 키가 그대로, Polyte를 끈 프로필의 셰이더 없음, `StaticMesh` 없는 머티리얼의 섹션이 바뀌지 않음. 두 정점 입력의 weight가 같은지는 장면이 있는 TN15f6에서 GPU로 본다 |
| TN15f4 | 렌더러의 전환 | 단위: 조건 셋의 조합(컴파일 중인 섹션 포함), 상한을 넘은 그림자 view, voxel 태양 그림자, 전환 뒤의 그림자 캐시, 모으는 자리마다 한 행도 빠지거나 겹치지 않음. GPU: 같은 장면을 두 경로로 그린 화면의 차이 |
| TN15f5 | `TerrainPolyteComponent`, 등록, 낡음, 저장 전 처리, 상세 패널, 쿠킹한 게임 | World: 등록과 해제, 붓과 undo, 저장 뒤 전환, region 스트리밍, Tryout. 쿠킹한 게임에서 그림 |
| TN15f6 | Sandbox 장면과 측정 | GPU: 두 정점 입력에서 weight가 같음(channel 넷, 나눠 쓴 배치). 산맥 장면을 두 경로로 그려 화면을 비교하고, 삼각형 수, GPU 시간, 메모리, 쿠킹 시간을 잰다. 큰 지형에서 UV 한계(16.4절)를 확인한다 |
