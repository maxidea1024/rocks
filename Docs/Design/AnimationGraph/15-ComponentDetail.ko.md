# 15. AG3 세부: 컴포넌트 연결

9장과 8장의 슬롯, 관성을 구현하는 방법이다. 규칙이 8·9장과 다르면 8·9장이 맞고, 이 장을 고친다. 말은 [14장](14-ExecutionDetail.ko.md)의 표를 따르고, 아래를 더한다.

| 말 | 뜻 |
|---|---|
| 그래프 재생 | 컴포넌트 하나가 가진 그래프의 실행. 자료, 연결, 인스턴스, 파라미터를 묶은 것 |
| 준 값 | 게임 코드가 `SetAnimationParameter`로 준 파라미터 값 |
| 바탕 | 슬롯이 덮기 전의 pose. 단일 재생이나 슬롯 노드의 입력 |
| 스냅숏 | 슬롯 노드가 갱신할 때 적어 두는, 그 슬롯에서 도는 재생들의 상태 |
| 컴포넌트의 관성 | 그래프와 컴포지션이 끝난 pose에 마지막으로 적용하는 `PoseInertializer` |

## 15.1 범위

| AG3에 넣는 것 | 뒤로 미루는 것 |
|---|---|
| `AnimationMode::AnimationGraph`, 그래프의 로드, 그래프 재생의 수명 | 상태를 읽는 함수(AG4), 전이 요청(AG5) |
| 파라미터 API, 레벨에 저장하는 시작 값 | Sparks 함수, 진단 글(AG8) |
| 이벤트, root motion, 보이지 않을 때 | 후처리 그래프, 레이어(AG7) |
| `Slot`, `Inertialize` 노드, 고르기의 관성 | 컴포지션의 동기 그룹(AG6) |
| 컴포넌트의 관성을 그래프도 쓰게 하기 | 고르기의 본별 프로필(AG5) |

**옮기지 않는 UE 설정.** 관성 노드의 요청 태그와 커브·본 거르기(`Tag`, `FilteredCurves`, `FilteredBones`), 다시 살아날 때 기록을 남기는 설정(`bResetOnBecomingRelevant` 끄기). 필요해지면 노드의 속성으로 더한다.

## 15.2 로드와 연결

`AnimationGraphShared`는 `ComponentAssetShared`와 `AnimationGraphData`를 잇는 타입이다. `AnimationBlendShared`와 같은 방법으로 로드하고, 같은 에셋 객체를 읽는 컴포넌트가 나눠 쓴다. 로드 자리는 `ComponentAnimationGraphAssetSlot` 하나를 새로 둔다. 단일 재생의 자리와 따로 두는 까닭은 AG7의 레이어와 후처리 그래프가 같은 방법으로 자리를 더하기 때문이다.

**연결을 나눠 쓰기.** (그래프, 메시)마다 연결 하나를 함께 쓴다(AGD21). 표는 `AnimationGraphShared`가 갖는다.

- 항목은 메시 사본의 번호(`SkinnedMeshShared::generation`)와 `WeakPtr<const AnimationGraphBinding>`이다. 번호는 프로세스에서 하나뿐이라 다시 쓰이지 않는다.
- 약하게 쥐므로 마지막 캐릭터가 놓으면 연결이 사라진다. 연결은 그래프 자료를 쥐지만 자료는 연결을 약하게만 쥐어 서로를 붙들지 않는다. 사라진 항목은 새 항목을 넣을 때 치운다.
- 연결의 경고(`Warnings()`)는 만든 때 한 번만 로그로 낸다. 두 번째 캐릭터부터는 나오지 않는다.
- 표는 게임 스레드에서만 읽고 쓴다.

메시의 본 표 둘은 메시 사본을 함께 쥐는 `SharedPtr`로 넘긴다. 메시 사본이 바뀐 뒤에도 옛 연결이 안전하다.

## 15.3 재생 방식과 필드

`AnimationMode::AnimationBlueprint`의 이름을 `AnimationGraph`로 바꾼다. 값은 0 그대로다. 저장하는 값은 정수이고 옛 이름이 적힌 에셋은 없으므로 옛 이름을 읽는 길은 만들지 않는다. `Ai`의 재생 task와 시험, 화면 문구를 함께 고친다.

```cpp
// 재생할 그래프다. 바꾸는 함수는 아래의 SetAnimationGraph다.
SoftObjectRef<AnimationGraph> animationGraph;
// 레벨에 저장하는 시작 값이다. 이름과 타입이 그래프의 선언과 같아야 한다.
Array<AnimationGraphInitialValue> initialParameters;   // {name, type, value}
```

`AnimationGraphInitialValue`를 따로 두는 까닭은 `AnimationGraphParameter`가 도움말까지 갖는 선언이기 때문이다. 타입을 함께 적어야 그래프를 로드하지 않고도 값을 읽을 수 있고, 선언의 타입이 나중에 바뀐 것을 알 수 있다.

| 함수 | 하는 일 |
|---|---|
| `SetAnimationGraph(graph)` | 그래프를 넣고 방식을 `AnimationGraph`로 바꾼다. 둘 다 이미 같으면 아무 일도 하지 않는다. 빈 참조면 그래프를 멈추고 참조 pose를 보인다. 잘못된 참조 `InvalidArgument`, 할당 실패 |
| `SetInitialAnimationParameters(values)` | 저장하는 시작 값을 바꾼다. 다음에 그래프를 시작할 때 쓴다. 빈 이름이나 유한하지 않은 수, 같은 이름이 둘이면 `InvalidArgument` |
| `IsAnimationGraphPlaying()` | 그래프의 인스턴스가 있는지. 로드를 기다리거나 실패했으면 거짓 |

`enableAnimation`이 꺼져 있으면 `SetAnimationGraph`는 참조만 바꾸고 방식은 바꾸지 않으며 Warning을 낸다. 지금의 `SetAnimationMode`와 같다.

## 15.4 파라미터

```cpp
mesh.SetAnimationParameter(speedName, 320.0f);
mesh.SetAnimationParameter(isFallingName, true);
Optional<float> speed = mesh.AnimationParameterFloat(speedName);
```

- 핸들은 두지 않는다(AGD28). 이름은 이미 정수라, 그래프의 파라미터 표에서 찾는 일은 정수를 몇 번 비교하는 것이다. 핸들을 두면 그래프를 바꿀 때마다 게임 코드가 다시 찾아야 하고, 로드하기 전에는 핸들을 줄 수 없다.
- 값의 타입마다 함수 하나다: `bool`, `int32`, `float`, `Vec2`, `Vec3`, `Name`. 읽는 함수는 타입을 이름에 붙인다(`AnimationParameterBool` 등). 포인터를 받는 오버로드는 지운다. 문자열을 값으로 주면 `bool`로 바뀌어 조용히 참이 되기 때문이다.
- 정수 값을 `Float` 파라미터에 주면 `TypeMismatch`다. 저절로 바꾸지 않는다.

| 때 | 결과 |
|---|---|
| 빈 이름, 유한하지 않은 수 | `InvalidArgument` |
| 그래프를 넣지 않음 | `NotReady` |
| 그래프를 로드하기 전 | 성공. 적어 두었다가 로드한 뒤 넣는다. 같은 이름을 다른 타입으로 다시 주면 새것으로 바꾼다 |
| 로드했는데 이름이 없음 | `NotFound` |
| 로드했는데 타입이 다름 | `TypeMismatch` |
| 적어 두는 자리의 할당 실패 | 그 오류. 앞의 값은 그대로다 |

**값이 정해지는 순서.** 선언의 기본값, `initialParameters`, 준 값의 차례로 덮는다. 로드한 뒤 맞지 않는 시작 값과 준 값은 건너뛰고 이름마다 한 번 경고한다.

**언제까지 남는가.** 준 값은 컴포넌트가 이름, 타입, 값으로 갖는다.

- 메시가 바뀌어 인스턴스를 새로 만들어도 남는다. 게임 코드는 메시가 언제 로드되는지 몰라도 된다.
- `enableAnimation`을 껐다 켜거나, 방식을 단일 재생으로 바꿨다가 돌아와도 남는다.
- 에셋을 다시 가져와 그래프가 새 판이 되면, 이름과 타입이 같은 것만 남는다.
- 다른 그래프를 넣거나 등록을 해제하면 버린다.

값은 다음 갱신부터 쓰인다. 이벤트 처리기 안에서 준 값은 다음 프레임에 보인다. 읽는 함수는 방금 준 값을 돌려준다. 그래프가 없거나, 이름이 없거나, 타입이 다르면 비어 있다.

## 15.5 그래프 재생의 수명

`WorldIntegration` 비공개 클래스 `SkeletalMeshGraphPlayback`이 자료, 연결, 인스턴스, 준 값, 아직 내지 않은 이벤트를 갖는다. 컴포넌트가 처음 그래프를 쓸 때 만든다.

**시작.** 아래가 모두 맞으면 인스턴스를 만든다: 등록됨, `enableAnimation`, 방식이 `AnimationGraph`, 그래프와 메시가 로드됨.

1. 연결을 찾거나 만들고 인스턴스를 만든다.
2. 파라미터를 넣고 진행 시간 0으로 한 번 갱신한다(UE `InitAnim`). 이때 root motion은 뽑지 않는다.
3. `useRefPoseOnInitAnim`이 거짓이면 바로 평가해 보인다. 다른 컴포넌트의 pose를 따르는 중이면 평가하지 않는다.

실패하면 에셋과 까닭을 Error로 내고 참조 pose로 둔다. 그래프나 메시가 바뀌기 전에는 다시 시도하지 않는다. 프레임마다 같은 오류를 내지 않기 위해서다. 스켈레톤이 다른 메시도 여기에 들어간다.

| 일어난 일 | 인스턴스 | 도는 컴포지션 | 준 값 |
|---|---|---|---|
| 다른 그래프를 넣음 | 새로 만든다 | 이어진다 | 버린다 |
| 방식을 바꿈 | 지운다. 돌아오면 새로 만든다 | 이어진다 | 남는다 |
| 그래프의 새 판이 로드됨 | 새로 만든다 | 이어진다 | 맞는 것만 남는다 |
| 다른 메시를 넣음, 메시의 새 판 | 새로 만든다 | 끝난다 | 남는다 |
| `enableAnimation`을 끔 | 멈춘 채 남는다 | 멈춘 채 남는다 | 남는다 |
| 다른 pose를 따름 | 멈춘 채 남는다 | 멈춘 채 남는다 | 남는다 |
| 등록을 해제함 | 지운다 | 끝난다 | 버린다 |

그래프를 바꿔도 컴포지션이 이어지는 것은 UE와 다르다. UE는 재생이 인스턴스 안에 있어 함께 끝난다. 여기서는 컴포넌트의 것이고, 방식을 바꿀 때 이미 이어지게 되어 있다. 무기를 바꾸며 그래프를 갈아도 공격 동작이 끊기지 않는다(AGD29).

새 그래프로 바뀌는 순간은 섞지 않는다. 부드럽게 바꾸려면 AG7의 레이어를 쓴다.

**처리기 안에서 바꿀 때.** 9.3절대로 한다. 시작할 때의 갱신에서 나온 이벤트는 적어 두었다가 다음 갱신의 이벤트 앞에 붙인다. 진행 시간이 0이라 걸쳐 있는 구간 이벤트만 나온다. 다음 갱신에도 걸리면 하나로 친다.

## 15.6 한 프레임

`AdvanceAnimation`과 `TickAnimation`의 자리는 그대로이고, 단일 재생이 하던 일을 그래프 재생이 대신한다.

1. 컴포지션을 진행한다. 즉시 이벤트의 처리기가 그래프를 바꿀 수 있으므로 여기서 방식을 다시 본다.
2. 그래프를 갱신한다. 진행 시간에 `globalAnimRateScale`을 곱한다. `pauseAnims`면 갱신하지 않는다.
3. 슬롯 노드가 관성 요청을 읽었으므로 재생기의 요청을 비운다. 그래프에 없는 슬롯의 요청은 여기서 버려진다. 그 컴포지션의 자세는 보이지 않으므로 섞을 것이 없다.
4. root motion을 모은다(15.9절).
5. pose를 평가하고 컴포넌트의 관성을 적용한다.
6. 이벤트를 낸다. 그래프의 이벤트, 컴포지션의 이벤트와 통지 순서다.

**보이지 않을 때.** `PlanSkeletalMeshPoseTick`의 `advancesClip`을 `advancesBase`로, `endsClipEvents`를 `endsBaseEvents`로 바꾸고 두 방식이 함께 쓴다. 규칙은 그대로다. 컴포지션만 진행한 프레임의 관성 요청은 다음에 그래프를 갱신할 때까지 남는다.

**이벤트.** 단일 재생의 추적기(`ClipEventStateTracker`)와 처리 함수를 함께 쓴다. `SkeletalMeshAnimationSource`에 그래프 자료를 더해 `source`의 주소로 클립을 찾는다. 그래프의 이벤트 문맥에는 전용 서버인지, 예측 LOD, 컴포넌트의 난수를 넣는다. `suppressNotifyEventDispatch`면 모은 것을 버린다.

그래프를 바꾸거나 멈추면 옛 그래프가 시작한 구간 이벤트의 끝을 낸다. 이벤트를 내는 동안에는 옛 자료를 쥐고 있는다. 단일 재생이 클립을 바꿀 때와 같다.

**평가.** 그래프 방식이면 `EvaluateLocalPose`가 그래프의 pose를 그대로 쓰고 `slotLayers`를 거치지 않는다. `RefreshBoneTransforms`도 그래프를 평가한다. 갱신하지 않고 다시 평가하면 마지막 갱신의 자세가 나온다.

**필요한 본만 묻기.** `EvaluateAnimationBones`는 관성을 뺀 목표 자세를 준다. 평가의 선택 `isQuery`를 켜면 관성 노드가 입력을 그대로 넘기고 아무것도 기록하지 않으며, `PoseCurve`가 읽을 커브도 남기지 않는다. 그래서 물어본 것이 화면에 보일 자세를 바꾸지 않는다.

## 15.7 슬롯 노드

| 종류 | 핀 | 속성 |
|---|---|---|
| `Slot` | **`Source`** → `Pose` | `slot`(이름. 비어 있으면 컴파일 오류), `alwaysUpdateSource`(거짓) |

갱신의 규칙은 8.3절이다. 노드는 `AnimationGraphStep::compositions`의 재생기에서 슬롯의 재생을 읽는다. 없으면 도는 재생이 없는 것으로 본다. 메뉴가 만드는 노드의 `slot`은 `DefaultSlot`이다. 스켈레톤에 없는 이름이면 연결할 때 경고하고, 도는 재생이 없는 슬롯으로 본다.

- 바탕의 가중은 `ComputeAnimationSlotWeights`의 `source`다. 바탕의 root motion 비율도 같다.
- 바탕을 비활성으로 보는 것은 바탕의 가중이 앞 갱신보다 줄었거나 슬롯의 가중이 1일 때다. 처음이나 다시 살아난 갱신에는 앞의 가중을 1로 본다.
- `alwaysUpdateSource`로 의미가 없는 바탕을 갱신할 때는 0.00002의 가중, root motion 비율 0, 평가하지 않음이다. 다른 노드의 "항상 갱신"과 같다.
- 평가에서 슬롯의 가중이 0.00001 이하면 바탕이 그대로 지나간다. 아니면 `EvaluateAnimationSlot`을 부른다. 바탕을 평가하지 않았으면 기준 자세와 빈 커브를 바탕으로 준다. 가산 재생만 도는데 바탕의 가중이 0인 경우가 그렇고, UE도 기준 자세를 쓴다.

**스냅숏.** 갱신할 때 재생들의 상태를 적어 두고 평가는 그것만 읽는다. 재생기를 직접 읽으면 안 되는 까닭이 둘이다. 평가를 작업 스레드로 옮길 수 없고, 컴포지션만 진행한 뒤 다시 평가하면 바탕은 옛것이고 컴포지션은 새것인 자세가 나온다.

`AnimationSlotPlayback`은 재생기가 가진 자료를 포인터로 가리키고, 그 자료는 재생이 끝나면 사라진다. 그래서 자료를 함께 쥐는 타입을 `AnimationRuntime`에 둔다.

```cpp
struct AnimationSlotSnapshot {
    Array<AnimationSlotPlayback> playbacks;
    // playbacks가 가리키는 컴포지션 자료, 연결, 곡선을 살려 둔다.
    Array<AnimationCompositionPlaySource> sources;
    Array<SharedPtr<const TangentCurve>> curves;
};

// 재생기의 함수. 아래의 CollectSlot과 같은 것을 담고 자료를 함께 쥔다.
Result<void> SnapshotSlot(Name slot, AnimationSlotSnapshot& out) const noexcept;
```

슬롯 레이어는 진행한 바로 뒤에 평가하고 인스턴스를 넘지 않으므로 지금의 `CollectSlot`을 그대로 쓴다. 도는 재생이 없으면 스냅숏은 비어 있고 비용이 없다.

## 15.8 관성

| 종류 | 핀 | 속성 |
|---|---|---|
| `Inertialize` | **`Source`** → `Pose` | `boneProfile`(이름. 요청에 프로필이 없을 때 쓴다. 비워 두어도 된다) |

노드는 `PoseInertializer` 하나를 갖는다. 갱신에서 흐른 시간을 더하고, 평가에서 요청을 시작하고 남은 차이를 더한다. 다시 살아나면 요청과 기록을 지운다. 메시에 없는 프로필은 연결할 때 경고하고 없는 것으로 본다.

**요청.** 노드는 갱신 도중에 문맥의 `RequestInertialBlend(seconds, boneProfile)`를 부른다. 인스턴스가 8.5절의 길로 받을 노드를 찾는다.

1. 요청한 노드에서 시작해 자기를 읽는 노드로 올라간다.
2. `Inertialize`를 만나면 그 노드에 주고 그 길은 끝난다. 요청한 노드 자신은 세지 않는다.
3. 저장 노드를 만나면 이번에 갱신된 읽는 노드 모두로 갈라져 올라간다.
4. 출력까지 갔으면 컴포넌트의 관성에 준다.

노드마다 한 번만 지나므로 저장한 pose를 여러 겹으로 읽어도 비용은 노드 수를 넘지 않는다. 노드를 읽는 쪽은 저장 노드 말고는 하나뿐이라, 연결할 때 `AnimationPoseNode::consumer`에 적어 둔다. 읽는 쪽이 먼저 갱신되므로 받을 노드는 이미 이번 갱신을 마쳤고, 요청은 이번 평가에서 시작한다. 받는 노드는 요청을 평가할 때까지 갖고 있는다. 갱신만 하고 평가하지 않은 프레임이 있어도 사라지지 않는다.

**누가 요청하나.**

- 슬롯 노드: 재생기의 요청 가운데 자기 슬롯이 든 그룹의 것. 한 그룹의 슬롯이 여러 노드에 있으면 노드마다 자기 길로 보낸다. 끊긴 재생과 새 재생이 같은 그룹의 다른 슬롯을 쓸 수 있어, 두 슬롯의 자세가 함께 튀기 때문이다. 슬롯의 그룹은 연결할 때 스켈레톤에서 찾아 노드의 공유 자료에 둔다.
- 고르기: `AnimationSelectBlend`에 `transition`(`Blend`, `Inertial`. 기본 `Blend`)을 더한다. `Inertial`이면 고른 입력이 바뀔 때 가중을 바로 1로 하고, 새 입력의 시간 핀 값만큼 요청한다. 시간은 지금 가중으로 줄이지 않는다(UE와 같다). 첫 갱신이거나 시간이 0이면 요청하지 않는다. `easing`은 쓰지 않는다.

**컴포넌트의 관성.** 지금은 컴포지션 재생(`SkeletalMeshAnimationCompositions`)이 갖고 있다. 컴포지션을 한 번도 재생하지 않은 컴포넌트에서도 그래프가 써야 하므로 `SkeletalMeshInertialPose`로 떼어 컴포넌트가 갖는다. 지금의 규칙(기억, 순간 이동, 참조 pose에서 지우기)은 그대로 옮긴다.

- 단일 재생에서는 지금처럼 재생기의 요청을 바로 넣는다. 그래프 방식에서는 인스턴스의 `InertialRequests()`만 넣는다. 컴포지션의 요청은 슬롯 노드를 거쳐 온다.
- 그래프가 바뀌거나 메시가 바뀌면 옛 인스턴스가 낸 요청은 함께 사라진다.
- `AnimationNodeType::requestsInertia`는 설정을 받아 그 노드가 요청할 수 있는지 알려 준다. 연결할 때 요청할 수 있는 노드에서 출력까지 `Inertialize` 없이 이어지는 길이 있으면 `AnimationGraphProgram::UsesComponentInertia()`가 참이다. 컴포넌트는 그때부터 pose를 기억한다. 슬롯은 여기에 세지 않는다. 관성을 쓰는 컴포지션을 로드할 때 이미 기억하기 시작한다.
- 표시가 없어도 요청이 오면 동작한다. 기억한 것이 없으면 지금 보이는 pose에서 속도 0으로 잇는다.

평가할 때의 위치와 순간 이동을 알아야 하므로 `Evaluate`에 선택을 하나 더 받는다.

```cpp
struct AnimationGraphEvaluation {
    Transform componentToWorld = Transform::Identity();
    ObjectHandle attachParent;
    // 한 프레임에 이보다 멀리 가면 순간 이동이다. 0이면 보지 않는다.
    float teleportDistance = 0.0f;
    bool isQuery = false;                       // 15.6절
};
```

관성 노드가 할당에 실패하면 그 평가가 실패하고, 컴포넌트는 앞 pose를 보인다. 그 관성은 끝난다.

## 15.9 root motion

| `rootMotionMode` | 그래프의 재생 | 슬롯의 재생 | 결과 |
|---|---|---|---|
| `None` | 고정하지 않는다 | 고정하지 않는다 | 없음 |
| `Discard` | 고정한다 | 고정한다 | 없음 |
| `Everything` | 고정하고 뽑는다 | 고정한다 | 그래프의 몫과 슬롯의 몫을 섞는다 |
| `AnimationCompositionsOnly` | 고정하지 않는다 | 고정한다 | 컴포지션의 움직임을 그대로 잇는다. 그래프는 보지 않는다 |

"고정"은 `rootMotion.enable`을 켠 클립의 root를 pose에서 움직이지 않는 것이다. `AnimationCompositionsOnly`에서 그래프의 클립을 고정하지 않는 것은 UE와 같다(`ShouldExtractRootMotion`). 단일 재생은 고정한다. 그것도 UE와 같다.

`AnimationGraphStep`에 `lockRoot`와 `lockSlotRoot`를 더한다. `extractRootMotion`이 참이면 `lockRoot`도 참이어야 한다(assert).

**슬롯의 몫.** 갱신한 슬롯 노드마다 `(슬롯, root motion 비율)`을 인스턴스가 기억한다. 컴포넌트는 재생마다 `재생의 움직임 × 비율 × 슬롯 안의 가중`을 그래프의 몫에 더하고, 합이 1보다 작으면 나머지를 움직임 없음으로 채운다.

- 슬롯 노드가 스스로 더하지 않는 까닭은 보이지 않을 때 때문이다. 컴포지션만 진행한 프레임에도 캐릭터는 움직여야 한다. 그때는 마지막으로 갱신한 비율을 쓴다(UE `GetSlotNodeGlobalWeight`와 같다). 그래프의 몫은 없다.
- 컴포지션이 진행하지 않은 프레임에는 앞 진행의 움직임이 남아 있으므로 더하지 않는다.
- 그래프에 없는 슬롯의 몫은 0이다. `AnimationCompositionsOnly`에서는 슬롯이 그래프에 있는지 보지 않는다.
- 같은 슬롯의 노드가 둘이면 두 비율을 더한다. 서로 다른 가지에 있으면 이것이 맞다.

`AnimationGraphInstance::RootMotion()`은 지금처럼 채운 값을 주고, 채우기 전의 값은 `BlendedRootMotion()`이 `RootMotionAccumulator`로 준다. 채우는 일은 두 몫을 더한 뒤 한 번만 한다.

캐릭터 이동이 먼저 진행하는 길(`AdvanceRootMotion`)과 다른 Actor를 옮기는 길은 바뀌지 않는다.

## 15.10 오류

| 곳 | 결과 |
|---|---|
| 그래프를 로드하거나 읽지 못함 | Warning, 참조 pose. 이미 도는 그래프의 새 판이면 옛 판으로 계속한다 |
| 연결이나 인스턴스를 만들지 못함 | Error 한 번, 참조 pose |
| 갱신이 실패함(할당) | Warning. 이번 프레임의 그래프 이벤트와 그래프의 root motion은 없다. pose는 앞의 것이다 |
| 평가가 실패함(할당) | Warning, 앞 pose |
| 잘못된 계산(`TakeInvalidValue`) | 그래프 재생마다 한 번 Warning |

참조 pose로 두는 동안에도 컴포지션은 재생되고 이벤트를 낸다. 자세는 `slotLayers`로 참조 pose에 덮는다. 그래프가 없는 컴포넌트와 같다. 로드가 끝나면 슬롯 노드가 이어받는다.

## 15.11 파일

| 모듈 | 더하거나 바꾸는 것 |
|---|---|
| `AnimationRuntime` | `AnimationSlotSnapshot`, `AnimationCompositionPlayer::SnapshotSlot`, 스켈레톤의 슬롯과 그룹을 읽는 `ReadAnimationSlotGroups`(지금 `AnimationSlotClipData.cpp` 안에 있는 것) |
| `AnimationGraph` | `Slot`, `Inertialize` 노드와 속성, 고르기의 `transition`, `AnimationGraphEvaluation`, 요청의 길, `consumer`, `UsesComponentInertia`, 슬롯의 비율, `AnimationGraphStep`과 `AnimationGraphMesh`의 새 칸(`slotGroups`) |
| `AnimationGraphTools` | 빈 슬롯 이름의 오류, 같은 슬롯이 둘일 때의 경고 |
| `EngineAssets` | `ComponentAnimationGraphAssetSlot` |
| `WorldIntegration` | `AnimationGraphShared`, 연결의 표, `AnimationGraphInitialValue`, `SkeletalMeshGraphPlayback`, `SkeletalMeshInertialPose`, `SkinnedMeshShared::slotGroups`, 컴포넌트의 필드와 함수, 방식의 이름 |
| `Ai` | 방식의 이름 |

`WorldIntegration`은 `AnimationGraph` 모듈에 공개로 의존한다. 반대쪽 의존은 없다. 컴포넌트의 새 함수는 `SkeletalMeshAnimationGraph.cpp`에 둔다.

## 15.12 시험

| 묶음 | 확인하는 것 |
|---|---|
| 슬롯 | 재생이 없으면 바탕과 bit까지 같다. 재생이 있으면 `EvaluateAnimationSlot`을 직접 부른 것과 같다. 완전히 덮으면 바탕을 갱신하지 않는다. `alwaysUpdateSource`. 비활성으로 바뀌는 때. 가산만 도는 슬롯 |
| 스냅숏 | 갱신한 뒤 재생기를 진행하고 재생이 끝나 사라진 뒤에 평가해도 갱신한 때의 자세다. 곡선을 쓰는 블렌드도 같다 |
| 관성 노드 | 같은 입력을 `PoseInertializer`로 직접 돌린 것과 같다. 같은 갱신에서 두 번 평가해도 같다. 다시 살아나면 기록이 없다. `isQuery`가 다음 평가를 바꾸지 않는다 |
| 요청의 길 | 가장 가까운 노드 하나, 저장한 pose를 두 곳에서 읽을 때 양쪽, 갱신되지 않은 읽는 노드는 빼기, 받을 노드가 없을 때 컴포넌트, 겹겹이 저장한 pose에서 한 번씩 |
| 고르기 | 관성으로 바꿀 때의 가중과 시간, 첫 갱신, 시간 0 |
| 파라미터 | 15.4절의 표마다 하나. 로드 전후, 메시·방식·그래프를 바꾼 뒤 남는 것, 새 판에서 타입이 바뀐 것, 처리기 안에서 준 값 |
| 수명 | 15.5절의 표마다 하나. 그래프와 메시의 로드 순서 둘. 같은 메시와 그래프를 쓰는 둘이 연결 하나를 쓰고, 둘 다 사라지면 연결도 사라진다 |
| 이벤트 | 처리기 안에서 그래프, 방식, 메시를 바꾸기, 컴포넌트 파괴. 옛 구간의 끝이 한 번 나온다. 시작할 때 걸친 구간이 다음 프레임에 한 번 시작한다 |
| root motion | 방식 넷과 고정. 슬롯과 바탕의 합. 보이지 않을 때 컴포지션만 진행한 프레임. 그래프에 없는 슬롯. 캐릭터 이동이 먼저 진행할 때 |
| 보이지 않을 때 | 설정 다섯마다 갱신, 평가, 구간 이벤트의 끝 |
| 실패 | 만들기, 갱신, 평가의 할당 위치마다 실패를 넣는다. 다음 프레임에 이어진다 |
| 지금 있던 것 | 단일 재생과 컴포지션의 시험이 고치지 않고 통과한다. 관성을 옮긴 것이 결과를 바꾸지 않는다 |

앞의 다섯 묶음은 `AnimationGraph/Tests`, 나머지는 `WorldIntegration/Tests`에 둔다. 컴포넌트 시험의 그래프는 표를 손으로 채운 프로그램으로 만들고, 에셋을 로드하는 길은 쿠킹한 패키지 하나로 본다.

## 15.13 구현 순서

1. 스냅숏, 슬롯 노드, 슬롯의 비율.
2. 관성 노드, 요청의 길, 고르기의 관성.
3. 컴포넌트의 관성 떼어 내기. 동작은 바뀌지 않는다.
4. 방식의 이름, 필드, 로드, 연결의 표, 그래프 재생, 파라미터.
5. 프레임의 순서, 이벤트, root motion, 필요한 본만 묻기.

단계마다 시험을 함께 넣고, 다섯이 끝나면 리뷰를 받는다.
