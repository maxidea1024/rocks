# 지형 — 8.13 spline 메시

[목차](README.ko.md) · [8.12 spline과 Splines 도구](08-SplineTools.ko.md)

### 8.13 spline 메시(TN10b)

지형 spline의 점에 교차로 같은 메시 하나를, segment를 따라 도로 같은 메시를 이어 놓는다. 휘는 메시 컴포넌트는 [EngineRuntime 46장](../EngineRuntime/46-SplineMesh.ko.md)이다. UE 줄 번호의 약자는 8.12절과 같다(`ST`, `SP`, `SR`).

#### 8.13.1 단계

| 단계 | 내용 | 끝난 상태 |
| --- | --- | --- |
| TN10b1 | 점과 segment의 메시 값, socket 연결, 그에 따른 곡선, 점의 래스터, 조작과 글 복사 | 교차로 메시의 socket에 길이 붙고, 교차로 안의 땅도 맞춰진다 |
| TN10b2 | 메시 놓기의 계산, 만든 메시를 담는 Actor, 갱신, 쿠킹 | 길이 화면(CM6b4 뒤), 충돌, 라이트맵, 게임에 있다 |
| TN10b3 | 도구와 Inspector, 눌러 고르기, `SplineComponent`로 복사하기 | viewport에서 모두 조작한다 |

두지 않는 것:

- **"Update Spline Mesh Levels"**(ST:754). 만든 메시를 맞는 레벨로 옮기는 단추다. Rocks는 갱신이 늘 맞는 자리에 둔다.
- **편집용 메시** `SplineEditorMesh`(SP:3150). 메시가 없는 segment를 누르게 하려고 놓는 것이다. Rocks는 면을 직접 그리고 고른다(8.12.5절).
- `UControlPointMeshComponent`와 짝이 되는 클래스. 기본 충돌이 다를 뿐이라 `StaticMeshComponent`에 값을 적는다.
- virtual texture와 HLOD 값. 그 기능(TN14, TN15)과 함께 더한다.

#### 8.13.2 데이터(TN10b1)

메시는 World의 다른 컴포넌트처럼 `SoftObjectRef<StaticMesh>`다. 모두 EditorOnly이고, 게임에는 만든 컴포넌트만 간다.

| 타입 | 더하는 필드 |
| --- | --- |
| `TerrainSplinePoint` | `meshOffset`(0, "Mesh Vertical Offset"), `layerName`, `raisesTerrain`과 `lowersTerrain`(참), `mesh`, `materialOverrides`, `meshScale`(1, 1, 1), `rendering` |
| `TerrainSplineSegment` | `meshes`(`TerrainSplineSegmentMesh` 배열, "Spline Meshes"), `randomSeed`(만들 때 정한다), `rendering` |
| `TerrainSplineSegmentMesh` | `mesh`, `materialOverrides`, `centersHorizontally`(참, "Center Horizontally"), `centerAdjust`(0, 0), `scalesToWidth`(참), `keepsHeight`(거짓, "No Z Scaling". `scalesToWidth`일 때만), `scale`(1, 1, 1), `forwardAxis`(X), `upAxis`(Z) |
| `TerrainSplineConnection` | `socketName`, 그리고 숨은 값 `socketLocation`과 `socketRotation` |
| `TerrainSplineMeshSettings`(점과 segment의 `rendering`) | `castShadow`(참), `hiddenInGame`(거짓), `placesInRegions`(참, "Place Spline Meshes in Streaming Levels"), `maxDrawDistance`(0, "Max Draw Distance"), `translucencySortPriority`(0), `renderCustomDepth`, `customDepthStencilWriteMask`, `customDepthStencilValue`, `collision`(`BodyCollisionDefaults`, 기본 BlockAll) |

- **숨은 socket 값**은 메시 좌표의 socket 자리와 회전이다. 그래서 곡선, 그리기, 래스터는 메시 에셋을 읽지 않는다. 고를 때와, 메시 에셋이 바뀔 때 다시 적는다. 이름이 비면 뜻이 없다.
- **값 사본.** `TerrainSplineNetwork`의 점과 segment는 조작마다 여러 번 복사한다. 배열이 든 메시 값은 바꾸지 않는 공유 값(`SharedPtr<const TerrainSplinePointMesh>`, `SharedPtr<const TerrainSplineSegmentMeshes>`)으로 갖고, 같은지는 내용으로 본다. 메시가 하나도 없고 나머지가 기본값이면 null이다.
- **난수 seed**는 segment를 만들 때 객체 이름의 해시로 정한다(UE는 `FMath::Rand`). 같은 조작이 같은 결과를 낸다. 나눈 segment는 새 seed를 받고, 복사한 segment는 원본의 것을 갖는다.
- `forwardAxis`와 `upAxis`가 같은 메시는 쓰지 않는다(SP:3050). Inspector의 그 줄에 까닭을 보인다.

**연결 자리.** socket이 있으면 segment의 끝은 socket의 것이다: 변환 = socket × (점의 회전, 자리, `meshScale`). 회전은 정규화한다. 폭, 감쇠, roll의 식은 그대로고 앞쪽과 roll만 socket의 회전에서 온다(SP:2060–2087).

**점의 모양**(SP:2535–2600). 메시가 있고 이어진 segment가 있으면 연결마다 단면 하나를 낸다. 자리와 회전은 연결 자리고 폭과 감쇠는 점의 값이다. 점에서 본 yaw의 순서로 놓는다. 메시가 없으면 지금처럼 하나다. `TerrainSplineShape`가 `Point(i)`와 함께 `PointSides(i)`(단면의 목록)를 준다. 그리기는 단면마다 한다.

**점의 래스터**(SR:387–490). 단면이 둘 이상인 점만 한다. 이웃한 단면 (i, j)마다(마지막 다음은 처음) 삼각형 넷이다: (가운데, i의 오른쪽, j의 왼쪽), (가운데, j의 왼쪽, j의 오른쪽), 그리고 i의 오른쪽과 j의 왼쪽 사이의 감쇠 둘. 가운데는 점의 자리다. 높이의 합치기, 칠, 변조는 segment와 같다. 점들을 먼저 하고 segment를 한다: 겹치면 segment가 이긴다.

#### 8.13.3 socket 고르기와 조작(TN10b1)

- **가장 좋은 socket**(SP:2010). 먼 끝을 향한 점수 = (|먼 끝 − 점| − |먼 끝 − socket|) · |dot(먼 끝 − socket 자리, socket의 앞쪽)|. 가장 큰 것이고, socket이 없으면 없음이다. 두 점이 모두 메시를 가지면 먼 끝의 자리는 그쪽의 지금 연결 자리다.
- **다시 고르기**(`AutoSetConnections` — SP:2190). 이름이 지금 메시에 없는 연결만, 또는 모두를 다시 고른다. 바뀐 연결은 접선 길이를 양수로 하고, socket이 없어졌으면 먼 끝을 향하게 부호를 고른다. `AutoFlipTangents`는 socket이 없는 끝만 뒤집는다.
- **적어 둔 자리는 늘 지금 메시의 것이다.** 이름이 있는 연결은 다시 고르지 않아도 자리와 회전을 새로 적고 접선 길이를 양수로 한다(UE는 segment를 고칠 때 양수로 한다). 고친 Transaction 안, 메시 에셋이 바뀐 뒤, 레벨을 연 뒤, undo와 redo가 연결을 되돌린 뒤, 붙여 넣은 network가 그때다. 메시를 읽지 못하면 적힌 값을 두고 메시마다 한 번 Warning을 남긴다.
- socket의 목록은 메시 에셋에 있으므로 묻는 곳을 인터페이스 `TerrainSplineMeshSource`로 둔다. 에디터가 에셋을 열어 답한다(8.12.3절의 변조와 같다). 답은 socket들이다. 에디터의 정적 메시 패키지에는 LOD가 없으므로 원본 상자와 머티리얼 칸 수는 여기서 답하지 않고, 메시를 놓을 때(8.13.4절) World의 AssetManager가 연 메시에서 읽는다.

`TerrainSplineEdit`에서 바뀌는 것:

| 조작 | 하는 일 |
| --- | --- |
| `Open(world, terrain, meshes)` | 메시를 묻는 곳을 함께 받는다. 없으면(null) socket을 고치지 않는다 |
| `Join` | 두 끝의 socket을 고르고, 옵션과 함께 메시 목록과 `rendering`도 복사한다(ST:143–190) |
| `Split` | 두 segment가 메시 목록과 `rendering`을 갖는다. 새 점은 메시가 없다. 바깥 끝의 socket은 그대로다 |
| `Flip`, `DeletePoint`의 잇기 | 연결을 통째로 옮기므로 socket이 따라간다 |
| `AutoRotate` | 이웃의 방향과 견주는 앞쪽이 socket의 것이고, 이웃의 자리는 그쪽 연결 자리다(SP:2089–2170) |
| `SetConnections(point, includingValid)` | 위의 다시 고르기다. 점을 옮기거나 돌린 뒤 도구가 모두(참)로 부른다(`bAutoChangeConnectionsOnMove`의 기본값은 켜짐 — ST:697, 1498, 1660) |
| `CopyPart`, `AddNetwork`, 글 | 모두 담는다. 글의 판은 2다. 1도 읽는다(메시가 없는 spline) |

읽지 못한 메시(에셋이 없거나 깨짐)의 연결은 고치지 않는다. 숨은 값이 남아 있으므로 모양도 그대로다.

**Inspector에서 메시를 바꿀 때.** 점의 `mesh`를 바꾸면 Transaction이 닫히기 전에 병합 처리기가 그 지형의 연결을 "없어진 이름만" 다시 고른다. segment 끝의 socket 이름을 바꿔도 같다: 메시에 있는 이름이면 숨은 자리만 새로 적고, 없는 이름이면 가장 좋은 것으로 바꾼다. 같은 Transaction에 기록되므로 undo하면 메시와 socket이 함께 돌아온다. 레벨을 열거나 메시 에셋이 바뀌면 모든 연결을 같은 규칙으로 보고, undo 기록 없이 고친다.

#### 8.13.4 메시 놓기의 계산(TN10b2)

`PlanTerrainSplineMeshes(network, boxes, out)`이 놓을 메시의 목록을 낸다. World를 모르는 순수 함수다. 식은 UE 그대로다(SP:3096–3500). 메시의 상자는 `TerrainSplineMeshBoxes`가 답한다.

쓸 메시는 `mesh`가 있고, 앞 축과 위 축이 다르고, `scale`의 세 값이 모두 0.0001보다 큰(절댓값) 항목이다(UE `FLandscapeSplineMeshEntry::IsValid`).

**segment 하나.** 길이가 0보다 크고, 두 폭 가운데 하나가 0보다 크고, 쓸 메시가 있을 때다.

1. 길이를 채운다. t = 0에서 시작해 메시를 하나씩 고른다. 번호 = 버림(난수 · 쓸 메시 수)이고 난수는 UE `FRandomStream`과 같은 순서다(`LcgFractionStream`).
   - 폭 W = 두 끝 폭의 코사인 보간(t). 옆 축 = 앞 축 × 위 축.
   - 배율 = `scale`. `scalesToWidth`면 W / (상자의 옆 축 반 길이)를 모든 축에 곱한다. `keepsHeight`면 메시의 X와 Y에만 곱한다. 위 축이 Z가 아니어도 그대로 두는 것은 Z다(UE `bNoZScaling`).
   - 메시의 길이 = |상자의 앞 축 길이 · 배율|, t의 폭 = 길이 / 전체 길이. 끝을 넘지 않으면 실제 곡선 길이로 두 번 고친다.
   - 처음이 아니고 (1 − t) < (t + 폭 − 1)이면 더 넣지 않는다. 남은 틈보다 넘치는 쪽이 크다는 뜻이다.
   - 한 segment에 20개까지다.
2. 넣은 폭의 합으로 나눠 t를 0–1에 맞춘다. 이웃한 메시는 틈 없이 이어진다.
3. 메시마다 곡선의 두 자리와 접선(도함수 × t의 폭), roll, 단면의 배율과 자리를 정한다.
   - roll은 두 끝의 코사인 보간이다. 앞 축과 위 축이 (X, Y), (Y, Z), (Z, X)면 −90도를 더한다.
   - 단면의 자리는 메시의 단면 두 축(첫째 a, 둘째 b)으로 구한다. 보통은 a가 옆이고 b가 위다: a = `centerAdjust.x` − c, b = `centerAdjust.y`. −90도를 더하는 축에서는 a가 위고 b가 왼쪽이다: a = `centerAdjust.y`, b = −`centerAdjust.x` − c. c는 `centersHorizontally`일 때 상자 가운데의 옆 축 값이고 아니면 0이다.
   - (a, b)에 단면의 배율을 곱하고, 메시를 돌린 roll만큼 돌려 곡선의 단면으로 옮긴다. `meshOffset`의 코사인 보간은 길의 위쪽에 더한다. 길의 위쪽은 −90도를 더하지 않은 roll만큼 기운 위다.
   - 단면의 위쪽은 (0, 0, 1)이다. 앞 축의 배율이 음수면 시작과 끝을 바꾼다.
4. 컴포넌트의 자리는 두 끝의 가운데다. 곡선 값은 그 자리에서 잰다.

**점 하나.** 메시가 있으면 (자리, 회전, `meshScale`)에 `StaticMeshComponent` 하나다.

단면의 자리를 돌리는 식은 UE와 다르다(11.2절). UE는 도를 받는 `GetRotated`에 radian을 넘겨 거의 돌지 않는다(SP:3447). 그래서 기운 길에서 가운데가 어긋나고, −90도를 더하는 축에서는 옆 대신 위로 옮긴다. Rocks는 바르게 돌린다.

상자는 확장하지 않은 원본 상자다(46.3절). 쿠킹한 메시에만 있으므로 World의 `AssetManager`로 읽는다. 편집한 메시를 저장하기 전의 상자는 쓰지 않는다: 놓인 컴포넌트도 저장된 메시를 그린다.

| 답 | 하는 일 |
| --- | --- |
| 상자 | 놓는다 |
| `NotReady` | 읽는 중이다. 그 segment는 이미 만든 것을 그대로 두고, 다 읽은 뒤 다시 계산한다 |
| 그 밖의 오류 | 그 segment는 이미 만든 것을 그대로 두고 문제 목록에 넣는다 |
| 앞 축이나 옆 축의 길이가 0인 상자 | 그 항목을 빼고 고른다. 문제 목록에 넣는다 |

결과가 유한하지 않은 segment도 이미 만든 것을 그대로 두고 문제 목록에 넣는다. 점의 메시는 상자가 필요 없다.

#### 8.13.5 만든 메시를 담는 Actor(TN10b2, TND35)

UE는 만든 컴포넌트를 지형 Actor의 spline component에 붙이고, World Partition이면 쿠킹 전에 따로 돌리는 builder가 셀마다 `ALandscapeSplineMeshesActor`로 복사한다. Rocks는 처음부터 `TerrainSplineMeshesActor`에 만든다. 갱신이 곧 builder다.

| 지형 | Actor |
| --- | --- |
| region이 없다 | 하나. 늘 로드된다 |
| region이 있다 | 메시의 자리가 드는 칸마다 하나. `spatiallyLoaded`, `runtimeGrid`, `worldLayers`는 region처럼 주인에서 받는다(9.8.2절). `placesInRegions`가 꺼진 것은 늘 로드되는 하나에 모은다 |

- **지형 Actor에 두지 않는 까닭.** 만든 것은 spline에서 구하는 값이라 undo에 기록하지 않는다. 지형이나 region의 삭제와 되살리기는 그 Actor의 컴포넌트를 통째로 기록하므로, 거기 섞으면 되살아난 것과 다시 만든 것이 겹친다. Inspector의 컴포넌트 목록에도 수백 개가 섞이지 않는다.
- **저장한다.** 쿠킹, 충돌 행(46.6절), 라이트맵, 내비게이션이 저장된 컴포넌트를 읽는다.
- **정체성이 바뀌지 않는다.** Actor의 GUID는 (지형 GUID, 칸)의 해시다. 컴포넌트는 출처(점이나 segment의 이름과 번호)로 찾아 값만 고친다. 그래서 길을 고쳐도 구운 라이트맵이 이어지고, 모양이 바뀐 것은 라이트맵 지문이 알아본다. segment를 지웠다가 되돌리면 컴포넌트가 새로 생기므로 그 라이트맵은 다시 굽는다.
- 사용자가 고르거나 고칠 수 없다: `IsListedInOutliner`가 거짓이고 피커에 없다. 화면에서 만든 메시를 누르면 지형이 골라진다. 새 virtual `Actor::PickTarget()`(기본은 자신)을 viewport가 따른다([RocksStrata 42.9절](../RocksStrata/42-LevelViewportEditing.ko.md) 4).
- 필드는 모두 EditorOnly다: `terrainGuid`, `cell`, `isCell`(칸의 것인지, 늘 로드되는 하나인지), 출처 목록 `meshes`. 출처 하나(`TerrainSplineMeshRecord`)는 컴포넌트의 약한 참조, 점이나 segment의 이름, 번호, 넣은 값의 해시다. 주인은 `terrainGuid`로 지형 색인에서 찾는다. 지형을 지웠다가 되돌려도 끊기지 않는다.
- root는 Static이다. 방향과 크기는 spline component와 같다. 자리는 칸의 것이면 그 칸 땅의 가운데(지형 좌표의 높이 0), 아니면 spline component의 자리다. 스트리밍 셀은 저장할 때 읽혀 있는 메시의 상자로 정하고, 읽히지 않았으면 root의 자리로 정한다. 그래서 메시를 읽기 전에 저장해도 셀이 맞다. UE도 셀의 가운데에 만든다(`UActorPartitionSubsystem`).

#### 8.13.6 갱신(TN10b2)

`TerrainSplineMeshUpdate::Process(world, terrainGuid, boxes, sink, outcome)`이다. `TerrainTools`에 둔다.

1. 주인과 spline component를 찾는다. 없으면 그 지형의 Actor를 모두 없애고 끝난다.
2. 계산한다. 메시를 읽지 못한 점과 segment는 문제 목록에 넣고, 이미 만든 것을 그대로 둔다.
3. 놓을 것을 Actor와 출처로 나눠 지금 것과 견준다. 출처가 같으면 값의 해시가 다를 때만 값을 다시 넣고, 없으면 만들고, 남으면 없앤다. 칸이 바뀐 것은 새 Actor에 만들고 옛것을 없앤다. 빈 Actor는 없앤다.
4. 모두 같으면 아무것도 쓰지 않는다. 레벨이 바뀐 것으로 표시되지 않는다.

- 계산을 모두 한 뒤에 쓴다. 없애기와 만들기는 sink의 목록 함수로 종류마다 한 번이다.
- **기록하지 않는다.** 그래서 열린 Transaction이나 끌기 안에서는 돌지 않는다. 에디터의 `TerrainEditorSplineMeshUpdate`가 병합 처리기 다음 차례의 Tick에서 기록 없는 구간을 열고 부른다. sink는 기록하지 않는 구간에서만 구조를 바꾸는 `TerrainEditorUnrecordedSink`다. 바뀐 Actor의 패키지는 저장할 것으로 표시한다. 끄는 동안은 선만 따라오고, 메시는 놓은 다음 프레임에 바뀐다. UE는 끄는 내내 옮긴다.
- **저장 전에는 남은 것을 끝낸다.** 읽는 중인 메시는 기다린다. 자동 저장의 사본은 기다리지 않는다. 끝내지 못했으면 옛 메시로 저장된다고 Warning 하나를 남기고, 다음에 레벨을 열 때 맞춘다.
- **메시를 읽는 곳**은 World의 컴포넌트가 쓰는 `AssetManager`다(`TerrainSplineWorldMeshBoxes`). 처음 물으면 읽기 시작하고 `NotReady`를 답한다. 다 읽으면 번호(`ReadySerial`)가 오르고, 그 지형을 다시 계산한다. 번호가 그대로면 다시 묻지 않는다. 읽지 못한 메시는 그 패키지가 바뀌거나 저장할 때 다시 읽는다. 읽은 뒤에는 상자만 두고 에셋을 놓는다.
- **편집 World 없이 도는 도구**(레벨을 만들어 저장하는 commandlet, 자동화, 절차 생성)는 에셋을 읽는 곳이 없어 위의 소스가 `DependencyFailed`로 답한다. 이런 도구는 에디터 패키지로 답하는 `TerrainPackageSplineMeshBoxes`를 쓴다. 칠 layer의 `TerrainPackageLayers`(14.7.5절)와 같은 자리다.
  - 에디터 메시 패키지에는 렌더 데이터가 없다. 그래서 MeshTools의 `BuildStaticMeshBounds`가 쿠킹과 같은 입력 선택(LOD 그룹, 플랫폼 값)과 빌드로 LOD 0을 만들어 잰다. 높이 그림으로 미는 메시(Polyte 9.8절)는 민 모양까지, 조립 메시(Polyte 11.7절)는 부품까지 담는다. 값은 같은 프로파일로 쿠킹한 `renderData.box`·`sphereRadius`와 bit까지 같다. 소스의 위치에서 바로 재면 `buildScale`과 변위가 빠져 다르다.
  - 프로파일은 만드는 쪽이 준다. 에디터와 같은 호스트 프로파일을 쓴다.
  - 처음 물을 때 빌드하고 답과 실패를 적어 둔다. 늘 바로 답하므로 `NotReady`가 없다.
- **옛 메시가 화면에 있는 동안.** 메시 에셋을 고쳐 저장해도 World의 컴포넌트는 쥐고 있던 옛 판을 레벨을 닫을 때까지 쓴다. 그동안은 상자도 옛것이라 화면의 메시와 간격이 맞는다. 레벨을 다시 열면 둘 다 새것이 되고, 간격이 달라졌으면 레벨이 바뀐 것으로 표시된다.
- **저장 hook은 World를 정리하고 끝난다**(`World::Settle`). 메시를 없앤 채로 끝나면 그 저장이 Busy로 실패한다. 자동 저장의 사본은 실패한 메시를 다시 읽지도 않는다.
- **구하지 못한 메시의 자리.** Actor는 root를 둔 자리(`origin`, spline 좌표)를 적어 둔다. 격자가 바뀌어 root가 옮겨 가면, 이번에 구하지 못해 그대로 둔 메시는 그만큼 거꾸로 옮겨 제자리에 둔다.
- **범위 밖의 설정**(음수나 유한하지 않은 그리기 거리, 0–255 밖의 stencil)은 넣을 때 자른다. UE의 stencil setter와 같다.
- **머티리얼 덮어쓰기**가 컴포넌트의 슬롯 상한(64)을 넘으면 넘는 것은 쓰지 않는다. 메시의 슬롯도 그 수까지다.
- **지형의 값은 살핀다.** 지형의 자리, region의 격자, 스트리밍 값, spline component의 자리는 요청 없이 Tick마다 해시(`OwnerKey`)를 견줘 알아챈다. 값을 바꾸는 길이 여럿이라(Inspector, gizmo, undo) 길마다 요청을 걸면 빠지는 것이 생긴다.
- **언제.** 지형 색인의 요청을 spline layer와 나눠 쓴다. `RequestSplineUpdate` 하나가 두 번호를 함께 올리고, 끝내는 것은 따로다(`FinishSplineMeshUpdate`). 메시만 낡으면 `RequestSplineMeshUpdate`다. layer가 없는 지형도 메시는 만든다. 요청은 8.12.3절의 테이블에 다음을 더한다.

| 일 | 요청 |
| --- | --- |
| 쓰는 메시 에셋을 저장했거나 다시 가져옴 | 상자를 읽어 둔 메시면 모든 지형. socket의 숨은 값은 8.13.3절이 다시 적는다 |
| 지형 Actor를 옮기거나 돌리거나 크기를 바꿈 | 그 지형(값을 살핀다) |
| region의 격자나 `newRegionsSpatiallyLoaded`, `runtimeGrid`, `worldLayers`가 바뀜 | 그 지형(값을 살핀다) |
| 주인 없는 `TerrainSplineMeshesActor`가 있음(지형을 지움) | 그것을 없앤다 |

- 문제는 처음 나왔을 때 한 번만 로그에 남긴다. 읽지 못한 메시와 유한하지 않은 자리는 Error, 납작한 메시는 Warning이다. 없어졌다가 다시 나오면 다시 남긴다. 패널에서는 spline layer의 문제와 같은 자리에 보인다. layer의 문제가 갱신을 막은 것이면 그것이 먼저다.
- 지형의 Resize와 격자 바꾸기는 따로 할 일이 없다. 새 지형의 spline이 새 메시를 만들고, 옛 지형의 것은 주인이 없어져 사라진다.

#### 8.13.7 쿠킹과 실행(TN10b2)

만든 Actor와 컴포넌트는 보통의 것이다. 셀은 Actor의 상자로 정하고(월드 스트리밍 3.3절), 휜 충돌은 46.6절의 행으로 굽는다. spline 데이터와 출처 목록은 EditorOnly라 빠진다. 충돌이 없는 메시는 46.6절의 규칙대로 굽지 않는다. `hiddenInGame`인 메시는 보이지 않아도 부딪히므로 굽는다.

실행 중에 지형 spline을 고치는 길은 없다(UE와 같다).

#### 8.13.8 도구와 화면(TN10b3)

- **누르기.** 점의 메시를 누르면 그 점, segment의 메시를 누르면 그 segment를 고른다(ST:1002). 점, 선, 면(8.12.5절)에 맞은 것이 없을 때 본다. 그래서 길 폭보다 넓은 메시와 큰 교차로도 눌린다.
  - 메시는 화면의 GPU picking으로 찾는다. 모드가 클릭을 넘기고, 답(맞은 컴포넌트)을 `EditorMode::OnPicked`로 받는다([RocksStrata 51.5절](../RocksStrata/51-EditorModes.ko.md)). 지형이 앞을 가린 메시는 맞지 않는다.
  - 컴포넌트가 든 `TerrainSplineMeshesActor`의 기록에서 출처의 이름을 찾고, 그 지형의 점이나 segment 객체를 고른다. 방금 지워 출처가 없으면 빈 곳을 누른 것과 같다.
  - 만든 메시가 아닌 것이나 빈 곳이면 고른 것을 놓는다. Shift를 눌렀으면 그대로 둔다. Actor는 고르지 않는다.
  - Shift와 gizmo의 규칙은 점과 선을 누를 때와 같다.
- **점을 옮기거나 돌리면** 걸음마다 고른 점에 이어진 연결을 모두 다시 고른다(`SetConnections(점, 참)` — ST:1660). 메시가 없는 점도 접선의 부호를 다시 고른다. Alt 끌기로 만든 점도 같다. 점을 더하거나 이을 때는 `Join`이 이미 고른다. R, T, End는 다시 고르지 않는다(UE와 같다).
- **새 점은 메시를 받지 않는다**(`bCopyMeshToNewControlPoint`의 기본값은 꺼짐). Alt 끌기로 만든 점도 같다.
- **접선 손잡이**는 연결 자리에서 socket의 앞쪽으로 놓인다(ST:1575). socket에 붙은 끝의 길이는 늘 양수다.
- **Inspector.** 값은 묶음 "Terrain Spline Meshes"에 있다. 이름과 툴팁은 UE의 것에서 "Landscape"만 바꾼다. segment의 "Start"와 "End" 아래의 "Socket Name"은 그 점 메시의 socket을 고르는 목록이다(UE는 이름을 적는 칸이다. 배치가 주는 후보 — RocksStrata 29장 ST6d15).
  - segment를 여럿 골랐으면 모든 점의 메시에 있는 이름만 낸다.
  - 맨 앞은 "None"이다. 메시에 socket이 없거나 메시가 없을 때의 값이고, socket이 있는데 고르면 가장 맞는 것을 다시 고른다(UE에서 이름을 지운 것과 같다).
  - 지금 이름이 목록에 없으면 까닭을 붙여 맨 앞에 보인다: "(missing)", 점에 메시가 없으면 "(no mesh)", 메시를 읽지 못했으면 "(mesh not loaded)".
  - 고르면 8.13.3절의 처리가 같은 Transaction에서 숨은 값과 접선 길이의 부호를 맞춘다.
- **패널.** 메시를 읽지 못했으면 spline layer의 문제와 같은 자리에 Error로 보인다.
- **`SplineComponent`로 복사하기**(`CopyTerrainSpline(network, componentToWorld, segment, SplineComponent&)` — SP:804). segment 하나를 지나는 길을 하나의 spline으로 만든다. UE처럼 화면에는 없는 함수다.
  - 길은 segment의 양쪽으로 갈림길(셋 이상 이어진 점)이나 끝까지다. 방향은 8.12.5절의 "차례"와 같다: 번호가 가장 작은 segment를 시작에서 끝으로 지난다. 그 segment로 돌아오면 고리고, 닫힌 spline이 된다. 갈림길을 거쳐 그 자리로 돌아와도 고리다.
  - 점마다 도착과 출발 접선을 적으므로 World에서 곡선이 같다. 거꾸로 지나는 segment는 두 접선의 부호를 바꾼다.
  - 점의 메시에서 들어온 socket과 나가는 socket의 자리가 다르면 점을 둘 두고 그 사이를 곧게 잇는다.
  - 폭과 roll은 옮기지 않는다(UE와 같다). UE는 만든 메시의 자리마다 점을 두어 메시가 없으면 아무것도 나오지 않는다. 여기서는 곡선에서 바로 얻으므로 메시가 필요 없다.
  - 이음을 읽는 `TerrainSplineLinks`를 TerrainEditor에서 TerrainTools의 공개 헤더로 옮긴다. 손상된 segment(점이 없음) 앞에서도 길이 끝난다. 두 끝이 같은 점인 segment도 손상된 것이라 `InvalidArgument`다. `componentToWorld`는 `TerrainSplineEdit::ComponentToWorld()`와 같은 행렬이다.

#### 8.13.9 시험

- **연결**: UE 식을 옮긴 참조와 대조(메시 배율이 축마다 다를 때, 돌린 socket), socket 고르기의 점수와 동점, 이름이 없어진 socket, 메시를 뗐을 때의 접선 부호, 숨은 값이 다시 적힘.
- **점의 래스터**: 단면 둘, 셋, 넷의 높이와 칠을 손으로 구한 값과 대조, yaw가 ±180도 근처, segment가 위에 덮음, 옵션 끔, 칸 경계.
- **놓기**: UE 식을 옮긴 참조와 무작위로 대조(축 여섯 쌍, 폭이 변함, 난수로 고름, 음수 배율, 20개 상한), 이웃한 메시의 끝과 시작이 같음, 확장한 상자가 아니라 원본 상자로 이음, 쓸 수 없는 메시.
- **갱신**: 만들기, 값만 고치기(객체가 그대로), 줄이기, 두 번째는 아무것도 쓰지 않음, undo와 redo 뒤의 같은 정체성, 지형을 지우고 되돌리기, 칸을 넘어 옮기기, 칸마다 root의 자리, 격자 바꾸기, 돌리고 키우고 뒤집은 지형, 읽는 중에 격자를 바꿔도 제자리, 범위 밖의 설정, 저장 전에 없앤 뒤 정리됨, `placesInRegions`, 읽지 못한 메시의 것이 남음, 저장하고 다시 열어 바뀐 것이 없음, 열린 Transaction 안에서는 돌지 않음.
- **쿠킹**: 셀마다 자기 메시와 충돌 행, spline 데이터가 빠짐, 쿠킹한 길 위로 trace, 셀을 내렸다 다시 올리기.
- **메시의 상자**: 읽는 중과 다 읽은 뒤, 기다려 읽기, 바뀐 패키지, 읽지 못한 메시와 다시 읽기, 에셋을 읽는 곳이 없는 World, 읽는 도중에 없어진 소스. 에디터 패키지로 답한 상자가 쿠킹한 메시를 읽은 World의 답과 같음(LOD가 여럿, 민 메시, 조립 메시, 빈 메시, 메시가 아닌 에셋, 없는 에셋).
- **viewport**: `PickTarget`이 다른 Actor, 없음, 지워지는 Actor일 때의 클릭과 사각형 선택.
- **도구**: 실제 viewport 입력으로 메시를 눌러 고르기, 옮긴 뒤의 socket, 접선 손잡이, Inspector로 메시를 바꾸고 undo, 글의 왕복과 판 1, `SplineComponent`로 복사한 곡선.
- **끝 확인**: 산맥 장면에 도로와 교차로를 놓은 그림(CM6b4 뒤).
