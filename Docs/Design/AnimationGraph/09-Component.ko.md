# 9. 컴포넌트

## 9.1 재생 방식

`AnimationMode::AnimationBlueprint`를 `AnimationGraph`로 바꾼다. 값은 0 그대로다. 저장한 에셋이 옛 이름을 쓰면 읽을 수 있게 하고, 옛 이름을 쓰는 `Ai` 모듈의 재생 task도 함께 고친다.

`SkeletalMeshComponent`에 더하는 것:

| 필드 | 뜻 |
|---|---|
| `animationGraph` | 재생할 그래프 |
| `initialParameters` | 레벨에 저장하는 파라미터의 시작 값 |
| `postProcessGraph` | 마지막에 한 번 더 도는 그래프. 메시 에셋에도 두고, 컴포넌트의 것이 있으면 그것을 쓴다 |

- `SetAnimationGraph`는 그래프를 넣고 방식을 `AnimationGraph`로 바꾼다(UE `SetAnimInstanceClass`와 같다).
- 그래프를 바꾸면 인스턴스를 새로 만들고, 진행 시간 0으로 한 번 갱신한다. 도는 컴포지션은 멈춘다. 같은 그래프를 다시 넣으면 아무 일도 하지 않는다.
- 그래프가 로드되기 전에는 참조 pose다. 그 사이에 준 파라미터와 요청은 기억했다가 넣는다. 요청의 유지 시간은 로드가 끝난 뒤부터 잰다.
- 이름으로 기억한 파라미터가 로드한 그래프에 없으면 경고한다.

**후처리 그래프.** 주 평가와 컴포지션이 끝난 pose를 입력 pose로 받는다. 물리 섞기 전이다. 재생 방식과 관계없이 돈다. leader pose를 따르는 컴포넌트에서는 돌지 않는다. 파라미터는 `SetPostProcessParameter`로 따로 준다. 동기 그룹도 따로다.

## 9.2 게임 코드 API

```cpp
AnimationGraphParameterHandle handle = mesh.FindAnimationParameter("Speed");
mesh.SetAnimationParameter(handle, 320.0f);
mesh.SetAnimationParameter("IsFalling", true);
mesh.RequestAnimationTransition("Jump");           // 설정은 6.6절

mesh.CurrentAnimationState("Locomotion");          // 상태 이름
mesh.AnimationStateWeight("Locomotion", "Run");    // 가중
mesh.AnimationStateSeconds("Locomotion");          // 머문 시간
mesh.SetAnimationLayer("Upper", rifleLayer);       // 레이어 바꾸기
```

- 핸들은 그래프 에셋에 묶인다. 그래프가 바뀌면 옛 핸들은 실패를 돌려준다.
- 상태 기계의 이름은 주 그래프에서 먼저 찾는다. 부른 그래프와 레이어 안의 것은 `레이어 이름/상태 기계 이름`으로 찾는다.
- `SetAnimationLayer`는 서명이 맞지 않거나, 자기를 다시 부르게 되는 그래프를 거부하고 까닭을 돌려준다.
- 상태를 읽는 함수는 마지막 갱신의 결과를 준다.
- Sparks에는 이름으로 부르는 함수를 같은 이름으로 낸다.

## 9.3 순서

1. 게임 코드의 갱신(이동, 입력)
2. 컴포지션 진행. 가중이 정해져야 슬롯 노드가 바탕을 갱신할지 정할 수 있다. 즉시 이벤트는 지금처럼 여기서 낸다
3. 그래프 진행(5.1절 1–3번), 후처리 그래프의 진행
4. root motion 적용
5. 평가, 컴포넌트의 관성, 후처리 그래프의 평가, 물리 섞기
6. 이벤트와 알림 내기. 처리기가 이번 pose를 본다

지금 단일 재생과 컴포지션이 지키는 순서 그대로다. 이동이 root motion을 먼저 필요로 하면 2번과 3번을 이동이 부른다. 같은 프레임에 두 번 진행하지 않는다.

**처리기가 재생을 바꿀 때.** 6번의 처리기가 그래프, 레이어, 재생 방식, 메시를 바꿀 수 있다.

- 이번에 모은 이벤트와 알림은 옛 인스턴스의 것이라도 끝까지 낸다. 이를 위해 옛 프로그램과 클립을 쥐고 있는다.
- 옛 인스턴스가 시작한 구간 이벤트는 그 뒤에 끝을 알린다.
- 새 인스턴스는 진행 시간 0으로 한 번 갱신한다. 이때 나온 이벤트와 알림은 다음 프레임의 6번에 낸다.
- 2번의 즉시 이벤트가 그래프를 바꾸면 3번은 새 인스턴스로 한다.

**보이지 않을 때.** 컴포넌트의 갱신 설정을 단일 재생과 같게 읽는다. 진행을 건너뛰면 상태, 요청의 읽기, 동기 그룹이 모두 멈추고, 진행 중인 구간 이벤트는 단일 재생의 규칙대로 끝낸다. 진행만 하고 평가하지 않으면 애니메이션 커브 값이 마지막 것에 머문다(4.2절).

leader pose를 따르는 컴포넌트는 그래프를 돌리지 않는다.

## 9.4 네트워크

상태, 전이, 가중은 보내지 않는다. 이미 복제되는 속도와 이동 방식으로 각자 파라미터를 채운다([네트워킹](../GameNetworking/09-Prediction.ko.md) 9장). 컴포지션은 재생 기록을 보낸다. 이동의 예측은 재생 기록이 있는 root motion만 쓸 수 있으므로, 네트워크 캐릭터를 그래프의 root motion으로 움직이지 않는다. 전용 서버는 갱신만 하거나(이벤트와 root motion이 필요할 때) 아무것도 하지 않는다. 컴포넌트의 지금 설정을 따른다.

## 9.5 살펴보기

`DescribeAnimationGraph`가 노드마다 가중, 재생 시간, 상태, 그룹과 이끄는 재생, 마지막으로 맞은 전이를 글로 낸다. CVar `anim.graph.debug`가 화면에 그린다. Strata의 실행 표시는 같은 자료를 읽는다.
