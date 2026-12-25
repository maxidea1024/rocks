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

`SplineMeshCurve`는 위 값과 메시 bounds로 만드는 값 객체다. CPU 계산은 double이고 정점 셰이더(46.8절)는 같은 식의 float다.

1. **자리.** `RatioAlong(d)`는 메시 forward 축 값 d를 곡선 매개변수로 바꾼다: 경계 값이 있으면 `(d − min) / (max − min)`, 없으면 메시 상자의 forward 축 범위로 같은 식이다. 상자 두께가 1e-8 이하면 0이다.
2. **범위.** 경계 값이 없으면 [0, 1]이다. 있으면 메시 상자의 양 끝이 놓이는 자리이고 [−4, 4]로 자른다(UE `ComputeVisualMeshSplineTRange`). 경계의 max가 min보다 작으면 양 끝의 순서가 뒤집히므로 작은 쪽을 앞에 둔다(UE는 뒤집힌 채 두어 bounds가 어긋난다).
3. **위치와 방향**(A = 자리). Hermite 위치 `(2A³−3A²+1)P0 + (A³−2A²+A)T0 + (A³−A²)T1 + (−2A³+3A²)P1`와 그 미분이다. 범위 밖은 범위 끝의 위치에서 그 끝의 미분 방향으로 잇는다.
4. **단면.** X축 = normalize(up × 방향), Y축 = normalize(방향 × X축). 여기에 offset을 더하고 roll만큼 돌리고 배율을 둔다. roll, 배율, offset은 A(또는 smoothstep(A))로 직선 보간한다. A는 [0, 1]로 자르지 않는다(UE와 같다. smoothstep은 스스로 자른다).
5. **축 배치.** forward가 X면 (방향, X축, Y축), Y면 (Y축, 방향, X축), Z면 (X축, Y축, 방향)이 메시의 (x, y, z)다. forward 축의 배율은 1이다.
6. **점.** `Deform(p)`는 p의 forward 축 값으로 단면을 찾고, 그 축을 0으로 둔 p를 단면으로 옮긴다.

`SplineMeshSlice`는 축 벡터 셋, 배율, 원점이다. UE는 `FTransform`(quaternion)을 거친다. 방향과 up이 나란하면 X축과 Y축이 0 벡터가 되는데, quaternion으로 바꾸면 값이 정해지지 않는다. 축 벡터 그대로면 단면이 한 점으로 줄고 셰이더와 결과가 같다(ERD210). `ToTransform()`은 회전이 필요한 곳(캡슐)이 쓰고, 나란할 때는 방향만 맞춘 회전을 준다.

### 46.4 API

- `SetSpline(params)`가 모든 값을 한 번에 바꾼다. `SetStartAndEnd`, `SetStartPosition` 같은 UE setter마다의 함수도 둔다. 경계 값 둘은 함께 뜻이 있어 `SetSplineBoundaries(min, max)` 하나다. 각각 마지막 인자가 `SplineMeshUpdate {Now, Later}`(기본 `Now`)다. `Later`는 값만 바꾸고 `UpdateMesh()`가 한 번에 반영한다(UE `bUpdateMesh`, `UpdateMesh()`).
- 값이 같으면 아무것도 하지 않는다(UE는 setter마다 다르다). 비유한 값, 길이가 0인 up 방향, 1보다 작은 `polyteClusterBoundsScale`은 `InvalidArgument`이고 바뀌지 않는다.
- Mobility는 보지 않는다(UE와 같다).
- `Curve()`는 지금 값의 `SplineMeshCurve`다. 메시가 읽히지 않았으면 메시 상자가 0이다. 단면은 `Curve().SliceAt(d)`이고, 회전·배율·위치가 필요하면 `.ToTransform()`이 UE `CalcSliceTransform`의 값이다.
- **반영**(`UpdateMesh`): bounds 무효화, 휜 충돌 다시 만들기(46.5절), 렌더 상태 갱신, 물리 상태 다시 만들기, 내비게이션 알림. 메시를 읽었을 때(`OnLoadedMeshChanged`)와 같은 길이다. `Later`로 남은 변경은 등록할 때도 반영된다.
- **필드 직접 변경**(인스펙터, prefab override, undo): 생성 setter의 `Apply`가 값을 고르고 반영한다. up 방향은 단위 벡터로 만든다. 잘못된 값은 Warning `SplineMeshValue`(컴포넌트, 필드) 뒤 그 필드의 기본값으로 둔다. 저장 데이터를 읽었을 때도 등록할 때 같은 검사를 한다(43.2절 ERD163과 같은 규칙).

### 46.5 bounds, 충돌, 내비게이션, 천

**bounds**(UE `CalcBounds`, `Desc.cpp` `ComputeDistortedBounds`). 메시 상자에서 forward 축을 뺀 단면 상자를 범위의 양 끝과, 곡선의 x, y, z가 극값인 자리에 놓고 감싼다. 극값은 미분이 0인 자리다: `a A² + b A + c = 0`. UE는 `a`가 0이면 건너뛰는데, 양 끝 접선이 대칭인 활 모양이 정확히 그 경우라 꼭대기가 상자 밖으로 나간다. Rocks는 1차식의 근도 넣는다(ERD211). 구의 반지름은 상자의 대각선이다. `boundsScale`은 기반처럼 곱한다(UE는 이 컴포넌트에서만 무시한다). 메시가 없으면 위치의 점이다.

단면이 두 극값 사이에서 돌거나 커지는 몫은 UE처럼 넣지 않는다. roll이 큰 메시는 그만큼 상자 밖으로 나갈 수 있고 `boundsScale`로 넓힌다.

**충돌**(UE `RecreateCollision`). 메시의 충돌 형상을 휘어 이 컴포넌트의 형상으로 쓴다. `StaticMeshComponent`의 형상 읽기를 보호 virtual `CollisionShapes()`로 모으고 이 클래스가 바꾼 형상을 준다. 단순/복잡 규칙, 삼각형 재질, 질의 역할은 기반 그대로다. 형상은 반영 뒤 처음 물을 때 한 번 만들어 쥔다(충돌도 내비게이션도 천도 없는 메시는 만들지 않는다).

| 메시 형상 | 휜 형상 |
|---|---|
| 구 | 중심을 옮기고 반지름에 단면 배율의 가장 큰 절댓값을 곱한다 |
| 캡슐, 테이퍼드 캡슐 | 중심의 단면으로 옮기고 돌린다. 원통 길이는 옮긴 축 벡터의 길이, 반지름은 구와 같다 |
| 상자 | 꼭짓점 8개의 convex. 반폭은 1 cm 이상이다. 점마다 휜다 |
| 원기둥(Rocks 추가) | 양 끝 16각형의 convex. 점마다 휜다 |
| convex | 점마다 휜다 |
| 삼각형 | 정점마다 휜다. 순서와 슬롯은 그대로다. 두 단면 배율의 곱이 전 구간 음수면 삼각형을 뒤집는다 |

convex 하나는 휜 뒤에도 볼록 껍질이다. 많이 휘는 구간에 상자 하나짜리 충돌을 쓰면 안쪽이 메워진다. 그런 메시는 복잡 충돌을 쓰거나 충돌 상자를 forward 축으로 나눈다(UE와 같다).

**내비게이션**은 기반처럼 충돌 형상을 넣으므로 휜 형상이 그대로 들어간다. UE의 `NavCollision`은 Rocks에 없다(카탈로그).

**천 환경.** 정적 메시의 천 몫(`StaticMeshLoadInfo::clothEnvironment`)도 휜 값을 준다. `StaticMeshComponent::ClothEnvironment()`를 virtual로 두고 이 클래스가 휜 형상으로 만든 값을 준다. 원기둥은 천 환경 충돌이 쓰지 않아 휘지 않고 옮긴다.

### 46.6 쿠킹한 충돌

Release는 실행 중 convex 껍질과 메시 삼각형 형상을 만들지 않는다. 휜 형상은 컴포넌트마다 다르므로 메시 에셋의 쿠킹 형상을 쓸 수 없다. UE는 컴포넌트마다의 `BodySetup`을 쿠킹한다. Rocks는 레벨 쿠킹이 컴포넌트 행([레벨 패키지 7장](../LevelPackage/07-ComponentData.ko.md))으로 휜 형상을 담는다.

- 행은 지금 native 편집 데이터가 있는 형만 만든다. 이 컴포넌트에는 편집 소스가 없으므로, 편집 행 없이 쿠킹하는 쿠커를 레벨 패키지에 더한다(`LevelComponentDataCooker::CooksWithoutEditData`). 빈 편집 데이터를 저장하게 하지 않는다(ERD212).
- 쿠커는 메시 에셋의 충돌 형상을 읽어 런타임과 같은 `SplineMeshCurve`로 휘고 convex와 삼각형 형상을 굽는다. 행의 키는 양 끝 값, 메시 지문, 형식 판이다. `neverNeedsCookedCollisionData`, 충돌 없음(`NoCollision`이고 물리 상태를 늘 만들지도 않음), 메시 없음은 행이 없다.
- 행은 구운 때의 값(양 끝 값과 메시 충돌의 해시)을 갖는다. 실행 중에 곡선이나 메시를 바꾸면 해시가 어긋나 쓰지 않는다.
- Release에서 쓸 행이 없으면 구와 캡슐만 남고, convex나 삼각형이 있었으면 Warning `SplineMeshCollisionNotCooked`를 컴포넌트마다 한 번 남긴다. 실행 중에 만드는 스플라인 메시의 충돌은 구와 캡슐로 준비한다. 개발 구성은 늘 실행 중에 만든다.
- 배치 prefab이 펼친 컴포넌트는 레벨 행이 없다(레벨 패키지 7.3절). 같은 Warning이 나온다. prefab 패키지의 컴포넌트 행은 그 문서의 후속이다.

### 46.7 라이트맵과 path tracing

Ignis는 정적 메시를 월드 행렬 하나로 넣는다. 이 컴포넌트는 정점을 휜 메시를 따로 만들어 넣는다(위치, 법선, tangent). lightmap UV와 해상도 규칙은 정적 메시와 같다. 지문에 곡선 값을 넣는다. 그때까지 Ignis는 이 컴포넌트를 가림에도 라이트맵에도 넣지 않고 굽기 결과에 IGN010(detail 3)을 남긴다(곧은 메시로 굽지 않는다 — Ignis 14.8.4절). 다시 구울 물체 수에도 세지 않는다.

### 46.8 렌더(렌더러 개정과 함께)

`render-fu13`이 본선에 들어온 뒤 렌더러 문서에 새 장으로 설계한다. 정해 둔 것:
- 프리미티브 종류를 더한다(`RenderInstanceKind::SplineMesh`). 양 끝 값은 GPU Scene 행이 가리키는 버퍼의 원소 하나(float4 7개)다. 이전 프레임 값도 두어 velocity가 맞다.
- 정점 셰이더 공용 함수 `VertexInput/SplineMeshDeform.rsh`가 모든 pass의 메시 정점 가져오기에서 위치, 법선, tangent를 휜다. 배율이 음수면 법선 부호를 맞춘다.
- 시작 배율의 두 축 부호가 다르면 앞뒤를 뒤집어 그린다(UE `bReverseCulling`).
- 머티리얼 쓰임 `usedWithSplineMeshes`를 더한다.
- 이 단계 전에는 렌더 상태를 만들지 않는다. 곧은 메시를 잘못 그리지 않게 하기 위해서다(ERD155와 같다).

### 46.9 들이지 않은 UE 속성

| UE | 사유 |
|---|---|
| `bAllowSplineEditingPerInstance` | Blueprint 인스턴스 편집. Rocks는 prefab override가 필드마다 된다 |
| `VirtualTextureMainPassMaxDrawDistance` | 런타임 가상 텍스처(TN15) 때 |
| `HLODLayer` override·`IsRelevantForSplinePartitioning` | CR36·CM19 |
| `CachedMeshBodySetupGuid`·`FSplineMeshInstanceData` | 충돌은 반영 때 다시 만든다. 구성 스크립트 재실행은 필드 값이 대신한다 |
| 소켓 | Rocks `StaticMeshComponent`에 아직 소켓 조회가 없다. 생기면 단면으로 옮긴다(`SliceAt`) |
| 텍스처 스트리밍 배율 | 텍스처 스트리밍 단계(43.7절과 같다). 값은 휜 상자와 원래 상자 extent의 가장 큰 비다 |

### 46.10 단계, 결정, 시험

| 단계 | 내용 | 선행 |
|---|---|---|
| CM6b1 | 46.1–46.5절: 값, 계산, API, bounds, 충돌(실행 중), 내비게이션, 천. 렌더 상태는 만들지 않는다 | 없음 |
| CM6b2 | 46.6절 쿠킹한 충돌 | CM6b1 |
| CM6b3 | 46.7절 Ignis | CM6b1 |
| CM6b4 | 46.8절 렌더 | `render-fu13`, 렌더러 개정 |

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| ERD210 | 단면의 표현 | 축 벡터 셋과 배율 | quaternion을 거치면 방향과 up이 나란할 때 값이 정해지지 않고 셰이더와 갈린다 |
| ERD211 | bounds의 극값 | 1차식의 근도 넣는다 | UE는 접선이 대칭인 활 모양의 꼭대기를 상자에서 빠뜨린다. 보이는 메시가 잘려 나간다 |
| ERD212 | 쿠킹한 충돌의 자리 | 레벨 컴포넌트 행, 편집 행 없이 굽는 쿠커 | 형상이 컴포넌트마다 다르다. 빈 편집 데이터를 저장하는 것은 우회다 |
| ERD213 | Release의 실행 중 변경 | convex와 삼각형을 빼고 Warning | Release는 실행 중 형상을 만들지 않는다(PhysicsModule 7.1.30절) |

시험 `WorldIntegration/Tests/SplineMesh*Tests.cpp`(`SplineMesh_` 접두):
1. 계산: 곧은 곡선은 항등, 양 끝 단면, 축 셋의 배치, roll 90°, offset, 배율과 smoothstep, 범위 밖 잇기, 경계 값과 [−4, 4], 뒤집힌 경계, 두께 0 상자, up과 나란한 방향이 유한한 값. UE 식을 그대로 옮긴 참조 구현과 무작위 대조.
2. bounds: 곧은 곡선, 활 모양 꼭대기(ERD211), S자, 배율과 offset, 회전한 컴포넌트, `boundsScale`, 메시 없음. 무작위 곡선에서 중심선 전체와 양 끝 단면이 들어감(극값 사이에서 단면이 도는 몫은 46.5절대로 들지 않는다).
3. API: 값마다의 setter, `Later`와 `UpdateMesh`, 같은 값은 반영 없음, 잘못된 값 거부와 무변경, 필드 직접 변경의 정리와 Warning, 저장 왕복, 기본값.
4. 충돌: 형상 종류마다 휜 값, 원소 순서, 삼각형과 슬롯, 뒤집힌 배율, 복잡 충돌 규칙, trace가 휜 도로 위에 맞고 곧은 자리에는 없음, 뒤집은 단면의 도로, 곡선을 바꾼 뒤 body, 같은 값이면 body 그대로, 할당 실패.
5. 내비게이션 형상과 천 몫이 휜 값.
6. 렌더 상태를 만들지 않음(CM6b1).
