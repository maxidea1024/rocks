# 2. 실행

## 2.1 한 번의 풀이

```
입력 pose(local) ─▶ IkPose(local, component)
목표 ─▶ component 공간으로 바꾸고 입력 pose와 섞기(2.3절)
솔버 1 ─▶ 솔버 2 ─▶ … (적은 차례. 꺼진 것은 건너뛴다)
IkPose(local) ─▶ 출력 pose. 노드의 세기만큼 입력과 섞는다
```

```cpp
// 모듈 안의 모습이다. 그래프 노드가 이렇게 부른다.
IkRigRunner runner(allocator);
if (auto bound = runner.Bind(binding); !bound) { ... }        // 메시나 필요한 본이 바뀔 때만
runner.SetGoal(goal);                                          // 이름이 같은 목표를 바꾼다
runner.Solve(componentToWorld, pose.Local());                  // 할당하지 않는다
```

## 2.2 `IkPose`

본마다 local과 component 변환을 갖는다. 본 번호는 `PoseSkeleton`의 번호이고 부모가 늘 자식보다 앞이다.

| 함수 | 뜻 |
|---|---|
| `Load(local)` | 입력을 받아 component를 구한다 |
| `SetComponent(bone, transform)` | 본 하나를 옮기고 그 본의 local을 맞춘다. 자식의 component는 아직 옛것이다 |
| `RefreshChildren(bone)` | 자식의 local을 그대로 두고 component를 다시 잇는다. 자식이 따라 움직인다 |
| `RefreshChain(chain)` | 사슬의 본은 component를 그대로 두고 local을 맞춘 뒤, 사슬에 없는 자식을 다시 잇는다 |
| `Store(local)` | local을 내보낸다 |

- 가지의 본은 번호가 이어진다고 볼 수 없다(가상 본은 뒤에 붙는다). 자식 목록은 연결할 때 만들어 둔다. UE는 번호가 이어진다고 본다.
- 크기 변환도 이어 간다. 솔버는 크기를 바꾸지 않는다.
- 부모의 크기에 0이 있으면 local을 구할 수 없다. 그 본의 local은 입력 그대로 둔다.

## 2.3 목표

| 필드 | 기본값 | 뜻 |
|---|---|---|
| `name` | | 에셋에 적은 목표의 이름 |
| `position`, `rotation` | 0 | 목표의 위치와 회전 |
| `positionSpace`, `rotationSpace` | `Component` | 아래 표 |
| `positionAlpha`, `rotationAlpha` | 1 | 입력 pose의 본에서 목표까지 가는 비율(0–1). 0이면 목표가 본을 따라다닌다 |
| `sourceBone` | 없음 | 있으면 목표의 본 대신 이 본의 자리에서 시작한다. `Additive`의 기준도 이 본이다 |
| `isEnabled` | 참 | 거짓이면 이 목표가 없는 것처럼 푼다 |

| 공간 | 목표의 자리 |
|---|---|
| `Component` | 준 값 |
| `World` | 메시의 자리로 바꾼 값 |
| `Additive` | 위치는 본의 자리에 더하고(component 축), 회전은 본의 회전에 앞에서 곱한다 |

- 목표를 주지 않으면 비율이 0인 것과 같다(에셋의 비율로 입력 pose의 본을 목표로 삼는다). 전신 솔버에서는 그 자리에 붙들어 두는 역할을 한다. 풀이에서 빼려면 `isEnabled`를 끈다. UE와 같다.
- 에셋에 적은 비율에 실행 중의 비율을 곱하지 않는다. 준 값이 에셋의 값을 대신한다(UE와 같다).
- 모르는 이름의 목표는 버리고 이름마다 한 번 알린다. UE는 말없이 버린다.
- 유한하지 않은 값은 받지 않는다(오류 `InvalidArgument`). 앞의 값이 남는다. 회전은 정규화한다.

## 2.4 뼈대가 다른 메시

에셋은 본을 이름으로 적는다. 메시에 연결할 때 번호를 찾는다.

- 본을 찾지 못한 솔버는 쉬고(IKD5), 전신 솔버에서는 그 목표나 본 설정만 빠진다.
- 부모가 달라도 찾은 본으로 사슬이 이어지면 쓴다. 사이에 본이 더 있어도 된다.
- 에셋에서 뺀 본(`excludedBones`)은 전신 솔버가 풀지 않고 부모를 그대로 따라간다. UE와 같다.
- 가상 본도 목표의 본과 `sourceBone`으로 쓸 수 있다. 자식을 움직이는 솔버의 본으로는 쓰지 못한다.

## 2.5 LOD

필요한 본(`RequiredBones`)이 줄면 사슬의 본이 계산되지 않을 수 있다. 그때 그 솔버는 쉰다. 나머지는 돈다. 필요한 본이 바뀌면 다시 연결한다. 연결 결과는 (에셋, 메시, 필요한 본)마다 하나를 함께 쓴다.

노드에 `lodLimit`이 있다. 메시의 LOD가 이보다 크면 노드가 입력을 그대로 넘긴다(그래프의 다른 노드와 같다).

## 2.6 기억하는 것

대부분의 솔버는 프레임 사이에 기억하는 것이 없다. 팔다리 솔버만 다리가 곧게 펴졌을 때 쓰려고 마지막으로 굽었던 방향을 기억한다(3.2절). 순간 이동하거나 그래프가 다시 시작하면 지운다. 질의 평가(`isQuery`)는 기억을 바꾸지 않는다.
