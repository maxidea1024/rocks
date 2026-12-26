# 6. DynamicMeshComponent(DM9)

[목차](README.ko.md)

편집할 수 있는 메시(5장) 하나를 갖고, 고칠 때마다 그림과 충돌이 따라오는 컴포넌트다. 예: 드릴이 닿은 자리의 바위를 깎는다. 플레이어가 손잡이를 끌어 벽의 구멍을 넓힌다.

기준은 UE `UBaseDynamicMeshComponent`, `UDynamicMeshComponent`, `ADynamicMeshActor`(`RT/GeometryFramework`)다. 구간의 배열을 통째로 넣기만 하면 되는 메시에는 `ProceduralMeshComponent`(4장)가 가볍다.

## 6.1 단계

| 단계 | 내용 |
|---|---|
| DM9a(구현) | 메시를 byte로 쓰고 읽기(6.2절, `DynamicMesh` 모듈) |
| DM9b(구현) | 그릴 정점 만들기(6.4절, `DynamicMeshFramework` 모듈) |
| DM9c(구현) | 두 컴포넌트가 함께 쓰는 충돌 기반(6.5절) |
| DM9d(구현) | 컴포넌트: 편집, 저장, 경계, 머티리얼, 그리기(6.3–6.4절) |
| DM9e | 충돌(6.5절) |
| DM9f | `DynamicMeshActor`, Sparks 함수, Details 표시, 정점 색 머티리얼, 화면 시험(6.6절) |

## 6.2 저장 값(DM9a)

`WriteDynamicMesh(mesh, bytes)`와 `ReadDynamicMesh(bytes, mesh)`가 메시를 버전이 있는 byte로 바꾼다. World도 리플렉션도 쓰지 않으므로 도구와 작업 스레드에서도 쓴다.

- 번호, 이웃 고리의 차례, 모든 층, 원소 번호를 그대로 담는다. 읽은 메시에 앞서 만든 `MeshChange`를 적용할 수 있다. UE는 저장할 때 번호를 당기고 되돌리기에서만 그대로 둔다. 여기서는 형식을 하나로 한다(DMD35). 끝에 남은 빈 번호는 담지 않는다. 그래서 같은 메시는 늘 같은 byte가 된다.
- 배치는 값의 종류마다 이어 놓는다. 정수와 실수는 little endian이다.

| 차례 | 내용 |
|---|---|
| 헤더 | 식별 값, 버전, 켠 층의 수와 종류 |
| 번호 표 셋 | 정점·모서리·삼각형의 끝 번호와 수. 빈 번호가 있으면 쓰는 번호의 비트 |
| 정점 | 위치(f64 × 3), 그다음 첫 모서리·모서리 수·삼각형 수 |
| 모서리 | 정점 둘, 삼각형 둘, 앞뒤 모서리 넷 |
| 삼각형 | 정점 셋, 모서리 셋 |
| 코너 값 층 | UV들, 법선, 접선, 색의 차례. 층마다 원소의 번호 표, 정점과 쓰는 수, 값, 삼각형마다 원소 셋 |
| 삼각형 층, 정점 층 | 머티리얼 번호, 묶음들, 가중치들. 층마다 값의 수가 앞에 온다 |

- 읽기는 파일을 믿지 않는다. 길이와 수를 먼저 견주고, 자리를 잡기 전에 값의 수가 남은 byte에 들어가는지 본다. 다 읽은 뒤 `CheckMesh`를 돌리고 값이 유한한지 본다. 쓰는 쪽이 만들지 않는 표기(끝의 빈 번호, 모르는 층)도 거부한다. 어긋나면 `CorruptData`, 모르는 버전이면 `Unsupported`다. 실패하면 대상 메시는 그대로다.
- 층은 빈 번호에도 자리를 둔다. 이 빈 자리의 합이 256 MiB보다 크면 쓰지도 읽지도 않는다. 쓰기는 `CapacityExceeded`이고, `Compact()`로 번호를 당긴 뒤 다시 쓴다. 층 넷이면 지운 삼각형이 수백만 개일 때다. 이 상한이 없으면 빈 번호가 많고 층도 많다고 적은 140 KB 파일이 메모리를 4 GB 넘게 잡는다. 층이 없는 메시는 빈 번호가 정점·모서리·삼각형 표에만 자리를 두므로, 파일의 200–300배에서 그친다.
- 크기는 삼각형 하나에 100–200 byte다(층에 따라 다르다). 실행 중에 고치지 않는 큰 메시는 정적 메시 에셋으로 굽는다(4.7절).

컴포넌트는 이 byte를 1 MiB씩 나눈 배열로 갖는다(리플렉션 배열의 상한이 1,048,576개다). 저장, 복사, 되돌리기, prefab이 모두 이 필드를 읽는다.

## 6.3 편집(DM9d)

`EditMesh(edit)`가 메시를 내준다. `edit`가 끝나면 컴포넌트가 바뀐 것을 찾아 저장 값, 경계, 그림, 충돌을 차례로 맞추고 알린다.

```cpp
world.With<DynamicMeshComponent>(rock, [&](DynamicMeshComponent& component) noexcept {
    return component.EditMesh([&](DynamicMesh& mesh) noexcept -> Result<void> {
        Dig(mesh, drillTip, radius);
        return RecomputeNormals(mesh);
    });
});
```

- 무엇을 고쳤는지 부르는 쪽이 알리지 않는다(DMD36). 메시의 버전 셋(모양, 이웃, 속성)과 삼각형의 구간 배정을 앞의 것과 견준다. UE는 `ChangeType`과 플래그를 받고, 잘못 주면 그림이 틀리거나 멈춘다.
- `edit`가 실패를 돌려줘도 그때까지 고친 것은 남는다. 컴포넌트는 남은 메시에 맞추고 그 오류를 돌려준다. 되돌리려면 `MeshChange`를 쓴다.
- `edit` 안에서 이 컴포넌트를 다시 고치면 `Busy`다.
- 저장 값을 만들 메모리가 없으면 메시는 바뀐 채이고 Error를 남긴다. 다음 편집과 레벨 저장 앞에서 다시 만든다. 레벨을 저장할 때도 만들지 못하면 저장이 실패한다.
- 읽은 저장 값이 깨졌으면 메시는 비고 Error를 한 번 남긴다. 다른 메시로 바꿔 보이지 않는다.
- 편집이 끝날 때마다 메시를 한 번 훑고 저장 값을 새로 만든다. 비용은 고친 양이 아니라 메시의 크기를 따른다. 한 프레임에 여러 번 고치면 `EditMesh` 하나로 묶는다.

| 함수 | 내용 | UE |
|---|---|---|
| `GetMesh()` | 읽기 전용 메시 | `ProcessMesh`, `GetMesh` |
| `EditMesh(edit)` | 위와 같다 | `EditMesh`, `NotifyMeshUpdated`, `FastNotify…Updated` |
| `SetMesh(mesh)` | 통째로 바꾼다. 받은 메시의 allocator가 다르면 복사한다 | `SetMesh` |
| `ApplyChange(change)`, `RevertChange(change)` | 변경 기록(5.7절)을 적용하거나 되돌린다 | `ApplyChange` |
| `TransformMesh(transform)`, `InverseTransformMesh(transform)` | 정점, 법선, 접선을 옮긴다. 뒤집히는 배율이면 삼각형도 뒤집는다 | `ApplyTransform` |
| `ConfigureMaterials(materials)`, `FitMaterialSlots()` | 머티리얼 슬롯을 통째로 넣는다. 메시가 쓰는 번호에 슬롯 수를 맞춘다. 메시가 비어도 하나는 둔다 | `ConfigureMaterialSet`, `ValidateMaterialSlots` |
| `ContentRevision()` | 바뀔 때마다 는다 | `OnMeshChanged` |

바뀐 것은 필드 통지(`mesh`)로도 받는다. 메시를 따로 감싼 객체(UE `UDynamicMesh`)와 그 풀은 두지 않는다(DMD37).

## 6.4 그리기(DM9b·DM9d)

그릴 메시는 `SceneMesh`(4.4절)다. 삼각형마다 정점 셋을 따로 둔다(DMD38, UE와 같다). 정점 번호는 삼각형의 차례에서 바로 나온다. 그래서 이음매가 바뀌어도 배치가 그대로이고, 위치나 속성만 바뀐 편집은 정점 값만 GPU로 보낸다.

| 바뀐 것 | 하는 일 |
|---|---|
| 위치, 법선, 접선, UV, 색 | 정점 값만 바꾼다 |
| 삼각형, 머티리얼 번호, 보조 삼각형, 그리는 UV 층의 수 | 메시를 새로 만든다. 그 프레임까지 앞 메시를 그린다 |

어느 쪽인지는 그릴 배치를 새로 만들어 앞의 것과 견주어 정한다. 배치는 구간마다 그릴 삼각형 번호의 목록이다. 그래서 모서리를 돌린 편집처럼 삼각형의 수와 머티리얼이 그대로면 정점 값만 보낸다.

- 구간은 삼각형이 쓰는 머티리얼 번호마다 하나이고, 번호의 차례다. 보조 삼각형의 구간은 그 뒤에 같은 차례로 온다. 쓰지 않는 번호의 구간은 만들지 않는다. 구간의 차례와 슬롯 번호가 다르므로, 렌더러는 `MeshComponent::SectionMaterial(section)`으로 구간의 머티리얼을 묻는다. 기본 구현은 `RenderMaterial(section)`이다.
- 값이 없는 삼각형은 법선이면 면의 법선, 접선이면 법선에 수직인 방향, UV면 0, 색이면 흰색이다. 길이가 0이거나 유한하지 않은 법선·접선도 같다. UV는 앞의 네 층까지 그린다.
- 위치는 float로 줄인다. float에 담을 수 없는 위치가 있으면 그리지 않고 Error를 한 번 남긴다. 메모리가 모자라도 같다. 반만 바뀐 메시를 그리지 않는다.

설정(모두 저장한다. 괄호는 기본값이다):

| 필드 | 뜻 | UE |
|---|---|---|
| `tangents`(`FromMesh`) | `FromMesh`는 접선 층, `Computed`는 UV 0과 법선에서 계산, `None`은 접선 없이 | `TangentsType` |
| `flatShading`(끔) | 면의 법선으로 그린다. 접선은 그대로다 | `bEnableFlatShading` |
| `twoSided`(끔) | 뒷면도 그린다. 같은 정점을 거꾸로 도는 삼각형을 함께 넣는다. 법선은 뒤집지 않는다(UE와 같다) | `bTwoSided` |
| `colorOverride`(`None`) | `VertexColors`는 정점 색, `Groups`는 묶음 층 0의 색, `Constant`는 `constantColor`를 정점 색 머티리얼로 보인다. 보조 구간까지 모든 구간이 이 머티리얼을 쓴다 | `ColorMode` |
| `constantColor`(흰색) | 위의 `Constant`가 쓰는 색 | `ConstantColor` |
| `vertexColorSpace`(`Unchanged`) | 정점 색을 8 bit로 옮길 때의 변환: `Unchanged`, `LinearToSrgb`, `SrgbToLinear` | `ColorSpaceMode` |

저장하지 않는 설정(편집 도구용):

| 함수 | 뜻 |
|---|---|
| `SetOverrideRenderMaterial(material)` | 모든 구간을 이 머티리얼로 그린다. 자기 머티리얼을 넣은 보조 구간과 `colorOverride`는 이보다 앞선다 |
| `SetSecondaryTriangles(filter)` | 거르는 함수가 참인 삼각형을 보조 구간으로 옮긴다. 고른 면을 다른 색으로 보일 때 쓴다 |
| `SetSecondaryRenderMaterial(material)`, `SetSecondaryVisible(visible)` | 보조 구간의 머티리얼과 보이기. 머티리얼이 없으면 원래 머티리얼로 그린다 |
| `SetTriangleColors(color)` | 삼각형마다 색을 정하는 함수. 정점 색보다 앞선다 |
| `SetVertexColorRemap(remap)` | 정점 색을 그리기 전에 바꾸는 함수. 예: 가중치 채널 하나만 회색으로 보인다 |
| `RefreshDrawing()` | 위 함수의 결과가 달라졌을 때 다시 부르게 한다. 배치를 견주므로 색만 달라졌으면 정점 값만 보낸다 |

두지 않는 것: 렌더 버퍼 나누기(`FMeshRenderDecomposition`), 그리기 직전의 메시 처리(`IRenderMeshPostProcessor`), Wireframe 겹쳐 보이기와 그 머티리얼, 그리기 경로 고르기, 뷰 모드 재정의, 면 고르기 허용. 앞의 둘은 조각 도구를 만들 때 비용을 재고 정한다. 그리기 경로는 고를 것이 없다. 나머지는 이 엔진의 렌더러와 편집기에 받을 자리가 생길 때 더한다. 거리장은 UE에서도 없어졌다.

## 6.5 충돌(DM9c·DM9e)

`ProceduralMeshComponent`의 충돌(4.3절)과 비동기(4.6절)에서 메시의 모양을 묻는 곳만 떼어, 추상 클래스 `RuntimeCollisionMeshComponent`로 옮긴다(DM9c). 두 컴포넌트가 이것을 상속한다. 형상 보관, 정점만 보내기, 작업 스레드, 거부된 형상의 처리를 한 번만 쓴다. DM9c는 동작을 바꾸지 않는다.

기반은 `ProceduralMesh` 모듈에 있다. `DynamicMeshFramework`가 이미 이 모듈을 쓰므로 새 모듈을 두지 않는다. 파생 클래스가 답하는 것은 셋이다.

| 함수 | 답 |
|---|---|
| `BuildCollisionShape(shape)` | 지금 메시의 충돌 원소들. 삼각형 메시는 마지막 하나다 |
| `AppendCollisionVertices(vertices)` | 위 삼각형 메시의 정점만, 같은 차례로 |
| `NumMaterials()` | 삼각형이 쓰는 재질 슬롯의 수 |

메시를 바꾼 뒤에는 `UpdateCollisionShape(change)`를 부르고, 무엇이 바뀌었는지(`Vertices`, `Shape`)만 알린다.

`DynamicMeshComponent`의 충돌은 처음에 꺼져 있다(`NoCollision`, UE와 같다).

| 필드 | 뜻 | UE |
|---|---|---|
| `complexCollision`(끔) | 메시의 삼각형으로 충돌 메시를 만든다 | `bEnableComplexCollision` |
| `collisionComplexity`(`SimpleAsComplex`) | 단순·complex 질의가 무엇을 보는가. 정적 메시의 값과 같다 | `CollisionType` |
| `simpleCollision`(빔) | 상자, 구, 캡슐, 볼록체. 정적 메시의 단순 충돌과 같은 값이다 | `AggGeom` |
| `deferCollisionUpdates`(끔) | 메시를 고쳐도 `UpdateCollision()`을 부를 때까지 앞 형상을 둔다 | `bDeferCollisionUpdates` |
| `useAsyncCooking`(끔) | 4.6절과 같다 | `bUseAsyncCooking` |

- 넓이가 없는 삼각형은 뺀다. 면의 재질 슬롯은 머티리얼 번호다. `TriangleFromCollisionFace(face)`가 맞은 면을 메시의 삼각형 번호로 바꾼다. 드릴이 맞은 자리에서 바로 고칠 수 있다.
- 위치만 바뀌면 충돌 정점만 보낸다. 넓이가 없던 삼각형이 넓어지거나 그 반대면 형상을 다시 만든다.
- 삼각형이 `dynamic_mesh.max_collision_triangles`보다 많으면 충돌 메시를 만들지 않고 Warning을 한 번 남긴다. 기본값은 250,000이고 음수면 상한이 없다(UE `geometry.DynamicMesh.MaxComplexCollisionTriCount`).
- 편집 도구가 끄는 동안만 미루려면 `HoldCollisionUpdates(true)`를 쓴다. 저장하지 않는다(UE `SetTransientDeferCollisionUpdates`).

## 6.6 Actor·스크립트·편집기(DM9f)

- `DynamicMeshActor`: 뿌리가 `DynamicMeshComponent`다. Movable, `BlockAll`이고 겹침 이벤트는 끈다(UE와 같다).
- Sparks: `ResetMesh`, `ResetMeshToCube`, `IsMeshEmpty`, `MeshTriangleCount`, 위 설정의 함수, `UpdateCollision`, `ConfigureMaterials`, `FitMaterialSlots`. 메시를 고치는 연산 묶음은 Geometry Script에 해당하고 이 문서의 범위 밖이다(1.1절).
- Details는 설정만 보인다. 메시의 byte는 보이지 않는다.
- 엔진 머티리얼 `/Engine/Materials/M_VertexColor`(Unlit, 정점 색을 그대로 낸다)를 더한다.
- 화면 시험은 장면 PM(4.4절)에 넣는다: 면을 깎은 뒤의 모양, 보조 삼각형, 색 재정의 셋, 뒷면.

## 6.7 시험

- byte: 무작위로 고친 메시와 모든 층을 쓰고 읽으면 번호와 비트까지 같다. 읽은 메시에 앞서 만든 기록이 적용된다. 모든 길이에서 자른 byte와 한 자리씩 바꾼 byte는 오류이거나 검사를 통과하는 메시다. 할당 실패마다 대상이 그대로다.
- 그릴 정점: 이음매, 빈 층, 면 법선, 보조 삼각형, 색 재정의, 부분 갱신이 새로 만든 것과 byte까지 같은 것.
- 편집: 바뀐 것마다 그림이 한 일(갱신과 새로 만들기), 실패를 돌려준 편집, 겹친 편집, 메모리 부족, 되돌리기와 복사, 저장하고 읽은 World.
- 충돌: 4.8절의 충돌·비동기 시험을 두 컴포넌트가 함께 돈다. 미루기, 삼각형 상한, 맞은 면의 삼각형 번호, `CollisionComplexity` 넷.
