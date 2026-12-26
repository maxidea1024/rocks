# 지형 — 16. Polyte 지형(TN15f)

[목차](README.ko.md)

지형을 Polyte 메시로도 그린다(UE Nanite 지형). 높이와 weight 데이터, 편집, 충돌, grass는 그대로이고 화면에 그리는 삼각형만 바뀐다. Polyte로 그릴 수 없는 view와 장치에서는 지금의 heightmap 경로(3장)가 그린다.

## 16.1 UE 5.8 방식(확인한 사실)

1. **메시.** proxy마다 `ULandscapeNaniteComponent`(정적 메시 component의 하위 형)를 둔다. component 하나가 지형 component를 많아야 64개(`NaniteComponentMaxSide` 8의 제곱) 맡는다(`L/Classes/LandscapeProxy.h:1089–1091`). 메시는 레벨 패키지에 든다(`L/Private/LandscapeNaniteComponent.cpp` `PostLoad`가 패키지로 옮긴다).
2. **모양.** `ExportToRawMeshDataCopy`(`L/Private/LandscapeEdit.cpp:4120–`)가 LOD `NaniteLODIndex`(기본 0)의 높이로 quad마다 삼각형 둘을 만든다. 좌표는 proxy 기준이다. 지형 component 하나가 섹션(polygon group) 하나다. 법선과 tangent는 heightmap의 것이고 다시 계산하지 않는다.
3. **구멍.** weight 문턱(170/255)에서 marching squares로 삼각형을 자른다(`GenerateMarchingSquaresGeometry` — `:3938`, `:4444`). 구멍 모서리가 heightmap 경로의 픽셀 mask와 똑같지는 않다.
4. **UV.** 0은 지형 XY, 1은 XZ, 2는 lightmap, 3은 weightmap이다. subsection이 둘이면 weightmap UV가 갈라지므로 경계 정점을 나눈다.
5. **skirt.** `bNaniteSkirtEnabled`(기본 끔)이면 메시 묶음의 바깥 변에 한 줄을 더해 `NaniteSkirtDepth`(기본 0.1)만큼 내린다. 바깥으로 내려가는 비탈이면 그 기울기만큼 더 내린다.
6. **빌드 설정.** 대체 메시는 삼각형 1%·상대 오차 1로 거의 두지 않는다. 위치 정밀도는 log2(가장 큰 축 scale) + `NanitePositionPrecision`, `MaxEdgeLengthFactor`는 16이다.
7. **머티리얼.** 섹션마다 그 지형 component의 머티리얼 instance를 그대로 쓴다. Nanite 사용 마커(`MATUSAGE_Nanite`)를 세우고, 하나라도 Nanite로 그릴 수 없으면(`AuditNaniteMaterials`) heightmap으로 그린다. 이 component는 WPO를 계산하지 않고 ray tracing에 보이지 않는다.
8. **낡음 판정.** `GetNaniteContentId`(`L/Private/Landscape.cpp:612–705`)가 높이 텍스처의 해시, 구멍 weight, 위 설정으로 id를 만들고 component의 id와 비교한다. 다르면 에디터는 heightmap으로 그린다(`UpdateRenderingMethod` — `:7990–8034`). 저장할 때 다시 만들고, 편집 중에 만들려면 콘솔 변수 `LiveRebuildNaniteOnModification`(기본 0)을 켠다. 상세 패널에 "Build Data" 단추가 있다.
9. **view마다의 전환.** Nanite가 켜진 지형 component는 `NaniteMeshes` show flag가 켜진 view에서 주 pass, 그림자, velocity, custom depth에 그려지지 않는다. 지형 편집 모드에서는 도구 표시 때문에 dynamic으로 남는다(`L/Private/LandscapeRender.cpp:2166–2187`).

## 16.2 구조

| 부분 | 자리 | 내용 |
| --- | --- | --- |
| 설정 | `TerrainProxy`의 공유 속성 | 16.3절 |
| 묶음 목록 | `TerrainProxy::polyteGroups`(저장) | 묶음마다 component 칸과 내용 해시 |
| 메시 | **파생 에셋** `StaticMesh` | 생성기 `TerrainPolyte`(모듈 TerrainTools). 원본은 레벨이다 |
| 실행 중 component | `TerrainPolyteComponent`(`StaticMeshComponent`의 하위 형, 저장하지 않음) | proxy가 등록될 때 묶음마다 하나 |
| 그리기 | 렌더러의 정적 메시와 Polyte 경로 | 새 셰이더가 없다. view마다의 전환만 더한다(16.6절) |

**파생 에셋으로 두는 까닭(TND43).** 렌더 메시 캐시, Polyte page 스트리밍, 정적 메시 쿠킹(계층, 인코딩, 너겟)이 모두 에셋 단위다. 메시를 레벨 패키지의 component 데이터로 두면 이 길을 하나씩 더 만들어야 한다. 조합 머티리얼(TND-M1)과 같은 판단이다.

**원본이 레벨인 파생 에셋.** 레벨은 파생 메시를 Hard로 쓰고, 메시는 레벨의 저장된 편집 데이터에서 만든다. 뒤의 관계를 Hard로 두면 순환이다. 생성기의 `Describe`는 레벨을 **Build** 의존으로만 낸다. Build 키에는 레벨의 내용 해시가 들고 쿠킹 키는 들지 않으므로 두 그래프 어느 쪽에도 순환이 없다. 레벨을 저장할 때마다 파생 메시의 쿠킹 키가 바뀌지만, 정적 메시의 계층은 자기 내용의 너겟에서 나오므로 높이가 그대로면 다시 만들지 않는다.

- 레벨의 저장 태그에서 원본이 자기 자신인 레시피는 Hard 의존을 내지 않는다(에셋 시스템 24.2절 개정). 자기 의존은 저장 오류이기 때문이다.
- 묶음으로 복제한 레벨은 원본 id가 사본 id로 바뀌는 지금 규칙을 그대로 쓴다. 해시는 내용에서 나오므로 같다.

## 16.3 설정과 묶음

공유 속성(2.5절, 범주 "Polyte")이다. 이름과 기본값은 UE와 대응한다.

| Rocks | UE | 기본 |
| --- | --- | --- |
| `enablePolyte` | `bEnableNanite` | 끔 |
| `polyteLodIndex` | `NaniteLODIndex` | 0 |
| `polyteSkirtEnabled`, `polyteSkirtDepth` | `bNaniteSkirtEnabled`, `NaniteSkirtDepth` | 끔, 0.1 |
| `polytePositionPrecision` | `NanitePositionPrecision` | 0 |
| `polyteMaxEdgeLengthFactor` | `NaniteMaxEdgeLengthFactor` | 16 |

- **묶음 나누기**(`TerrainPolyteGroups`, 모듈 Terrain). proxy의 component를 칸 번호 (y, x) 순서로 늘어놓고, proxy의 가장 작은 칸에서 8 × 8칸씩 자른다. UE는 component 수만 64로 자르지만, 자리로 자르면 component 하나를 더하거나 지워도 다른 묶음이 그대로다(이름 있는 차이).
- **묶음의 내용 해시.** BLAKE3에 다음을 차례로 넣는다: 형식 번호, 위 설정, component 크기 셋, component마다 칸 번호, 병합된 높이와 법선, 구멍 plane. weight와 머티리얼은 넣지 않는다. 모양이 바뀌지 않기 때문이다.
- **레시피 값.** `<지형 GUID>|<묶음의 첫 칸 x>,<y>|<해시 64자>`다. 생성기는 레벨에서 그 지형, 그 묶음을 찾아 해시를 다시 구하고 다르면 `CorruptData`로 실패한다. 저장된 높이와 다른 메시가 조용히 나가지 않는다.
- `polyteGroups`는 저장 전에 채운다(16.7절). 쿠킹한 게임은 이 목록과 자기 레벨의 id로 파생 id를 계산한다. 쿠킹 데이터에 따로 적지 않는다.

## 16.4 메시 만들기

`TerrainPolyteMesh`(TerrainTools)가 묶음 하나의 편집 데이터에서 정적 메시의 원본 LOD 하나를 만든다. World 없이 저장된 byte만 읽는 순수 함수다.

- **정점.** proxy 로컬 좌표다. 높이와 법선은 2.4절의 mip `polyteLodIndex`에서 읽는다. LOD n의 quad 수는 `((quad + 1) >> n) − 1`이고 정점 간격은 그만큼 넓다. tangent는 heightmap 경로와 같은 식(`TerrainTangentToWorld`)이다.
- **삼각형.** quad를 나누는 대각선은 heightmap 경로의 index 버퍼와 같다. 두 경로의 LOD 0 표면이 같은 삼각형이 된다.
- **섹션.** 지형 component 하나가 섹션 하나다. 섹션 번호는 묶음 안 component의 차례이고 슬롯 이름은 `Component_<x>_<y>`다. 구멍 때문에 삼각형이 없는 component도 빈 섹션으로 남는다.
- **UV.** 채널 0은 지형 XY, 1은 XZ, 2는 0, 3은 weightmap이다. 채널 2는 lightmap이 정적 지형에 들어올 때 쓴다. 지형 노드는 이미 이 번호로 읽는다(`Terrain.LayerCoords`의 YZ는 0과 1에서 만든다). weightmap UV는 쿠킹한 배치(component마다 자기 텍스처 — TND19)와 에디터의 배치(이웃과 나눠 씀)가 다르다. 그래서 메시에는 **component 안의 정규 좌표**(0–1, subsection 이음매 포함)를 넣고, 배치의 scale과 bias는 머티리얼 instance가 준다(16.5절).
- **용접.** 위치, 법선, UV가 모두 같은 정점만 합친다. subsection 경계에서는 채널 3이 달라 나뉜다. component 경계는 섹션이 달라 나뉘지만 위치가 bit까지 같으므로 틈이 없다.
- **구멍.** UE의 marching squares다(16.1절 3). 문턱은 충돌과 같은 170이다. 잘린 정점의 법선과 UV는 quad 안에서 bilinear로 구한다.
- **skirt.** 16.1절 5의 규칙이다. 다른 묶음이나 다른 proxy와 맞닿은 변도 바깥 변이다.
- **메시 설정.** `virtualGeometry.enabled`는 참, `lerpUvs`는 참, 위치 정밀도와 모서리 길이는 16.1절 6이다. 대체 메시는 `PercentTriangles` 0.01로 줄인다. 그리지는 않지만 정적 메시에는 LOD 0이 있어야 한다. 충돌은 없음, 내비게이션 없음, 섹션의 `affectDistanceFieldLighting`은 거짓이라 거리장과 카드가 비어 있다. 지형의 거리장과 간접광은 heightmap 경로가 이미 맡는다.

**UV 정밀도의 한계.** Polyte의 UV는 가수 14비트 실수다(Polyte 3.2절). 정수 좌표는 16384까지 정확하므로 줄이지 않은 cluster의 UV 0은 정확하다. 줄인 cluster에서 옮겨진 정점은 좌표 4096–8192에서 많아야 1/4 quad 어긋날 수 있다. UE와 같은 형식이고 같은 한계다. TN15f6에서 큰 지형으로 재고, 눈에 보이면 UV 0을 위치에서 구하는 길로 바꾼다.

## 16.5 머티리얼

- 섹션마다 그 지형 component가 heightmap 경로에서 쓰는 머티리얼 instance를 준다(LOD 0의 것 — UE와 같이 `perLodOverrideMaterials`는 듣지 않는다). weight 텍스처와 channel mask는 그 instance에 이미 있다.
- **weightmap UV.** 지형 노드의 weight 샘플은 `Terrain` 정점 입력에서 채널 3을 그대로 쓴다. `Polyte` 판에서는 채널 3이 정규 좌표이므로 instance의 벡터 파라미터 `TerrainWeightmapUvScaleBias`를 곱하고 더한다. 정점 입력마다 다른 식은 공급 함수 하나(`MaterialPassTerrainWeightUv`)에 두고 노드 lowering은 그것만 부른다.
- **셰이더 판.** 조합 instance는 정점 입력 `Terrain`만 갖는다(TND-M6). `enablePolyte`인 지형의 조합 레시피에는 끝에 `|polyte`를 붙이고, 생성기가 그 instance에 정점 입력 `Polyte`를 더한다. 대체 메시는 그리지 않으므로 `StaticMesh`는 더하지 않는다. Polyte를 쓰지 않는 지형의 셰이더 수는 그대로다.
- **WPO.** `TerrainPolyteComponent`는 `evaluateWorldPositionOffset`을 끈다(UE 16.1절 7). 머티리얼에 WPO가 있으면 heightmap 경로와 모양이 달라지므로 켤 때 Warning을 한 번 남긴다.
- 구멍 머티리얼(Masked)은 쓰지 않는다. 구멍은 이미 삼각형으로 잘려 있으므로 구멍이 있는 component도 지형 머티리얼을 쓴다.

## 16.6 그리기 — 두 경로의 전환

전환을 게임 쪽 상태 하나로 하면(UE `bNaniteActive`) 메시의 루트 page가 아직 올라오지 않았거나 머티리얼 셰이더가 준비되지 않은 동안 지형이 비거나 두 번 그려진다. Rocks는 렌더러가 **view마다, 묶음마다** 정한다(TND44).

- `TerrainRenderDesc`에 `polyteInstance`(그 묶음의 정적 메시 인스턴스, 없으면 null)를 더한다. 정적 메시 인스턴스에는 플래그 `RenderInstancePolyteOnly`를 더한다. 이 플래그가 선 행은 보통 메시로 그리지 않는다.
- **판정.** 묶음을 Polyte로 그리는 조건은 셋이다.
  1. view가 Polyte를 그린다(Polyte 1.3절 1과 2).
  2. `PolyteRowSource::FallbackReasonOf(행)`이 `None`이다(메시, 루트 page, 머티리얼, 셰이더).
  3. 묶음의 어느 component에도 편집 표시(3.9절)가 없다. 덧그리는 도구 표시는 heightmap 경로의 삼각형과 깊이가 같아야 하므로, 지형 편집 모드에서 표시를 받는 묶음은 heightmap으로 그린다.
- 셋이 참이면 그 view에서 묶음의 지형 component를 뺀다. 아니면 메시를 빼고 지형 component를 그린다. 판정은 view 준비에서 한 번 하고 주 pass, 그림자, velocity, custom depth, 집기, 선택이 같은 답을 쓴다. 그래서 빠지거나 겹치는 프레임이 없다.
- **그림자.** 그림자 view는 LOD 블록을 빌려 쓰는 주 view(`contextView`)의 판정을 따른다. voxel 태양 그림자는 voxel과 같은 표면이 드리워야 하므로 늘 heightmap이다.
- **계속 heightmap인 것.** Radia의 거리장과 카드, voxel, grass map, 충돌 굽기, 내비게이션이다. 화면에 보이는 삼각형이 아니다.
- **집기.** 메시의 집기 결과는 `TerrainPolyteComponent`이고 에디터는 주인 proxy를 고른다. 지형 도구는 물리 질의를 쓰므로 영향이 없다.
- 콘솔 변수 `terrain.render_polyte`(기본 1, UE `landscape.RenderNanite`)가 0이면 조건 1이 거짓이다.

## 16.7 에디터

- **낡음.** 병합이 높이, 법선, 구멍을 바꾼 component의 묶음은 낡은 것이 된다. 낡은 묶음은 `TerrainPolyteComponent`를 내리고 heightmap으로 그린다. undo로 되돌아오면 해시를 다시 구해 저장된 값과 같을 때 다시 쓴다.
- **만들기.** 파생 에셋은 저장된 레벨에서 만들어지므로 메시는 **저장할 때** 새로 생긴다. 저장 전 처리(6.8절의 grass와 같은 자리)가 낡은 묶음의 해시를 다시 구해 `polyteGroups`에 적고, 저장이 태그를 낸다. 저장이 끝나면 에셋 소스가 새 메시를 뒤에서 쿠킹하고, 준비되면 화면이 바뀐다. UE도 저장이 기본 시점이다.
- UE의 `LiveRebuildNaniteOnModification`과 "Build Data" 단추는 두지 않는다. 앞은 기본이 꺼진 실험이고, 뒤가 할 일은 저장이 한다(TND45). 지형 상세 패널에는 상태 한 줄(묶음 수, 낡은 묶음 수, 만드는 중)을 보인다.
- 저장하지 않은 레벨(이름 없는 새 레벨)에는 메시가 없다. 저장하면 생긴다.
- Tryout World는 에디터 World의 `polyteGroups`와 레벨 id를 쓴다. 낡은 묶음은 heightmap이다.

## 16.8 쿠킹과 게임

- 레벨 쿠킹은 파생 메시를 조합 머티리얼과 같은 길로 싣는다. 셀로 나눈 레벨은 셀의 region이 쓰는 메시를 그 셀의 에셋 목록에 둔다(TND25).
- 대상 프로필이 Polyte를 끄면(`polyte` 거짓) 태그가 있어도 메시를 쿠킹할 까닭이 없다. 레벨 처리기는 이때 `TerrainPolyte` 선언을 건너뛴다. 게임은 매니페스트에 없는 메시를 요청하지 않는다: 쿠킹한 레벨의 `polyteGroups`도 비운다. 서버 프로필도 같다.
- 게임에서 proxy가 등록되면 묶음마다 `TerrainPolyteComponent`를 만들어 메시를 요청한다. 레벨의 참조가 이미 메시를 올려 두었으므로 요청은 바로 끝난다.
- 높이 텍스처는 Polyte 지형에서도 싣는다. heightmap 경로가 대신 그릴 수 있어야 하고, 간접광과 grass가 읽는다. UE도 둘 다 싣는다.

## 16.9 결정

| 번호 | 결정 | 버린 안 | 상태 |
| --- | --- | --- | --- |
| TND43 | 묶음의 메시는 레벨을 Build 원본으로 하는 파생 `StaticMesh`다 | 레벨 component 데이터에 page를 직접 싣기(렌더 메시 캐시, 스트리밍, 쿠킹의 길을 다시 만들어야 한다) | 확정(권장안) |
| TND44 | 두 경로의 전환은 렌더러가 view와 묶음마다 정한다 | 게임 쪽 상태 하나(UE) — 메시나 셰이더가 준비되기 전에 비거나 겹친다 | 확정(권장안) |
| TND45 | 메시는 저장할 때 만든다. 편집 중 다시 만들기와 단추는 두지 않는다 | 편집 중 뒤에서 만들기 — 저장하지 않은 레벨을 원본으로 읽을 수 없다 | 확정(권장안) |
| TND46 | 묶음은 자리(8 × 8칸)로 자른다 | component 수로 자르기(UE) — 하나를 지우면 뒤 묶음이 모두 바뀐다 | 확정(권장안) |

## 16.10 단계와 시험

| 단계 | 내용 | 완료 기준 |
| --- | --- | --- |
| TN15f1 | 공유 속성, 묶음 나누기, 해시, 레시피 글, `polyteGroups` | 단위: 필드 복사와 덮어쓰기, 음수 칸과 빈 칸이 있는 묶음, component를 더하고 지워도 다른 묶음이 그대로, 해시가 값마다 바뀜(weight는 바뀌지 않음), 레시피 왕복과 거부 |
| TN15f2 | 메시 만들기, 생성기, 자기 원본 태그, 쿠킹 | 단위: LOD 0 표면이 heightmap 경로의 정점과 bit까지 같음, LOD 1, subsection 1과 2, 구멍(가장자리, 모두 구멍), skirt, 섹션 순서, 할당 실패. 쿠킹: 해시가 다르면 실패, 높이만 바꾸면 그 묶음만 새 너겟, 순환 없음, 복제한 레벨, Polyte를 끈 프로필과 서버에 없음 |
| TN15f3 | 조합의 `Polyte` 판, weightmap UV 공급 | 단위: 레시피와 정점 입력 집합, Polyte를 쓰지 않는 지형의 셰이더가 그대로. GPU: 두 정점 입력에서 weight가 같음(channel 넷, 나눠 쓴 배치) |
| TN15f4 | 렌더러의 전환 | 단위: 조건 셋의 조합, 그림자가 주 view를 따름, 한 행도 빠지거나 겹치지 않음. GPU: 같은 장면을 두 경로로 그린 화면의 차이 |
| TN15f5 | `TerrainPolyteComponent`, 등록, 낡음, 저장 전 처리, 상세 패널, 쿠킹한 게임 | World: 등록과 해제, 붓과 undo, 저장 뒤 전환, region 스트리밍, Tryout. 쿠킹한 게임에서 그림 |
| TN15f6 | Sandbox 장면과 측정 | 산맥 장면을 두 경로로 그려 화면을 비교하고, 삼각형 수, GPU 시간, 메모리, 쿠킹 시간을 잰다. 큰 지형에서 UV 한계(16.4절)를 확인한다 |
