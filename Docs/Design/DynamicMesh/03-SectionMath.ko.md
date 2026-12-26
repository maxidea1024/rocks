# 3. 구간 값과 계산 함수

[목차](README.ko.md)

UE `KismetProceduralMeshLibrary.cpp`의 계산 부분이다. 모두 World 없이 부를 수 있는 자유 함수이고, 부르는 스레드를 가리지 않는다.

## 3.1 값

```cpp
// 정점의 접선이다. flipBitangent면 cross(normal, direction)의 반대를 쌍법선으로 쓴다.
ROCKS_STRUCT()
struct ProceduralMeshTangent {
    Vec3 direction{1, 0, 0};
    bool flipBitangent = false;
};

ROCKS_STRUCT()
struct ProceduralMeshVertex {
    Vec3 position;
    Vec3 normal{0, 0, 1};
    ProceduralMeshTangent tangent;
    Color color{255, 255, 255, 255};
    Vec2 uv0, uv1, uv2, uv3;
};

ROCKS_STRUCT()
struct ProceduralMeshSection {
    explicit ProceduralMeshSection(Allocator&) noexcept;

    Array<ProceduralMeshVertex> vertices;
    Array<uint32> indices;          // 삼각형마다 셋
    bool collisionEnabled = false;
    bool visible = true;
};
```

- 삼각형의 앞면 차례는 정적 메시와 같다. 삼각형 `(a, b, c)`의 앞면 법선은 `cross(c - a, b - a)` 방향이고, 앞에서 보면 반시계 방향이다(UE와 같다).
- `ProceduralMeshStreams`는 만들기와 갱신의 입력이다(빌린 `Span` 묶음: `positions`, `normals`, `uvs[4]`, `colors`, `tangents`). 비어 있는 배열은 "없음"이다. 그 밖에는 길이가 `positions`와 같아야 한다(DMD2).

```cpp
// 구간을 새 값으로 만든다(UE CreateMeshSection의 데이터 부분). 없는 배열은 기본값이다. 같은 정점을 두 번 쓰는
// 삼각형은 버리고 droppedTriangles에 센다. 실패하면 out을 바꾸지 않는다.
Result<void> BuildProceduralSection(const ProceduralMeshStreams& streams, Span<const uint32> indices,
                                    ProceduralMeshSection& out, usize& droppedTriangles) noexcept;

// 있는 배열만 구간의 정점에 덮어쓴다(UE UpdateMeshSection의 데이터 부분). 정점 수가 구간과 달라야 할 때는
// 구간을 새로 만든다. 실패하면 구간을 바꾸지 않는다.
Result<void> UpdateProceduralSection(const ProceduralMeshStreams& streams,
                                     ProceduralMeshSection& section) noexcept;
```

오류(`InvalidArgument`): 길이가 다른 배열, 3의 배수가 아닌 번호 수, 범위 밖 번호, 유한하지 않은 위치·법선·접선·UV. 갱신은 `positions`가 비어도 되고(위치를 그대로 둔다), 있는 배열의 길이는 구간의 정점 수와 같아야 한다.

UE의 갱신은 위치가 늘 있어야 한다. 색만 바꾸는 호출이 흔하므로 위치를 빼도 되게 한다.

## 3.2 도형

`ProceduralMeshGeometry`는 도형 함수의 출력이다(`positions`, `indices`, `normals`, `uvs`, `uv1s`, `tangents` 배열). 함수는 쓰지 않는 배열을 비운다.

| 함수 | UE | 내용 |
|---|---|---|
| `GenerateBoxMesh(halfExtent, out)` | `GenerateBoxMesh` | 면마다 정점 넷, 모두 24개. 법선·접선·UV도 UE와 같은 차례다 |
| `AppendQuad(indices, a, b, c, d)` | `ConvertQuadToTriangles` | `(a, b, d)`, `(b, c, d)` |
| `CreateGridTriangles(numX, numY, winding, out)` | `CreateGridMeshTriangles` | 정점 번호는 `x * numY + y`다 |
| `CreateGridWelded(numX, numY, spacing, out)` | `CreateGridMeshWelded` | 정점을 나눠 쓴다. 원점이 가운데이고 정점 번호는 `y * numX + x`다 |
| `CreateGridSplit(numX, numY, spacing, out)` | `CreateGridMeshSplit` | 칸마다 정점 넷. UV0은 칸 안의 0–1, UV1은 칸 가운데 |

- `GenerateBoxMesh`는 음수인 `halfExtent`를 거부한다(UE는 뒤집힌 상자를 만든다).
- `numX`나 `numY`가 2보다 작으면 UE처럼 빈 결과다. 음수이거나 정점 수가 `uint32`를 넘으면 `InvalidArgument`다. 간격이 유한하지 않아도 `InvalidArgument`다.
- `CreateGridSplit`은 UE의 계산을 그대로 옮긴다: 가운데를 잡을 때 칸 수가 아니라 정점 수를 쓰고(반 칸 치우친다), 높이는 `칸 번호 % 5 × 간격`이다. 이 함수로 만든 UE 메시와 모양이 같아야 하기 때문이다. 평평한 격자는 `CreateGridWelded`를 쓴다고 주석에 적는다.

## 3.3 법선과 접선

`CalculateMeshTangents(positions, indices, uvs, normals, tangents)`는 UE `CalculateTangentsForMesh`다.

1. 삼각형 법선은 `normalize(cross(p1 - p2, p0 - p2))`다.
2. 정점의 법선은 그 정점과 같은 자리(축마다 차이 0.0001 cm 이하)에 있는 모든 정점의 삼각형 법선을 삼각형마다 한 번씩 더해 단위로 만든 값이다. 면적이나 각도로 무게를 주지 않는다.
3. 접선은 그 정점을 직접 쓰는 삼각형의 UV 방향을 더한 값이다. UV가 없으면 `normalize(p0 - p2)`를 쓴다.
4. 접선을 법선에 직교하게 만들고, `dot(cross(normal, tangent), 쌍법선 합) < 0`이면 `flipBitangent`다.

UE와 다른 점:

- 같은 자리 찾기는 격자 해시로 한다(UE는 정점마다 전체를 훑는다). 결과는 같다.
- UV가 겹쳐 방향을 정할 수 없는 삼각형은 접선 합에 더하지 않는다. 합이 0인 정점은 법선에 수직인 축 하나를 쓴다. UE는 뒤집을 수 없는 행렬의 역행렬을 단위 행렬로 보므로 `normalize(p1 - p0)`가 접선으로 들어간다. UV와 관계없는 방향이다.
- 두 변의 외적 길이가 0.0001보다 짧은 삼각형은 법선이 없다. 이 규칙은 UE `GetSafeNormal`의 기본값과 같다.
- 합의 길이가 0.0001보다 짧으면 0으로 본다. 서로 지운 뒤 남은 반올림을 방향으로 쓰지 않는다.
- 법선 합이 0인 정점(삼각형이 없거나 서로 지운다)은 `(0, 0, 1)`이다. 렌더와 자르기는 단위 법선을 전제로 한다.

오류는 3.1절과 같다. 번호가 범위를 벗어나면 거부한다(UE는 마지막 정점으로 자른다).

## 3.4 구간 자르기

```cpp
// 자른 면 위에 생긴 선 하나다(컴포넌트 공간). 삼각형의 둘레를 따라 남는 쪽을 벗어나는 점이 start, 다시 들어오는 점이 end다.
struct SectionSliceEdge { Vec3 start; Vec3 end; };

// source를 plane으로 자른다. 앞면 쪽(거리 > 0)이 kept, 나머지가 other다. other가 null이면 버린다. 자르며 생긴 선을
// edges 뒤에 더한다. source와 출력이 같은 구간이어도 된다. 실패하면 출력은 모두 그대로다.
Result<void> SliceSection(const ProceduralMeshSection& source, const Plane<double>& plane,
                          ProceduralMeshSection& kept, ProceduralMeshSection* other,
                          Array<SectionSliceEdge>& edges) noexcept;
```

- 정점은 거리가 0보다 크면 남는 쪽, 0 이하면 빠지는 쪽이다(UE와 같다).
- 두 쪽에 걸친 삼각형은 모서리마다 만나는 점을 만들어 다각형(정점 셋 또는 넷)으로 나누고 첫 정점에서 부채꼴로 삼각형을 만든다. 삼각형 차례는 그대로다.
- 만나는 점은 늘 남는 쪽 정점에서 빠지는 쪽 정점으로 보간한다(DMD7). 비율은 `d0 / (d0 - d1)`을 0–1로 자른 값이다. 위치·법선·접선·UV 넷은 선형 보간, 색은 채널마다 보간해 버림한다. 보간한 법선과 접선은 단위로 만든다(UE는 줄어든 길이를 그대로 둔다). 길이가 0이 되면 남는 쪽 값을 쓴다. `flipBitangent`는 남는 쪽 값이다.
- 같은 모서리를 두 삼각형이 자르면 만나는 정점을 하나만 만든다(모서리 → 새 정점 번호 해시). UE는 삼각형마다 새로 만든다.
- 두 점이 같은 자리인 선은 `edges`에 넣지 않는다.
- 선의 방향은 삼각형의 꼭짓점 차례를 따른다. 그래서 한 메시에서 나온 선은 모두 속이 찬 부분을 같은 쪽에 둔다(DMD12).
- `collisionEnabled`와 `visible`은 두 결과에 그대로 옮긴다. UE는 자른 구간의 충돌이 꺼지고 다시 보이게 된다. 자르지 않고 통째로 남은 구간은 값을 지키므로, 같은 규칙으로 맞춘다.
- 상자로 먼저 거르는 일은 컴포넌트 함수(4.5절)가 한다.

## 3.5 자른 면

```cpp
// edges로 닫힌 다각형을 찾아 section 뒤에 자른 면을 더한다. 면은 plane의 뒤쪽을 본다(남은 조각의 바깥).
Result<void> AppendSliceCap(Span<const SectionSliceEdge> edges, const Plane<double>& plane,
                            ProceduralMeshSection& section, SliceCapReport& report) noexcept;

// 앞 함수가 더한 면을 뒤집어 다른 조각의 구간에 더한다.
Result<void> AppendFlippedCap(const ProceduralMeshSection& from, usize firstVertex, usize firstIndex,
                              ProceduralMeshSection& to) noexcept;
```

1. **평면에 놓기**: 평면 법선에 수직인 두 축(`FindBestAxisVectors`)과 원점에서 평면에 내린 점을 기준으로 2D 자리를 구한다.
2. **잇기**:
   - 다른 선의 끝점이 선의 중간에 0.001 cm 안으로 닿으면 그 자리에서 선을 나눈다. 벽에 닿은 구멍과 T자 이음매가 매듭을 얻는다.
   - 똑같은 자리의 끝점을 매듭 하나로 묶는다. 끝점이 홀수인 매듭은 0.01 cm(UE `EdgeMatchTolerance`) 안에서 서로 가장 가까운 홀수 매듭과 합친다(DMD13).
   - 끝이 막힌 가지를 떼어 낸다. 나머지 선의 방향은 넓이 합의 부호로 정한다. 모든 선이 거꾸로인 메시도 결과가 같다.
   - 매듭마다 선을 각도 차례로 놓고, 들어온 선과 그 선에서 시계 방향으로 가장 가까운 나가는 선을 괄호를 맞추듯 짝짓는다(DMD12). 같은 메시가 두 번 들어 똑같은 선이 겹치면 같은 벌의 선끼리 짝이 된다. 그래서 줄이 서로 가로지르지 않는다. 한 점에서 만나는 두 덩어리는 따로 나오고, 바깥 윤곽에 한 점으로 닿은 구멍은 바깥 윤곽과 한 줄이 된다.
   - 방향이 고르지 않은 메시에서 남은 끝점은 각도로 이웃한 것끼리 잇는다. 선이 넷 이상 모이는 점이 없으면 방향과 관계없이 결과가 같다.
   - 막힌 끝에서 시작한 줄이 지나온 매듭에 다시 닿으면 그 사이를 닫힌 줄로 건진다. 남은 줄은 버리고 `report.openChains`에 센다.
3. **다듬기**: 제곱 거리 0.0001 미만으로 붙은 점(UE `FixPolyWinding`)과 한 직선 위의 점을 지우고, 점이 셋보다 적거나 넓이가 없으면 버린다. 직선 판정은 앞뒤 점을 이은 선에서의 거리 0.001 cm다. 이어서 지운 점의 거리를 모두 더해 견주므로 잘게 나눈 곡선이 조금씩 깎이지 않는다(UE는 두 변의 방향 차이 0.01로 판정한다. 큰 원일수록 더 많이 깎인다). 넓이의 부호로 도는 방향을 맞춘다(UE는 꺾인 각의 `asin` 합 — 90°를 넘는 꺾임이 많으면 틀릴 수 있다).
4. **구멍**: 다각형마다 몇 개의 다른 다각형 안에 있는지 센다. 홀수면 구멍이고, 자기를 바로 둘러싼 다각형에 붙인다(DMD6). 안에 있다는 것은 모든 꼭짓점이 안이나 테두리(0.02 cm)에 있고 두 테두리가 가로지르지 않는 것이다. 서로 파고든 두 덩어리의 윤곽은 가로지르므로 구멍이 되지 않고 따로 메워진다. 겹친 자리는 두 번 덮인다(UE와 같다). 넓이 차이가 백만분의 1보다 작고 서로 겹친 다각형은 포개진 것이다. 도는 방향이 같으면 하나만 남기고, 반대면 다른 다각형 안에서는 둘 다 없앤다. 밖에서는 양면으로 만든 메시이므로 하나를 메운다(DMD14). 구멍의 가장 오른쪽 점에서 바깥 다각형의 보이는 점으로 다리를 놓아 하나의 줄로 만든다.
5. **삼각형 만들기**: 귀 자르기다. 볼록한 꼭짓점이고 그 삼각형 안에 다른 점이 없으면 잘라 낸다. 귀가 하나도 없으면 변에 닿은 점은 막지 않는 것으로 보고 다시 찾는다(맞닿은 다각형). 변에서 0.001 cm보다 얕게 든 점도 닿은 것으로 본다. 그래도 귀를 찾지 못하면 그 다각형을 버리고 `report.failedPolygons`에 센다(UE와 같다).
6. **정점**: 법선은 평면 법선의 반대, 접선은 첫 축, UV0은 2D 자리를 64로 나눈 값, 색은 흰색이다. 나머지 UV는 0이다.

원점에서 먼 메시는 float 자리의 간격이 커진다. 컴포넌트 원점에서 81.92 m를 넘으면 0.001 cm, 163.84 m를 넘으면 0.002 cm다. 그 밖에서는 서로 다른 메시의 맞닿은 면이 닿은 것으로 잡히지 않을 수 있다. 자를 메시는 컴포넌트 원점 가까이에 만든다. 월드 자리는 컴포넌트 변환이 맡으므로 넓은 월드와는 관계없다.

`report`에 버린 것이 있으면 컴포넌트 함수가 Warning 하나를 남긴다. UE는 알리지 않는다.

뒤집은 면은 법선에 −1을 곱하고 삼각형 차례를 뒤집는다. 접선 방향은 그대로 두고 `flipBitangent`를 바꾼다. UV를 그대로 쓰므로 U와 V가 늘어나는 방향도 그대로여야 하기 때문이다. UE는 접선에 −1을 곱해 U 방향이 거꾸로가 되고, 반대쪽 조각의 normal map이 좌우로 뒤집힌다. `AppendFlippedCap`의 두 구간이 같으면 양면이 된다.

## 3.6 볼록 자르기

```cpp
// points의 볼록 껍질을 plane으로 자른 볼록체의 점들을 out에 쓴다. 남는 부피가 없으면 out이 비고 성공이다.
Result<void> SliceConvexPoints(Span<const Vec3> points, const Plane<double>& plane,
                               Array<Vec3>& out) noexcept;
```

- 거리가 0보다 큰 점을 모두 넣고, 남는 점과 빠지는 점을 잇는 모든 선분이 평면과 만나는 점을 모은다(DMD5).
- 만나는 점은 평면 위에 있으므로 2D 볼록 껍질로 바깥 점만 남긴다. 껍질은 자리로 정렬해 아래쪽과 위쪽을 훑는 방법(monotone chain)으로 모듈 안에 둔다. Core의 `ComputeConvexHull2D`는 UE의 결과를 그대로 재현하는 함수라 같은 자리의 점이나 한 줄로 놓인 점에서 실패하는데, 여기서는 그런 점이 늘 나온다. 껍질에서도 꺾이는 점만 남긴다(3.5절의 직선 판정과 같다). 기운 평면에서는 한 직선 위의 점이 반올림만큼 튀어나와 껍질에 남기 때문이다. 점이 n개면 만나는 점은 많아야 n²/4개다. 껍질의 점 수 상한(256)에서 16,384개다.
- 빠지는 점이 없으면 입력 그대로, 남는 점이 없으면 빈 결과다. 결과가 네 점보다 적으면 빈 결과다(UE `SlicedConvexVerts.Num() >= 4`).

## 3.7 시험

- 상자: 정점 24개·삼각형 12개, 모든 삼각형의 앞면 법선이 정점 법선과 같은 쪽, 접선이 법선에 수직.
- 격자: 정점과 삼각형 수, 가장자리 자리, `winding`에 따라 뒤집히는 앞면, 2보다 작은 수의 빈 결과. `CreateGridSplit`의 높이와 치우침은 UE 값으로 고정한다.
- 접선: 상자의 위치·번호·UV만 넣어 계산한 접선이 `GenerateBoxMesh`의 접선과 같다. 나뉜 정점(같은 자리, 다른 번호)의 법선이 매끈하게 섞인다. UV가 뒤집힌 삼각형의 `flipBitangent`. UV가 한 점에 모인 삼각형과 삼각형이 없는 정점의 기본값.
- 구간 만들기·갱신: 빈 배열의 기본값, 길이가 다른 배열과 범위 밖 번호의 거부(구간이 그대로), 버린 삼각형 수, 색만 갱신.
- 자르기: 상자를 가운데에서 자르면 두 쪽의 부피 합이 상자와 같다(자른 면까지 더해 닫힌 메시의 부피로 잰다). 기울어진 평면과 무작위 평면 여러 개로 되풀이한다. 정점이 평면 위에 있는 경우, 한쪽에 아무것도 남지 않는 경우. 자른 모서리의 정점이 하나만 생긴다. UV 넷과 색의 보간 값.
- 자른 면: 관(안팎 두 겹의 상자)을 자르면 고리의 넓이가 나온다. 떨어진 두 상자는 면이 둘이다. 오목한 다각형(ㄷ자)의 넓이. 구멍 안의 섬. 닫히지 않은 메시는 면 없이 `openChains`만 센다. 선의 차례를 섞어도 결과 넓이가 같다.
- 볼록 자르기: 상자를 자른 점들의 껍질 부피, 양쪽 부피의 합, 평면이 스치는 경우, 점 256개.
- 구멍이 여럿인 덩어리(빈 상자 27개)와 면을 맞댄 상자 여덟을 무작위 평면으로 자른다. 부피의 합은 자른 면이 빠져도 같으므로, 두 조각의 앞면 벡터 합이 0인지(닫혔는지)도 잰다.
- 어려운 윤곽: 정사각형 칸으로 만든 무작위 모양 200개를 돌려 가며 메우고, 칸마다 정확히 한 번 덮였는지 본다(벽을 뺀 것과 남긴 것, 섞은 차례, 거꾸로 돈 선). 두 번 든 모양과, 서로 파고들거나 테두리만 맞댄 두 사각형도 메운다. 오목한 모서리와 벽에 닿은 구멍, 포개진 다각형, 허용 거리보다 짧은 선, 윤곽과 구멍을 잇는 한 겹의 벽도 본다.
- 상자를 쌓은 무작위 덩어리 150개를 자른다. 셋 가운데 하나는 격자의 꼭짓점을 지나는 대각 평면이다. 두 조각이 닫혔는지와 부피의 합을 본다.
- 할당 실패: 모든 함수에 `NFailAllocator`로 실패를 차례로 넣어 출력 규칙과 누수를 본다.
