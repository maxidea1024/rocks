# 엔진 런타임 — 46. 스플라인 메시(CM6b)

[목차](README.ko.md)

## 46. 스플라인 메시(CM6b)

설계일 2026-12-25. [컴포넌트 카탈로그](../ComponentCatalog/03-RequiredComponents.ko.md) CM6의 `SplineMeshComponent`다(UE `USplineMeshComponent`). 정적 메시 하나를 Hermite 곡선 한 구간을 따라 휜다. 도로, 난간, 관이 대표 쓰임이고 지형 스플라인 메시([지형](../Terrain/README.ko.md) TN10b)가 첫 사용자다. 지형 세션이 맡는다(컴포넌트 세션과 합의).

UE 경로 약어: `E/` = `Engine/Source/Runtime/Engine/`(UE 5.8), `SMC.cpp` = `E/Private/Components/SplineMeshComponent.cpp`, `Desc.cpp` = `E/Private/SplineMeshSceneProxyDesc.cpp`.

곡선 전체를 쥔 `SplineComponent`(CM5)와는 다르다. 이 컴포넌트는 양 끝 값만 안다. 긴 곡선은 구간마다 컴포넌트 하나를 놓는다.

### 46.1 모듈·클래스·파일

`WorldIntegration`의 `Public/WorldIntegration/Components/`(클래스당 파일 하나).

| 파일 | 내용 |
|---|---|
| `SplineMeshAxis.h` | 메시가 나아가는 축 `SplineMeshAxis` {X, Y, Z}(UE `ESplineMeshAxis`) |
| `SplineMeshParams.h` | 양 끝 값 `SplineMeshParams`(반사 struct, UE `FSplineMeshParams`) |
| `SplineMeshSlice.h` | 곡선 한 자리의 단면 좌표계 |
| `SplineMeshCurve.h` | 변형 계산. 컴포넌트 없이 쓴다(충돌, 쿠커, Ignis, 시험이 같은 함수) |
| `SplineMeshComponent.h` | `StaticMeshComponent`의 파생 |

생성자 기본값(UE `SMC.cpp:214–240`): Mobility Static, 충돌 profile `NoCollision`.

### 46.2 데이터(영속)

`SplineMeshParams`(컴포넌트 local, cm):

| 필드 | 기본 | 뜻 |
|---|---|---|
| `startPos`·`endPos` | (0,0,0)·(100,0,0) | 양 끝 위치 |
| `startTangent`·`endTangent` | (100,0,0)·(100,0,0) | 양 끝 접선(Hermite) |
| `startScale`·`endScale` | (1,1) | 단면의 두 축 배율. 음수는 뒤집기다 |
| `startRoll`·`endRoll` | 0 | 접선을 축으로 돌린 각(radian) |
| `startOffset`·`endOffset` | (0,0) | 단면의 두 축으로 옮긴 양 |
| `polyteClusterBoundsScale` | 1 | Polyte cluster 상자를 키우는 배율(1 이상, UE `NaniteClusterBoundsScale`). Polyte가 읽는다 |

`SplineMeshComponent`:

| 필드 | 기본 | 뜻 |
|---|---|---|
| `splineParams` | 위 | |
| `splineUpDir` | (0,0,1) | 단면의 위쪽을 정하는 local 방향. 단위 벡터로 둔다 |
| `splineBoundaryMin`·`splineBoundaryMax` | 0·0 | 곡선 0과 1에 놓을 메시의 forward 축 값(cm). 둘이 같으면(차이 1e-8 이하) 메시 bounds의 양 끝이다 |
| `forwardAxis` | X | 메시의 어느 축이 곡선을 따라가는가 |
| `smoothInterpRollScale` | 거짓 | roll, 배율, offset을 직선 대신 smoothstep으로 잇는다 |
| `neverNeedsCookedCollisionData` | 거짓 | 참이면 쿠킹이 휜 충돌을 만들지 않는다(46.6절) |

### 46.3 변형 계산

`SplineMeshCurve`는 위 값과 메시 상자 둘로 만드는 값 객체다. CPU 계산은 double이고 정점 셰이더(46.8절)는 같은 식의 float다.

메시 상자는 둘이다. **맞춤 상자**(`sourceBounds`)는 LOD 0 정점의 상자이고 에셋의 bounds 확장이 들지 않는다. 메시를 곡선에 맞추는 일(자리와 범위)에 쓴다. **단면 상자**(`meshBounds`)는 확장을 더한 상자이고 휜 bounds의 단면에만 쓴다. 확장한 상자로 맞추면 이웃한 메시 사이가 확장한 만큼 벌어진다(UE도 `SourceMeshBounds`로 맞춘다).

1. **자리.** `RatioAlong(d)`는 메시 forward 축 값 d를 곡선 매개변수로 바꾼다: 경계 값이 있으면 `(d − min) / (max − min)`, 없으면 맞춤 상자의 forward 축 범위로 같은 식이다. 상자 두께가 1e-8 이하면 0이다.
2. **범위.** 경계 값이 없으면 [0, 1]이다. 있으면 맞춤 상자의 양 끝이 놓이는 자리이고 [−4, 4]로 자른다(UE `ComputeVisualMeshSplineTRange`). 경계의 max가 min보다 작으면 양 끝의 순서가 뒤집히므로 작은 쪽을 앞에 둔다(UE는 뒤집힌 채 두어 bounds가 어긋난다).
3. **위치와 방향**(A = 자리). Hermite 위치 `(2A³−3A²+1)P0 + (A³−2A²+A)T0 + (A³−A²)T1 + (−2A³+3A²)P1`와 그 미분이다. 범위 밖은 범위 끝의 위치에서 그 끝의 미분 방향으로 잇는다.
4. **단면.** X축 = normalize(up × 방향), Y축 = normalize(방향 × X축). 여기에 offset을 더하고 roll만큼 돌리고 배율을 둔다. roll, 배율, offset은 A(또는 smoothstep(A))로 직선 보간한다. A는 [0, 1]로 자르지 않는다(UE와 같다. smoothstep은 스스로 자른다).
5. **축 배치.** forward가 X면 (방향, X축, Y축), Y면 (Y축, 방향, X축), Z면 (X축, Y축, 방향)이 메시의 (x, y, z)다. forward 축의 배율은 1이다.
6. **점.** `DeformPoint(p)`는 p의 forward 축 값으로 단면을 찾고, 그 축을 0으로 둔 p를 단면으로 옮긴다.
7. **방향.** `DeformDirection(d, v)`는 자리 d의 단면으로 법선과 tangent를 돌린다. 크기는 넣지 않고 부호만 넣는다: 배율이 음수인 축과, 경계가 뒤집힌 메시의 진행 축은 반대로 향한다. 배율이 다른 두 축에서도 역전치를 쓰지 않는 것은 UE(`SplineMeshCalcSliceRot`)와 같다. 진행 축의 부호는 UE에 없어 뒤집힌 메시의 앞뒤 면이 거꾸로 밝아진다. 거울상인 자리에서는 쌍법선의 부호도 바꾼다(ERD262).
8. **거울상.** `IsMirroredAt(d)`는 그 자리의 단면 배율 두 값의 곱이 음수인지와, 경계 값이 뒤집혔는지(max < min) 가운데 하나만 참인지다. 배율이 도중에 0을 지나는 메시는 자리마다 다르다.
9. **늘어난 배율.** `LargestStretch()`는 휜 메시가 원래보다 얼마나 늘어났는지다. 곡선을 33곳에서 잰 접선의 최대 길이 ÷ 메시 길이, 양 끝 단면 배율의 절댓값, 1 가운데 가장 큰 값이다. 텍스처 스트리밍이 쓴다([텍스처 스트리밍 5.7.4절](../TextureStreaming/05-MipTransfer.ko.md)).

`SplineMeshSlice`는 축 벡터 셋, 배율, 원점이다. UE는 `FTransform`(quaternion)을 거친다. 방향과 up이 나란하면 X축과 Y축이 0 벡터가 되는데, quaternion으로 바꾸면 값이 정해지지 않는다. 축 벡터 그대로면 단면이 한 점으로 준다. 나란한지는 UE `GetSafeNormal`과 같이 외적의 길이 제곱이 1e-8보다 작은지로 정한다. 셰이더의 `normalize`는 0 벡터에서 값이 정해지지 않으므로, 46.8절의 셰이더도 같은 문턱값의 안전한 normalize를 쓴다(ERD237). `ToTransform()`은 회전이 필요한 곳(캡슐)이 쓰고, 나란할 때는 방향만 맞춘 회전을 준다.

### 46.4 API

- `SetSpline(params)`가 모든 값을 한 번에 바꾼다. `SetStartAndEnd`, `SetStartPosition` 같은 UE setter마다의 함수도 둔다. 경계 값 둘은 함께 뜻이 있어 `SetSplineBoundaries(min, max)` 하나다. 각각 마지막 인자가 `SplineMeshUpdate {Now, Later}`(기본 `Now`)다. `Later`는 값만 바꾸고 `UpdateMesh()`가 한 번에 반영한다(UE `bUpdateMesh`, `UpdateMesh()`).
- 값이 같으면 아무것도 하지 않는다(UE는 setter마다 다르다). 비유한 값, 크기가 10³⁰을 넘는 값(렌더러가 float로 받는다), 길이가 0인 up 방향, 1보다 작은 `polyteClusterBoundsScale`은 `InvalidArgument`이고 바뀌지 않는다.
- Mobility는 보지 않는다(UE와 같다).
- `Curve()`는 지금 값의 `SplineMeshCurve`다. 메시가 읽히지 않았으면 메시 상자가 0이다. 단면은 `Curve().SliceAt(d)`이고, 회전·배율·위치가 필요하면 `.ToTransform()`이 UE `CalcSliceTransform`의 값이다.
- **반영**(`UpdateMesh`): bounds 무효화, 휜 충돌 다시 만들기(46.5절), 렌더 상태 갱신, 물리 상태 다시 만들기, 내비게이션 알림. 메시를 읽었을 때(`OnLoadedMeshChanged`)와 같은 길이다. `Later`로 남은 변경은 등록할 때도 반영된다.
- **필드 직접 변경**(인스펙터, prefab override, undo): 생성 setter의 `Apply`가 값을 고르고 반영한다. up 방향은 단위 벡터로 만든다. 잘못된 값은 Warning `SplineMeshValue`(컴포넌트, 필드) 뒤 그 필드의 기본값으로 둔다. 저장 데이터를 읽었을 때도 등록할 때 같은 검사를 한다(43.2절 ERD163과 같은 규칙).

### 46.5 bounds, 충돌, 내비게이션, 천

**bounds**(UE `CalcBounds`, `Desc.cpp` `ComputeDistortedBounds`). 메시 상자에서 forward 축을 뺀 단면 상자를 범위에 고르게 놓고 감싼다. 간격은 32개이고, 이웃한 두 단면 사이에서 roll이 π/16보다 많이 돌면 늘린다(1,024개까지). 단면 사이로 부푸는 몫은 간격 가운데의 단면이 양 끝을 이은 선분에서 벗어난 양이다. 여유 1/4을 더해 그 간격에만 넓힌다. 많이 벗어난 간격은 반으로 나눈다(열 번까지). 기준은 중심이 양 끝 거리의 1/16이나 단면 반지름의 1/32보다, 뻗는 방향이 단면 반지름의 1/32보다 더 벗어나는 것이다. 진행 방향이 up 옆을 스치면 단면이 아주 짧은 구간에서 반 바퀴 돌아, 고르게 놓은 단면만으로는 그 사이의 단면이 상자 밖으로 나간다. 열 번 나눈 뒤에도 뒤집히면 어느 방향의 단면이든 들어가는 상자를 넣는다. 곡선의 x, y, z가 극값인 자리(미분 `a A² + b A + c = 0`의 근)도 놓는다. `a`가 0이면 1차식의 근을 쓴다(ERD238). 구의 반지름은 상자의 대각선이다. `boundsScale`은 기반처럼 곱한다(UE는 이 컴포넌트에서만 무시한다). 메시가 없으면 위치의 점이다.

메시를 읽기 전에 레벨을 저장하면 스트리밍 행은 에셋의 상자를 휘어 적는다([WorldStreaming](../WorldStreaming/02-DataModel.ko.md) 2.5.1절 — `TryLocalMeshBounds` 재정의). 에셋을 묻는 길은 확장이 든 상자 하나만 주므로 맞춤 상자로도 그것을 쓴다. 그래서 경계 값(`splineBoundaryMin`·`splineBoundaryMax`)이 있고 메시에 forward 축 bounds 확장도 있으면 읽은 뒤의 상자와 조금 다르다. 경계 값이 없으면 범위가 늘 [0, 1]이라 같다.

UE는 양 끝과 극값 자리의 단면만 감싼다. 반 바퀴 도는 널빤지는 가운데가 상자 밖으로 나가고, 화면에 그 부분만 걸리면 물체가 통째로 사라진다. 사용자가 `boundsScale`로 넓혀야 하는 일을 남기지 않는다(ERD265).

**충돌**(UE `RecreateCollision`). 메시의 충돌 형상을 휘어 이 컴포넌트의 형상으로 쓴다. `StaticMeshComponent`의 형상 읽기를 보호 virtual `CollisionShapes()`로 모으고 이 클래스가 바꾼 형상을 준다. 단순/복잡 규칙, 삼각형 재질, 질의 역할은 기반 그대로다. 형상은 반영 뒤 처음 물을 때 한 번 만들어 쥔다(충돌도 내비게이션도 천도 없는 메시는 만들지 않는다).

| 메시 형상 | 휜 형상 |
|---|---|
| 구 | 중심을 옮기고 반지름에 단면 배율의 가장 큰 절댓값을 곱한다 |
| 캡슐, 테이퍼드 캡슐 | 중심의 단면으로 옮기고 돌린다. 원통 길이는 옮긴 축 벡터의 길이, 반지름은 구와 같다 |
| 상자 | 꼭짓점 8개의 convex. 반폭은 1 cm 이상이다. 점마다 휜다 |
| 원기둥(Rocks 추가) | 양 끝 16각형의 convex. 점마다 휜다 |
| convex | 점마다 휜다 |
| 삼각형 | 정점마다 휜다. 순서와 슬롯은 그대로다. 삼각형 중심의 자리가 거울상이면(46.3절 8) 그 삼각형의 두 index를 바꿔 바깥을 앞면으로 둔다 |

convex 하나는 휜 뒤에도 볼록 껍질이다. 많이 휘는 구간에 상자 하나짜리 충돌을 쓰면 안쪽이 메워진다. 그런 메시는 복잡 충돌을 쓰거나 충돌 상자를 forward 축으로 나눈다(UE와 같다).

**내비게이션**은 기반처럼 충돌 형상을 넣으므로 휜 형상이 그대로 들어간다. UE의 `NavCollision`은 Rocks에 없다(카탈로그).

**천 환경.** 정적 메시의 천 몫(`StaticMeshLoadInfo::clothEnvironment`)도 휜 값을 준다. `StaticMeshComponent::ClothEnvironment()`를 virtual로 두고 이 클래스가 휜 형상으로 만든 값을 준다. 원기둥은 천 환경 충돌이 쓰지 않아 휘지 않고 옮긴다.

### 46.6 쿠킹한 충돌

Release는 실행 중 convex 껍질과 메시 삼각형 형상을 만들지 않는다. 휜 형상은 컴포넌트마다 다르므로 메시 에셋의 쿠킹 형상을 쓸 수 없다. UE는 컴포넌트마다의 `BodySetup`을 쿠킹한다. Rocks는 레벨 쿠킹이 컴포넌트 행([레벨 패키지 7장](../LevelPackage/07-ComponentData.ko.md))으로 휜 형상을 담는다.

**행을 만드는 컴포넌트.** 이 컴포넌트에는 편집 소스가 없으므로 편집 행 없이 쿠킹하는 쿠커를 쓴다(`LevelComponentDataCooker::CooksWithoutEditData`, 레벨 패키지 7.4절). 빈 편집 데이터를 저장하게 하지 않는다(ERD239). 다음은 행이 없다.
- 메시가 없다(에셋 안의 다른 객체를 가리키는 참조도 컴포넌트가 읽지 않으므로 같다).
- `neverNeedsCookedCollisionData`가 켜져 있다.
- 충돌이 꺼져 있다: 실효 profile이 `NoCollision`이거나, `Custom`이고 충돌 켬이 `NoCollision`이다. `useDefaultCollision`이면 메시의 기본 충돌 값으로 같은 판정을 한다. `alwaysCreatePhysicsState`가 켜져 있거나 navmesh에 늘 형상을 내면(`navigationGeometryExport`가 `Always`이고 `canEverAffectNavigation`이 참, Navigation 13.4절) 충돌이 꺼져 있어도 행을 만든다. 프로젝트가 정한 다른 profile은 켜진 것으로 본다.
- 휜 뒤 껍질이 될 원소도 삼각형도 없다. 구와 캡슐은 실행 중에 휜다.

**쿠커** `SplineMeshCollisionCooker`(Developer 모듈 `MeshComponentCook`).
1. 임시 Registry의 컴포넌트에서 값을 읽는다. 저장 값은 등록을 거치지 않았으므로 잘못된 값과 단위가 아닌 up 방향을 등록 때와 같은 규칙으로 고친 `CurveFor(meshBounds, sourceBounds)`를 쓴다(상자 둘 모두 LOD 0의 상자다 — bounds 확장은 단면 상자에만 쓰고 충돌을 바꾸지 않는다). 고친 값은 컴포넌트에 쓰지 않는다.
2. 메시의 충돌 소스를 `BuildStaticMeshCollision`(MeshTools)으로 읽는다. 에디터 메시 패키지에는 렌더 데이터가 없으므로 LOD 0(상자)과 충돌 LOD(삼각형)를 메시 쿠커와 같은 입력 선택과 빌드로 만든다. 다른 메시를 가리키는 `complexCollisionMesh`, `lodForCollision`, complexity 규칙도 메시 쿠커와 같은 함수다. 높이 그림으로 미는 메시는 상자가 민 모양까지 담고 삼각형은 민 대체 메시의 것이다([Polyte](../Polyte/09-Displacement.ko.md) 9.8.4절). 밀기 전 상자를 쓰면 진행 축의 범위가 달라 변형 해시가 실행 중의 값과 어긋난다. 같은 레벨의 행들은 대개 같은 메시를 쓰므로 마지막에 읽은 메시 하나를 쥐고 다시 쓴다(메시와 의존의 지문, 프로파일 설정이 같을 때만). 쿠커가 사는 동안 쥔다.
3. 런타임과 같은 `BendCollisionElements`와 `BendTriangleMesh`로 휘고 `CookConvexShape`와 `CookTriangleMeshShape`로 굽는다.
4. 물리가 거부한 껍질과 삼각형(점 부족 등 `InvalidArgument`)은 빈 자리로 남긴다. 휜 값이 `MaxBentCollisionCoordinate`(1e8 cm = 1,000 km)를 넘거나 유한하지 않은 원소(아주 큰 스플라인 값)는 `BendCollisionElements`가 빼고, 수를 행에 적는다. 물리는 부피와 관성을 float로 계산하므로(길이의 다섯제곱) 더 큰 형상은 무한대가 된다. 삼각형은 정점 하나라도 넘으면 `BendTriangleMesh`가 비우고 거부된 삼각형으로 적는다. 실행 중에 휘는 형상과 천 환경 형상도 같은 한도다. 그 밖의 오류는 레벨 쿠킹 실패다.
5. 빠진 형상은 쿠킹 경고 `InvalidSource`(setting = 원소 번호, 삼각형은 `StaticMeshCookedTriangleWarningSetting`, 한도를 넘은 원소는 `SplineMeshSkippedWarningSetting`)와 Warning이다. 행의 byte에서 읽어 `ReportCooked`(레벨 패키지 7.4절)가 알리므로 행 너겟이 적중한 쿠킹도 같은 경고를 낸다. 메시 쿠커와 같다.

**행의 byte**(`SplineMeshCookedCollision`, 판 2). 'SMCC', 판, 변형 해시, 빠진 원소 수, 원소 배열, 삼각형 형상(없음, 있음, 물리가 거부함), 형상이 있으면 거울상 삼각형의 번호(수와 커지는 u32들).
- 거울상 번호는 `BendTriangleMesh`가 두 모서리의 차례를 바꾼 삼각형이다(`FindMirroredTriangles`). 배포 빌드는 소스 삼각형이 없어 이 번호로 메시의 모서리 UV를 휜 형상에 맞춘다([물리 재질 마스크](../PhysicsModule/14-MaterialMasks.ko.md) 14.6절). 번호가 커지지 않으면 손상이다.
- 변형 해시는 `SplineMeshCookedCollision::KeyOf(curve, mesh)`다. `SplineMeshCurve::HashDeform`(정점의 자리를 정하는 값: 양 끝 값, up 방향, 축, smoothstep, 곡선 0과 1에 놓이는 축 값, 범위)와 메시 에셋 id의 BLAKE3다. `polyteClusterBoundsScale`과 단면 상자는 충돌을 바꾸지 않아 들지 않는다.
- 원소는 휜 뒤의 값 전부다(종류, 중심, 회전, 크기, 충돌 켬, 질량). 껍질은 물리 형상을 함께 담는다. 메시의 원소 번호와 짝짓지 않고 배열 전체를 갖는 까닭은, Release의 메시 사본이 쿠킹하지 못한 convex를 빼서 번호가 어긋날 수 있기 때문이다.
- 물리 형상의 byte(형식, 해시, 내용, 슬롯)는 지형 충돌 행과 같은 함수 `<World/Physics/CookedShapeBytes.h>`로 쓰고 읽는다.

**키.** `WriteLevelKey`는 행의 판, 물리 형상 형식, 메시 빌드 판들을 쓴다. 조립 메시의 펼친 삼각형은 Polyte 축소가 정하므로 Polyte와 조립 메시의 판도 든다([메시 에셋](../MeshAnimationAssets/05-StaticMesh.ko.md) 5.5.2절 10). `WriteComponentKey`는 결과를 정하는 값을 모두 쓴다: 곡선 필드, 충돌 판정에 쓰는 값, 메시와, 메시에서 Build 의존과 `StaticMesh` 의존을 끝까지 따라간 에셋의 id와 지문(복잡 충돌 메시, 조립 메시의 부품, 메시를 미는 높이 그림). 레벨 자신의 cookKey는 Build 의존을 따르지만 행 너겟의 키는 따르지 않으므로 여기서 적는다. `WriteEmbeddedLevelKey`는 굽는 안쪽 레벨이 의존하는 정적 메시마다 같은 지문을 쓴다. 본문 타입 태그로는 파생 컴포넌트를 알 수 없으므로 이 컴포넌트가 있는지 보지 않는다. 자기 레벨은 메시가 Hard 의존이고 복잡 충돌 메시는 그 메시의 Build 의존이라 cookKey가 이미 따른다.

**읽기.** `ReadCookedLevelData`가 행을 쥔다. 휜 형상을 만들 때 지금 값의 변형 해시가 행과 같으면 **구성과 관계없이** 행의 원소와 형상을 쓴다. 개발 구성은 메시의 소스 점과 삼각형이 있으면 휜 소스를 함께 붙여, 물리 형상 형식이 다를 때 다시 만들 수 있게 한다. 개발 구성의 전용 서버처럼 메시에 쿠킹 삼각형만 있는 경우도 행으로 부딪힌다. 물리가 거부한 빈 자리는 소스 점이 있어도 붙이지 않는다. 다시 만들면 그 껍질 하나 때문에 body 전체가 실패한다. 해시가 다르면(실행 중에 곡선이나 메시를 바꿈) 행이 없는 것과 같다. 행은 버리지 않으므로 값을 되돌리면 다시 쓴다.

**행이 없을 때.** Release는 구와 캡슐만 남고, convex나 삼각형이 있었으면 Warning `SplineMeshCollisionNotCooked`를 컴포넌트마다 한 번 남긴다. `neverNeedsCookedCollisionData`가 켜져 있으면 알리지 않는다(사용자가 고른 것이다). 실행 중에 만드는 스플라인 메시의 충돌은 구와 캡슐로 준비한다. 개발 구성은 실행 중에 만든다.

배치 prefab이 펼친 컴포넌트는 레벨 행이 없다(레벨 패키지 7.3절). 같은 Warning이 나온다. prefab 패키지의 컴포넌트 행은 그 문서의 후속이다.

### 46.7 라이트맵과 path tracing

Ignis는 정적 메시를 월드 행렬 하나로 넣는다. 이 컴포넌트는 정점을 휜 메시를 따로 만들어 넣는다(위치, 법선, tangent와 쌍법선 부호, 거울상 삼각형의 순서). 라이트맵 UV와 해상도 규칙, 다시 구울 물체 수는 정적 메시와 같다. 항목 지문에는 휜 정점이 아니라 곡선의 입력 값을 넣는다. 편집기는 메시를 빌드하지 않고 지문을 견주기 때문이다. 세부는 Ignis 14.8.8절다.

### 46.8 렌더

[렌더러 56장](../Renderer/56-SplineMeshDesign.ko.md)이 정한다. 이 컴포넌트에서 지킬 것:
- 렌더 상태를 만들고, 추가에 곡선 값과 `DeformBounds()`의 상자를 싣는다. 머티리얼이 읽는 물체 경계도 이 상자이고 굽기도 같은 값을 준다.
- `UpdateMesh()`는 메시가 그대로이면 렌더 프리미티브의 값만 바꾼다(ERD264). 이전 프레임 값이 남아 velocity가 맞는다.
- 화면 크기로 LOD를 고른다(30.9.3절). 휜 경계를 쓰고, 곡선만 바뀌어도 경계를 다시 읽는다.
- 법선, tangent, 쌍법선 부호는 46.3절 7의 `DeformDirection`과 같은 식이다. 구운 라이트맵과 어긋나지 않는다.
- 시작 자리가 거울상이면(두 배율의 부호가 다른지와 경계가 뒤집혔는지 가운데 하나만 참) 앞뒤를 뒤집어 그린다.
- 머티리얼은 `SplineMesh` 정점 입력의 셰이더가 필요하다. 레벨과 prefab에서 유도한다(렌더러 56.8절).

### 46.9 들이지 않은 UE 속성

| UE | 사유 |
|---|---|
| `bAllowSplineEditingPerInstance` | Blueprint 인스턴스 편집. Rocks는 prefab override가 필드마다 된다 |
| `VirtualTextureMainPassMaxDrawDistance` | [가상 텍스처](../VirtualTexture/08-PrimitivesTerrain.ko.md) 8.1절(VT4) |
| `HLODLayer` override·`IsRelevantForSplinePartitioning` | CR36·CM19 |
| `CachedMeshBodySetupGuid`·`FSplineMeshInstanceData` | 충돌은 반영 때 다시 만든다. 구성 스크립트 재실행은 필드 값이 대신한다 |
| 소켓 | Rocks `StaticMeshComponent`에 아직 소켓 조회가 없다. 생기면 단면으로 옮긴다(`SliceAt`) |

### 46.10 단계, 결정, 시험

| 단계 | 내용 | 선행 |
|---|---|---|
| CM6b1 | 46.1–46.5절: 값, 계산, API, bounds, 충돌(실행 중), 내비게이션, 천. 렌더 상태는 만들지 않는다 | 없음 |
| CM6b2 | 46.6절 쿠킹한 충돌 | CM6b1 |
| CM6b3 | 46.7절 Ignis | CM6b1 |
| CM6b4 | 46.8절 렌더(렌더러 56장) | CM6b1 |
| CM6b5 | Polyte 메시의 cluster를 휜다(렌더러 56.10절) | CM6b4 |

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| ERD237 | 단면의 표현 | 축 벡터 셋과 배율, UE 문턱값의 안전한 normalize | quaternion을 거치면 방향과 up이 나란할 때 값이 정해지지 않고 셰이더와 갈린다 |
| ERD238 | bounds의 극값 | 1차식의 근도 넣는다 | UE는 접선이 대칭인 활 모양의 꼭대기를 상자에서 빠뜨린다. 보이는 메시가 잘려 나간다 |
| ERD265 | 단면 사이의 bounds | 단면을 고르게 놓고 부푸는 몫을 더한다 | UE는 극값 사이에서 단면이 돌거나 커지는 몫을 빠뜨린다. 렌더러의 culling과 그림자가 이 상자로 물체를 버린다 |
| ERD239 | 쿠킹한 충돌의 자리 | 레벨 컴포넌트 행, 편집 행 없이 굽는 쿠커 | 형상이 컴포넌트마다 다르다. 빈 편집 데이터를 저장하는 것은 우회다 |
| ERD260 | Release의 실행 중 변경 | convex와 삼각형을 빼고 Warning | Release는 실행 중 형상을 만들지 않는다(PhysicsModule 7.1.30절) |
| ERD261 | 쿠킹한 충돌의 내용 | 휜 원소 배열 전체와 변형 해시, 모든 구성에서 쓴다 | 메시 원소 번호와 짝지으면 Release가 뺀 convex에서 어긋난다. Release에서만 쓰면 개발 서버와 시험이 다른 길을 지난다 |
| ERD262 | 뒤집힌 경계의 법선 | 진행 축의 부호와 쌍법선 부호도 바꾼다 | UE는 배율의 부호만 본다. 경계를 뒤집은 메시는 앞면이 안쪽을 향하는 것처럼 밝아진다 |
| ERD264 | 곡선만 바뀐 갱신 | 렌더 상태를 다시 만들지 않고 값만 보낸다 | UE도 값만 바꾼다. 다시 만들면 속도와 그림자 캐시가 끊긴다 |

시험 `WorldIntegration/Tests/SplineMesh*Tests.cpp`(`SplineMesh_` 접두):
1. 계산: 곧은 곡선은 항등, 양 끝 단면, 축 셋의 배치, roll 90°, offset, 배율과 smoothstep, 범위 밖 잇기, 경계 값과 [−4, 4], 뒤집힌 경계, 두께 0 상자, up과 나란한 방향이 유한한 값. UE 식을 그대로 옮긴 참조 구현과 무작위 대조.
2. bounds: 곧은 곡선, 활 모양 꼭대기(ERD238), S자, 배율과 offset, 회전한 컴포넌트, `boundsScale`, 메시 없음. 무작위 곡선(roll 스무 바퀴, 배율, offset, smoothstep, 경계 값)에서 모든 단면의 귀퉁이가 들어가고 상자가 실제 크기의 1.25배를 넘지 않음, 진행 방향이 up 옆을 스치는 곡선(스치는 거리 0까지, offset 있음과 없음), 반 바퀴 도는 널빤지의 가운데(ERD265).
3. API: 값마다의 setter, `Later`와 `UpdateMesh`, 같은 값은 반영 없음, 잘못된 값 거부와 무변경, 필드 직접 변경의 정리와 Warning, 저장 왕복, 기본값.
4. 충돌: 형상 종류마다 휜 값, 원소 순서, 삼각형과 슬롯, 뒤집힌 배율, 복잡 충돌 규칙, trace가 휜 도로 위에 맞고 곧은 자리에는 없음, 뒤집은 단면의 도로, 곡선을 바꾼 뒤 body, 같은 값이면 body 그대로, 할당 실패.
5. 내비게이션 형상과 천 몫이 휜 값.
6. 렌더 상태(CM6b4): 시험은 렌더러 56.11절이다.
7. bounds 확장이 맞춤을 바꾸지 않음, 자리마다의 거울상, 뒤집힌 경계의 도로(리뷰 반영).
8. 쿠킹한 충돌(CM6b2):
   - 행 byte 왕복, 손상과 새 판 거부, 형상 byte 함수의 왕복(지형과 공용).
   - 변형 해시: 필드마다 다름, 충돌을 바꾸지 않는 값은 같음.
   - 컴포넌트: 행이 맞으면 행의 형상과 붙인 소스, 곡선이나 메시를 바꾸면 쓰지 않음, 되돌리면 다시 씀, 소스가 없는 메시(쿠킹 삼각형만)의 충돌, 행 없음.
   - 쿠커: 행의 byte가 런타임이 휜 형상을 구운 것과 같음, 행이 없는 경우마다, 저장 값의 수리, 복잡 충돌 메시와 충돌 LOD, 거부된 껍질과 넘친 형상의 경고(너겟 적중 포함)와 나머지 형상의 충돌, 키가 입력마다 바뀜(높이 그림 포함), 높이 그림으로 미는 메시의 상자와 삼각형이 쿠킹한 메시와 같음(충돌 LOD 셋, 복잡 충돌 메시), 밀지 않는 메시도 쿠킹한 충돌 LOD와 삼각형 순서까지 같음.
   - 레벨 끝단: 저장, 쿠킹, 로드 뒤 trace가 휜 도로에 맞음, 셀과 굽는 안쪽 레벨의 컴포넌트.
9. 라이트맵(CM6b3): 방향 옮기기는 무작위 곡선에서 유한 차분한 접선과 견준다(배율 1). 배율의 부호와 뒤집힌 경계에서 법선이 휜 삼각형의 바깥을 향한다. 추출과 지문의 시험은 Ignis 14.8.8절이다.
