# 5. 편집할 수 있는 메시(DM8)

[목차](README.ko.md)

정점·모서리·삼각형의 이웃 관계를 늘 맞게 유지하는 메시다. 한 자리를 고칠 때 메시 전체를 다시 만들지 않는다. 예: 총알 자국 둘레의 삼각형만 잘게 나누고 안쪽으로 민다. 조각 도구가 붓 아래의 짧은 모서리를 접고 긴 모서리를 나눈다.

기준은 UE `FDynamicMesh3`, `TDynamicMeshOverlay`, `FDynamicMeshAttributeSet`이다(`GC/Public/DynamicMesh/`). 동작은 UE를 따르고 구현은 따로 쓴다. 다른 점은 5.9절과 [결정](01-ScopeStages.ko.md)에 적는다.

## 5.1 모듈과 단계

| 모듈 | 내용 | 의존 |
|---|---|---|
| `DynamicMesh`(`Engine/Source/Runtime/DynamicMesh`) | 메시, 편집 연산, 속성, 법선과 접선 | 공개: `Core`. World도 리플렉션도 쓰지 않는다 |
| `DynamicMeshFramework`(`Engine/Source/Runtime/DynamicMeshFramework`) | `MeshSource`·`ProceduralMeshSection`과의 변환, DM9의 컴포넌트 | `DynamicMesh`, `MeshSource`, `ProceduralMesh`, `WorldIntegration` |

UE도 `GeometryCore`와 `GeometryFramework`로 나눈다. 작업 스레드나 명령행 도구가 World 없이 메시를 고칠 수 있다.

| 단계 | 내용 |
|---|---|
| DM8a(구현, 빌드 전) | 저장, 번호, 더하기·지우기·뒤집기, 이웃 조회, 검사, 번호 당기기 |
| DM8b(구현, 빌드 전) | 모서리 연산: 나누기, 돌리기, 접기, 삼각형 찌르기, 모서리·정점 합치기, 정점 나누기 |
| DM8c(구현, 빌드 전) | 속성: 코너 값(UV, 법선, 접선, 색)과 이음매, 삼각형 값(머티리얼, 묶음), 정점 가중치 |
| DM8d1(구현, 빌드 전) | 법선과 접선 계산 |
| DM8d2(구현, 빌드 전) | 두 메시 형식과의 변환 |
| DM8e(구현, 빌드 전) | 변경 기록(되돌리기, 5.7절) |

## 5.2 저장

| 요소 | 값 |
|---|---|
| 정점 | 위치(`Vec3d`), 첫 모서리, 모서리 수, 삼각형 수 |
| 모서리 | 정점 둘(작은 번호 먼저), 삼각형 둘(둘째가 없으면 경계), 두 정점의 모서리 고리에서 앞뒤 모서리 |
| 삼각형 | 정점 셋과 모서리 셋. 모서리 `i`는 정점 `i`와 `i + 1`을 잇는다 |

규칙:

- 요소는 `SparseArray`에 담는다. 번호는 지우기 전까지 바뀌지 않고, 지운 번호는 다시 쓴다. 번호가 이어져 있지 않을 수 있으므로 반복은 `Vertices()`·`Edges()`·`Triangles()`로 한다.
- 정점의 모서리는 모서리 안에 든 앞뒤 번호로 고리를 이룬다. 더하고 빼는 데 할당이 없고 걸리는 시간이 일정하다. UE는 정점마다 번호 블록을 잡는다(`FSmallListSet`).
- 모서리에는 삼각형이 하나나 둘 붙는다. 셋째를 붙이는 편집은 거부한다. 삼각형이 하나도 없는 모서리는 바로 없앤다.
- 정점 하나를 두 부채꼴이 나눠 쓰는 것(나비 넥타이)은 허용한다. UE와 같다.
- 앞면은 정적 메시와 같다: 삼각형 `(a, b, c)`의 법선은 `Cross(c - a, b - a)` 방향이다.
- 이웃한 두 삼각형의 도는 방향이 다를 수 있다. 더할 때 막지 않고, 검사가 옵션으로 본다. UE와 같다.
- 위치는 배정밀도다. 되풀이해 나누고 접는 동안 오차가 쌓이고, 월드 단위로 다시 나누는 계산에도 쓰기 때문이다.

### 5.2.1 실패해도 그대로다

모든 편집은 세 단계다: 조건을 본다 → 필요한 자리를 모두 잡는다 → 고친다. 셋째 단계는 실패하지 않는다. 그래서 조건에 맞지 않거나 메모리가 모자라면 메시는 부르기 전과 같다(잡아 둔 용량만 늘 수 있다). UE는 할당 실패에서 프로세스를 끝내고, 고치는 도중의 모순은 `Failed_UnrecoverableError`로 돌려준다.

편집은 `MeshEditStatus`를 돌려준다. 다시 나누기는 같은 메시에서 모서리 수만 개를 시도하고 거절된 까닭에 따라 다음 일을 정하므로, `ErrorCode` 하나로는 모자라다.

| 값 | 뜻 | UE `EMeshResult` | `ErrorCode` |
|---|---|---|---|
| `Ok` | | `Ok` | `None` |
| `OutOfMemory` | 자리를 잡지 못했다 | — | `OutOfMemory` |
| `TooManyElements` | 번호가 32비트를 넘는다 | — | `CapacityExceeded` |
| `InvalidValue` | 유한하지 않은 위치, 0–1 밖의 비율 | — | `InvalidArgument` |
| `NotAVertex`·`NotAnEdge`·`NotATriangle` | 없는 번호 | `Failed_NotA*` | `NotFound` |
| `AlreadyExists` | 지정한 번호를 이미 쓴다 | `Failed_VertexAlreadyExists`, `Failed_TriangleAlreadyExists` | `AlreadyExists` |
| `RepeatedVertex` | 한 삼각형이 같은 정점을 두 번 쓴다 | `Failed_InvalidNeighbourhood` | `InvalidArgument` |
| `NonmanifoldEdge` | 모서리에 셋째 삼각형이 붙는다 | `Failed_WouldCreateNonmanifoldEdge` | `Unsupported` |
| `IsBoundaryEdge` | 안쪽 모서리에만 되는 연산이다 | `Failed_IsBoundaryEdge` | `InvalidArgument` |
| `NotABoundaryEdge` | 경계 모서리에만 되는 연산이다 | `Failed_NotABoundaryEdge` | `InvalidArgument` |
| `EdgeExists` | 돌린 모서리가 이미 있다 | `Failed_FlippedEdgeExists` | `AlreadyExists` |
| `OrientationMismatch` | 두 삼각형의 도는 방향이 맞지 않는다 | `Failed_SameOrientation` | `InvalidArgument` |
| `InvalidNeighborhood` | 고치면 두 모서리나 두 삼각형이 겹친다 | `Failed_InvalidNeighbourhood` | `Unsupported` |
| `CollapsesComponent` | 접으면 그 덩어리가 없어지거나(삼각형 하나, 앞뒤 두 장, 사각형) 앞뒤 두 장으로 납작해진다(사면체) | `Failed_Collapse*`, `Failed_FoundDuplicateTriangle` | `Unsupported` |
| `CreatesBowtie` | 고치면 두 부채꼴이 한 정점에서만 만난다 | `Failed_WouldCreateBowtie` | `Unsupported` |
| `NotAnElement` | 코너 값 층에 없는 원소 | — | `NotFound` |
| `ElementOfOtherVertex` | 원소가 다른 정점의 것이다 | `Failed_InvalidNeighbourhood` | `InvalidArgument` |
| `AttributeSeam` | 속성의 이음매 때문에 값을 정할 수 없다(5.5절) | — (부르는 쪽이 막는다) | `Unsupported` |

`ToErrorCode(status)`가 마지막 열로 바꾸고, `MeshEditStatusName(status)`가 이름을 준다. 거절을 가리는 차례는 표의 차례와 상관없다. 까닭이 둘이면 먼저 본 것 하나를 준다.

## 5.3 기본 연산(DM8a)

```cpp
DynamicMesh mesh(allocator);
auto a = mesh.AddVertex({0, 0, 0});            // Result<uint32>
...
uint32 triangle = InvalidMeshId;
MeshEditStatus added = mesh.AddTriangle({a, b, c}, triangle);

for (uint32 edge : mesh.VertexEdges(vertex)) { ... }
```

| 함수 | 뜻 |
|---|---|
| `AddVertex(position)`, `InsertVertex(id, position)` | 정점을 더한다. `Insert`는 번호를 정해 더한다. `id`가 끝보다 크면 사이의 번호는 빈 번호가 된다 |
| `AddTriangle(vertices, id&)`, `InsertTriangle(id, vertices)` | 삼각형을 더하고 필요한 모서리를 만든다 |
| `RemoveTriangle(id, IsolatedVertices)` | 삼각형을 지운다. 기본값 `Remove`는 삼각형이 하나도 남지 않은 정점도 지운다 |
| `RemoveVertex(id)` | 정점과 거기 붙은 삼각형을 모두 지운다. 그 때문에 홀로 남은 이웃 정점은 남긴다 |
| `RemoveIsolatedVertices()` | 삼각형이 없는 정점을 지우고 개수를 준다 |
| `SetTriangle(id, vertices, IsolatedVertices)` | 번호를 두고 정점을 바꾼다. 두 정점이 그대로인 모서리는 번호도 그대로다. 코너 값은 비우고, 머티리얼 번호와 묶음은 남긴다 |
| `ReverseTriangle(id)`, `ReverseOrientation()` | 도는 방향을 뒤집는다. 정점 0과 1을 바꾼다 |
| `SetPosition(id, position)` | 위치를 바꾼다 |
| `Reserve(vertices, triangles)`, `Clear()`, `CopyFrom(other)` | `CopyFrom`은 번호를 지킨다. 빈 번호를 다시 쓰는 차례는 원본과 다를 수 있다 |
| `Append(other, MeshAppendOffsets&)` | 다른 메시를 통째로 뒤에 붙인다. 붙은 번호는 `원래 번호 + 시작 번호`다 |
| `Compact(MeshCompactMap*)` | 빈 번호를 없앤다. 차례는 지키고, 옛 번호에서 새 번호로 가는 표를 준다 |

조회(할당하지 않는다):

- `Position`, `TriangleVertices`, `TriangleEdges`, `EdgeVertices`, `EdgeTriangles`, `TrianglePositions`, `TriangleNormal`, `TriangleArea`, `TriangleCentroid`.
- `VertexEdges(v)`, `VertexTriangles(v)`, `VertexNeighbors(v)`: 고리를 도는 범위. 삼각형은 한 번씩만 나온다. 고리의 차례는 더한 차례일 뿐 둘레 차례가 아니다.
- `FindEdge(a, b)`(모서리가 적은 쪽 정점에서 찾는다), `FindTriangle(a, b, c)`, `OtherVertex(edge, v)`, `OtherTriangle(edge, t)`, `NeighborTriangle(t, side)`, `OpposingVertex(edge, t)`.
- `IsBoundaryEdge`, `IsBoundaryVertex`, `IsBoundaryTriangle`, `IsBowtieVertex`, `IsClosed()`.
- `Bounds()`는 정점에서 다시 센다. 삼각형이 없는 정점도 넣는다. 정점이 없으면 빈 상자다.
- `VertexFans(v, Array<uint32>& triangles, Array<MeshFan>& fans)`: 정점 둘레의 삼각형을 이어진 묶음마다 둘레 차례로 준다. 닫힌 묶음인지도 준다(UE `GetVtxContiguousTriangles`). 배열을 채우므로 `Result<void>`다.

없는 번호로 조회하면 `SparseArray`의 규칙대로 프로세스를 끝낸다. 확실하지 않으면 `IsVertex`·`IsEdge`·`IsTriangle`로 먼저 본다.

`ShapeVersion()`은 위치나 이웃이 바뀔 때, `TopologyVersion()`은 이웃이 바뀔 때 1씩 는다. 렌더와 충돌은 이 값으로 다시 만들지 정한다(DM9). 거부된 편집은 값을 바꾸지 않는다. 메시를 대입해도(`a = Move(b)`) 받는 쪽의 값은 되돌아가거나 그대로 있지 않고 1 는다. 내준 쪽도 빈 메시가 되므로 는다.

### 5.3.1 검사

`CheckMesh(mesh, MeshCheckOptions, MeshCheckIssue&)`는 처음 어긋난 규칙과 번호를 준다. 연산마다 시험이 부르고, 밖에서 들어온 메시를 받은 도구가 부른다. 보는 것: 모서리와 삼각형이 서로를 가리킨다, 모서리 고리의 앞뒤와 개수가 맞다, 같은 두 정점을 잇는 모서리가 둘이 아니다, 위치가 유한하다, 속성의 번호와 쓰임 수가 맞다, 삼각형의 끝 번호 밖에 코너 값이 남지 않았다. 옵션 `allowBowties`(기본 켬), `allowOppositeOrientation`(기본 켬)을 끄면 그것도 어긋난 것으로 본다. 작업 배열을 잡으므로 `Result<bool>`이다(참이면 맞다).

## 5.4 모서리 연산(DM8b)

각 연산은 결과 구조체를 준다. 속성(5.5절)과 부르는 쪽이 같은 구조체를 쓴다. 아래에서 `t0 = [a, b, c]`, `t1 = [b, a, d]`가 모서리 `ab`를 나눠 쓴다.

| 연산 | 결과 |
|---|---|
| `SplitEdge(edge, t, info)` | 새 정점 `f = lerp(a, b, t)`. `t0 = [a, f, c]`, 새 `t2 = [f, b, c]`, `t1 = [f, a, d]`, 새 `t3 = [b, f, d]`. 원래 모서리는 `af`가 된다. 경계 모서리면 `t1`·`t3`가 없다. `t`는 `EdgeVertices`의 첫 정점에서 잰다 |
| `FlipEdge(edge, info)` | 모서리가 `cd`가 된다. `t0 = [c, d, b]`, `t1 = [d, c, a]`. `cd`가 이미 있으면 `EdgeExists`, 두 삼각형의 도는 방향이 다르면 `OrientationMismatch` |
| `CollapseEdge(keep, remove, t, options, info)` | `remove`가 `keep`으로 들어간다. `keep`의 위치는 `lerp(keep, remove, t)`. `t0`·`t1`이 없어진다 |
| `PokeTriangle(triangle, weights, info)` | 안에 정점을 더해 셋으로 나눈다: `[a, b, f]`, `[b, c, f]`, `[c, a, f]` |
| `MergeEdges(keep, discard, t, options, info)` | 경계 모서리 둘을 하나로 붙인다. 두 모서리가 정점을 나눠 써도 된다. 함께 붙는 모서리는 아래 규칙을 본다 |
| `MergeVertices(keep, remove, t, options, info)` | 모서리로 이어졌으면 접고, 함께 아는 정점이 있으면 그리로 가는 경계 모서리를 모두 붙이고, 없으면 나비 넥타이를 만든다. 뒤의 것은 두 정점이 모두 경계일 때만 한다(`options.allowInteriorBowties`를 켜면 언제나) |
| `SplitVertex(vertex, triangles, info)` | 준 삼각형만 새 정점으로 옮긴다. 옮기는 쪽과 남는 쪽 사이의 모서리는 둘로 갈라져 경계가 된다 |

규칙:

- 나누기와 찌르기는 각 삼각형이 원래 돌던 방향을 지킨다. UE의 `SplitEdge`는 `t1`이 `t0`와 맞물려 돈다고 보고 다시 써서, 방향이 어긋난 이웃을 조용히 뒤집는다.
- 접기의 조건은 이웃 조건이다: 두 정점이 함께 아는 정점은 `c`와 `d`뿐이어야 한다. 아니면 두 삼각형이 포개진다(`InvalidNeighborhood`).
- 두 정점을 합치면(접기, 모서리 붙이기, 정점 합치기) 두 정점이 함께 아는 정점마다 그리로 가는 두 모서리가 하나로 붙는다. 붙일 모서리를 모두 먼저 보고, 하나라도 다음에 걸리면 전체를 거부한다. 그래서 이웃 고리의 차례와 상관없이 답이 같다.
  - 두 모서리 가운데 하나라도 경계가 아니다: `InvalidNeighborhood`.
  - 붙이면 두 삼각형이 같은 세 정점을 쓴다: `InvalidNeighborhood`. 접기에서는 `CollapsesComponent`이고 `allowTetrahedronCollapse`로 받아들인다.
  - 두 삼각형이 같은 방향으로 돈다: `OrientationMismatch`. 나눠 쓰는 정점에서 둘 다 나가거나 둘 다 들어오는 두 모서리를 `MergeEdges`로 붙일 때도 같다.
- 찌르기의 무게는 합을 1로 맞춰 쓰고, 위치는 첫 정점에서 잰 차이로 정한다. 원점에서 멀어도 자리가 밀리지 않는다.
- 접기의 옵션은 UE와 같고 모두 기본 끔이다: 경계의 두 정점을 잇는 안쪽 모서리 접기(`allowBoundaryBridge`), 삼각형 구멍 메우기(`allowHoleCollapse`), 사면체를 앞뒤 두 장으로 접기(`allowTetrahedronCollapse`). 사면체인지는 두 정점의 건너편 면이 모두 있는지로 보므로 어느 쪽을 남기든 답이 같다.
- 옵션을 모두 켜도 조각이 통째로 없어지는 접기는 `CollapsesComponent`다: 떨어진 삼각형 하나, 사각형, 앞뒤로 포갠 두 장.
- 앞뒤로 포갠 두 삼각형의 모서리는 나누거나 돌릴 수 없다(`InvalidNeighborhood`).
- `MergeEdges`는 삼각형이 도는 방향으로 짝을 정한다. 그 짝이 엇갈린 짝보다 멀면 `OrientationMismatch`다. `checkPositions`를 끄면 멀어도 붙인다.
- 정점 합치기는 한쪽에 삼각형이 없으면 옵션 없이 한다. 나비 넥타이가 생기지 않는다.
- 접기, 돌리기, 합치기는 할당하지 않는다. 접기와 합치기의 비용은 없어지는 정점의 둘레에 비례한다. 다만 접을 수 있는지 볼 때 두 정점이 모두 경계인지 확인하느라 남는 정점의 둘레를 돌 수 있다.
- `CanCollapseEdge(keep, remove, options)`는 고치지 않고 판정만 한다. 실제 접기와 같은 함수를 쓴다.

## 5.5 속성(DM8c)

`mesh.Attributes()`가 `MeshAttributes`를 준다. 처음에는 층이 하나도 없고, 쓸 것만 켠다(`SetUvLayerCount`, `EnableNormals` 등). 켜는 함수는 실패하면 아무것도 바꾸지 않는다. 층의 포인터는 그 층을 끄거나 메시를 대입·파괴할 때까지 유효하다. `CopyFrom`도 메시를 통째로 바꾸므로 대입과 같다. 층을 켜고 끄거나 값을 정하면 `AttributeVersion()`이 는다. 편집 연산이 함께 바꾼 값은 `TopologyVersion()`이 알린다.

### 5.5.1 코너 값

UV처럼 한 정점에서 삼각형마다 다를 수 있는 값이다. 값은 원소에 담고, 삼각형마다 원소 번호 셋을 둔다. 한 모서리의 두 삼각형이 다른 원소를 쓰면 그 모서리가 이음매다. UE의 overlay와 같다.

| 층 | 값 | UE |
|---|---|---|
| UV | `Vec2`, 0–8층 | `GetUVLayer` |
| 법선 | `Vec3` | `PrimaryNormals` |
| 접선 | `Vec4`. `w`는 종법선의 부호(±1) | `PrimaryTangents`와 `PrimaryBiTangents` |
| 색 | 선형 `Vec4` | `PrimaryColors` |

원소는 쓰이는 동안 정점 하나에만 속한다. 처음 쓰는 삼각형이 그 정점을 정한다. 다른 정점에서 쓰려 하면 `ElementOfOtherVertex`다. 삼각형은 원소 셋을 모두 갖거나 하나도 갖지 않는다. 쓰는 삼각형이 없어진 원소는 없앤다. `AddElement`로 더하고 아직 쓰지 않은 원소는 `RemoveUnusedElements()`까지 남는다.

편집 연산이 값을 맞춘다:

- 나누기는 새 정점의 값을 보간한다. 이음매면 양쪽에 하나씩 만든다.
- 접기는 없어지는 두 삼각형이 쓰던 원소를 같은 비율로 보간한다. 이음매를 따라 접으면 양쪽을 따로 보간하고, 한쪽에만 값이 있으면 그쪽만 보간한다. 두 정점의 다른 원소는 자리가 옮겨져도 값이 그대로다. 섞을 짝이 없기 때문이다. UE도 같다.
- 모서리와 정점 합치기는 원소를 합치지 않는다. 붙인 자리가 이음매가 된다.
- 삼각형을 새로 더하거나 `SetTriangle`로 정점을 바꾸면 값이 없다.
- 정점을 나누면 옮긴 쪽이 원소의 사본을 갖는다. 그 원소를 쓰는 삼각형이 모두 옮겨 갔으면 원소도 옮겨 간다.
- 뒤집기는 코너의 차례만 맞춘다. 법선의 방향은 그대로이므로 필요하면 다시 센다(5.6절).
- 번호 당기기(`Compact`)는 원소의 번호를 바꾸지 않는다.
- 붙이기(`Append`)는 한쪽에만 있는 층을 켠다. 값을 조용히 버리지 않는다.

보간한 법선과 접선은 길이를 1로 맞춘다. 반대 방향이라 섞은 길이가 섞기 전 길이의 1e-6배보다 짧으면 비율이 큰 쪽 값을 둔다. 종법선의 부호는 섞지 않고 비율이 큰 쪽을 쓴다. 비율이 정확히 1이면 값을 그대로 옮긴다. UE는 맞추지 않는다.

`AttributeSeam`으로 거부하는 것: 이음매 모서리를 돌리기, 한쪽 삼각형에만 값이 있는 모서리를 돌리기, 이음매의 끝(두 정점 가운데 한쪽에서만 원소가 갈린 모서리)을 접기. UE는 이 경우를 부르는 쪽이 막아야 하고, 그러지 않으면 값이 틀어진다. 값을 버려도 되는 도구는 그 층을 먼저 비운다.

`IsSeamEdge`는 경계 모서리를 이음매로 보지 않는다. UE는 이음매로 본다.

조회: `IsSeamEdge`, `IsSeamEndEdge`, `IsSeamVertex`, `ElementAt(triangle, vertex)`, `VertexElements(v, out)`. 만들기: `CreatePerVertex()`(정점마다 하나), `CreateFromPredicate(canShare)`(정점 둘레에서 이웃한 두 삼각형이 원소를 함께 쓰는지 묻는다), `CreateFromCorners(groups, count)`(삼각형의 코너마다 쓸 원소의 번호를 준다). 셋 다 값은 0으로 만들고, 부르는 쪽이 `SetValue`로 채운다. 나누고 합치기: `SplitElement`, `MergeElements`, `SplitBowties()`.

### 5.5.2 삼각형 값과 정점 값

- `MaterialIds()`: 삼각형마다 `uint32`. 켜지 않으면 `nullptr`.
- `GroupLayer(i)`: 삼각형마다 `uint32`. 다각형이나 고른 면을 묶는다. UE의 `TriangleGroups`와 polygroup 층을 하나로 본다.
- `WeightLayer(i)`: 정점마다 `float`. 붓의 세기 같은 값이다.

나눈 삼각형은 원래 삼각형의 값을 물려받는다. 나누고 접고 합친 정점은 위치와 같은 비율로 보간한다. 새로 더한 요소는 0이다.

### 5.5.3 스킨 가중치와 morph(MM2)

에디터의 [메시 모델링 도구](../MeshModeling/README.ko.md)가 스킨 메시의 원본을 고칠 때 쓴다. 이름이 있는 층이다. 이름의 대소문자(ASCII)는 가리지 않는다.

- `SkinLayer(i)`(`MeshSkinLayer`): 정점마다 `MeshBoneWeights`. 본 12개까지이고 가중치는 0–65535다. 큰 것부터, 같으면 본 번호가 작은 것부터 둔다. 합은 언제나 65535이거나, 묶인 본이 없으면 비어 있다. 값을 넣을 때 맞춘다: 같은 본은 더하고, 12개를 넘으면 작은 것을 버린다(UE `FBoneWeights`).
- `MorphLayer(i)`(`MeshMorphLayer`): 정점마다 `Vec3` 위치 차이(UE `FDynamicMeshMorphTargetAttribute`).

나누고 접고 합친 정점은 다른 정점 값처럼 위치와 같은 비율로 섞는다. 가중치는 본마다 섞은 뒤 다시 맞추고, 한쪽이 비어 있으면 다른 쪽을 그대로 쓴다. 새로 더한 정점은 비어 있다. `Append`는 이름이 같은 층끼리 잇는다. `TransformMesh`는 morph의 차이도 함께 돌리고 늘린다. 본 번호가 가리키는 계층은 메시가 갖지 않는다.

본과 조각 층은 두지 않는다. 스킨 메시의 실행 중 편집은 이 문서의 범위 밖이다(1.1절).

## 5.6 법선·접선과 변환(DM8d)

### 5.6.1 법선과 접선(DM8d1)

- `ComputeVertexNormals(mesh)`: 법선 층을 정점마다 하나로 다시 만든다. 넓이와 꼭짓점 각을 곱해 섞는다(UE `FMeshNormals`의 기본값). `MeshNormalWeights`로 하나씩 끌 수 있다. 다른 법선 함수도 같다.
- `ComputeNormalsByAngle(mesh, degrees)`: 이웃한 두 면의 각이 이보다 작을 때만 원소를 나눠 쓴다(UE `InitializeOverlayTopologyFromOpeningAngle`).
- `ComputeNormalsByGroup(mesh, groupLayer)`: 묶음 층의 값이 같은 삼각형끼리만 원소를 나눠 쓴다(UE `InitializeOverlayTopologyFromFaceGroups`).
- `RecomputeNormals(mesh)`: 지금의 이음매를 두고 값만 다시 센다.
- `RecomputeNormalsOf(mesh, triangles)`: 준 삼각형이 쓰는 원소만 다시 센다. 할당하지 않는다. 붓으로 일부만 옮길 때 쓴다.
- `ComputeTangents(mesh, uvLayer)`: 이음매는 UV와 법선의 이음매를 합친 것에, 종법선의 부호가 바뀌는 자리를 더한 것이다. 면의 접선을 법선에 수직인 평면에 눕혀 꼭짓점 각을 무게로 섞는다. `ComputeCornerTangents(mesh, uvLayer, out)`는 메시를 바꾸지 않고 코너마다의 값만 준다. 그리기가 쓴다(6.4절).

메모리가 모자라 실패하면 층의 내용이 그대로이고, 없던 층을 켜 두지도 않는다. 섞은 값이 서로 지워지면(섞기 전 길이의 1e-6배보다 짧으면) 무게가 가장 큰 면의 값을 쓴다. 넓이가 있는 면이 하나도 없으면 법선은 +Z다. 무게가 비기면 번호가 작은 삼각형이 이긴다. 그래서 일부만 다시 센 값과 모두 다시 센 값이 반올림 안에서 같다.

눌린 삼각형은 정확히 0인지 보지 않고 비율로 거른다. 한 직선 위의 세 점도 반올림 때문에 넓이가 0이 되지 않고, 그 방향은 아무 뜻이 없는데 꼭짓점 각은 180도라 이웃 전체와 같은 무게로 섞이기 때문이다. 위치는 높이가 가장 긴 변의 1e-6배보다 낮으면, UV는 float 좌표의 반올림보다 넓지 않으면 눌린 것으로 본다. `ProceduralMesh`의 접선도 같은 기준이다.

접선을 셀 수 없는 자리:

| 삼각형 | 접선 |
|---|---|
| UV가 점이나 선으로 눌렸거나, 넓이가 없다 | UV와 법선의 원소가 같은 이웃의 원소를 함께 쓴다. 이웃이 없으면 법선에 수직인 아무 방향이다 |
| 법선이 없거나 길이가 0이다 | 면의 법선으로 세고 이웃과 나눠 쓰지 않는다 |
| UV가 없다 | 접선도 없다 |

종법선은 `Cross(법선, 접선) * w`다. 정적 메시의 정점과 같다.

### 5.6.2 변환(DM8d2)

세 함수 모두 World가 필요 없고 어느 스레드에서나 부른다. 실패하면 받는 쪽이 그대로다.

**`ReadMeshSource(source, options, DynamicMesh&, MeshReadReport&)`** — 정적 메시 원본을 편집할 메시로 읽는다(UE `FMeshDescriptionToDynamicMesh`).

- 정점과 삼각형의 번호는 원본과 같다. 그래서 번호를 잇는 표가 따로 필요 없다.
- 같은 정점을 두 번 쓰는 삼각형은 빼고, 그 번호는 비워 둔다.
- 이미 두 삼각형이 붙은 모서리에 셋째가 붙으면 그 모서리의 두 정점을 복제해 붙인다. 복제한 정점은 원본의 정점 뒤에 온다. 세 모서리가 모두 복제한 정점에 닿으므로 그 삼각형은 이웃에서 통째로 떨어진다. 다시 써도 붙지 않는다.
- 한 정점에서 값이 같은 코너끼리 원소 하나를 쓴다. 원본에 없는 속성의 층은 켜지 않는다.
- 딱딱한 모서리(`IsHard`)는 법선 층의 이음매가 된다. 법선이 같거나 0이어도 양쪽이 원소를 따로 쓴다. 법선이 없고 딱딱한 모서리만 있으면 층을 켜고 0을 담는다. `RecomputeNormals`를 부르면 딱딱한 모서리를 지켜 다시 센다.
- 유한하지 않은 값은 `SanitizeMeshSource`와 같은 값으로 고친다. 뺀 삼각형, 복제한 정점, 고친 값의 수를 보고에 적는다.
- `polygonLayer`를 켜면 다각형 번호를 묶음 층에 담는다. `attributes`를 끄면 모양만 읽는다.

**`WriteMeshSource(mesh, options, MeshSource&)`** — 정적 메시 에셋으로 저장하는 길이다(UE `FDynamicMeshToMeshDescription`).

- 삼각형마다 다각형 하나이고, 머티리얼 번호가 다각형 묶음이다. 슬롯 이름은 옵션으로 준다.
- 코너는 삼각형마다 셋을 새로 만든다(UE와 같다). 정적 메시 빌드가 접선과 라이트맵 UV를 코너마다 쓰므로, 나눠 쓰면 마지막 삼각형의 값이 다른 삼각형에도 남는다. 같은 렌더 정점은 빌드가 다시 합친다.
- 머티리얼 슬롯 이름은 메시가 갖지 않는다. `ReadMaterialSlotNames(source, names)`로 읽어 옵션에 넘긴다. 넘기지 않으면 이름이 없어져 빌드가 번호로 슬롯을 찾는다.
- 법선의 이음매를 딱딱한 모서리(`IsHard`)로 적는다. 값이 없는 법선은 0이 되고, 정적 메시 빌드가 그 코너만 다시 센다.

**`BuildProceduralSections(mesh, Array<ProceduralMeshSection>&)`** — 머티리얼 번호마다 구간 하나다. 렌더(DM9)와 디버그가 쓴다. 법선이 없거나 길이가 0인 삼각형은 면의 법선을 써서 각지게 보인다. UE는 정점 법선을 쓰고, 컴포넌트에서 각진 셰이딩을 켰을 때만 면의 법선을 쓴다. 정적 메시 빌드는 그런 자리를 부드럽게 채우므로, 구운 모습과 맞추려면 먼저 법선을 센다.

엔진 이름이 없는 층은 원본의 사용자 속성 둘에 담는다. 채널 하나가 층 하나이고 255층까지다.

| 층 | 속성 |
|---|---|
| 묶음(`GroupLayer`) | 삼각형 `GroupLayers`(`UInt32`) |
| 가중치(`WeightLayer`) | 정점 `WeightLayers`(`Float`) |

스킨 가중치와 morph는 엔진 이름의 속성(`SkinWeights`, `SkinWeights-<이름>`, `Morph-<이름>`)과 오간다. 합이 맞지 않는 가중치와 유한하지 않은 morph 값은 고치고 센다.

옮기지 않는 것: 다각형(쓸 때 삼각형이 된다), 삼각형이 쓰지 않는 모서리와 코너, 부분 이름, morph의 법선 차이(없으면 스킨 메시 빌드가 다시 센다), 그 밖의 사용자 속성.

## 5.7 변경 기록(DM8e)

`MeshChange`는 메시의 두 상태가 다른 자리만 담은 값이다(UE `FDynamicMeshChange`). 되돌리기 기록 하나가 이 값 하나를 갖는다. 예: 붓질을 시작할 때 메시를 복사해 두고, 붓을 떼면 두 메시를 비교해 기록을 만든다.

```cpp
DynamicMesh before(allocator);
if (auto copied = before.CopyFrom(mesh); !copied) { return copied; }
// ... mesh를 마음껏 고친다 ...
MeshChange change(allocator);
if (auto captured = change.Capture(before, mesh); !captured) { return captured; }
// 되돌리기: change.Revert(mesh), 다시 하기: change.Apply(mesh)
```

담는 것:

- 정점·모서리·삼각형의 칸 가운데 값이 다르거나 한쪽에만 있는 것. 양쪽의 값을 모두 담는다. 모서리 고리의 앞뒤 번호까지 담으므로, 되돌린 메시는 요소의 번호와 고리의 차례까지 처음과 같다.
- 층마다 다른 원소와 값, 코너, 삼각형 값, 정점 값. 켜고 끈 층도 담는다(그 층의 기본값은 빼고 담는다). 이름이 있는 층은 차례와 이름도 담고, 적용할 때 이름까지 같아야 한다. 층은 차례로 견주므로 가운데 층을 없애면 뒤의 층도 바뀐 것으로 담긴다.
- 정점이 바뀐 삼각형의 코너. 코너가 그대로여도 담아서, 그 사이 코너가 달라진 메시를 알아본다.

적용(`Apply`·`Revert`):

1. 기록한 자리의 지금 값이 기록과 같은지 모두 본다. 층의 구성도 같아야 한다. 새로 적을 코너는 그 삼각형의 정점과 원소의 정점이 맞는지, 새로 이을 두 정점이 이미 이어져 있지 않은지도 본다. 다르면 `InvalidArgument`이고 메시는 그대로다.
2. 자리를 모두 잡는다. 메모리가 모자라면 메시는 그대로다.
3. 칸을 바꿔 쓴다. 실패하지 않는다.

- 기록하지 않은 자리는 건드리지 않는다. 그래서 층의 구성이 같으면, 서로 떨어진 곳을 고친 두 기록은 만든 차례와 상관없이 되돌릴 수 있다. 위치만 바꾼 기록도 그 사이 층을 켜거나 껐으면 거부한다. 겹치면 거부한다. 뒤의 편집이 앞의 편집에서 비운 번호를 다시 쓴 것도 겹친 것이다. 고친 칸이 겹치지 않아도 같은 두 정점을 저마다 이었으면 거부한다. 정점 c를 b에 합치면 모서리 a–c가 a–b가 되지만 a의 칸은 그대로라서, 다른 쪽에서 b에 붙은 모서리를 a로 옮긴 편집과 겹치는 칸이 없다. 같은 까닭으로, 같은 상태인 다른 사본에도 쓸 수 있다.
- 층을 없애는 기록은 그 층에 기록하지 않은 값이 있으면 거부한다. 층을 켜는 기록은 담은 값을 둘 요소가 없으면 거부한다.
- 번호의 끝(`VertexIdLimit` 등)과 잡아 둔 용량은 줄지 않는다. 되돌리며 비운 번호는 작은 것부터 다시 쓴다.
- 버전은 되돌려도 줄지 않는다. 위치만 바꾸는 기록은 `TopologyVersion`을 올리지 않는다. `ChangesTopology()`로 미리 알 수 있다.

`ByteSize()`는 기록이 쥔 byte다. 되돌리기 목록이 예산을 셀 때 쓴다.

UE는 고치기 전에 삼각형마다 `SaveTriangle`을 부르게 한다. 하나라도 빠뜨리면 되돌린 메시가 조용히 어긋난다. 여기서는 두 상태를 비교하므로 빠뜨릴 수 없고, 어떤 연산이나 외부 함수로 고쳤든 같다. 대신 고치는 동안 사본 하나만큼의 메모리를 쓰고, 만드는 시간이 메시 크기에 비례한다(UE의 `BeginChange`도 메시 크기에 비례한다).

## 5.8 시험

- 모든 편집 시험은 끝에 `CheckMesh`를 부른다.
- 무작위 편집 시험: 고정한 씨앗으로 연산 수천 번을 섞어 하고(기본 연산은 정점 열네 개, 모서리 연산은 격자와 닫힌 메시), 연산마다 검사한다. 단순한 참조 구현(삼각형 목록만 들고 매번 이웃을 다시 센다)과 이웃·경계·개수를 맞댄다. 접기와 합치기를 거부한 까닭도 참조 구현이 따로 센 것과 같아야 하고, 결과 구조체의 번호도 맞댄다.
- 할당 실패 시험: 연산마다 n번째 할당을 실패시키고(`NFailAllocator`), 메시가 부르기 전과 같은지 본다.
- 거부하는 까닭마다 가장 작은 메시 하나(삼각형 하나, 앞뒤 두 장, 사면체, 사각형, 나비 넥타이).
- 속성: 이음매를 가로질러·따라·끝에서 나누고 접기, 값이 일부 삼각형에만 있는 층, 층이 없을 때.
- 법선과 접선: 정육면체의 모서리(각·묶음), 넓이와 각의 무게, 뒤집힌 UV가 만나는 자리, 눌린 UV, 일부만 다시 센 값과 모두 다시 센 값.
- 변경 기록: 무작위 편집 묶음마다 기록을 만들고, 모두 거꾸로 되돌리고 다시 해서 단계마다의 사본과 맞댄다. 떨어진 두 자리의 기록은 차례를 바꿔 되돌린다. 같은 메시(격자와 띠)에서 갈라진 두 편집의 한쪽 기록을 다른 쪽에 적용해, 거부하거나 이웃 관계가 맞는 메시가 되는지 수천 번 본다. 기록과 다른 메시, 켜고 끈 층, 할당 실패를 따로 본다.
- 변환: `MeshSource`를 읽고 다시 쓰면 위치·UV·법선·머티리얼이 같다. 셋이 나눠 쓰는 모서리는 정점을 복제한다. 쓴 원본을 `BuildStaticMeshLod`로 빌드해 거울 UV의 접선과 딱딱한 모서리도 본다.

이 모듈은 `Core`만 쓰므로 시험을 엔진 빌드 없이 따로 돌릴 수 있다.

## 5.9 UE와 다른 점

- 편집이 실패하면 메시가 그대로다. 메모리가 모자란 경우도 같다(5.2.1절).
- 속성의 이음매를 망가뜨리는 돌리기와 접기를 거부한다(5.5.1절).
- 정점마다 하나뿐인 법선·UV·색(`EnableVertexNormals` 등)이 없다. 코너 값 층 하나로 쓴다.
- 접선은 층 하나이고 종법선은 부호로 둔다. 정적 메시의 정점과 같은 꼴이다.
- 경계 모서리는 이음매가 아니다(5.5.1절).
- 접선은 종법선의 부호가 같은 삼각형끼리만 묶는다. UE는 부호를 보지 않고, 섞고 있는 합과 접선이나 종법선의 내적이 −0.99 이하인 삼각형만 따로 나눈다.
- UV가 눌린 삼각형은 같은 UV와 법선의 원소를 쓰는 이웃의 접선을 쓴다. UE는 아무 이웃 모서리의 접선을 베낀다(5.6.1절).
- 메시를 붙일 때 한쪽에만 있는 속성 층을 켠다.
- 두 정점을 합칠 때 함께 붙는 모서리도 방향과 포개짐을 본다. UE는 경계인지만 보고 붙인다(5.4절).
- 똑같은 삼각형이 두 번 있으면 둘째를 겹친 면으로 둔다. UE는 버린다.
- 에셋 원본의 딱딱한 모서리를 법선의 이음매로 지킨다. UE 변환은 법선 값만 본다(5.6.2절).
- 변경 기록은 두 상태를 비교해 만들고, 적용하기 전에 메시가 기록과 맞는지 본다. UE는 고치는 쪽이 자리를 저장하고, 어긋나면 `ensure`만 남긴 채 계속한다(5.7절).
- 한 정점에 붙는 모서리 수의 상한(UE는 65,535에서 `Failed_HitValenceLimit`)이 없다.
