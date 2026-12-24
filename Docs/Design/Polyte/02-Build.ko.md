# 2. 빌드

입력은 StaticMesh 쿠킹이 만든 LOD 0 렌더 결과(용접된 정점, uint32 색인, 섹션)다. 결과는 3장의 쿠킹 데이터와 대체 메시다. 빌드는 순수 함수이고 같은 입력이면 byte까지 같은 결과를 낸다(너겟 캐시 계약).

## 2.1 모듈

| 모듈 | 자리 | 맡는 일 |
|---|---|---|
| `MeshOptimizer` | `Engine/Source/ThirdParty/MeshOptimizer` | meshoptimizer 1.3(MIT) 소스. 할당은 `meshopt_setAllocator`로 엔진 할당자에 잇는다 |
| `MeshReduction` | `Engine/Source/Developer/MeshReduction` | 어댑터: 속성 보존 축소, 정점 cache·fetch 순서, cluster 나누기, cluster 묶기. Polyte를 모른다 |
| `PolyteBuild` | `Engine/Source/Developer/PolyteBuild` | cluster 계층, page 묶기, 인코딩, 대체 메시 |
| `Mesh` | 기존 | 쿠킹 데이터 타입 `StaticMeshPolyte`와 검증 |

UE는 자체 축소기(`FMeshSimplifier`)와 METIS 그래프 분할을 쓴다. Rocks는 두 일을 모두 meshoptimizer로 한다(PYD1). 이 라이브러리는 계획 13.1절과 MeshAnimationAssets 5.2절 11이 이미 어댑터 후보로 정한 것이다. 같은 어댑터가 정적 메시의 축소 LOD(`MeshReductionSettings`)와 정점 순서 최적화도 맡는다([MeshAnimationAssets 5.7절](../MeshAnimationAssets/05-StaticMesh.ko.md)).

## 2.2 축소기 규칙

`SimplifyMesh(input)`은 위치와 속성을 새 값으로 옮기는 축소다(`meshopt_simplifyWithUpdate`). 속성 가중치는 값 1의 차이를 몇 cm로 볼지이고, 오차도 cm다. 라이브러리는 둘 다 메시의 가장 긴 변에 대한 비율로 받으므로 어댑터가 바꾼다. 그래서 메시 크기가 달라도 같은 가중치가 같은 뜻이다.

- Polyte의 가중치는 UE 값을 따른다(`NB/Cluster.cpp:963–1017`): 법선 1, tangent 1/16, 색 1/16, UV는 `1 / (128 · sqrt(UV 면적 / 삼각형 수))`. UE는 삼각형 평균 넓이가 1/16이 되게 메시 크기를 바꾼 뒤 이 값을 쓴다. Rocks는 크기를 바꾸지 않고 그 배율(`4 · sqrt(넓이 / 삼각형 수)` cm)을 가중치에 곱한다. `lerpUvs`가 거짓이면 UV 가중치는 0이고 축소 뒤 가장 가까운 원래 정점의 UV를 쓴다.
- UV 거울 경계, 머티리얼 경계, 색 seam은 접지 않는다. 섹션이 다른 정점은 합치지 않으므로 머티리얼 경계는 seam이다.
- 잠근 정점은 위치와 속성이 bit까지 그대로다.
- 평면만 줄여도 오차가 정확히 0은 아니다. 삼각형 모양을 고르게 하는 항 때문에 옮긴 거리의 0.0003배쯤이 든다.

## 2.3 cluster

- 상한은 삼각형 128개, 정점 256개다(`ND`). 정점은 머티리얼과 속성이 모두 같아야 같은 정점이다.
- 잎 cluster는 `BuildClusters`가 위치 인접으로 나눈다. 최소 채움은 96개다.
- cluster 안 삼각형은 머티리얼 번호로 묶고, 같은 머티리얼 안에서 정점 재사용 순서로 놓는다. 머티리얼 범위는 cluster당 64개까지다. 넘으면 그 메시는 Polyte 없이 쿠킹하고 `PolyteTooManyMaterials` 경고를 낸다.
- cluster마다 경계 상자, 경계 구, LOD 경계 구, LOD 오차, 가장 긴 모서리 길이를 구한다.

## 2.4 계층 만들기

단계(level)마다 아래를 되풀이한다(`NB/ClusterDAG.cpp:1067–1305`).

1. **묶기.** 이웃한 cluster를 8–32개씩 묶는다. `PartitionClusters`에 목표 24를 준다(결과 상한은 목표의 4/3인 32). cluster가 32개 이하면 한 묶음이다.
2. **잠그기.** 다른 묶음과 위치를 함께 쓰는 정점을 잠근다. 한 묶음 안의 옛 cluster 경계는 풀린다. 단계마다 묶는 자리가 달라지므로 같은 경계가 계속 잠기지 않는다.
3. **줄이기.** 묶음의 삼각형을 합쳐 절반으로 줄인다. 목표는 부모 cluster 수 × 126이고, 부모 수는 `ceil(삼각형 수 / 256)`이다.
4. **다시 나누기.** 줄인 결과를 cluster로 나눈다. 부모 수를 넘으면 목표를 2씩 낮춰 원래 묶음에서 다시 줄인다. 하한은 64다.
5. **오차 이어 주기.** 부모의 LOD 오차는 자식 오차와 이번 축소 오차 중 큰 값이다. 부모의 LOD 구는 자식 LOD 구를 모두 감싼다. 두 값은 위로 갈수록 줄지 않는다. 같은 묶음에서 나온 부모는 모두 같은 구와 오차를 가진다. 이 규칙 덕분에 이웃 cluster가 서로 다른 단계를 골라도 틈이 없고 부모와 자식이 함께 그려지지 않는다.

cluster가 하나 남으면 끝난다. 줄지 않는 묶음은 순서대로 (a) 속성 seam을 넘는 축소, (b) 위상을 보지 않는 축소(잠근 정점은 유지, 오차 2배)를 시도한다. 그래도 한 단계에서 cluster 수가 하나도 줄지 않으면 남은 cluster를 모두 루트로 둔다. 루트가 여럿인 것은 올바른 데이터지만 멀리 있을 때 비용이 크므로 루트 cluster가 64개를 넘으면 `PolyteUnreducible` 경고에 메시 이름과 수를 적는다.

`shapePreservation`이 `PreserveArea`면 잃은 면적만큼 열린 경계를 바깥으로 민다(UE `PreserveSurfaceArea`). 잎사귀가 멀리서 사라지지 않게 하는 설정이다. 잠근 정점은 밀지 않는다.

`keepPercentTriangles`·`trimRelativeError`는 계층을 만든 뒤 자른다. 목표에 맞는 절단면(cut)을 찾고 그 아래 묶음을 버린다. 절단면의 cluster가 새 잎이다(`NB/NaniteBuilder.cpp:732–777`).

## 2.5 결정성

- 라이브러리 호출은 묶음마다 단일 스레드다. 묶음은 서로 다른 task가 처리하되 결과는 묶음 번호 순서로 모은다. UE처럼 끝난 순서로 모은 뒤 정렬하지 않는다.
- 부동소수 결과가 컴파일러 옵션에 따라 달라지지 않게 `MeshOptimizer`는 fast-math 없이 빌드한다.
- 공개 상수 `PolyteBuildVersion`을 너겟 키에 넣는다. 라이브러리 버전이 바뀌면 이 값도 올린다.
