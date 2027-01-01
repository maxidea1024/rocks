# 4. ProceduralMeshComponent

[목차](README.ko.md)

## 4.1 데이터와 함수(DM3)

`ProceduralMeshComponent : MeshComponent`다. `sections_`(구간 배열)와 `collisionConvexes_`(볼록 충돌 배열, 원소는 점 배열을 가진 구조체)를 저장한다.

| 함수 | 내용 |
|---|---|
| `CreateMeshSection(index, streams, indices, collision)` | 구간을 만들거나 바꾼다. 배열이 짧으면 빈 구간으로 늘린다 |
| `UpdateMeshSection(index, streams)` | 정점만 바꾼다. 삼각형은 그대로다 |
| `ClearMeshSection(index)`, `ClearAllMeshSections()` | 구간을 비운다(번호는 그대로), 모두 지운다 |
| `SetMeshSectionVisible(index, visible)`, `IsMeshSectionVisible(index)` | 그리기만 끈다. 충돌은 그대로다(UE와 같다) |
| `NumSections()`, `MeshSection(index)`, `SetMeshSection(index, section)` | 구간 읽기와 통째로 넣기 |
| `AddCollisionConvexMesh(points)`, `ClearCollisionConvexMeshes()`, `SetCollisionConvexMeshes(list)` | 볼록 충돌 |
| `useComplexAsSimpleCollision`(기본 참) | 삼각형을 단순 충돌로도 쓴다. 이 컴포넌트를 물리로 움직이려면 끄고 볼록 충돌을 넣는다 |
| `useAsyncCooking`(기본 거짓) | 4.6절 |

규칙:

- `index`가 음수이거나 `MaxMaterialSlots` 이상이면 `InvalidArgument`다. 갱신·비우기·보이기는 없는 번호면 `NotFound`다(UE는 조용히 넘어간다). 묻는 함수는 없는 번호에 거짓이나 null을 준다.
- 볼록은 점이 4–65,535개이고 부피가 있어야 한다. 아니면 `InvalidArgument`다(UE `AddCollisionConvexMesh`는 점이 적으면 조용히 버리고 `SetCollisionConvexMeshes`는 그대로 넣는다). 부피는 가장 먼 두 점, 그 선에서 가장 먼 점, 그 평면에서 가장 먼 점으로 잰다. 두께가 0.01 cm보다, 원점에서 멀면 거리의 10만분의 1보다 두꺼워야 한다. 볼록은 65,534개까지다(넘으면 `CapacityExceeded`).
- 버린 삼각형이 있으면 함수마다 Warning 하나다.
- 선형 색 입력은 스크립트 함수(4.5절)가 `Color`로 바꾼다. sRGB로 바꿀지는 인자다. UE의 기본값은 만들기가 거짓, 갱신이 참이다. 같은 색을 만들고 갱신하면 화면이 달라지므로 Rocks는 둘 다 거짓이다.
- 모든 변경은 실패하면 앞 상태를 지킨다. 저장한 값이 바뀌면 필드 변경을 알린다. 충돌을 먼저 바꾸고 알리므로, 알림을 받은 코드가 새 형상에 ray를 쏠 수 있다.
- 구간마다 상자를 저장하지 않는 필드로 둔다(DMD10). 등록할 때와 편집·되돌리기 뒤에 다시 센다.
- 저장할 수 있는 구간의 크기는 정점과 번호가 각각 1,048,576개다(필드의 `MaxElements`). 삼각형으로는 349,525개다. 더 크면 저장이 오류다. 실행 중에만 쓰는 구간에는 상한이 없다.
- 읽어 온 데이터는 등록할 때 검사한다. 범위 밖 번호나 3의 배수가 아닌 번호 수가 있는 구간은 Error를 남기고 그리기와 충돌에서 뺀다. 부피 없는 볼록체도 Error를 남기고 뺀다. 값은 지우지 않는다. 편집으로 다시 검사할 때는 문제가 달라졌을 때만 알린다.

## 4.2 경계와 재질

- 경계(`TryLocalBounds`)는 모든 구간 상자의 합이다. 숨긴 구간도 넣는다(UE와 같다). 볼록 충돌은 넣지 않는다. 구간이 없으면 원점의 크기 0 상자다.
- 재질 슬롯 수는 구간 수다. 슬롯 재질은 `MeshComponent`의 override뿐이다. 없으면 엔진 기본 머티리얼이다.
- 슬롯의 물리 재질은 override 머티리얼의 값이다. 없으면 기본 물리 재질이다. 단순 충돌은 슬롯 0의 값을 쓴다(UE `GetSimplePhysicalMaterial` → `GetMaterial(0)`).
- `SectionFromCollisionFace(face)`는 body가 쓰는 형상에서 그 삼각형의 구간 번호를 찾는다(DMD9). 형상에는 충돌이 켜진 구간의 삼각형만 있다. 삼각형이 아니면 −1이다. 머티리얼은 `OverrideMaterial(section)`으로 얻는다. UE `GetMaterialFromCollisionFaceIndex`는 둘을 함께 주는데, 구간 번호가 곧 슬롯 번호라 함수 하나면 된다.
- 구간 수가 바뀌면 삼각형의 슬롯 재질 표도 다시 보낸다. 형상만 바꾼 body는 앞 표를 그대로 쓰기 때문이다.

## 4.3 충돌

`BuildBodyGeometry`는 이렇게 만든다.

1. 볼록마다 `BodyShapeElement::RuntimeConvex`.
2. 충돌이 켜진 구간의 삼각형을 이은 `DeformableTriangleMesh` 하나. 번호는 구간의 첫 정점만큼 옮기고, 두 정점을 바꿔 기하 앞면 차례로 만든다(UE `bFlipNormals`). `materialSlots`는 구간 번호다. `doubleSided`는 참이다(UE `bDoubleSidedGeometry`). 물리 설정 `supportUvFromHitResults`를 켰으면 UV 채널 0도 둔다(PhysicsModule 14.11절).

넓이가 0.01 cm² 넘는 삼각형이 하나도 없는 구간은 충돌이 꺼진 구간과 같다. 물리는 그런 삼각형을 버리고, 남는 것이 없으면 body를 거부하기 때문이다(DMD17). 그래서 모두 접힌 구간은 부딪치지 않다가, 펴면 다시 부딪친다. `CreateSystemState`를 재정의해, 그래도 물리가 형상을 거부하면 Error를 한 번 남기고 body 없이 성공으로 끝낸다. 다음에 형상을 바꿀 때 다시 만든다.

원소의 역할은 정적 메시와 같다.

| `useComplexAsSimpleCollision` | 볼록 | 삼각형 |
|---|---|---|
| 참 | 단순 질의, 동적 body에서만 | 단순·복합 질의, 동적 body에서는 단순 역할 없음 |
| 거짓 | 단순 질의 | 복합 질의 |

삼각형이 없으면 참이어도 볼록을 그대로 쓴다. UE는 참이면 볼록을 버린다. 삼각형 메시는 동적 body에서 시뮬레이션하지 않으므로, 정적 메시와 같은 규칙으로 맞춘다.

갱신:

- 구간을 만들거나 비우거나 볼록을 바꾸면 `RefreshBodyGeometry`를 부른다. `PrimitiveComponent`에 새로 둔 함수로, 형상이 생기거나 없어지면 물리 상태를 만들거나 지우고, 그 밖에는 `UpdateBodyGeometry`로 형상만 바꾼다. UE는 늘 body를 다시 만든다. Rocks는 형상만 바꾸므로 속도와 접촉 설정이 남는다.
- 충돌이 켜진 구간의 위치를 갱신하면 `ReplaceDeformableVertices`로 정점만 보낸다. body가 weld된 부분이거나 weld된 자식을 가졌거나 앞 형상을 둔 채면 `RefreshBodyGeometry`다. 위치가 없는 갱신은 물리를 건드리지 않는다.
- weld된 부분의 형상이 사라졌다가 다시 생기면 body를 새로 만들어 다시 합친다. 물리 재질 override를 기다리는 동안에도 이미 있는 body는 앞 재질로 남는다. 기다리기는 처음 만들 때만 한다(물리 모듈 7.1.31절).
- 형상을 바꾸는 동안 겹침 이벤트를 받은 코드가 이 메시를 다시 바꿔도 된다. 나중 변경의 결과가 남는다.
- 정점 교체가 실패하면 앞 형상을 두고 Warning을 남긴다. 이어지는 실패는 다시 성공할 때까지 알리지 않는다.
- navmesh에 알린다(`NotifyNavigationDataChanged`). 정점 갱신도 알린다. 프레임마다 바꾸는 메시는 `canEverAffectNavigation`을 끄라고 주석에 적는다.
- 겹침과 이벤트는 `PrimitiveComponent`의 규칙 그대로다.

## 4.4 렌더(DM4)

UI가 만든 `SceneMesh`(UiToolkit 53.11.7절 UH6e2)를 넓힌다. 만든 뒤에 바꿀 수 있는 것은 정점 값과 구간 보이기 둘이다. 정점 수, 삼각형, 구간 나누기가 바뀌면 새로 만든다.

사용 예: 물결치는 수면은 프레임마다 정점만 바꾼다. 삼각형이 그대로이므로 렌더 상태를 다시 만들지 않고 바뀐 정점만 GPU로 보낸다.

**DM4a 장면 메시**

- UV 채널을 1–4개로 한다. `SceneMeshVertex::uv`가 채널 0이고, 나머지는 `SceneMeshDesc::extraUvs[3]`으로 따로 받는다. 배열은 비었거나 정점 수와 같아야 하고, 앞 채널을 비우고 뒤 채널을 넣으면 `InvalidArgument`다. 쓰지 않는 채널은 버퍼에 넣지 않는다. 버퍼에는 채널을 둘씩 묶어 담는다(정적 메시와 같은 정점 입력이다).
- 삼각형이 없는 구간을 받는다. 번호가 곧 슬롯이라 빈 구간의 자리가 있어야 한다. 삼각형이 하나도 없는 메시는 `InvalidArgument`다.
- `UpdateVertices(firstVertex, vertices, extraUvs)`는 이어진 정점의 값을 통째로 바꾼다. 게임 스레드에서만 부른다. 채널 수는 만들 때와 같아야 한다. 값을 모두 검사한 뒤에 쓰므로 실패하면 메시는 그대로다. 경계는 모든 정점으로 다시 세되, 누가 물을 때 한 번만 센다. 한 프레임에 여러 구간을 바꿔도 값이 늘지 않는다.
- `SetSectionVisible(section, visible)`은 그 구간의 그리기를 끄고 켠다. 삼각형이 없는 구간은 늘 꺼져 있다. 그래서 빈 구간은 그리기 명령도 만들지 않는다.
- 두 변경에는 저마다 판 번호가 있다(`VertexRevision`, `VisibilityRevision`). 0은 만든 그대로다.

**DM4b 장면 연결**

- 장면이 판 번호를 자기가 보낸 것과 견준다(DMD33). 컴포넌트는 메시만 바꾸고 장면에 따로 알리지 않는다.
- 연결(`RenderSceneConnection`)은 프레임을 만들 때 바뀐 정점만 `RenderLane::UpdateBuffer`로 올린다. 놓친 판이 있으면 정점 전체를 올린다. 명령은 순서대로 처리되므로 그 프레임의 그리기는 새 정점을 본다. 올리지 못하면 Warning을 한 번 남기고 다음 프레임에 다시 한다.
- 정점이 바뀌면 경계도 바뀐다. `RenderInstanceBoundsUpdate`를 입자 행 말고 정점이 바뀌는 메시(`RenderMeshDesc::hasDynamicVertices`)의 행도 받는다. 경계가 같아도 보낸다. 그림자 캐시, voxel 간접광(SVOTI), Realtime이 꺼진 에디터 뷰포트가 이 명령으로 다시 그린다. 정점을 올리지 못한 프레임에는 보내지 않고, 다시 올린 프레임에 보낸다. 먼저 보내면 옛 정점으로 다시 그린 뒤 새 정점은 아무도 모른다. 장면에 더할 때 이미 갱신한 메시면 추가와 경계를 한 packet에 싣는다.
- 구간 보이기는 메시 에디터의 섹션 숨기기와 같은 섹션 상태([렌더러 49.10절](../Renderer/49-EditorPickingOutlineDesign.ko.md))로 보낸다. 새 인스턴스는 추가에(`RenderInstanceDesc::sectionStates`), 그 뒤의 변경은 `sectionStateUpdates`에 싣는다. 에디터가 정한 섹션 값이 있으면 둘 가운데 하나라도 숨긴 구간을 숨긴다. 렌더러는 숨긴 구간의 그리기 항목을 만들지 않는다. 그림자, custom depth, 선택 화면에서도 빠진다. 거리장이 있는 메시는 예외다. 구운 거리장은 메시에 하나라, 다른 불투명 구간이 보이는 동안 거리장 그림자와 AO에는 숨긴 구간도 남는다. 그리지 않는 구간의 머티리얼이 없다는 경고도 나오지 않는다.
- 거부된 packet의 경계와 보이기는 다음 packet에 다시 싣는다.
- 거리장, Radia 카드, Polyte가 있는 메시와 skinned 메시는 `hasDynamicVertices`일 수 없다. 미리 구운 모양이 정점과 어긋나기 때문이다.
- 정점 이동의 velocity는 쓰지 않는다(UE와 같다). 빠르게 출렁이는 면은 시간 누적에 옅은 잔상이 생긴다. 컴포넌트의 이동은 velocity에 들어간다.

**DM4c 컴포넌트**

- `RuntimeMesh()`가 모든 구간을 이은 `SceneMesh`를 준다. 쓸 수 없는 구간과 삼각형이 없는 구간은 빈 구간이 된다. UV는 늘 넷이다(UE와 같다, DMD34).
- 바꾼 것마다 하는 일:

| 바꾼 것 | 그리기 |
|---|---|
| 구간 만들기·비우기·통째로 바꾸기, 자르기 | 메시를 버리고 렌더 상태를 다시 만든다. 새 메시를 그릴 수 있을 때까지 앞 메시를 그린다 |
| `UpdateMeshSection`, 접선·색·UV 바꾸기 | 그 구간의 정점만 `UpdateVertices` |
| `SetMeshSectionVisible` | `SetSectionVisible` |
| 머티리얼 바꾸기 | 렌더 상태만 다시 만든다. 메시와 버퍼는 그대로 쓴다 |

- 메시 사본은 처음 그릴 때 만든다. 렌더 연결이 없는 World(서버)와 숨은 컴포넌트는 만들지 않는다. 등록을 풀거나 숨기면 놓는다. 숨었어도 그림자나 간접광에 쓰이면 만든다. 이 판단은 `MeshComponent::WantsRenderPrimitive()` 하나가 하고, 렌더 상태를 만드는 쪽도 같은 함수를 쓴다.
- 길이가 0인 법선은 (0, 0, 1)로, 길이가 0인 접선은 법선에 수직인 방향으로 그린다. 유한하지 않은 법선·접선·UV도 고쳐 그린다(UV는 0). 저장한 값은 그대로 두고, 고친 정점이 생기면 Warning을 남긴다. 같은 컴포넌트는 다시 알리지 않다가, 메시를 통째로 만들 때 고칠 것이 없었으면 그 뒤부터 다시 알린다. 정점만 바꾸는 갱신은 한 구간만 보므로 다 나았는지 알 수 없다.
- 사본을 만들지 못하면(메모리 부족, 4 GiB를 넘는 메시) Error를 한 번 남기고 그리지 않는다. 구간의 모양, 정점, 보이기 가운데 무엇이든 바꾸면 다시 만들어 본다. 컴포넌트와 충돌은 그대로다. 정점만 바꾸다가 메모리가 모자라면 메시를 통째로 만드는 길로 돌아간다.
- Wireframe 색은 UE와 같은 선형 `(0, 0.5, 1)`이다.
- 화면 시험은 Sandbox 자체 시험의 장면 PM이다(`Programs/Sandbox/EditorSource/MaterialSceneProceduralMesh.cpp`). 지형 장면 TW처럼 World가 있는 `SandboxSource` 타깃에서만 돌고, 지형 장면의 렌더러 틀을 쓴다. 세 단계를 그려 readback으로 판정한다.
  1. 구간 셋과 머티리얼 셋. 셋째 구간은 UV1만 다른 두 반쪽이고 색이 달라야 한다. 카메라 뒤의 둘째 메시는 보이지 않는다.
  2. 한 프레임에 첫 구간을 앞으로 옮기고, 가운데 구간을 숨기고, 둘째 메시를 화면 안으로 옮긴다. 셋이 그 프레임에 보여야 한다. 경계를 갱신하지 않으면 둘째 메시가 컬링되어 떨어진다.
  3. 모두 되돌리면 첫 그림과 픽셀까지 같다.

## 4.5 라이브러리와 스크립트(DM5)

C++은 이름공간 함수로 낸다. 컴포넌트를 받는 함수는 `World`와 handle을 받는다. 스크립트는 컴포넌트의 함수와 `ProceduralMeshSystem`으로 같은 기능을 쓴다(DM5c).

**DM5a 자르기** — `SliceProceduralMesh(world, component, planePosition, planeNormal, options)`. `options`는 `createOtherHalf`, `cap`, `capMaterial`이다. 새 반쪽 컴포넌트의 handle을 돌려준다. 만들지 않았으면 null이다.

1. 월드 평면을 컴포넌트 공간으로 옮긴다. 월드 자리는 `p·M`이므로, 지역 법선은 월드 법선과 행렬의 세 축(행)의 내적이고 거리는 월드 거리에서 이동(넷째 행)과의 내적을 뺀 값이다. 축척이 축마다 달라도, 뒤집혀 있어도, shear가 있어도 맞다. 법선의 길이가 0이거나 옮긴 법선이 0이면 `InvalidArgument`다.
2. 평면 뒤쪽으로 0.0001 cm 넘게 들어간 점이 하나도 없으면 아무것도 바꾸지 않는다(DMD21). 구간마다 어느 쪽에 있는지 먼저 가린다. 앞면 쪽에 통째로 있으면 그대로, 뒤쪽이면 다른 조각으로, 걸치면 `SliceSection`이다. 남는 조각의 구간 번호는 원본과 같다(통째로 빠진 자리는 빈 구간). 번호나 위치가 온전하지 않은 구간은 자르지 않고 남는 조각에 둔다.
3. 자른 면을 만든다: `NoCap`, `CreateNewSection`(새 구간과 `capMaterial`), `UseLastSection`(마지막 구간에 붙인다). `UseLastSection`인데 다른 조각에 구간이 하나도 없으면 새 구간을 만든다(UE는 빈 배열의 마지막 원소를 읽는다). 새 구간은 자른 구간 가운데 충돌이 켜진 것이 있을 때만 충돌한다.
4. 볼록마다 같은 평면으로 자른다. 평면이 스쳐서 부피가 남지 않은 볼록 조각과 넓이가 남지 않은 다른 쪽 구간은 버린다.
5. 계산이 모두 끝난 뒤에 컴포넌트를 바꾼다. `ProceduralMeshComponent::ReplaceContents`가 구간과 볼록을 한꺼번에 넣으므로 경계와 충돌은 한 번만 다시 만든다. 도중에 실패하면 원본은 그대로이고 새 컴포넌트는 없앤다. 새 컴포넌트가 생기면서 난 겹침 이벤트에서 게임 코드가 원본을 바꾸면 `Busy`로 물린다. 앞 내용으로 만든 조각이 바꾼 것을 덮지 않는다(`ContentRevision`으로 안다).
6. 다른 조각은 같은 Actor에 새 `ProceduralMeshComponent`로 만든다. 월드 변환, 구간과 머티리얼, 충돌 profile과 충돌 켬, `useComplexAsSimpleCollision`, `useAsyncCooking`을 옮긴다. 빈 구간은 넣지 않아 번호가 당겨지고, 머티리얼도 함께 당긴다. 조각이 비면 만들지 않는다. 부모에는 붙이지 않는다(UE와 같다). 물리 시뮬레이션은 옮기지 않는다. 월드 변환을 이동·회전·축척으로 나눌 수 없으면(shear) `Unsupported`다.
   두 조각의 충돌은 `useAsyncCooking`을 켠 메시도 바로 만든다(DMD25).
7. 열린 메시라 자른 면을 다 메우지 못하면 Warning을 남기고, 자르기는 성공이다.
8. `CreateNewSection`은 자를 때마다 구간을 하나 더한다(UE와 같다). 컴포넌트가 머티리얼을 넣을 수 있는 슬롯은 64개(`ComponentMaterialSlotCount`)다. 자른 면이 64번 이후에 놓이는데 `capMaterial`이 있으면 `CapacityExceeded`다. 되풀이해 자르는 메시는 `UseLastSection`을 쓰거나 `ReplaceContents`로 빈 구간을 치운다.

**DM5b 정적 메시**

- `StaticMeshLodVertices::Open(mesh, package, lod)`(Mesh 모듈): 로드한 패키지의 bulk byte에서 LOD 하나의 정점과 번호를 읽는 창이다(DMD15). 압축한 접선과 UV를 풀어 준다. LOD가 없으면 `NotFound`, 정점 데이터가 메모리에 없으면(서버 쿠킹, 스트리밍하는 LOD, 렌더 데이터가 없는 에디터 패키지) `Unsupported`, 데이터가 깨졌으면 `CorruptData`다. 절차 메시와 관계없이 쓸 수 있다.
- `SectionFromStaticMesh(lodVertices, section, out)`: 한 구간을 꺼낸다. 그 구간이 쓰는 정점만 처음 나온 차례로 담는다. 위치, 법선·접선, UV 넷까지, 색을 옮긴다. 색 stream이 없으면 흰색이다. 구간이 없으면 `NotFound`다.
- 스트리밍하는 LOD를 컴포넌트에서 복사하려 하면 Warning이 메시의 `numStreamedLods`를 0으로 두라고 알린다.
- `CopyFromStaticMeshComponent(world, source, lod, target, collision)`: 모든 구간, 단순 충돌, 머티리얼을 복사한다. UE는 대상에 남은 뒤쪽 구간을 지우지 않는다. Rocks는 지운다(복사한 결과가 원본과 같아야 한다). 원본의 메시가 아직 로드되지 않았으면 `NotReady`, 메시가 없으면 `NotFound`다. 실패하면 대상의 구간과 충돌은 그대로다.
- 머티리얼은 원본 컴포넌트의 override가 먼저이고, 없으면 메시 슬롯의 머티리얼이다(DMD16).
- `collision`이 참이면 볼록 원소와 상자 원소를 볼록체로 옮긴다. 구·캡슐·원기둥과 두께 없는 상자는 옮기지 않고 Warning 하나에 개수를 적는다(UE는 볼록만 옮긴다). 충돌을 끈 형상은 뺀다. 구간의 충돌은 `collision`과 원본 구간의 `enableCollision`이 모두 참일 때 켠다.

**DM5c 스크립트** — UE처럼 구간을 다루는 함수는 컴포넌트에, 라이브러리 함수는 World 객체에 둔다.

- `ProceduralMeshComponent`의 함수: `CreateMeshSection`(위치·번호·법선·UV0), `UpdateMeshSection`(위치·법선·UV0), `SetMeshSectionUvs`(채널 0–3), `SetMeshSectionColors`, `SetMeshSectionTangents`, `RecalculateMeshSectionTangents`, `ClearMeshSection`, `ClearAllMeshSections`, `SetMeshSectionVisible`, `AddCollisionConvexMesh`, `ClearCollisionConvexMeshes`, `SetUseComplexAsSimpleCollision`, `SetUseAsyncCooking`, `IsCollisionPending`. 빈 배열은 "없음"이고 갱신에서는 앞 값을 둔다. 한 함수에 배열을 다 받지 않고 나눈 까닭은 DMD18이다.
- 읽는 함수: `NumSections`, `MeshSectionPositions`·`Indices`·`Normals`·`Uvs`·`Colors`·`Tangents`. 사본을 준다. 없는 구간이면 빈 배열이다.
- `ProceduralMeshSystem`(`ScriptWorldSystem`): `CreateBox`, `CreateGrid`, `CreateSplitGrid`, `GridTriangles`, `Slice`, `CopyFromStaticMesh`. 도형 함수는 배열을 돌려주지 않고 구간을 바로 만든다. 값이 필요하면 만든 구간에서 읽는다. UE의 `CalculateTangentsForMesh`는 컴포넌트의 `RecalculateMeshSectionTangents`가, `GetSectionFromProceduralMesh`는 읽는 함수가 맡는다.
- 값이 없는 함수는 `Result<void>`를 준다. 값을 주는 함수(`Slice`, `GridTriangles`)가 실패하면 null이나 빈 배열이고 Warning을 남긴다.
- 정점 번호는 `int32`다. 음수는 범위 밖 번호로 거부한다.
- 자른 면의 머티리얼과 컴포넌트의 머티리얼을 스크립트에서 넣을 수 있게 `MaterialBase`를 Sparks 형식으로 열고 `MeshComponent::SetMaterial`을 스크립트 함수로 냈다(UE도 BlueprintCallable이다).

네트워크로 보내지 않는다(UE와 같다). 서버와 클라이언트가 같은 결과를 원하면 자르는 평면을 보내 각자 자른다.

## 4.6 비동기 충돌(DM6b)

이 절의 코드는 `DynamicMeshComponent`와 함께 쓰는 기반 `RuntimeCollisionMeshComponent`에 있다(6.5절).

`useAsyncCooking`(UE `bUseAsyncCooking`, 기본 거짓)이고 게임이나 Tryout World면, 볼록 껍질과 삼각형 메시의 형상을 작업 스레드에서 만든다(2.5절 `PrepareBodyShape`). 게임 스레드는 끝난 형상을 body에 넣기만 한다.

사용 예: 지형을 파는 게임에서 삼각형이 십만 개인 구간을 바꾼다. 켜지 않으면 바꾼 프레임이 형상을 만드는 동안 멈춘다. 켜면 그 프레임은 넘어가고, 몇 프레임 뒤에 충돌이 새 모양이 된다. 그동안 캐릭터는 앞 모양을 밟는다.

**무엇이 언제 바뀌나**

| 바꾼 것 | 켰을 때 |
|---|---|
| 구간 만들기·지우기, 볼록체, `useComplexAsSimpleCollision` | 다음 갱신 때 작업 하나를 보낸다. 한 프레임에 여러 번 바꿔도 작업은 하나다 |
| `UpdateMeshSection`의 위치 | 기다리는 작업이 없으면 바로 정점만 보낸다(UE와 같다). 있으면 그 작업이 끝난 뒤 새 위치를 보낸다. 다른 body와 용접했거나, body가 아직 없거나, 앞 작업이 실패했으면 정점만 보낼 수 없어 작업을 보낸다 |
| 자르기(4.5절) | 두 조각 모두 바로 만든다 |
| 처음 만들기 | 작업이 끝날 때까지 충돌이 없다 |
| World를 읽어 등록하기, 편집·되돌리기가 필드를 바꾸기 | 바로 만든다(UE도 저장한 body 설정을 바로 쓴다) |

**흐름**

- World 하위 시스템 `RuntimeCollisionCookSubsystem`이 컴포넌트마다 "다시 만들어야 함" 표시와 도는 작업을 둔다. 컴포넌트마다 도는 작업은 하나다.
- 갱신(`LateUpdate`, 멈춘 World에서도)마다 먼저 끝난 작업을 보낸 차례로 적용하고, 그다음 표시된 컴포넌트의 지금 값을 복사해 작업을 보낸다. 작업은 복사한 값만 읽으므로 그동안 컴포넌트를 마음대로 바꿔도 된다.
- 작업이 도는 동안 또 바꾸면 표시만 남긴다. 끝난 결과를 적용한 뒤 그때의 값으로 다시 보낸다. 적용하는 동안 겹침 이벤트를 받은 코드가 충돌 갱신을 미루기 시작하면 이 표시도 함께 미룬다. 끊임없이 바뀌는 메시도 충돌이 뒤따라온다.
- 컴포넌트는 body가 쓰는 형상(`RuntimeCollisionShape`: 볼록 원소, 삼각형, 미리 만든 형상)을 쥔다. 작업을 기다리는 동안 다른 까닭으로 body를 다시 만들어도(용접, 충돌 켜기) 앞 형상이 그대로 나온다. `SectionFromCollisionFace`도 이 형상에서 구간을 찾으므로 body와 어긋나지 않는다.
- 끄면(`SetUseAsyncCooking(false)`) 기다리던 것을 버리고 지금 값으로 바로 만든다.
- 한 World가 한꺼번에 보내 두는 작업은 작업 스레드마다 넷까지다. 스케줄러는 GC와 navmesh도 함께 쓴다. 나머지는 먼저 부탁한 차례로 다음 갱신을 기다린다.
- `IsCollisionPending()`은 새 형상을 기다리는 동안 참이다. 예: 새로 판 길의 충돌이 준비된 뒤에 문을 연다.
- `BuildPendingCollision()`은 기다리는 충돌을 게임 스레드에서 바로 만든다. 예: 캐릭터를 방금 만든 바닥으로 옮기기 전에 부른다.
- 물리 스텝은 도는 작업을 기다리지 않는다. 물리도 같은 스케줄러에 일을 보내지만, 작업 스레드가 꺼내지 않은 것은 스텝 끝에 회수한다(PhysicsModule 7.1.1절).
- 정점만 보낸 메시는 새 정점을 형상 옆에 따로 두고, body를 다시 만들 때 형상에 넣는다. 매 프레임 바꾸는 메시가 삼각형 번호까지 복사하지 않는다.
- 새 형상을 기다리는 동안 구간을 지우고 재질을 바꿔도, body에 남은 삼각형은 자기 구간 번호의 재질을 쓴다.
- 미리 만드는 데 쓰는 물리 설정은 물리 장면과 같은 값이어야 한다. 다르면 게임 스레드가 다시 만든다. 그래서 World의 설정을 읽는 함수를 Physics 모듈의 `WorldPhysicsSettings(world)` 하나로 두고 물리·navmesh·절차 메시가 함께 쓴다. 물리 장면은 만들어질 때의 설정을 끝까지 쓰므로, 이 하위 시스템도 World를 시작할 때 읽은 값을 둔다.

**실패와 끝내기**

- 작업이 실패하면 앞 형상을 두고 Warning을 남긴다(성공할 때까지 한 번). 앞 형상이 없으면 충돌이 없다. 다음에 바꿀 때 다시 한다. 이때는 위치만 바꿔도 형상을 통째로 만든다. body의 삼각형이 지금 구간과 다르기 때문이다.
- `IsCollisionPending()`은 실패해도 거짓이 된다(UE도 실패를 따로 알리지 않는다).
- 물리가 새 형상을 받지 못해 body가 앞 형상을 그대로 쓰면, 컴포넌트가 쥔 형상도 앞 것으로 되돌린다.
- World에 작업 스케줄러가 없거나 작업을 보내지 못하면 게임 스레드에서 바로 만든다. 스케줄러가 가득 찬 것(`CapacityExceeded`)은 다음 갱신에 다시 보낸다. 스케줄러가 작업을 돌리지 않고 취소한 것도 바로 만든다.
- 등록을 해제하거나 없앤 컴포넌트, 끄기와 되돌리기로 버린 작업은 취소한다. 시작하지 않은 것은 바로 거두고, 도는 것은 만들던 원소까지만 만든다. 결과는 버린다.
- World를 닫을 때는 모든 작업을 먼저 취소한 뒤 도는 것만 기다린다. 하나씩 기다리면 그동안 다음 작업이 시작해 모두 끝날 때까지 닫지 못한다.

## 4.7 편집기 변환(DM7)

절차 메시 컴포넌트의 지금 모양을 정적 메시 에셋으로 저장한다(UE `ProceduralMeshComponentDetails`의 "Create StaticMesh"). 컴포넌트는 그대로 둔다. 예: 스크립트로 만든 바위 모양이 마음에 들면 에셋으로 저장해 여러 레벨에 놓는다.

에디터 모듈 `EditorProceduralMesh`(`Engine/Source/Editor/EditorProceduralMesh`)에 둔다(UE `ProceduralMeshComponentEditor`). Strata가 다른 에디터 기능 모듈과 같이 실행 중에 싣는다. 런타임 모듈은 메시 원본 형식을 모른다.

**DM7a: 값 옮기기**

`StaticMeshDraft`가 컴포넌트에서 읽은 값(메시 원본, 슬롯, 충돌)을 담는다. `ReadStaticMeshDraft(component, draft)`가 채우고 `WriteStaticMeshDraft(draft, args)`가 새 `StaticMesh` 객체에 쓴다. 둘로 나누면 이름을 묻기 전에 옮길 것이 있는지 알 수 있고, 창 없이 시험할 수 있다.

| 컴포넌트 | 정적 메시 |
|---|---|
| 구간의 정점 | 정점 하나와 코너 하나. 위치가 같은 정점을 합치지 않는다(UE와 같다) |
| 법선·접선·접선 뒤집기 | 코너 `Normal`·`Tangent`·`BinormalSign`(뒤집으면 −1). 빌드가 다시 계산하지 않게 `recomputeNormals`·`recomputeTangents`를 끈다 |
| 색(sRGB 8비트) | 코너 `Color`(선형) |
| UV 넷 | 코너 `TexCoord`. 끝에서부터 값이 모두 0인 채널은 뺀다. UV0은 늘 있다 |
| 머티리얼 | 슬롯. 머티리얼과 충돌 여부가 같은 구간은 슬롯 하나를 나눠 쓴다. 슬롯 이름은 `Section0`처럼 그 슬롯을 처음 쓴 구간의 번호다 |
| `collisionEnabled` | 섹션 정보 `enableCollision` |
| 볼록체 | 단순 충돌의 볼록 형상 |
| `useComplexAsSimpleCollision` | 참이면 `complexity`가 `ComplexAsSimple`, 거짓이면 `Default` |
| 삼각형 충돌은 늘 양면 | `doubleSidedGeometry`를 켠다 |

- 비었거나 쓸 수 없는 구간(4.1절)과 부피 없는 볼록체는 뺀다. 컴포넌트의 `IsSectionUsable(index)`과 `IsCollisionConvexUsable(index)`로 가린다. 그래서 그리기·충돌과 같은 규칙이다. 쓸 수 없는 것을 뺐으면 Warning이다. 옮길 삼각형이 하나도 없으면 `NotFound`다. 두 꼭짓점의 자리가 똑같은 삼각형은 빌드가 지우므로 없는 것으로 센다.
- 유한하지 않은 UV와 색은 빌드가 받지 않으므로 고쳐 옮기고 Warning이다. `removeDegenerates`는 끈다(UE와 같다). 켜면 아주 가까운 꼭짓점을 같은 자리로 보아 작은 삼각형을 지운다.
- 숨긴 구간도 옮긴다. 정적 메시에는 구간을 숨기는 값이 없다(UE와 같다).
- 정점은 컴포넌트 공간 그대로다. 컴포넌트의 배율과 위치는 굽지 않는다(UE와 같다). 저장한 에셋을 같은 자리에 같은 배율로 놓으면 겹친다.
- 라이트맵 UV는 빌드가 만든다. 원본은 UV0이고, 넣는 채널은 옮긴 UV 채널 바로 다음이다(DMD23).
- 머티리얼 참조를 열 수 없으면 그 슬롯을 비우고 Warning이다. 에셋은 만든다.

**DM7b: 단추와 대화 상자**

- Details의 "Procedural Mesh" 범주에 "Create Static Mesh" 단추 하나를 둔다. 여럿을 골랐으면 처음 것을 쓴다(UE와 같다). 클래스 기본값을 고치는 화면처럼 World에 없는 컴포넌트면 끈다.
- 누르면 먼저 값을 읽는다. 옮길 것이 없으면 까닭을 대화 상자로 알리고 끝난다. 경로를 고르는 동안 컴포넌트가 바뀌거나 사라져도 누른 때의 모양을 저장한다.
- 이어서 경로 대화 상자(`ShellAssetBrowsing::OpenPathDialog`, 이름 방식)를 연다. 제목은 "Choose New Static Mesh Location", 처음 폴더는 `/Game/Meshes`(없으면 `/Game`), 처음 이름은 `ProcMesh`에서 시작하는 빈 이름이다.
- OK면 그 경로가 비었는지 다시 보고 `EditorAssetSession::CreateAsset`으로 만든다. 이미 있는 경로면 만들지 않고 알린다. 말없이 다른 이름을 붙이지 않는다. 숫자로만 된 이름(`2024`)은 `CreateAsset`이 `2024_2`로 바꾸므로 받지 않고 까닭을 알린다. 머티리얼을 찾느라 연 패키지는 만든 뒤에 닫는다.
- 만들기는 에셋 작업이라 레벨의 되돌리기 기록에 들어가지 않는다. 실패는 대화 상자로 알린다.
- 저장 흐름(`StartStaticMeshConversion`)은 묻고 알리는 창을 `NewAssetDialogs`(`EditorFramework` — Docs/Design/RocksStrata 29.8절 ST6d23과 함께 쓴다)로 받는다. 시험은 답을 정해 둔 것으로 바꾼다.

## 4.8 시험

- 구간: 만들기·바꾸기·비우기·모두 지우기 뒤의 수와 값, 배열을 넘는 번호로 만들 때 생기는 빈 구간, 없는 번호의 오류, 실패한 만들기 뒤의 앞 상태.
- 경계: 만들기와 갱신 뒤의 월드 경계, 숨긴 구간, 빈 컴포넌트.
- 충돌: 두 구간의 삼각형에 ray를 쏘면 맞은 재질 슬롯이 구간 번호다. 충돌이 꺼진 구간은 지나간다. 뒷면에서 쏜 ray도 맞는다. 갱신한 자리에 맞고 옛 자리는 지나간다.
- 쓸 수 없는 형상: 부피 없는 볼록 하나가 나머지 충돌과 컴포넌트를 없애지 않는다(넣기, 저장하고 읽기). 접은 구간은 부딪치지 않다가 펴면 부딪친다. 재질을 기다리는 동안 구간을 더해도 바닥이 남는다. 알림을 받은 코드의 ray가 새 형상에 맞는다.
- 물리: `useComplexAsSimpleCollision`을 끄고 볼록을 넣은 컴포넌트가 바닥에 떨어진다. 참인 채로 움직이는 body는 볼록으로 부딪친다. 볼록과 삼각형이 함께 있을 때 정점을 갱신한다. 구간을 바꿔도 속도가 남는다.
- 재질: 슬롯 재질이 면마다 다르게 나온다. 충돌이 꺼진 구간이 앞에 있어도 `SectionFromCollisionFace`가 맞다.
- 그리기(창 없이): UV 넷과 빈 구간의 배치, 갱신의 잘못된 입력, 놓친 판, 거부된 packet, 숨긴 구간과 경계의 추가·갱신, 렌더 상태를 다시 만들 때 버퍼를 다시 올리지 않는 것, 고친 법선과 경고 횟수, 서버와 숨은 컴포넌트가 사본을 만들지 않는 것, 쓸 수 없는 구간의 빈자리, 속성을 바꿨을 때의 다시 그리기, 갱신 도중 메모리가 모자랄 때, 메시를 만들지 못한 뒤 정점이나 보이기만 바꿀 때, 늦게 올라간 정점의 경계, 정점이 바뀐 행의 voxel.
- 저장: 저장하고 읽은 World에서 같은 자리에 충돌한다. 번호가 깨진 구간은 Error를 남기고 나머지 구간은 살아 있다.
- navmesh: 만든 메시 위에 길이 생기고, 비우면 사라진다.
- 자르기: 두 조각의 부피와 충돌, `cap` 셋, 머티리얼, 축척과 회전이 있는 컴포넌트, 빈 조각, 도중 할당 실패 뒤에 원본이 그대로인 것.
- 정적 메시: 배치마다(UV 0–8 채널, half·float, byte·short 접선, 색 순서 둘, 16·32비트 번호) 쓴 값이 그대로 나온다. 구간은 쓰는 정점만 담는다. 컴포넌트 복사는 쿠킹한 패키지로 구간·볼록체·머티리얼·충돌과 오류마다 대상이 그대로인 것을 본다.
- 편집기 변환: 만든 원본이 메시 원본 검사를 통과한다. 옮긴 값이 표와 같다(법선·뒤집은 접선·색·쓰지 않는 UV 채널·합친 슬롯·충돌 설정). 저장하고 다시 연 에셋을 빌드하면 삼각형과 슬롯이 컴포넌트와 같다. 빈 컴포넌트, 이미 있는 경로, 숫자로만 된 이름, 열 수 없는 머티리얼, 경로를 고르는 동안 비운 컴포넌트, 닫힌 창을 본다. 단추는 World 밖의 컴포넌트와 닫힌 프로젝트에서 꺼진다.
- 비동기: 작업 스레드 하나를 시험 접점(`RuntimeCollisionCookTestHooks`)으로 붙잡아 끝나는 때를 정한다. 앞 형상으로 충돌하기, 여러 번 바꿔도 작업 하나, 도는 동안의 편집·위치·배율 변경, 끄기, 되돌리기, 없애기, World 닫기, 멈춘 World, 한 번에 보내는 수, 작업 실패와 보내기 실패, 스케줄러가 없을 때를 본다. 작업이 도는 동안 다른 body가 떨어지기, 기다리던 작업 거두기(없애기, World 닫기), 자르기, 기다리는 동안의 재질, 용접한 자식, 알림 안의 되돌리기도 본다.
