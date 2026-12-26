# 2. 물리

[목차](README.ko.md)

## 2.1 문제

절차 메시의 충돌은 볼록 원소 여럿과 삼각형 메시 하나다(UE `BodySetup`의 `AggGeom.ConvexElems`와 cook한 삼각형 메시). 지금 물리 모듈에는 막힌 곳이 둘 있다.

1. Release 구성은 실행 중 볼록 껍질을 만들지 않는다(쿠킹 형상만 쓴다). 실행 중에 생긴 점은 쿠킹할 기회가 없었다.
2. `PhysicsScene::ReplaceDeformableVertices`는 원소가 하나인 body만 받는다. 볼록 원소가 함께 있으면 정점만 바꿀 수 없다.

## 2.2 실행 중 만든 볼록 원소

`BodyShapeElement`에 값을 하나 더한다.

```cpp
// Convex의 점이 실행 중에 만들어졌다(쿠킹할 기회가 없었다). Release에서도 껍질을 만든다. Convex이고
// 쿠킹 형상이 없는 원소만 받는다(아니면 body 거부·Warning).
bool runtimeSource = false;

// 실행 중에 만든 점의 볼록 원소다(runtimeSource).
static BodyShapeElement RuntimeConvex(SharedPtr<ConvexHullPoints> points) noexcept;
```

- `MakeConvex`는 `runtimeSource`면 Release 거부를 건너뛴다. 공유 캐시는 그대로 쓴다(점은 넘긴 뒤 바꾸지 않는다).
- 볼록이 아닌 원소나 쿠킹 형상이 있는 원소에 켜면 `deformable`과 같은 방식으로 거부한다(`InvalidArgument`, Warning).
- 에셋에서 온 원소는 켜지 않는다. Release에서 쿠킹을 빠뜨린 에셋은 지금처럼 거부로 드러난다.

삼각형 메시는 `deformable`이 이미 같은 일을 한다.

## 2.3 정점 교체

`ReplaceDeformableVertices`의 조건을 바꾼다.

- 부분(part)이 하나이고, 원소 가운데 `deformable` 삼각형 메시가 정확히 하나면 받는다. 다른 원소는 그대로 둔다.
- `deformable` 원소가 없거나 둘 이상이면 `InvalidArgument`다. 정점 수가 다르거나 유한하지 않은 값도 지금처럼 `InvalidArgument`다.
- 부분이 여럿이면(weld) 지금처럼 `InvalidArgument`다. 부르는 쪽은 `UpdateBodyGeometry`로 전체를 다시 만든다.
- 다른 원소의 안쪽 형상은 다시 만들지 않는다: 볼록 원소는 공유 캐시에서 찾는다. 감싸는 compound만 새로 만든다.
- 동적 body의 질량은 바꾸지 않는다(`ShapeChange::Deform` — 삼각형 메시는 질량에 들지 않는다).

## 2.4 시험

`Physics/Tests/PhysicsDeformableMeshSceneTests.cpp`와 `PhysicsConvexTests.cpp`에 더한다.

- 볼록 하나와 삼각형 메시 하나인 body에서 정점을 바꾸면 ray가 새 자리의 삼각형에 맞고, 볼록 원소는 그대로 맞는다. 원소 차례를 뒤집어도 같다.
- `deformable`이 둘이면, 또는 하나도 없으면 `InvalidArgument`이고 형상이 그대로다.
- 바꾸는 도중의 할당 실패 뒤에 형상이 그대로다.
- 같은 점의 볼록 원소는 정점을 바꿔도 공유 캐시의 껍질 하나를 계속 쓴다.
- `RuntimeConvex` 원소로 만든 body가 `Convex` 원소와 같은 자리에 맞는다. Release 구성의 시험은 `Convex`가 거부되고 `RuntimeConvex`가 되는 것을 본다.
- 상자 원소나 쿠킹 형상이 있는 볼록 원소에 `runtimeSource`를 켜면 body가 거부된다.
