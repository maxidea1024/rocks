# 3. 쿠킹 데이터

## 3.1 담는 자리

`StaticMesh`와 `SkeletalMesh`(8.4절)에 `polyte`(`MeshPolyte`, 비어 있을 수 있음)를 둔다. 거리장·카드와 같은 자리, 같은 방식이다. 에디터 패키지에서는 늘 비어 있고 쿠킹이 채운다.

| 부분 | 자리 | 내용 |
|---|---|---|
| 머리 | 반영 필드 | 위치 정밀도, 법선·tangent 비트 수, UV 채널 수, 색 유무, 섹션 수, 표마다의 개수, 계층 깊이, cluster 수와 삼각형 수(통계) |
| `tables` | 패키지 안 bulk 하나 | page·조각·묶음 표, 종속 page, 부모 cluster, 계층 노드, 노드의 본 목록, 부품의 트리와 붙임 표(3.3–3.4절, 11.4절) |
| 루트 page | 패키지 안 bulk, page마다 하나 | 늘 상주하는 page. 루트 묶음부터 넓이 우선으로 채운다 |
| 스트리밍 page | 옆 파일(sidecar) bulk, page마다 하나 | 요청할 때 읽는다 |

읽기는 두 단계로 검사한다. 로드 때 `ValidateMeshPolyte`가 수와 크기를 본다. 내용은 쓰는 쪽이 열 때 본다: 표는 `PolyteTablesView::Open`, page는 `PolytePageView::Open`이다. 둘 다 모든 번호와 구간을 확인하므로 연 뒤의 읽기는 실패하지 않는다. 맞지 않으면 `CorruptData`다.

장치가 없는 프로필(서버)에는 쿠킹하지 않는다. 대상 프로필의 `polyte`가 켬·끔이다. 필드의 기본값은 끔이고 엔진의 Windows 프로필은 켬이다(PY9d부터). 켜면 두 가지가 달라진다. Polyte를 켠 메시(`VirtualGeometrySettings::enabled`, 기본 끔)는 LOD 0이 줄인 대체 메시가 되고, StaticMesh에 쓰는 머티리얼은 모두 Polyte pass의 셰이더를 더 컴파일한다(6.2.3절). Polyte 메시가 하나도 없는 프로젝트는 자기 프로필에서 `"polyte": false`로 꺼서 셰이더 컴파일을 줄인다. D3D11만 쓰는 프로필도 켤 이유가 없다.

## 3.2 cluster 인코딩

값은 모두 고정 격자의 정수로 만든 뒤 cluster 최솟값과의 차이만 필요한 비트로 적는다. 격자가 cluster가 아니라 **메시** 단위이므로 두 cluster가 같이 쓰는 정점은 같은 값으로 풀린다. 이것이 틈이 없는 조건이다.

| 값 | 격자 | 근거 |
|---|---|---|
| 위치 | 2^-p cm. p는 `positionPrecision`이고 자동이면 `max(4, 7 − round(평균 log2(상자 반 대각선)))`(가장 자세한 cluster의 평균)이다. 한 cluster가 축마다 21비트를 넘거나 32비트 정수를 벗어나면 메시 전체의 p를 1씩 낮춘다. −20에서도 안 되면 만들지 않는다(3.6절) | `ND` 위치 정밀도 -20–43 |
| 법선 | octahedral, 축마다 `normalPrecision` 비트(자동 8) | `ND` 상한 15 |
| tangent | `explicitTangents`일 때만. 법선 둘레 각 + 부호. 없으면 셰이딩에서 UV 기울기로 만든다 | `ND` 상한 12 |
| UV | 부호·지수 5·가수 14비트의 작은 실수를 크기 순서가 유지되는 정수로 | `ND` |
| 색 | 채널마다 8비트. cluster 안에서 모두 같으면 한 번만 | `ND` |

tangent의 각은 법선에 수직인 한 축에서 잰다. 축은 법선의 `|z|`가 `|x|`보다 크면 x축, 아니면 z축과의 외적이다. 격자에는 `|x| = |z|`인 법선이 많고, float로 풀어 견주면 인코더와 셰이더가 서로 다른 축을 골라 그 정점의 tangent가 엉뚱한 쪽을 본다. 그래서 둘 다 격자의 정수로 견준다(PYD69, C++ `PolyteTangentFrameOf`, 셰이더 `PolyteSwapsTangentAxes`). 이 규칙이 `PolyteBuildVersion` 4다.

색인은 삼각형마다 18비트다: 가장 작은 번호 8비트와 두 차이 5비트씩. 정점은 처음 쓰는 순서로 번호를 다시 매기고, 삼각형은 그때까지 쓴 가장 큰 번호에서 32칸 창 안의 정점만 쓴다. 정점 셰이더가 정점을 32칸 고리에 두고 다시 쓸 수 있는 조건이다. 창을 벗어난 정점은 복제한다. 인코더는 복제가 적은 삼각형 순서를 고른다. 복제 때문에 정점이 256개를 넘으면 cluster를 둘로 나눈다. UE의 strip 인코딩(삼각형당 약 5비트 + 표)보다 크다(PYD6).

cluster 머리는 uint4 일곱(112 byte)이다: 개수·비트 수·offset, 위치 최솟값, LOD 구, 상자, LOD 오차와 모서리 길이(half 2개), 섹션 구간, 플래그, 묶음 번호, 삼각형 묶음(13.4.1절). half로 적는 오차는 올림이다(작게 적으면 거친 cluster를 너무 일찍 고른다). 정확한 비트 배치는 `Engine/Shaders/Shared/PolyteLayout.h` 하나가 정하고 C++ 인코더·디코더와 셰이더가 함께 쓴다. 디코더가 C++에도 있으므로 GPU 없이 왕복을 시험한다.

섹션 구간이 3개 이하이고 섹션 번호가 1023 이하이면 머리에 바로 적고, 아니면 page 안 표를 가리킨다. cluster는 머티리얼이 아니라 섹션 번호를 가진다. 섹션 상태와 머티리얼은 실행할 때 표에서 찾는다(6.3절).

시험 메시로 잰 크기는 가장 자세한 단계의 삼각형 하나에 16–19 byte(계층 전체 포함, UV 하나, tangent 없음)이고 page는 98%쯤 찬다. 서로 떨어진 카드 묶음은 38 byte다.

## 3.3 page

- 루트 page 32 KiB, 스트리밍 page 128 KiB다. 단위는 GPU에 올라간 크기다. 빈 끝은 저장하지 않는다.
- 한 묶음의 cluster는 한 page나 이어진 page들에 놓는다. 나뉜 조각은 묶음마다 32개 이하다.
- 가까운 묶음끼리 같은 page에 놓는다. 순서는 뿌리 묶음, 그다음 거친 단계부터, 한 단계 안에서는 Morton 순서다.
- 뿌리 묶음은 대신 그릴 부모가 없으므로 모두 루트 page에 둔다. 그래서 루트 page 수는 `targetMinimumResidencyInKb`가 정한 수보다 많을 수 있다.
- page 표는 page마다 cluster 수, 든 조각의 구간, 종속 page의 구간이다. 어떤 묶음을 그리려면 그 묶음의 부모가 든 묶음이 통째로 먼저 있어야 한다(UE와 같다). 부모의 page만 기다리면, 부모의 묶음이 두 page에 걸쳐 있을 때 뒤 page가 늦거나 실패한 동안 그 위의 거친 cluster와 겹쳐 그려진다. 거친 단계를 먼저 놓으므로 종속은 늘 앞 번호다. 루트 page는 적지 않는다.
- 조각 표는 조각마다 묶음, page, page 안 cluster 구간, 계층의 잎 칸이다. page 하나가 올라오면 채울 칸을 바로 안다.
- 묶음 표는 묶음마다 조각의 구간과 부모 cluster의 자리(`page << 12 | page 안 번호`)다. 조각이 모두 올라오면 부모의 "지금은 잎" 표시를 지운다(4.4절). 조립 메시의 묶음은 붙임으로 가는 문의 자리도 적는다(11.4.3절).
- 디스크 형식과 GPU 형식이 같다. UE는 디스크에서 더 줄인 형식을 GPU가 풀어 쓰지만(`NS/NaniteTranscode.usf`), Rocks는 일반 압축만 한다(PYD7).

## 3.4 계층 노드

노드 하나가 자식 4칸을 가진다. 칸마다 다음을 적는다.

- LOD 구, 경계 상자 중심과 반크기
- 아래 cluster의 최소 LOD 오차, 최대 부모 LOD 오차(half 2개, 둘 다 cluster 머리와 같은 올림). 더 자세한 것이 없는 cluster는 최소 오차에 0으로 센다. 오차와 관계없이 그리기 때문이다
- 내부 노드면 자식 노드 번호, 잎이면 cluster 시작과 수, page 범위
- 잎의 cluster 시작은 page가 올라올 때 CPU가 채운다. 비어 있으면 "아직 없음"이다
- 스킨 메시면 아래 cluster가 쓰는 본의 목록(8.3절)

트리는 단계마다 따로 만든 뒤 단계 트리들을 한 루트 아래에 묶는다(`NB/Encode/NaniteEncodeHierarchy.cpp`). 단계마다 따로 만들어야 오차 범위가 좁아 일찍 끊긴다. 노드 수는 메시마다 65536개 이하다.

## 3.5 대체 메시

보통 메시 경로가 그리는 메시다(1.3절). `fallbackTarget`에 따라 만든다.

| 값 | 동작 |
|---|---|
| `Auto` | 상대 오차 1(UE 기본) |
| `PercentTriangles` | `fallbackPercentTriangles`. 1이면 줄이지 않는다 |
| `RelativeError` | `fallbackRelativeError`. 0이면 줄이지 않는다 |

상대 오차의 기준 길이는 `sqrt(min(2 · 표면적, 상자 겉넓이)) / 100`이다. 하한은 삼각형 64개다. 계층에서 목표에 맞는 절단면을 꺼낸 뒤 마지막으로 한 번 더 줄인다. 삼각형 수가 목표이면 4096개쯤 많게 꺼낸다. 오차가 목표이면 여유가 거의 없다(UE와 같다) (`NB/NaniteBuilder.cpp:407–460`). 줄이지 않는 설정이면 LOD 0은 원본 그대로다.

- 마지막으로 줄일 때는 떨어진 작은 조각부터 없앤다. 조각은 크기의 한도를 키워 가며 없애므로, 잎사귀 카드처럼 크기가 비슷한 조각이 많으면 한 번에 거의 모두 없어진다. 그래서 목표의 절반보다 적게 남으면 조각을 없애지 않고 접기만 다시 한다(PYD92). 접기는 카드도 하나씩 없애므로 목표에서 멈춘다. UE의 축소기는 처음부터 접기만 쓰고, 비면 가장 큰 삼각형 하나를 되살린다(MeshSimplifier/Private/MeshSimplify.cpp 996–1126). 크기가 같은 카드는 메시 전체에서 고르게 남는다(2.2절, PYD93). 남은 한계: `PreserveArea`는 묶음마다 카드를 조금씩 다르게 넓힌다. 대체 메시를 계층의 절단면보다 훨씬 적게 줄이면 더 넓어진 카드가 많은 묶음 쪽에 몰려 남을 수 있다(UE와 같다). 화면에 그리는 계층은 이 설정에서도 고르다.
- 대체 메시는 비지 않게 한다. 가장 큰 조각은 남긴다(축소기의 `keepLargestPart`, [MeshAnimationAssets](../MeshAnimationAssets/05-StaticMesh.ko.md) 5.7.1절 4). 이때는 목표보다 많이 남을 수 있다. 그래도 비면 원본을 LOD 0으로 쓰고 `PolyteFallbackLimited`를 값 0으로 경고한다.
- 섹션의 수와 차례는 원본과 같다. 삼각형이 모두 없어진 섹션은 0개로 남는다. 그래서 섹션 번호를 쓰는 설정과 6.3절의 상태가 두 표현에서 같다.
- tangent를 저장하지 않는 메시는 줄인 뒤 MikkTSpace로 다시 구한다. 꼭짓점마다 다르면 정점을 나눈다. UE는 나누지 않는다. 그러면 UV가 거울처럼 접히는 경계에서 한쪽 tangent가 틀린다(이름 있는 차이).
- `shapePreservation`이 `PreserveArea`나 `Voxelize`이면 열린 테두리를 넓혀 넓이를 지킨다(2.4절과 같은 규칙).
- 대체 메시가 원본에서 벗어난 크기(cm)를 `MeshPolyte::fallbackError`에 적는다. 줄이지 않았으면 0이다. 가속 구조는 대체 메시로 만들므로, 광선을 쓰는 기능은 그린 cluster의 오차와 이 값을 더해 두 표면의 차이를 안다(RayScene 7.3.1절).

결과는 LOD 0 자리에 들어간다. LOD 1부터와 화면 크기, 상자는 그대로다. 원본이 필요한 소비자는 원래 LOD 0에서 만든다: 거리장(37.5a절), 카드(37.5e절), 정밀 충돌, Ignis 굽기(PYD9·PYD12). 개발 구성은 쿠킹한 충돌 형상의 형식이 맞지 않으면 렌더 LOD로 다시 만든다. Polyte 메시의 충돌 LOD가 0이면 그렇게 하지 않는다. 줄인 메시로 바뀌기 때문이다. 쿠킹한 정밀 충돌이 없는 Polyte 메시는 Warning을 남기고 대체 메시를 쓴다.

`generateFallback`이 `PlatformDefault`이고 대상 프로필이 Polyte 전용이라고 해도 Rocks는 대체 메시를 늘 만든다(PYD8).

## 3.6 쿠킹 단계와 너겟

정적 메시 쿠킹의 4b단계다. 거리장·카드 다음, 화면 크기 앞이다. 프로필의 `polyte`와 메시의 `virtualGeometry.enabled`가 모두 참일 때만 한다. 굽는 변위가 있는 메시는 프로필과 상관없이 한다(9.8.4절).

1. LOD 0 빌드 결과(정점 순서를 바꾸기 전)를 입력으로 받는다. LOD 그룹의 플랫폼 보정은 이 메시의 LOD 0에 적용하지 않는다([MeshAnimationAssets](../MeshAnimationAssets/05-StaticMesh.ko.md) 5.8.3절 7). LOD 너겟이 적중해 빌드 결과가 없고 Polyte 너겟이 미적중이면 LOD 0만 다시 빌드한다.
2. 계층을 만들고, `keepPercentTriangles`·`trimRelativeError`가 정하면 자르고, 인코딩하고, 대체 메시를 만든다.
3. 대체 메시는 LOD 0과 같은 정점 순서·패킹 단계를 지난다.

너겟은 메시 렌더 데이터와 따로 둔다: bucket `polyte`. 값은 머리, 표, 모든 page, 대체 메시(있을 때)다. 적중한 값도 로드 검증과 `Open` 둘을 모두 지나야 쓴다. page마다의 cluster 수, 계층 깊이, cluster 수는 표와 머리를 서로 견준다. 키는 LOD 0의 입력(원본 정체성, 빌드 설정, 섹션 정보, 슬롯 이름, 빌드 규칙의 버전들), 색 형식, 결과를 바꾸는 `VirtualGeometrySettings` 값, `PolyteBuildVersion`, page 배치 버전이다. 머티리얼 교체로는 다시 빌드하지 않는다. 같은 버전들은 패키지 키(`WriteSettingsKey`)에도 들어가므로 버전만 올려도 이미 쿠킹한 패키지를 다시 만든다.

만들 수 없는 메시는 오류가 아니다. 경고를 내고 보통 메시로 쿠킹한다.

| 경고 | 경우 |
|---|---|
| `PolyteTooManyMaterials` | 한 cluster에 섹션이 64개를 넘는다 |
| `PolyteTooLarge` | page나 노드가 65536개를 넘거나(0), 위치를 격자에 담을 수 없거나(1), 조립 메시의 노드가 지나치게 깊다(2) |
| `PolyteUnreducible` | 가장 거친 단계에 cluster가 64개보다 많이 남았다. 만들기는 한다. 떨어진 조각이 많아 멀리서도 비싸다 |
| `PolyteAssemblyPart` | 조립 메시의 붙임이 거친 단계로 합쳐지지 않아 멀리서도 부품마다 그린다(값은 부품 번호). 값이 0xFFFFFFFF면 아주 작은 부품이 지나치게 많다(11.3절). 만들기는 한다 |
| `PolyteFallbackLimited` | 대체 메시를 설정대로 만들지 못했다. 조립 메시를 설정보다 더 줄였거나(값은 남긴 비율 %, 11.3.4절), 삼각형이 모두 없어져 원본을 쓴다(값 0, 3.5절) |
| `PolyteDisplacement` | 빌드할 때 굽는 변위(9.8절)의 경고다. setting 0은 `trimRelativeError`가 0이라 밀지 않음, 1은 높이 텍스처의 sRGB가 켜져 있음, 2는 삼각형이 한도에 이르러 목표 오차 전에 멈춤, 3은 Polyte를 만들 수 없어 밀지 못함 |

`shapePreservation`이 `Voxelize`이면 거친 단계를 voxel로 만든다. 설정과 키, 실패하는 값은 [10.5절](10-Voxel.ko.md)이다.
