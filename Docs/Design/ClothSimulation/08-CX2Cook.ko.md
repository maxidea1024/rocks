# 천 시뮬레이션 — 8. CX2 세부: 쿠킹 계산

[목차](README.ko.md)

## 8. CX2 세부 — 쿠킹 계산

### 8.1 범위와 나눔

- **CX2a.** 계산 함수: weight map 밀어 넣기, bone 정규화, 본 번호, 기준 본, tether, 자기 충돌 정점, 고정 정점 수, 메시 대 메시 매핑(렌더 매핑과 LOD 전환이 같은 함수). `MeshTools/Clothing/`(Public `MeshTools/Clothing/*.h`)에 둔다. 순수 함수이고 할당기는 인자로 받는다(MeshTools 내부 함수 — 쓰는 쪽 API가 아니다). 8.2–8.8절.
- **CX2b.** 처리기 통합: 쿠킹된 천 값 만들기, 섹션 바인딩 → `clothSections`·매핑 stream 패킹, 패키지에 쓰고 되돌리기, 너겟 키·part·적중 판정·verify, 경고. 8.9–8.11절.
- 계산은 모두 UE 원본과 같은 식·같은 순서·같은 정밀도다(float 자리는 float, double 자리는 double). 2.6절의 "결정적 double 계산 후 float로 굽는다"는 이 규칙으로 바꾼다. UE도 단일 스레드 결과와 병렬 결과가 같은 함수들이라(입력 순서로만 정해짐) 결정성(CXD10)과 맞는다.
- 초월 함수(`Acos`·`Cos`·`Pow`·정렬 깊이의 `Loge`)는 DeterministicMath를 쓴다(플랫폼 사이 같은 byte — UE CRT 값과는 마지막 비트가 다를 수 있다). `Sqrt`는 IEEE 정확 반올림이라 그대로다.
- UE 정렬·heap은 `Algo::IntroSort`(8개 이하 선택 정렬 — 처음 나온 최댓값을 끝으로 보내 같은 키의 순서가 뒤집힌다, 9개 이상 가운데 pivot quicksort, 깊이 한도 (uint32)(ln n × 2)를 넘으면 heap sort — 모두 안정 아님 — `Core/Public/Algo/IntroSort.h:55–140`)와 `Algo/Impl/BinaryHeap.h`를 줄 단위로 옮긴 헤더(`Cloth/ClothUeAlgo.h` — 처음엔 MeshTools 내부, 11.5.1절에서 Cloth 공개 헤더로 옮김)로 한다. 같은 키 원소의 순서까지 UE와 같아야 하기 때문이다(리뷰 반영 — 개정 9).
- UE 경로 약어는 1.5절이다(`CRC` = `Engine/Source/Runtime/ClothingSystemRuntimeCommon`, `CC` = ChaosCloth 플러그인). Core 수학은 `Core/`(`Engine/Source/Runtime/Core`)로 줄인다.

### 8.2 2장 정정

- **`fixedVertexCount`(2.3절 표).** UE `NumFixedVerts`는 `CalculateInverseMasses`에서만 센다(`CRC/Private/ClothPhysicalMeshData.cpp:174–190`). 문턱은 `< SMALL_NUMBER`(1e-8)이고 MaxDistance map이 없거나 비면 0이다. 0.1 이하라고 쓴 2.3절은 틀렸다. 쓰는 곳은 편집기 통계(`ClothingAsset.cpp:1000–1001`)뿐이다. Rocks 쿠킹은 이 식으로 다시 센다(UE는 Chaos가 `CalculateInverseMasses`를 부르지 않아 낡은 값이 남는다).
- **bone 정규화(2.8·2.9절).** UE `CalculateNumInfluences`(`ClothPhysicalMeshData.cpp:214–236`)의 번호 검사 `BoneIndices[i] == INDEX_NONE`은 uint16과 −1 비교라 늘 거짓이다. 실제 규칙은 "처음 가중치 0인 칸 앞까지"다. Rocks도 가중치만 본다.
- **없는 map의 뜻.** 2.3절 "없음 = 값 0"은 설정 가중 값(`ClothWeightedValue`)의 규칙이다. MaxDistance·TetherEndsMask가 없을 때 쿠킹 계산은 UE 빈 map과 같게 동작한다: tether 없음, 자기 충돌은 모든 정점이 후보, 매핑 비율 칸은 0이다(8.4–8.7절).

### 8.3 weight map·bone·본 번호·기준 본·고정 정점 수

천 LOD마다, 원본 값(편집기 칸)에서 계산한다.

1. **weight map 밀어 넣기**(`PushClothWeightMaps`, UE `FClothLODDataCommon::PushWeightsToMesh` — `CRC/Private/ClothLODData.cpp:70–81`). `ClothingLod::weightMaps`를 순서대로 보고 켜진 map만 대상별로 넣는다(같은 대상이면 뒤 것이 이긴다). 대상 `None`인 켜진 map은 건너뛴다(UE는 None 칸에 넣지만 아무도 읽지 않는다). 켜진 map의 값 수 ≠ 정점 수면 쿠킹 오류 `InvalidSetting`(detail = 천 번호 — UE는 검사하지 않고 sim이 범위 밖을 읽는다). 결과는 대상 오름차순이다(2.3절).
2. **bone 정규화**(`NormalizeClothBoneData`). 정점마다 `influenceCount` 안에서 처음 가중치 0인 칸 앞까지로 수를 줄이고, 그 뒤 칸을 (0xFFFF, 0)으로 쓴다.
3. **본 번호**(`ResolveClothUsedBones`, UE `RefreshBoneMapping` — `ClothingAsset.cpp:1009–1029`). `usedBoneNames`마다 메시 본에서 이름을 찾는다. 없으면 UE처럼 본 0(루트)을 쓰고 Warning `ClothBoneMissing`(detail = 천 번호)을 낸다.
4. **기준 본**(`ClothReferenceBone`, UE `CalculateReferenceBoneIndex` — `ClothingAsset.cpp:1031–1135`).
   - 가중 본: 모든 LOD의 정점마다 12칸을 앞에서부터 보고 가중치 > 1e-8(`SMALL_NUMBER`)인 동안 `usedBoneIndices[boneIndices[칸]]`(칸에 든 번호로 찾는다 — `ClothingAsset.cpp:1055–1057`)를 처음 나온 순서로 모은다(유일).
   - 가중 본이 없으면 0이다.
   - 가중 본마다 루트까지 경로를 만든다(자기 → 부모 … 본 0 또는 부모 없음에서 멈춤 — 본 0이 아닌 루트면 경로 끝에 −1이 들어간다, UE 그대로). 경로를 뒤집는다.
   - 첫 경로를 앞에서부터 보며, 그 본이 다른 모든 경로에 있으면 기준 본으로 두고 아니면 멈춘다.
5. **고정 정점 수**(8.2절): MaxDistance map 값 < 1e-8인 정점 수.

### 8.4 tether(`BuildClothTethers` — UE `FClothTetherData`, `CRC/Private/ClothTetherData.cpp`)

**만들지 여부**(UE `InvalidateFlaggedCachedData` — `ClothingAsset.cpp:1594–1612`, `CC/Public/ChaosCloth/ChaosClothConfig.h:81·87`):

- `tetherStiffness.low > 0` 또는 `high > 0`일 때만 만든다. 아니면 두 tether 모두 비운다.
- `useGeodesicDistance`면 geodesic, 아니면 Euclidean 한쪽만 만든다.
- map 고르기(UE `CalculateTethers` — `ClothPhysicalMeshData.cpp:238–274`): TetherEndsMask가 있으면 그것을, 없고 MaxDistance가 있으면 그것을 쓴다. UE는 TetherEndsMask를 MaxDistance 자리에 넣는 4인자 함수를 부른다 — 고정 판정도 그 map으로 한다.
- 둘 다 없거나 고른 map의 값 수 ≠ 정점 수면 tether가 없다(`:64–68`).
- 위치에 유한하지 않은 성분이 있으면 `InvalidArgument`다. UE는 거리가 모두 FLT_MAX 이상이면 `check`로 멈춘다(`:449`) — Rocks는 입구에서 거부한다(리뷰 반영).

**입력 정리**(`:207–252`). 문턱 τ = 0.1(`KinematicDistanceThreshold` — `ClothTetherData.h`).

- 이웃: 삼각형 (i0, i1, i2)를 차례로 보며 i0에 (i1, i2), i1에 (i0, i2), i2에 (i0, i1)을 처음 나온 순서로 더한다(중복 없음).
- 노드: index에서 처음 나온 순서의 정점이다. index에 없는 정점은 tether에 들지 않는다.
- 노드를 그 순서로 나눈다. 값 < τ면 고정(kinematic)이고 tether 끝 후보다. 아니면 동적이고 tether를 받는다.
- 고정 끝이 없으면 tether가 없다.

**고정 섬**(`ComputeKinematicNodeIslands` — `:336–419`). 고정 노드를 순서대로 본다.

- 이웃 순서대로 이미 섬이 있는 이웃을 찾는다. 첫 이웃의 섬에 들고, 다른 섬의 이웃을 더 만나면 그 섬을 지금 섬 끝에 붙이고 비운다. 빈 섬 번호는 재사용 목록 끝에 넣는다(이미 있으면 넣지 않는다).
- 이웃 섬이 없으면 재사용 목록 끝 번호를 꺼내고, 목록이 비었으면 새 번호를 만든다.
- 지금 고정 노드는 합치기가 끝난 뒤 그 섬 끝에 붙는다.
- 끝에 빈 섬을 "끝 원소로 바꿔 지우기"(`RemoveAtSwap`)로 앞에서부터 지운다.

**Euclidean**(`:421–475`). 동적 노드마다 다음을 한다.

- 섬마다 거리² 최소 고정 노드를 고른다. 거리²는 float 차의 `SizeSquared`이고, 엄격히 작을 때만 바꾸므로 같으면 섬 안 앞 노드다.
- (float sqrt 거리, 노드) 목록을 섬 순서로 만든다.
- 목록이 4(`MaxNumAttachments`)보다 길 때만 (거리, 노드) 사전순으로 정렬해 앞 4개를 남긴다. 4 이하면 섬 순서 그대로다.

**geodesic**(`:477–664`).

- 씨앗: 섬마다 섬 안 순서대로, 이웃 가운데 고정이 아닌 것이 있는 고정 노드다. 모든 씨앗은 섬 순서로 이어 붙인다.
- 씨앗마다 거리 표(동적 노드 → float 최댓값)를 만든다. UE의 우선순위 큐를 그대로 돈다.
  - 큐는 노드 번호의 이진 heap이다. 비교는 그때그때의 거리 표를 읽는다("표 값이 작다" — push 때 값이 아니다, `:546–549`). (거리, 노드) 쌍을 넣는 구현은 결과가 다르다.
    - push: 끝에 붙이고 위로 올린다. 부모 (i−1)/2보다 작으면 바꾼다.
    - pop: 맨 앞을 꺼내고, 끝 원소를 맨 앞에 옮겨 아래로 내린다. 두 자식 가운데 왼쪽이 오른쪽보다 작으면 왼쪽, 아니면 오른쪽을 고르고(오른쪽 자식이 없으면 왼쪽), 그 자식이 지금 원소보다 작지 않으면 멈춘다(`Core/Public/Algo/Impl/BinaryHeap.h` `HeapSiftDown`, `Containers/Array.h:3984` `HeapPop`).
  - 씨앗을 방문 표시하고 push한다. pop한 노드의 거리 d(씨앗이면 0)에서 이웃마다 다음을 한다.
    - 고정 이웃은 건너뛴다.
    - 새 거리 = d + |Pᵢ − Pₚ|(float)다. 표 값보다 작을 때만 표를 고치고, 그 안에서 이웃이 아직 방문 전이면 방문 표시하고 push한다(`:586–599`).
  - 큐에 든 노드의 값이 나중에 줄어도 heap을 다시 맞추지 않는다. 한 번 방문한 노드는 다시 넣지 않는다. 이 동작도 UE 그대로 옮긴다(CXD18).
- 동적 노드마다 다음을 한다.
  - 섬마다 씨앗 가운데 거리 최소인 것을 고른다(엄격히 작을 때 — 닿지 못한 노드는 거리가 float 최댓값이라 고르지 않는다).
  - 거리만 비교하는 UE `Sort`(`IntroSort` — 안정 아님, 8.1절)로 정렬한다(`:645–648`). 같은 거리의 순서도 UE 그대로다.
  - 앞 4개를 남긴다.

**묶음**(`UpdateCounts`·`GetBatchedTetherData` — `:314–334`·`:666–682`). tether는 (고정, 동적, 거리)다. 동적 노드마다 위 순서의 칸 0–3에 tether를 둔다. 묶음 s는 칸 s가 있는 동적 노드의 tether를 노드 순서로 모은 것이다. 묶음은 비지 않는다(칸 s가 있는 노드가 최소 하나). 결과는 `ClothTethers`의 평평한 목록과 `batchStarts`다.

### 8.5 자기 충돌 정점(`BuildClothSelfCollisionVertices`)

UE `BuildSelfCollisionData`(`ClothPhysicalMeshData.cpp:96–148`)와 같다.

- **만들지 여부.** `useSelfCollisionSpheres`이고 r = `selfCollisionSphereRadius` × `selfCollisionSphereRadiusCullMultiplier` > 0일 때만 만든다(UE `NeedsSelfCollisionData`·`GetSelfCollisionRadius` — `ChaosClothConfig.h:75·84`). 아니면 빈 목록이다. UE는 모든 설정의 최댓값을 쓰지만 Rocks는 천마다 설정이 하나다.
- **후보.** MaxDistance map이 있고 값 ≤ 0.1(`IsBelowThreshold` — `PointWeightMap.h:152–153`)인 정점은 빠진다. map이 없으면 모든 정점이 후보다.
- **고르기.** 정점을 번호 순서로 본다. 남은 후보를 결과에 넣고, 뒤 후보 가운데 거리² < 4r²인 것을 지운다.
  - 거리²는 double 차의 제곱합을 float로 바꾼 값이다.
  - 4r²는 float로 계산한다.
- **결과.** 번호 오름차순이다.

### 8.6 메시 대 메시 매핑(`GenerateClothMeshToMeshMappings`)

UE `ClothingMeshUtils::GenerateMeshToMeshVertData`(`CRC/Private/Utils/ClothingMeshUtils.cpp:678–826`)와 같다.

**입력**

- 대상 메시: 위치·법선·tangent(없을 수 있음)·삼각형.
- 원천 메시: 위치·삼각형. 원천 법선은 쓰지 않고 평균 법선을 계산한다.
- MaxDistance 값(없을 수 있음), `smoothTransition`, `useMultipleInfluences`, kernel 반경.

**원천 index가 비었거나 대상 위치가 비면** 빈 결과다(`:692–695`). 대상 삼각형이 없어도 계산은 진행된다(최대 변 길이가 모두 0).

**입력 검증.** 대상 위치·법선·tangent와 원천 위치에 유한하지 않은 성분이 있으면 `InvalidArgument`다. UE는 최근접 삼각형을 못 찾으면 `check`로 멈춘다(`:296·784`) — Rocks는 입구에서 거부한다(리뷰 반영).

**준비**

- **평균 법선**(`ComputeAveragedNormals` — `:178–209`).
  - 삼각형마다 (P2 − P0) × (P1 − P0)을 정규화해 세 정점에 더한다. 정규화에 실패한 퇴화 삼각형은 건너뛴다. float `Normalize`는 길이² > 1e-8일 때다.
  - 정점마다 정규화하고, 실패하면 (1, 0, 0)이다.
- **대상 tangent가 없으면** 법선의 `FindBestAxisVectors` 첫 축이다(`Core/Public/Math/Vector.h:2278–`).
  - |z|가 |x|와 |y| 둘보다 크면 (1, 0, 0), 아니면 (0, 0, 1)이다.
  - 거기서 법선 방향을 빼고 `GetSafeNormal`한다.
- **대상 정점별 최대 변 길이**(`GetMaxEdgeLengths` — `:147–176`). UE BVH 후보 상자에만 쓰이므로 영향 하나를 전수로 찾는 Rocks는 계산하지 않는다(대상 삼각형은 범위 검증만 한다).

**가장 가까운 삼각형**(`GetBestTriangleBaseIndex` — `:293–327`)

- 모든 원천 삼각형을 번호 오름차순으로 본다.
- `ClosestPointOnTriangleToPoint`(double — `Core/Private/Math/UnrealMath.cpp:2183`)까지 거리²가 엄격히 작을 때 바꾼다.
- UE는 삼각형이 100개를 넘으면 BVH 후보(`FindCandidateTriangles` — `:93–145`, 처음 상자 반 크기는 그 정점의 최대 변 길이 — `:783`·FixZero `:637`)만 본다. 후보 상자를 가장 가까운 후보 거리만큼 늘리므로 전역 최근접은 늘 후보 안에 들어 결과는 전수와 같다. 같은 거리일 때의 순서만 다를 수 있다(CXD16).
- 이 동률은 드물지 않다. UE sim 메시는 렌더 정점을 용접해 만들므로, 렌더 정점이 sim 정점 자리에 있으면 이웃 삼각형 4–6개가 거리 0으로 같다. 위치는 같게 복원되지만 고른 삼각형(번호·법선·tangent 칸)은 UE와 다를 수 있다. 그래서 UE 대조(8.8절)는 원천 삼각형이 100개를 넘으면 이 칸의 번호를 비교하지 않고 복원 결과를 비교한다(리뷰 반영).
- 탐색은 결과를 바꾸지 않는 공간 격자로 한다(CX2c — 8.12절).

**영향 하나**(`SingleSkinningDataForVertex` — `:440–486`)

- 삼각형 (A, B, C), 평균 법선 (NA, NB, NC)를 쓴다.
- |(B − A) × (C − A)|² < 1e-8(float)이면 퇴화다. 그 정점의 매핑은 모든 칸 0으로 남고 Warning `ClothMappingDegenerate`(detail = 천 번호, 한 번)를 낸다. UE도 0 칸을 남기고 알림만 띄운다(CXD15). 0 칸은 번호 (0, 0, 0)·무게중심 (0, 0, 0)이라 셰이더가 (0, 0, 1)로 읽어 정점이 sim 정점 0에 붙는다 — 로그 문구에 이 결과를 적는다(UE와 같은 한계). 단 sim 정점 0이 고정(MaxDistance ≤ 0.1)이면 세 번호가 모두 고정이라 비율 칸이 0xFFFF(skin만 — `:765·821`)이고, 정점은 sim이 아니라 skin 위치를 쓴다.
- 위치·위치 + 법선·위치 + tangent를 `GetPointBaryAndDistWithNormals`(아래)로 바꾼다.
- 번호 셋은 삼각형 정점, 넷째는 0, `weight` 1이다.

**영향 다섯**(`MultipleSkinningDataForVertex` — `:489–579`, `NUM_INFLUENCES_PER_VERTEX` 5)

- 가까운 삼각형 다섯(`GetNBestTrianglesBaseIndices` — `:334–421`)을 고른다. 거리는 float `DistanceToTriangle`이다.
  - 원천 삼각형이 5개 미만이면 모든 삼각형을 번호 순서로 쓴다. 나머지 칸은 번호 없음이다.
  - 아니면 처음 5개로 최대 heap을 만든다(`Algo::Heapify` — 위 heap 규칙에서 비교만 "거리가 크다").
  - 나머지를 차례로 보며, 맨 앞보다 엄격히 가까우면 맨 앞을 바꾸고 다시 heapify한다.
  - 결과 칸 순서는 heap 배치 그대로다.
- **후보(삼각형 > 100).** UE BVH 후보의 원소는 다음과 같다.
  - 정점을 중심으로 한 상자(반 크기 1e-4 — `KINDA_SMALL_NUMBER`)와 AABB가 겹치는 삼각형을 찾는다.
  - 그런 삼각형이 있으면, 그중 가장 가까운 거리만큼 상자를 더 늘려 겹치는 삼각형 전부가 후보다.
  - 없으면 후보가 없다.
  - 후보가 5개 미만이면 모든 삼각형을 쓴다.
  - 겹침 판정은 Chaos 그대로다: AABB는 double(float 꼭짓점에서), 경계를 포함한다(한 축이라도 "넘을 때"만 배제 — `C/Public/Chaos/AABBTree.h:351`). 상자를 늘리는 거리 d는 float `DistanceToTriangle`이고, 늘린 상자 반 크기는 1e-4 + d다(`Thicken`이 앞 상자를 다시 키운다).
  - 이 후보는 전역 다섯 근처를 다 담지 못할 수 있다(둘째–다섯째가 상자 밖) — Rocks는 전수가 아니라 이 후보 규칙을 그대로 재현한다.
  - Rocks는 후보 원소를 번호 오름차순으로 둔다. UE BVH의 반환 순서와 달라 heap 배치(칸 순서)가 다를 수 있고, 다섯째 자리에 같은 거리가 있으면 남는 삼각형도 다를 수 있다(CXD16).
- 칸마다 다음을 한다.
  - 번호 없음이면 `weight` 0, 넷째 0xFFFF다. 나머지는 UE 기본 생성 값을 따른다: 세 `Vec4`는 (0, 0, 0, 1)(`Core/Public/Math/Vector4.h:144`), 앞 세 번호는 UE가 초기화하지 않으므로 Rocks는 0으로 정한다(UE 대조에서 이 세 번호는 비교하지 않는다).
  - 퇴화 삼각형이면 쿠킹 오류다(CXD15). UE는 매핑 전체를 비운다.
  - 아니면 영향 하나와 같은 칸을 채우고, `weight` = Kernel(거리, 반경)이다. Kernel은 `:427–437`이다: 반경 0이면 0, R = clamp(거리/반경, 0, 1), (1 − R²)³ — float.
- 합 > 0이면 정규화한다.
- **0 가중 고치기**(`FixZeroWeightVertices` — `:581–674`).
  - 정점마다 넷째 < 0xFFFF인 칸의 `weight` 합 < 1e-4이면 다음을 한다.
    - 칸 0을 영향 하나 식으로 다시 채운다. 넷째 칸 값은 그대로 두고, 퇴화면 칸 0은 그대로 두고 Warning을 낸다.
    - 칸 1–4는 넷째 0xFFFF·`weight` 0으로 쓴다.

**비율 칸**(`ComputeVertexContributions` — `:1150–1201`)

- MaxDistance 값이 있으면 칸마다 세 번호의 고정 여부(값 ≤ 0.1, 번호가 범위 안)를 본다.
  - 셋 다 고정이거나 (다섯 영향이고 `weight` 0)이면 0xFFFF다.
  - 셋 다 동적이거나 `smoothTransition`이 아니면 0이다.
  - 아니면 (고정인 칸의 위치 무게중심 합)을 [0, 1]로 잘라 × 0xFFFF를 uint16으로 자른 값이다(float).
- MaxDistance가 없으면 모든 칸이 0이다. 다섯 영향의 번호 없음 칸도 0으로 덮인다(UE 그대로).

**`GetPointBaryAndDistWithNormals`**(`:1035–1148`)

- 법선을 뒤집어(−N) 쓴다.
- `CoplanarityParam`(`:968–1033`)으로 점이 {A + wNA, B + wNB, C + wNC} 평면에 놓이는 w 후보를 구한다.
  - 삼중곱 계수는 double이다.
  - 상수항이 거의 0(1e-8)이면 평면 거리 하나다.
  - 아니면 극값 가운데 함수값이 계수 합의 0.1배 안인 것과 실근(`CubicSolve`·`QuadraticSolve`·`CubicRoots` Viète — `:839–964`)을 모아 |w| 오름차순으로 정렬한다.
- w 후보를 차례로 본다.
  - |w| > 3 × (삼각형까지 거리)면 버린다.
  - 늘린 삼각형이 퇴화(double 면적² ≤ 1e-8)면 버린다.
  - `ComputeBaryCentric2D`(`UnrealMath.cpp:2283`)로 무게중심을 구한다. 세 값이 모두 [0, 1]이면 그것을 쓰고 끝낸다.
  - 아니면 (0.5, 0.5, 0.5)에서의 거리²가 가장 작은 것을 고른다.
- 해가 없거나 다시 투영한 점이 원래 점에서 1e-4보다 멀면 `GetPointBaryAndDist`(`:829–835` — 평면 투영 무게중심과 평면 거리)를 쓴다.
- 결과 (무게중심 xyz, w)를 float로 쓴다.

정밀도와 연산 순서는 UE 소스를 줄 단위로 옮긴다. `FPlane4f(A, B, C)`, `PointPlaneProject`, `PlaneDot`, `ClosestPointOnTriangleToPoint`, `ComputeBaryCentric2D`, `FMath::Acos`(값을 [−1, 1]로 자름)도 UE 식 그대로 MeshTools 내부 함수로 옮긴다. Core 수학에 같은 함수가 있어도 식이 같을 때만 쓴다.

### 8.7 렌더 매핑과 LOD 전환 입력

- **렌더 매핑**(UE `BindToSkeletalMesh` — `ClothingAsset.cpp:614–654`).
  - 대상은 바인딩된 빌드 섹션의 렌더 정점 [`minVertex`, `maxVertex`]다(CX1c가 연속·전용을 보장). 위치·법선·tangent는 빌드 결과 값이다(UE `SoftVertices`의 `Position`·`TangentZ`·`TangentX`).
  - 삼각형은 그 섹션 index − `minVertex`다.
  - 원천은 바인딩 천 LOD의 sim 위치·삼각형이다.
  - MaxDistance는 그 천 LOD의 밀어 넣은 map이다(8.3절 1).
  - 나머지 입력은 그 LOD의 `smoothTransition`·`useMultipleInfluences`·`skinningKernelRadius`다.
- **LOD 전환**(UE `BuildLodTransitionData` — `ClothingAsset.cpp:909–950`). 천 LOD i마다 다음을 만든다.
  - i > 0이면 위 전환 자료다. 대상은 LOD i(위치·저장된 sim 법선, tangent 없음·삼각형), 원천은 LOD i − 1이다.
  - i < 마지막이면 아래 전환 자료다. 원천은 LOD i + 1이다.
  - 둘 다 MaxDistance 없음·`smoothTransition` 거짓·영향 하나·반경 0이다. 그래서 비율 칸은 모두 0이다.
- UE는 바인딩 때 천 사용 본을 섹션 bone map·`RequiredBones`에 더한다(`:656–709`). Rocks 스킨 LOD의 필요 본은 메시 본 전체이고(MeshAnimationAssets 6.5절 11), 천 skin은 `usedBoneIndices`로 본 행렬을 직접 읽으므로 더할 것이 없다. LOD 본 지우기(`bonesToRemove` — MA5b 축소)가 들어오면 천 사용 본은 지우지 않는다(그 단계에서 MeshAnimationAssets 6.5절 11에 더한다).
- UE는 메시가 ray tracing을 지원하면 LOD bias 매핑(`ClothMappingDataLODs[1..]` — `ClothingAsset.cpp:712–723` → `UpdateLODBiasMappings` `:340–460`)을 더 만든다. Rocks는 bias 0만 굽고 나머지는 ray tracing 단계로 미룬다(CXD9).

### 8.8 CX2a 함수와 시험

함수(`MeshTools/Clothing/`, 기능마다 파일 하나):

- `PushClothWeightMaps`
- `NormalizeClothBoneData`
- `ResolveClothUsedBones`
- `ClothReferenceBone`
- `CountClothFixedVertices`
- `BuildClothTethers`
- `BuildClothSelfCollisionVertices`
- `GenerateClothMeshToMeshMappings`

UE 수학 옮김은 내부 헤더 `MeshTools/Private/Clothing/ClothMath.h`에 둔다. 상수는 이름 있는 상수다(`ClothKinematicThreshold` 0.1, `ClothMaxTetherAttachments` 4, `ClothBvhTriangleThreshold` 100, `ClothFixedVertexThreshold` 1e-8, `ClothZeroWeightThreshold` 1e-4).

시험(`MeshTools/Tests/ClothCook*Tests.cpp`) — 값은 손으로 푼 기대값이고, 식이 갈리는 지점마다 하나다:

- **weight map.**
  - 켜짐·꺼짐.
  - 같은 대상 둘(뒤 것).
  - None 건너뜀.
  - 값 수 오류.
  - 대상 오름차순.
- **bone.**
  - 중간 0 가중 → 수 줄임·빈 칸.
- **본 번호.**
  - 없는 이름 → 0과 Warning.
- **기준 본.**
  - 가지 둘의 공통 조상.
  - 가중 본 하나 → 그 본.
  - 가중 없음 → 0.
  - LOD 사이 합집합.
- **고정 수.**
  - 1e-8 경계.
  - map 없음 0.
- **tether.**
  - 3 × 3 격자, 고정 행 하나 → Euclidean·geodesic 거리 손 계산.
  - 고정 섬 둘(양 끝 행)과 섬 합치기 순서.
  - 섬 다섯 → 정렬·4개 자름. Euclidean의 같은 거리는 노드 번호로 정한다(`TPair` 사전순).
  - geodesic의 같은 거리 씨앗 둘·셋(대칭 격자) — 선택 정렬이 뒤집는 순서를 golden으로 고정한다.
  - UE 정렬 옮김(`ClothUeAlgo.h`): 8개 이하 같은 키 뒤집힘, 9개 이상 quicksort, 깊이 한도 heap sort 경로를 각각 손 계산 값과 비교한다.
  - TetherEndsMask 우선.
  - 강성 0 → 없음.
  - map 길이 불일치 → 없음.
  - index에 없는 정점.
  - 닿지 못한 노드(geodesic).
  - heap 순서가 결과를 바꾸는 작은 그래프. Dijkstra 정답과 다르고 UE 동작과 같은 값을 고정한다.
- **자기 충돌.**
  - 반경 경계(거리² = 4r² 바로 위·아래).
  - MaxDistance 0.1 경계.
  - map 없음.
  - 꺼짐·반경 0.
- **매핑.**
  - 평면 격자 위 점의 무게중심·거리.
  - 법선 쪽 offset 점.
  - 경계 밖 점의 대체 식.
  - 영향 다섯 Kernel 가중·정규화.
  - 삼각형 5개 미만 칸.
  - 0 가중 고치기.
  - 비율 칸 세 갈래와 smoothTransition 비율값.
  - MaxDistance 없음.
  - 퇴화 삼각형: 하나는 Warning·0 칸, 다섯은 오류.
  - tangent 없는 대상의 축.
  - 삼각형 101개 메시: 영향 하나는 후보 규칙이 전수와 같은 삼각형을 고름, 영향 다섯은 전역 다섯 근처 하나가 후보 상자 밖이라 전수와 다른 결과(UE 규칙 그대로).
- **LOD 전환.** LOD 셋의 위·아래 자료 길이·끝 LOD 빔·비율 0.
- **UE 대조.** 같은 입력을 UE 함수로 계산한 golden 값이다(UE 쪽 계산은 손으로 옮긴 식 — 렌더 RS9a1 방식). CX9 뒤에는 UE에서 가져온 천의 쿠킹 결과와 비교한다. 단 UE 자산에 낡은 값이 남을 수 있는 칸(자기 충돌 정점·`NumFixedVerts` — 마스크를 바꾸면 UE는 `InverseMasses | Tethers`만 다시 계산한다(`ApplyParameterMasks` `:870`), tether 강성 0이면 옛 tether를 남긴다)은 자산 값이 아니라 UE 함수로 다시 계산한 값과 비교한다.

### 8.9 CX2b 처리기 흐름

`SkeletalMeshCookProcessor`(MeshAnimationAssets 6.7.2절)에 더한다.

1. **쿠킹 천 값**(적중이어도 매번 — 원본 bulk가 아니라 객체 값이라 싸다).
   - **원본 검사**를 먼저 한다(개정 13). 로드 검증(`ValidateSkeletalMesh`)은 운영 로드에서 불리지 않으므로 쿠킹이 원본에서 직접 본다.
     - 메시 단위 천 규칙: 이름이 None이 아니고 앞 천과 다름, 공유 설정이 천 0과 같음(`ValidateClothingSet` — 7.4절 `ClothName`·`ClothSharedConfig`). detail = 천 번호.
     - 원본 LOD마다 `clothBindings`(`ValidateSkeletalMeshClothBindings` — 7.7.6절: section 엄격 증가, `dataIndex` < 천 수·LOD 안 유일, `clothLod` = `lodMap[원본 LOD]`). detail = 원본 LOD.
     - 천마다 원본 `lodMap` 전체(`ValidateClothLodMap` — 7.4절 `ClothLodMap`, 메시 LOD 수 = 원본 LOD 수: 길이·범위·중복). LOD를 빼기 전에 본다. 뺀 LOD에만 있는 위반이나 원본 LOD 수보다 긴 `lodMap`이 쿠킹 값에서 조용히 사라지지 않게 한다(개정 15). detail = 천 번호.
     - 위반은 `InvalidSource`(`InvalidArgument`)다. 에디터 객체에 `ValidateSkeletalMeshClothing`을 그대로 부르지 않는다(원본 `usedBoneIndices`가 비어 `ClothBoneData`에 걸린다 — 천 단위 규칙은 아래 천 단위 검사가 쿠킹 값으로 본다).
   - 천마다 원본 `ClothingData`를 깊은 복사한다(내부 `MeshTools/Private/SkeletalMeshClothCook.h` — `ClothingData`는 `ObjectRef`를 담아 nothrow 이동이 아니므로 `UniquePtr`로 쥔다). `physicsAsset`은 쓰기에서 바꾸지 않으므로 복사하지 않는다. 비싼 칸(자기 충돌·tether·전환)은 비워 둔다(개정 11).
   - `lodMap`을 쿠킹 LOD로 옮긴다: 쿠킹 LOD k의 값 = 원본 `lodMap[원본 LOD 번호]`. 원본이 없어 뺀 LOD는 쿠킹 LOD가 아니므로 빠진다.
   - 8.3절 1–5를 계산한다.
   - 공유 설정은 맞추지 않는다. 어긋난 값은 원본 검사가 거부한다(개정 13 — 전에는 로드 검증이 막는다고 적었으나 그 검증은 쿠킹 경로에서 불리지 않는다). UE `PropagateSharedConfigs`(`ClothingAsset.cpp:1334·1564` — PostLoad·편집 때 조용히 퍼뜨림)에 대응하는 일은 편집 경로(CX9 — 한 천의 공유 설정을 바꾸면 모든 천에 퍼뜨림)가 한다(리뷰 반영 — 2.2절 정정).
   - 미사용 칸이면 Warning `ClothFeatureUnsupported`를 낸다(7.5절, 천마다 한 번).
   - 경고 순서는 `ClothBoneMissing`(8.3절 3) 다음 `ClothFeatureUnsupported`다.
   - **천 단위 검사**를 끝에 한다(개정 14). 쿠킹 천 값(`lodMap` 옮김·본 번호·기준 본·map 밀어 넣기·정규화 뒤, 비싼 칸은 빈 상태)에 5와 같은 `ValidateClothValues`를 부른다. 빈 tether·자기 충돌 정점·전환은 유효하므로 여기서 걸리는 위반은 모두 원본 탓이다: 바인딩 없는 LOD의 `lodMap` 값 범위 밖·중복, 빈 `lods`, sim 배치(정점 3개 미만, `boneData` 수, `maxBoneWeights`), 유한하지 않은 config·LOD 값. `InvalidSource`(detail = 진단 `index` — 천 번호)다. 전에는 5의 검증이 처음 보아 진단 `None`(쿠킹 버그)으로 나갔다. 5는 쿠킹 계산 버그 확인으로 남는다.
   - 오류(detail = 천 번호): 켠 map 값 수 오류 `InvalidSetting`, 원본 `lodMap`이 원본 LOD보다 짧음·bone 영향 수·기준 본 번호·천 단위 검사 위반 `InvalidSource`(모두 `InvalidArgument`).
2. **비싼 계산**(미적중·verify만): tether·자기 충돌 정점·LOD 전환 자료(8.4–8.7절). 적중이면 너겟 part 2에서 읽는다.
   - 적중 판정이 part 2를 읽다 실패하면 앞 천의 비싼 칸이 바뀐 채 남는다. 다시 빌드는 다섯 칸을 모두 비우고 다시 채우며, 퇴화 여부도 거짓에서 다시 모은다(읽은 값은 버린다 — 개정 11).
   - sim 메시 위반(계산 함수의 `InvalidArgument`)은 `InvalidSource`(detail = 천 번호)다.
3. **섹션 바인딩.** 쿠킹 LOD k(원본 LOD s)의 `sourceLods[s].clothBindings`마다 다음을 한다.
   - `section` < 빌드 섹션 수이고 그 섹션 삼각형 수 > 0이어야 한다. 아니면 `InvalidSetting`(detail = 쿠킹 LOD — 7.7.2절).
   - `dataIndex`·`clothLod`가 범위 밖이면 `InvalidSource`(detail = 쿠킹 LOD — 1의 원본 검사가 먼저 막으므로 방어다).
   - 렌더 매핑을 계산한다(8.7절). 매핑 입력 검사(`ValidateClothMappingInput` — 길이·index 범위·유한값·원천 정점 상한·MaxDistance 값 수)를 먼저 하고, 위반은 `InvalidSource`다.
   - 입력이 맞으면 매핑 함수의 `InvalidArgument`는 영향 다섯의 퇴화 원천 삼각형뿐이라 `InvalidSetting`이다. 할당 실패는 진단 `None`이다(detail = 천 번호 — 개정 13).
   - 매핑과 함께 `SkinnedClothSection{sectionIndex = section, dataIndex, clothLod, influenceCount = useMultipleInfluences ? 5 : 1}`을 패킹에 넘긴다.
   - 생성·baked LOD도 같은 규칙이다(바인딩은 그 원본 LOD 항목).
4. **패킹.** `PackSkinnedMeshLod`에 인자 `Span<const SkinnedClothSectionPack>`(섹션 값 + 매핑 `Span<const ClothRenderMapping>`)을 더한다. 매핑 stream은 morph 다음, index 앞이고 천 섹션 순서다(7.7.4절). byte는 `WriteClothRenderMapping`이고 16 byte 정렬이다.
   - 패킹은 다음을 확인한다(위반 `InvalidArgument`): 섹션 번호 오름차순, 매핑 수 = (`maxVertex` − `minVertex` + 1) × 영향 수.
   - 장치 없는 프로파일: `StripStreams`가 매핑 stream도 비운다(천 섹션 값은 남는다 — 7.7.4절).
5. **검증.** 쿠킹 천 값으로 `ValidateClothingSet`(이름·공유 설정 — 개정 13, 로드 검증 `ValidateSkeletalMesh`의 천 범위와 같게)·`ValidateClothingData`(천 단위 7.4절 규칙, 메시 LOD 수 = 쿠킹 LOD 수)와 `ValidateSkeletalMeshRenderData`·`ValidateSkinnedRenderLodBulk`를 부른다. 위반은 쿠킹 오류다. 쿠킹 계산 버그를 저장 전에 잡는다.
   - 렌더 검증은 천 목록을 포인터로 받는 오버로드(`Span<const ClothingData* const>`)를 쓴다. 쿠킹 천 값은 객체 밖에 있고, `lodMap`이 쿠킹 LOD 번호라 객체의 `clothing`(원본 LOD 번호)으로는 규칙 4를 볼 수 없다(개정 11).
   - 다시 빌드의 위반은 진단 `None`(그 오류, detail = 진단 `index` — 검증마다 그 위치)이다. 적중 판정의 위반은 미적중이다.
6. **쓰기와 되돌리기.** 객체의 천 칸 가운데 쿠킹 값이 바뀌는 것을 쿠킹 값과 바꿔(`Move` 교환) 패키지를 쓰고, 성공·실패 모두 되돌린다(renderData와 같은 규칙).
   - 바뀌는 칸: `lodMap`·`usedBoneIndices`·`referenceBoneIndex`, LOD마다 `simMesh`의 `weightMaps`·`boneData`·`selfCollisionVertices`·tether 둘·`fixedVertexCount`, 전환 자료 둘. `sharedConfig`는 쿠킹이 바꾸지 않으므로 빠진다(1 — 개정 11).
   - 맞바꾸기는 같은 인자로 두 번 하면 제자리다. 쓰기 Borrow에서 맞바꾸고, 되돌리기(`Restore`)에서 다시 맞바꾼다. 맞바꾸기 전에 실패하면 되돌리기도 맞바꾸지 않는다.
   - 맞바꾸기는 먼저 객체의 천 수·천마다 LOD 수가 쿠킹 값과 같은지 본다. 다르면 아무 칸도 바꾸지 않고 `InvalidArgument`(진단 `None`)다(개정 13).
   - 되돌리기의 쓰기 Borrow가 실패하면 객체에 쿠킹 천 값이 남고 원본 값(원본 LOD 번호의 `lodMap`, 정규화 전 `boneData` 등)은 사라진다. 이 실패는 Error 로그로 알리고 쿠킹 오류(진단 `None`)다(개정 13).
   - EditorOnly `ClothingLod::weightMaps`는 쿠킹 패키지에 저장되지 않는다.
7. **경고 순서.** 메시 경고(쿠킹 LOD 순서) 다음에 천 경고를 천 번호 순서로 낸다. 천 하나 안에서는 1의 경고, 그다음 2–3의 경고 순서다. detail = 천 번호다. 새 `AssetDiagnosticCode`는 다음 셋이다: `ClothFeatureUnsupported`·`ClothBoneMissing`·`ClothMappingDegenerate`.
   - 셋은 열거 끝에 더한다(값이 너겟 머리 경고에 저장되므로 가운데에 넣지 않는다). 모두 경고다.
   - 천 경고는 너겟 머리에 넣지 않는다. 1의 경고는 매번 다시 계산하고, 퇴화 여부는 part 2에 있다.

### 8.10 너겟

- **part.** 0 머리, 1 inverse-bind, 2 천 계산 값(천이 없으면 0 byte), 3.. LOD 덩어리. LOD 시작 part 번호가 2 → 3으로 바뀐다.
- **정체성.** `SkeletalMeshNuggetProcessorId` 버전 3(part 2 — CX2b1 너겟은 LOD가 part 2라 part 수만으로 가려지지 않는다), `SkeletalMeshCookProcessorId` 버전 2(쿠킹 천 값·천 섹션 — 개정 11).
- **머리.** `SkeletalMeshNuggetHeaderVersion` 2. LOD마다 morph 다음에 천 섹션(수, 섹션마다 `sectionIndex`·`dataIndex`·`clothLod`·`influenceCount`·매핑 stream)을 둔다.
- **천 계산 값 byte**(`ClothCookedValuesCodec`, little endian). 버전 `ClothCookedValuesVersion` 1, 천 수, 그리고 천마다:
  - 천 LOD 수.
  - LOD마다: 자기 충돌 정점(수, int32), Euclidean·geodesic tether(각각 tether 수, (int32, int32, float), 묶음 수, uint32), 위·아래 전환 자료(각각 수, 64 byte 매핑).
  - 그 천의 매핑 퇴화 Warning 여부(uint8 — 렌더 매핑 포함, 적중이면 다시 계산하지 않으므로).
- **지역 키**(6.7.2절 키에 더한다).
  - `ClothCookVersion`(내부 `SkeletalMeshClothCook.h` — 1)과 천 수.
  - 천마다: sim 위치·법선·index 비트, 켜진 원본 weight map(순서·대상·값 비트), LOD 세 값, `useGeodesicDistance`, `tetherStiffness` low·high 비트, 자기 충돌 켜짐·반경·cull 배수 비트.
  - 쿠킹 LOD마다 그 원본 LOD의 `clothBindings`(섹션·천·천 LOD). 빠진 원본 LOD의 바인딩은 출력에 닿지 않아 키 밖이다(개정 11).
  - 실수는 `NuggetKeyWriter::WriteF32`다(비트 — NaN은 하나로, −0과 +0은 다르다). 켠 map은 대상 None도 넣는다(밀어 넣기가 건너뛰므로 출력은 같고 키만 바뀐다).
  - 1에서 매번 계산하는 값의 입력(본 이름·bone 가중치·공유 설정)은 비싼 계산에 닿지 않아 키 밖이다.
  - 모든 배열은 길이를 앞에 넣는다(천 LOD 수·map 수·값 수·바인딩 수 — 비트를 이어 붙일 때 경계가 모호하지 않게).
- **적중 판정.** part 수(3 + 장치면 LOD 수), 천 계산 값 읽기(천 수·LOD 수가 원본과 같음, 번호 범위는 5의 검증이 본다 — 천이 없으면 byte가 비어야 한다), 머리 읽기, 5의 검증이다.
- **verify.** 천 계산 값 byte도 비교한다.

### 8.11 CX2b 시험

- **처리기.**
  - 천 하나 든 메시 쿠킹: 쿠킹 패키지의 천 값(밀어 넣은 map·tether·자기 충돌·고정 수·`lodMap` 옮김·기준 본·전환)과 `clothSections`·매핑 byte를 확인한다.
  - 다시 쿠킹하면 적중이고 같은 byte다.
  - verify.
  - 원천 비트 하나(sim 위치 하나·map 값 하나·바인딩 하나·LOD 값 하나·tether 강성)를 바꾸면 키가 바뀐다.
  - 키 밖 값(감쇠 같은 설정)은 키가 같고 쿠킹 패키지 값만 바뀐다.
- **바인딩 오류.** 섹션 범위 밖·삼각형 0 섹션 → `InvalidSetting`.
- **장치 없는 프로파일.** 천 섹션 값은 남고 매핑 stream은 비며, 천 계산 값은 있다.
- **LOD.** 원본 LOD를 뺀 경우 `lodMap` 옮김과 바인딩 LOD 번호.
- **경고.** 셋의 순서·detail이 적중에서도 같다.
- **되돌리기.** 쿠킹 뒤 에디터 객체의 천 칸이 원본 그대로다(성공·쓰기 실패 둘).
- **패킹.**
  - 매핑 stream 위치(morph 다음·index 앞)·정렬.
  - 영향 1·5.
  - 섹션 순서·수 오류.
- **머리 왕복**(버전 2)과 천 계산 값 codec 왕복, 잘린 byte 거부.

### 8.12 CX2c 탐색 가속

8.6절의 가까운 삼각형 탐색을 결과를 바꾸지 않고 빠르게 한다. 대상 정점 × 원천 삼각형 전수는 큰 천(삼각형 수만 개)에서 쿠킹 시간의 대부분이다.

**격자**(`ClothTriangleGrid` — 내부 `MeshTools/Private/Clothing/ClothTriangleGrid.h`, 매핑 호출마다 한 번 만든다).

- 원천 삼각형마다 AABB를 만든다(float 꼭짓점을 double로).
- AABB를 여유 ε = 1e-6 × (1 + 원천 좌표의 최대 절댓값)만큼 넓혀 겹치는 칸 모두에 넣는다. ε는 원천 좌표 크기의 double 최근접점 반올림(상대 1e-16 수준)보다 훨씬 크다. 원천보다 훨씬 먼 점의 반올림은 ε가 아니라 멈춤의 상대 여유(1e-5)가 맡는다(그런 점은 최소 거리도 그만큼 크다).
- 칸 크기는 칸 수가 삼각형 수쯤 되게 정한다.
  - 넓힌 격자 상자의 축 가운데 가장 긴 축의 1e-3 이상인 축 k개의 길이 곱을 삼각형 수로 나눈 값의 k제곱근이 칸 한 변이다.
  - 축마다 칸 수는 1–1024이다. 1e-3 미만인 축(평면 천의 두께 축)은 칸 하나다.
  - **칸 항목 예산.** 칸 항목 수(삼각형마다 넓힌 AABB가 겹치는 칸 수의 합)가 삼각형 × 64(그리고 uint32 상한)를 넘으면 축마다 칸 수를 반으로(올림) 줄여 다시 센다. 큰 삼각형이 격자 대부분을 덮는 메시(부채꼴 등)에서 항목이 삼각형 × 칸 수까지 커지는 것을 막는다. 칸 하나면 항목이 삼각형 수라 늘 끝난다. 결과는 칸 크기와 상관없이 전수와 같으므로 대체 경로가 아니다(CX2c 리뷰 반영 — 전에는 uint32를 넘으면 `CapacityExceeded`로 실패했다).
- 칸 목록은 삼각형 번호 오름차순이다(CSR — 칸별 시작 위치와 번호 배열).

**최근접 삼각형**(영향 하나·0 가중 고치기 — `GetBestTriangleBaseIndex` 대응).

- 전수 결과는 "float 거리²가 `FLT_MAX`보다 작은 것 가운데 가장 작고, 같으면 번호가 가장 작은 삼각형"이다(엄격히 작을 때만 바꾸므로). 그런 삼각형이 없으면 0이다.
- **법선이 0인 삼각형은 늘 본다.**
  - UE `ClosestPointOnTriangleToPoint`는 면 평면 법선을 `((B − A) ^ (C − A)).GetSafeNormal()`로 만든다. 외적 제곱합이 `UE_SMALL_NUMBER`(1e-8) 미만이면 법선이 0이다. 그러면 변 평면 안쪽(코드 0 — 퇴화 삼각형은 모든 점)에서 투영이 점 자신이라 거리가 0이다.
  - 변 평면은 `triNormal = (A − B) ^ (B − C)`로 만든다. triNormal이 0이면 세 변 평면 법선이 0이라 코드는 늘 0이고, 면 법선이 0이 아니면 그 평면 위 아무 곳으로 투영될 수 있다. 세 반공간이 모두 바깥(코드 7 — 점 자신)은 법선이 0이 아닐 때만 생긴다.
  - 두 외적은 정확한 산술에서 같다. 법선이 0이 아닌 삼각형에서 triNormal 0·코드 7은 반올림으로만 생기고(변 길이 ~1e6 cm 이상이거나 높이가 좌표의 1e-16배 이하인 sliver), 실제 천 좌표에서는 닿지 않는다.
  - 그래도 두 식 가운데 하나라도 제곱합 < 1e-8이면(상위집합 — 결과는 같다) 만들 때 번호 오름차순으로 따로 모으고 질의마다 고리보다 먼저 본다(CX2c 리뷰 반영).
  - 위 두 문턱은 절대값이라 반올림 크기 논증을 다 없애지 못한다. 세 변 평면 판정의 합은 정확한 산술에서 −|N|²(N = triNormal)이고 각 항의 반올림은 약 u·|N|·|e|·(|P| + L)이라(u = double 반올림, e = 변, P = 점, L = 원천 좌표 크기), |N|이 그만큼 작은 sliver나 아주 먼 점에서는 코드 7(점 자신 — 거리 0)이 나올 수 있다(CX2c2 리뷰). 그래서 둘을 더 막는다(모두 상위집합이라 결과는 같다).
    - **상대 sliver**: 두 외적 가운데 하나라도 길이 < 1e-8 × 최장 변 × (1 + L)이면 늘 보는 목록에 넣는다.
    - **아주 먼 점**: 점 성분의 최대 절댓값이 1e6 × (1 + L)보다 크면 거리 하한을 쓰지 않는다(최근접은 모든 삼각형을 보고, 먼 삼각형 건너뛰기는 하지 않는다).
    - 이 둘 밖에서는 반올림 u·|N|·|e|·(|P| + L)가 |N|² 대비 1e-16 × 1e6 / 1e-8 ≈ 1e-2 아래라 코드 7이 반올림으로 생기지 않는다.
  - 그 밖의 삼각형의 결과 점은 삼각형 위(반올림 안)라 넓힌 AABB 안이다.
- 격자는 점의 칸(격자 밖이면 가장 가까운 칸)에서 시작해 체비셰프 고리 r = 0, 1, 2 …의 칸을 본다.
  - 삼각형마다 한 번만 거리를 계산한다(호출 번호 표지).
  - (float 거리², 번호) 사전순 최소를 고른다. 거리 계산은 전수와 같은 함수라 값이 같다.
- **멈춤.** 다음 둘 중 하나면 멈춘다.
  - 모든 칸을 보았다.
  - 고리 r 뒤 하한 B > 최소 × (1 + 1e-5)다.
    - 축 k마다 L_k = 격자 끝과 맞닿지 않은 본 상자 면(그 축의 양쪽)까지 점의 거리 가운데 작은 것이다(그런 면이 없으면 그 축은 빠진다).
    - O_j = 점이 격자 상자 밖으로 축 j에서 벗어난 거리(안이면 0)다.
    - B = min_k (max(L_k − ε, 0)² + Σ_{j≠k} O_j²)다(CX2c 리뷰 반영 — 평면 천 위로 멀리 뜬 점은 L만으로는 거의 모든 칸을 돈다).
- **같은 결과인 까닭.**
  - 보지 않은 삼각형은 늘 보는 목록에 없고, 넓힌 AABB의 칸 범위가 어떤 축 k에서 본 상자 밖이다. 칸 좌표는 단조라 그 축의 거리는 L_k + ε 이상(나눗셈 반올림 한 ulp 안)이다. 코드는 L_k − ε를 쓰므로 2ε가 남아 최근접점 반올림을 흡수한다.
  - 다른 축 j에서 삼각형은 격자 상자 안이라 그 축의 거리는 O_j 이상이다. 그래서 double 거리²는 B 이상이다.
  - 그 float 거리²는 최소 × (1 + 1e-5)보다 크다. float 반올림은 상대 6e-8이라 최소보다 엄격히 크다.
  - 따라서 최소와 같은 거리의 모든 삼각형(더 낮은 번호 포함)을 본다.

**후보 상자**(영향 다섯, 삼각형 > 100 — `FindCandidateTriangles` 대응).

- 상자와 겹치는 칸의 삼각형을 표지로 한 번씩 모은다.
- 넓히지 않은 double AABB로 경계 포함 판정(8.6절 그대로)을 한다.
- 번호 오름차순으로 정렬한다. 전수와 같은 집합·같은 순서다.

**바뀌지 않는 곳.**

- 영향 다섯에서 삼각형 ≤ 100이거나 후보가 5개 미만이면 모든 삼각형을 번호 순서로 본다. heap 결과가 처리 순서에 달리므로 순서·비교식·`Heapify`는 전수 그대로다. 다만 heap을 바꿀 수 없는 삼각형은 거리를 계산하지 않고 건너뛴다(아래 "먼 삼각형 건너뛰기" — CX2c2).
- 평균 법선·영향 하나 식·비율 칸은 그대로다.

**먼 삼각형 건너뛰기**(CX2c2, 영향 다섯의 전수 갈래 — `ClothTriangleGrid::NextPossiblyCloser`).

- 까닭(측정, Debug, 원천 평면 물결 천·대상은 원천 칸의 반 간격 격자): 대상 점이 원천 면에서 떨어져 있으면 ±1e-4 상자 질의가 비어 전수 갈래로 간다. 그래서 영향 다섯은 정점 × 삼각형이다. UE도 같은 차례를 단일 스레드로 돈다.

  | 원천 삼각형 | 대상 정점 | 면과 거리 | 영향 하나 | 영향 다섯(전) |
  | --- | --- | --- | --- | --- |
  | 8,192 | 16,641 | 0.5 cm | 0.2 s | 16.0 s |
  | 8,192 | 16,641 | 20 cm | 1.7 s | 17.8 s |
  | 32,768 | 66,049 | 0.5 cm | 0.6 s | 277.8 s |
  | 32,768 | 66,049 | 20 cm | 7.7 s | 239.8 s |

- heap은 float 거리 d가 지금 heap 최대(root)보다 **엄격히 작을 때만** 바뀌고, root는 줄기만 한다. 그래서 d ≥ root임이 확실한 삼각형은 처리 순서에서 빼도 heap의 모든 상태가 같다.
- 판정: 삼각형의 넓히지 않은 double AABB까지 점의 double 거리 D가 root × (1 + 1e-5) + 2ε 이상이면 건너뛴다(ε는 격자 여유).
  - 늘 보는 목록 밖의 삼각형은 최근접점이 삼각형 위(반올림 안)다. 반올림 크기는 점이 원천 가까이면 ε 아래, 먼 점이면 u·|P| 수준이다.
  - 여유의 역할: (2 − √3)ε는 넓힌 AABB의 대각 여유(√3ε)를 넘고 남는 몫으로 상자 거리² 계산의 반올림을 덮는다. 1e-5 상대 여유는 먼 점의 최근접점 반올림(u·|P|)을 덮는다(root ≥ |P| − √3L이라 1e-5 × root ≫ u·|P| — 고리 멈춤과 같은 논리). 그래서 최근접점까지 double 거리 ≥ root다.
  - float 변환은 단조 반올림이고 root가 float이므로 double 거리 ≥ root면 float 거리 ≥ root다.
  - 늘 보는 목록의 삼각형은 건너뛰지 않는다. 아주 먼 점(위)은 건너뛰지 않는다.
- 묶음: 번호 64개씩 묶음의 AABB 합을 만든다. 묶음 첫 번호에 닿았을 때 묶음 합까지 거리가 위 판정을 넘고 늘 보는 삼각형이 없으면 묶음 전체를 건너뛴다(묶음 합까지 거리 ≤ 각 삼각형 AABB까지 거리). 번호 순 메시는 묶음이 공간적으로 모여 있어 점에서 먼 묶음을 한 번에 넘는다.
- root가 0이면 더 작은 거리가 없으므로 남은 삼각형을 모두 건너뛴다.
- 측정(같은 조건, 구현 뒤): 영향 다섯 8,192 삼각형 0.5 cm 1.5 s·20 cm 2.8 s, 32,768 삼각형 0.5 cm 14.7 s·20 cm 21.9 s(10–19배). 남은 비용은 점보다 앞 번호 줄마다 heap을 실제로 바꾸는 삼각형이 든 묶음을 도는 몫이다(그 삼각형들은 전수와 같은 결과를 내려면 계산해야 한다). 영향 하나 20 cm(최근접 고리 탐색)는 7.7 s → 5.5 s로 이 단계와 상관없다.
- 시험(`ClothCookMappingGridTests.cpp`): 무작위 메시(번호 순서 섞음·퇴화 삼각형 섞음·평면·입체·먼 점)마다 (1) 건너뛴 모든 삼각형의 float 거리 ≥ 그때 bound, (2) 시험 쪽 전수 heap과 건너뛰기 heap의 배치(번호·거리)가 같음, (3) 메시마다 실제로 건너뛴 삼각형이 있음. 묶음 시험: 늘 보는 삼각형이 든 묶음은 통째로 넘지 않음, 보통 묶음은 넘음, 묶음 중간 시작, 먼 마지막 부분 묶음, 아주 먼 점은 건너뛰지 않음. 기존 매핑 golden(8.8절)은 그대로 통과한다.

**시험**(`MeshTools/Tests/ClothCookMappingGridTests.cpp` — 내부 헤더를 쓰고, 전수 참조는 시험 쪽 사본).

- 결정적 무작위 메시마다 격자 최근접 = 전수 최근접, 격자 후보 = 전수 후보(집합·순서)를 확인한다. 전수 거리는 격자를 거치지 않고 최근접점 함수로 직접 계산한다.
  - 삼각형 1·7·150·3000개.
  - 평면(두께 0)·입체.
  - 격자 밖의 먼 점, 원천 크기의 1–2배 밖 점, 큰 좌표(1e5 cm 평행 이동).
  - 다른 고리에 걸친 0 아닌 동률(+x·+y로 같은 거리, 낮은 번호를 늦게 닿는 쪽에 — 격자 밖 점도). 칸 나눔(61×5×1)을 시험이 확인해, 높은 번호를 먼저 찾고 다음 고리에서 낮은 번호로 바꾸는 경로를 실제로 탄다(개정 14 — 전에는 낮은 번호가 먼저 닿았다).
  - 칸 항목 예산을 넘는 메시(모든 삼각형이 평면 대부분을 덮음). 칸 수 < 삼각형 수(처음 칸 나눔은 늘 삼각형 수보다 많다)와 항목 수 ≤ 64 × 삼각형 수로 다시 나눈 것을 확인한다(개정 14).
  - 같은 거리가 많은 점(격자 정점 위 — 이웃 삼각형 4–6개가 거리 0).
  - 퇴화·아주 작은 삼각형 섞음(어디서든 거리 0 — 가장 낮은 번호의 퇴화 삼각형이 이긴다).
- 기존 매핑 golden(8.8절) 시험이 그대로 통과한다.
