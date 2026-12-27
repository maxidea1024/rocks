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

## 2.4 시험(DM1)

`Physics/Tests/PhysicsDeformableMeshSceneTests.cpp`와 `PhysicsConvexTests.cpp`에 더한다.

- 볼록 하나와 삼각형 메시 하나인 body에서 정점을 바꾸면 ray가 새 자리의 삼각형에 맞고, 볼록 원소는 그대로 맞는다. 원소 차례를 뒤집어도 같다.
- `deformable`이 둘이면, 또는 하나도 없으면 `InvalidArgument`이고 형상이 그대로다.
- 바꾸는 도중의 할당 실패 뒤에 형상이 그대로다.
- 같은 점의 볼록 원소는 정점을 바꿔도 공유 캐시의 껍질 하나를 계속 쓴다.
- `RuntimeConvex` 원소로 만든 body가 `Convex` 원소와 같은 자리에 맞는다. Release 구성의 시험은 `Convex`가 거부되고 `RuntimeConvex`가 되는 것을 본다.
- 상자 원소나 쿠킹 형상이 있는 볼록 원소에 `runtimeSource`를 켜면 body가 거부된다.

## 2.5 미리 만든 형상(DM6a)

볼록 껍질 계산과 삼각형 메시의 탐색 트리 구축은 큰 메시에서 몇 ms씩 걸린다. 이 일을 작업 스레드에서 끝내고, 게임 스레드는 결과를 body에 넣기만 한다(UE `CreatePhysicsMeshesAsync`).

```cpp
// Physics/PhysicsShapePrepare.h — 어느 스레드에서나 부른다.
Result<void> PrepareBodyShape(BodyShapeElement& element, const Vec3d& scale,
                              const PhysicsSettings& settings) noexcept;
bool CanPrepareBodyShape(const BodyShapeElement& element) noexcept;
```

- 결과는 `BodyShapeElement::prepared`(`SharedPtr<PreparedShape>`)에 든다. `PreparedShape`는 World 모듈의 빈 기반 클래스이고, 안쪽은 물리 모듈만 안다. 저장하지 않는다.
- 받는 원소는 `runtimeSource`인 볼록 원소와 `deformable`인 삼각형 메시뿐이다. 에셋에서 온 원소는 쿠킹 형상이 있다. `CanPrepareBodyShape`가 받는 원소인지 답한다. 볼록과 삼각형 메시, 상자와 구가 섞인 형상을 작업 스레드에서 만들 때 받지 않는 원소는 건너뛴다. 다른 원소에 `prepared`가 있으면 body를 거부한다(`InvalidArgument`, Warning).
- 만들 때의 조건(소스 객체, 원소의 `center`와 `rotation`, 볼록의 둥근 모서리 크기)을 함께 적어 둔다. body를 만들 때 조건이 같으면 그대로 쓰고, 다르면 소스로 다시 만든다. 어느 쪽이든 형상은 같고 걸리는 시간만 다르다. 예: scale 1로 만든 볼록을 scale 100인 body에 넣으면 둥근 모서리가 상한에 걸려 크기가 달라지므로 다시 만든다.
- 밀도는 만들 때 모른다(body 재질이 정한다). body를 처음 만들 때 정하고, 다른 밀도의 body가 같은 것을 쓰려 하면 소스로 만든다. 그래서 움직이지 않던 body의 시뮬레이션을 켜서 볼록의 밀도가 바뀌면 그때 한 번 다시 만들 수 있다.
- 미리 만든 볼록은 장면의 공유 캐시에 넣지 않는다. 캐시는 형상을 자기만 쥐고 있을 때 항목을 지우는데, `PreparedShape`도 형상을 쥐고 있기 때문이다.
- `ReplaceDeformableVertices`는 새 정점으로 형상을 만들고 그 원소의 `prepared`를 놓는다.
- 거부하는 점과 삼각형, 남기는 Warning은 body를 만들 때와 같다. 실패하면 원소는 그대로다.

쿠킹 바이트(`CookTriangleMeshShape`)를 쓰지 않는 까닭은 DMD19다.

시험(`PhysicsDeformableMeshSceneTests.cpp`): 다른 스레드에서 만든 형상을 body가 쓰고 맞는 자리와 질량이 소스로 만든 body와 같다. 정점을 바꾸면 놓는다. 변환·소스·둥근 모서리가 다르면 다시 만든다. 받지 않는 원소와 잘못된 소스, 할당 실패 뒤에 원소가 그대로다. Jolt 할당이 남지 않는다.
