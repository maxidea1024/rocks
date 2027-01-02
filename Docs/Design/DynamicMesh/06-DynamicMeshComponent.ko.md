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
| DM9e(구현) | 충돌(6.5절) |
| DM9f(구현) | `DynamicMeshActor`, Sparks 함수, Details 표시, 정점 색 머티리얼, 화면 시험(6.6절) |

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
| 이름이 있는 층 | 판 2에만 있다. 스킨 가중치들, morph들. 층마다 이름의 길이와 이름, 값의 수, 값 |

- 스킨 가중치나 morph 층이 있을 때만 판 2로 쓴다. 없으면 판 1 그대로이므로 지금까지의 byte와 저장한 레벨이 달라지지 않는다.
- 읽기는 파일을 믿지 않는다. 길이와 수를 먼저 견주고, 자리를 잡기 전에 값의 수가 남은 byte에 들어가는지 본다. 다 읽은 뒤 `CheckMesh`를 돌리고 값이 유한한지 본다. 쓰는 쪽이 만들지 않는 표기(끝의 빈 번호, 모르는 층)도 거부한다. 어긋나면 `CorruptData`, 모르는 버전이면 `Unsupported`다. 실패하면 대상 메시는 그대로다.
- 층은 빈 번호에도 자리를 둔다. 이 빈 자리의 합이 256 MiB보다 크면 쓰지도 읽지도 않는다. 쓰기는 `CapacityExceeded`이고, `Compact()`로 번호를 당긴 뒤 다시 쓴다. 층 넷이면 지운 삼각형이 수백만 개일 때다. 이 상한이 없으면 빈 번호가 많고 층도 많다고 적은 140 KB 파일이 메모리를 4 GB 넘게 잡는다. 층이 없는 메시는 빈 번호가 정점·모서리·삼각형 표에만 자리를 두므로, 파일의 200–300배에서 그친다.
- 크기는 삼각형 하나에 100–200 byte다(층에 따라 다르다). 실행 중에 고치지 않는 큰 메시는 정적 메시 에셋으로 굽는다(4.7절).

컴포넌트는 이 byte를 1 MiB씩 나눈 배열로 갖는다(조각 필드의 `MaxElements`가 1,048,576개다). 저장, 복사, 되돌리기, prefab이 모두 이 필드를 읽는다. 세이브 게임에는 담지 않는다.

담을 수 있는 크기에는 상한이 있다.

- 레벨: 메시 하나가 60 MiB보다 크면 레벨 저장이 `CapacityExceeded`로 실패하고 Error가 크기와 상한을 적는다. 레벨 파일은 배열 원소를 모두 합쳐 2^26개까지 받으므로, 레벨 하나의 편집 메시를 모두 합쳐도 64 MiB가 끝이다.
- prefab: 배열 원소를 모두 합쳐 2^22개다. 메시로는 4 MiB쯤이다.

더 큰 메시는 정적 메시 에셋으로 굽는다.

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
- `edit` 안에서 이 컴포넌트를 다시 고치면 `Busy`다. 그리기 함수(6.4절의 `SetTriangleColors` 등) 안에서 고쳐도 같다.
- 저장 값을 만들 메모리가 없으면 메시는 바뀐 채이고 Error를 남긴다. 다음 편집과 레벨 저장 앞에서 다시 만든다. 아무것도 고치지 않은 편집도 다시 만든다. 레벨을 저장할 때도 만들지 못하면 저장이 실패한다. 되돌리기와 복제는 저장 값을 읽으므로, 그때까지는 앞서 저장한 메시를 본다.
- 읽은 저장 값이 깨졌으면 메시는 비고 Error를 한 번 남긴다. 다른 메시로 바꿔 보이지 않는다. 다음 편집은 빈 메시에서 시작한다.
- 저장 값을 읽을 메모리가 없으면 메시가 빈 것처럼 보이지만 저장 값은 그대로다. 편집은 `OutOfMemory`로 실패해 덮어쓰지 않는다. 그림과 충돌도 빈 메시로 만들지 않고 같은 오류로 멈춘다. 메모리가 생긴 뒤의 편집이 모두 다시 맞춘다.
- 편집이 끝날 때마다 메시를 한 번 훑고 저장 값을 새로 만든다. 비용은 고친 양이 아니라 메시의 크기를 따른다. 한 프레임에 여러 번 고치면 `EditMesh` 하나로 묶는다.

| 함수 | 내용 | UE |
|---|---|---|
| `GetMesh()` | 읽기 전용 메시 | `ProcessMesh`, `GetMesh` |
| `EditMesh(edit)` | 위와 같다 | `EditMesh`, `NotifyMeshUpdated`, `FastNotify…Updated` |
| `SetMesh(mesh)` | 통째로 바꾼다. 받은 메시의 allocator가 다르면 복사한다 | `SetMesh` |
| `ApplyChange(change)`, `RevertChange(change)` | 변경 기록(5.7절)을 적용하거나 되돌린다 | `ApplyChange` |
| `TransformMesh(transform)`, `InverseTransformMesh(transform)` | 정점, 법선, 접선을 옮긴다. 뒤집히는 배율이면 삼각형도 뒤집는다 | `ApplyTransform` |
| `ConfigureMaterials(materials)`, `FitMaterialSlots()` | 머티리얼 슬롯을 통째로 넣는다. 메시가 쓰는 번호에 슬롯 수를 맞춘다. 메시가 비어도 하나는 둔다. 저장 값을 읽지 못했으면 슬롯을 없애지 않고 그 오류를 돌려준다 | `ConfigureMaterialSet`, `ValidateMaterialSlots` |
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
- 위치는 float로 줄인다. float에 담을 수 없는 위치가 있으면 그리지 않고 Error를 한 번 남긴다. 메모리가 모자라도 같다. 반만 바뀐 메시를 그리지 않는다. 정점과 색인을 합쳐 4 GiB가 넘는 메시는 자리를 잡기 전에 거른다.
- 색과 보조 삼각형을 정하는 함수는 읽기만 한다. 그 안에서 메시를 고치면 `Busy`이고, 그리기 함수를 바꾸면 Error를 남기고 무시한다.
- 재정의 머티리얼 함수는 에셋만 받는다. 실행 중에 만든 머티리얼은 `SetRuntimeMaterial`로 슬롯에 넣는다.
- UE와 다른 점: 슬롯에 머티리얼이 없는 번호도 자기 구간을 갖고 기본 머티리얼로 그린다. UE는 슬롯보다 큰 번호의 삼각형을 0번으로 그리거나 뺀다. 법선이 없는 삼각형은 면의 법선을 쓴다.

설정(모두 저장한다. 괄호는 기본값이다):

| 필드 | 뜻 | UE |
|---|---|---|
| `tangents`(`FromMesh`) | `FromMesh`는 접선 층, `Computed`는 UV 0과 법선에서 계산, `None`은 접선 없이 | `TangentsType` |
| `flatShading`(끔) | 면의 법선으로 그린다. 접선은 그대로다 | `bEnableFlatShading` |
| `twoSided`(끔) | 뒷면도 그린다. 메시는 그대로 두고 렌더러가 컬링만 끈다(`MeshComponent::DrawsBackFaces()`, Renderer 53.3절). 법선은 뒤집지 않는다(UE와 같다). 뒷면에서 법선까지 뒤집으려면 양면 머티리얼을 쓴다 | `bTwoSided`(`bDisableBackfaceCulling`) |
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
| `SetStoresMesh(false)` | 편집이 저장 값(6.2절)을 만들지 않는다. 저장, 복제, 되돌리기, prefab에는 빈 메시가 들어간다. 프레임마다 바뀌고 원본이 다른 곳에 있는 미리보기가 쓴다(메시 모델링 도구). UE에는 이 설정이 없다 |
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

메시를 바꾼 뒤에는 `UpdateCollisionShape(change)`를 부르고, 무엇이 바뀌었는지(`Vertices`, `Shape`)만 알린다. `None`이면 아무 일도 하지 않는다. 만들지 못해 앞 형상을 쓰는 중이면 `IsBodyShapeStale()`이 참이고, 파생 클래스가 `Shape`로 다시 부탁할 수 있다. 답하는 함수는 컴포넌트를 바꾸지 않는다. 답이 오류면 앞 형상을 둔다.

`DynamicMeshComponent`의 충돌은 처음에 꺼져 있다(`NoCollision`, UE와 같다).

| 필드 | 뜻 | UE |
|---|---|---|
| `complexCollision`(끔) | 메시의 삼각형으로 충돌 메시를 만든다 | `bEnableComplexCollision` |
| `collisionComplexity`(`SimpleAsComplex`) | 단순·complex 질의가 무엇을 보는가. 정적 메시의 값과 같다 | `CollisionType` |
| `simpleCollision`(빔) | 상자, 구, 캡슐, 볼록체. 정적 메시의 단순 충돌과 같은 값이다 | `AggGeom` |
| `deferCollisionUpdates`(끔) | 메시를 고쳐도 `UpdateCollision()`을 부를 때까지 앞 형상을 둔다 | `bDeferCollisionUpdates` |
| `useAsyncCooking`(끔) | 4.6절과 같다 | `bUseAsyncCooking` |
| `disableUvHitResults`(끔) | 물리 설정이 켜졌어도 이 메시의 충돌에는 UV를 두지 않는다. 메모리와 만드는 시간이 준다 | `bDisableMeshUVHitResults` |

- 넓이가 없는 삼각형은 뺀다. 기준은 물리 엔진이 버리는 것과 같다: 두 배 넓이가 0.02 cm² 이하(컴포넌트 배율을 곱하기 전)다. UE의 기준은 0.0001 cm²다. 한 변이 1.4 mm보다 작은 격자는 삼각형 충돌이 없으므로, 그런 메시는 배율로 키우지 말고 정점을 크게 만든다. 면의 재질 슬롯은 머티리얼 번호다. `TriangleFromCollisionFace(face)`가 맞은 면을 메시의 삼각형 번호로 바꾼다. 드릴이 맞은 자리에서 바로 고칠 수 있다. 앞 형상으로 부딪치는 동안 삼각형을 더하거나 지웠으면, 맞은 삼각형이 메시의 같은 자리에 그대로 있을 때만 번호를 주고 아니면 -1이다. 지운 번호를 새 삼각형이 다시 쓰기 때문이다.
- 위치만 바뀌면 충돌 정점만 보낸다. 넓이가 없던 삼각형이 넓어지거나 그 반대면 형상을 다시 만든다. 어느 쪽인지는 지금 형상의 면(삼각형 번호, 정점, 재질 슬롯)을 메시와 견주어 정한다. 그래서 법선이나 색만 바꾼 편집은 충돌을 건드리지 않는다. 비동기 작업이 도는 동안의 속성 편집(UV, 법선, 색, 머티리얼 번호)은 적어 두었다가 작업이 끝난 뒤 새 형상과 견준다. 면이 같으면 작업을 다시 보내지 않으므로, 매 프레임 색을 바꾸는 메시도 작업 하나로 끝난다.
- 물리 설정 `supportUvFromHitResults`를 켜면 충돌 메시가 UV 층을 모두 둔다. 맞은 자리의 UV를 `FindCollisionUv`가 준다(물리 모듈 14.11절). 예: 깎은 바위에 총알 자국을 그린다.
  - 채널 번호는 UV 층 번호다. 값이 없는 삼각형은 (0, 0)이다(UE와 같다). UV 층이 없는 메시는 `NotFound`다.
  - UV를 고치면 형상을 다시 만든다. 지금 형상의 UV를 메시와 견주므로, UV가 그대로인 편집은 다시 만들지 않는다. 설정을 실행 중에 바꾸면 다음 편집이 맞춘다. UE는 어떤 편집에도 다시 만든다.
  - 매 프레임 UV를 바꾸면서 그 UV를 묻지 않는 메시는 `disableUvHitResults`를 켠다. 켜면 UV 편집이 충돌을 건드리지 않는다.
  - 형상을 만들지 못한 뒤에는 UV만 고쳐도 다시 만들지 않는다(아래의 규칙). 그동안 `FindCollisionUv`는 앞 UV를 준다. `UpdateCollision()`이 지금 UV로 맞춘다.
- `complexCollision`이 꺼졌으면 삼각형은 어느 질의에도 들지 않는다. `ComplexAsSimple`로 쓰려면 둘 다 켜야 하고, `SetComplexAsSimpleCollision(true)`가 한 번에 한다.
- `SimpleAsComplex`에서 쓸 수 있는 단순 형상이 하나라도 있으면 그 형상이 complex 질의도 받고, 삼각형은 만들지 않는다(정적 메시와 같다). 단순 형상이 없으면 삼각형을 만들어 complex 질의에만 쓴다.
- 볼록체는 자기 점을 갖는다. 메시의 정점 번호를 가리키지 않으므로 메시를 고쳐도 그대로다. 점이 모자라거나 크기가 0인 도형은 `SetSimpleCollision`이 거부한다. 저장 값이나 Details에서 온 것은 그 도형만 빼고 Error를 한 번 남긴다.
- 미루기 시작할 때 이미 도는 비동기 작업은 끝나면 들어간다. 아직 시작하지 않은 것은 거두어 함께 미루고, 새 작업은 부탁하지 않는다. 미루는 동안 `UpdateCollision()`으로 부탁한 작업은 시작할 때의 메시로 만든다. `deferCollisionUpdates`와 `HoldCollisionUpdates`는 따로 켜지는데, 하나로 이미 미루는 중에 다른 하나를 켜도 그 작업은 거두지 않는다. 충돌 설정은 미루는 동안 setter로 바꿔도 함께 미룬다. Details와 되돌리기로 바꾸면 미루지 않고 바로 만든다.
- 삼각형이 `dynamic_mesh.max_collision_triangles`보다 많으면 충돌 메시를 만들지 않고 Warning을 한 번 남긴다. 단순 형상이 모든 질의를 받아 삼각형을 쓰지 않을 때와 충돌이 꺼져 있을 때(`NoCollision`)는 알리지 않는다. 충돌을 켜는 때 알린다. 기본값은 250,000이고 음수면 상한이 없다(UE `geometry.DynamicMesh.MaxComplexCollisionTriCount`).
- 편집 도구가 끄는 동안만 미루려면 `HoldCollisionUpdates(true)`를 쓴다. 저장하지 않는다(UE `SetTransientDeferCollisionUpdates`).
- 형상을 만들지 못했으면(메모리 부족, 실패한 작업) 앞 형상을 둔다. 모양이나 충돌 설정을 다시 바꾸거나 `UpdateCollision()`을 부르면 다시 만들어 본다. UV·색·머티리얼 번호만 바꾼 편집은 다시 만들지 않는다. 매 프레임 색을 바꾸는 메시가 실패를 되풀이하지 않게 한다.

## 6.6 Actor·스크립트·편집기(DM9f)

- `DynamicMeshActor`: 뿌리가 `DynamicMeshComponent`다. Movable, `BlockAll`, `CollisionComplexity::Default`이고 겹침 이벤트는 끈다(UE와 같다). 삼각형으로 부딪치려면 `SetComplexAsSimpleCollision(true)`를 부른다. UE의 계산용 메시 풀(`AllocateComputeMesh`)은 두지 않는다(DMD37).
- Sparks: `ResetMesh`, `ResetMeshToCube`, `IsMeshEmpty`, `MeshTriangleCount`, 6.4·6.5절 설정의 읽기와 쓰기, `HoldCollisionUpdates`, `UpdateCollision`, `ClearSimpleCollision`, `SetDisableUvHitResults`, `TriangleFromCollisionFace`, `ConfigureMaterials`, `FitMaterialSlots`, `SetOverrideRenderMaterial`, `SetSecondaryRenderMaterial`. `constantColor`는 Sparks의 `Color`로 주고받고 값을 그대로 옮긴다(sRGB 변환이 없다). 함수를 받는 설정(`SetTriangleColors` 등)과 단순 형상 넣기는 C++에만 있다. 메시를 고치는 연산 묶음은 Geometry Script에 해당하고 이 문서의 범위 밖이다(1.1절).
- `ResetMesh`와 `ResetMeshToCube`는 `DynamicMesh` 모듈의 `EnableStandardLayers`와 `BuildCubeMesh`를 쓴다: UV·법선·머티리얼·묶음 층을 켠 빈 메시, 한 변 100 cm이고 원점이 가운데인 상자(UE `FMinimalBoxMeshGenerator`와 정점·삼각형 차례가 같고 면마다 묶음이 하나다).
- 레벨 쿠킹(`Commandlet`)과 Strata가 이 모듈의 형식을 등록한다.
- Details는 설정만 보인다. 메시의 byte는 보이지 않는다. 단순 형상의 목록은 원소마다 `name`을 제목으로 쓴다.
- 엔진 머티리얼 `/Engine/Materials/M_VertexColor`(Unlit, 정점 색을 그대로 낸다)를 더하고, 필수 목록(`EngineContent.json5`)에 넣어 쓰는 에셋이 없어도 쿠킹되게 한다. 원본은 `Engine/SourceArt/Materials/M_VertexColor.rmaterial`이다. `colorOverride`가 코드에서 고정 id(`Material/EngineMaterialIds.h`의 `EngineVertexColorMaterialId`)로 찾기 때문이다.
- 화면 시험은 장면 PM(4.4절)의 둘째 부분이다(`Programs/Sandbox/EditorSource/MaterialSceneDynamicMesh.cpp`). 판 셋짜리 메시와 뒷면만 카메라를 보는 판 하나를 놓고, 설정을 하나씩 바꾸며 그린 깊이와 색을 대조한다: 슬롯의 머티리얼, 보조 삼각형의 머티리얼, 숨긴 보조 삼각형, 정점 색, 한 색, 묶음 색, 가운데 판을 깎은 뒤, 양면. 여덟 장면을 왼쪽부터 이어 `DynamicMesh_<장치>.png`로 쓴다.

## 6.7 시험

- byte: 무작위로 고친 메시와 모든 층을 쓰고 읽으면 번호와 비트까지 같다. 읽은 메시에 앞서 만든 기록이 적용된다. 모든 길이에서 자른 byte와 한 자리씩 바꾼 byte는 오류이거나 검사를 통과하는 메시다. 할당 실패마다 대상이 그대로다.
- 그릴 정점: 이음매, 빈 층, 면 법선, 보조 삼각형, 색 재정의, 부분 갱신이 새로 만든 것과 byte까지 같은 것.
- 편집: 바뀐 것마다 그림이 한 일(갱신과 새로 만들기), 실패를 돌려준 편집, 겹친 편집, 메모리 부족, 되돌리기와 복사, 저장하고 읽은 World, 깨진 저장 값, 그리기 함수 안의 편집.
- 충돌: 기반의 규칙(작업 취소, 거부된 형상, 실패한 작업)은 4.8절의 `ProceduralMeshComponent` 시험이 본다. 여기서는 이 컴포넌트의 답을 본다. 바꾼 것마다 형상을 만들거나 정점만 보내는지, 만드는 동안의 편집, 미루기, 삼각형 상한, 맞은 면의 삼각형 번호, `CollisionComplexity` 넷.
- hit의 UV: 설정을 켜고 끈 메시, 층 둘, 없는 층, 값이 없는 삼각형, 위치만 옮긴 뒤, UV만 고친 뒤(바로 만들 때와 작업이 도는 동안), 컴포넌트에서 끄고 켠 것과 되돌리기, 만들지 못한 뒤에 끄기, 지운 삼각형 뒤의 면, 이음매, 실행 중에 바꾼 물리 설정, 메시를 가진 채 등록하기, 견주기, 할당 실패.
