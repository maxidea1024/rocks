# 14. AG2 세부: 실행

5장과 8장을 구현하는 방법이다. 규칙이 5·8장과 다르면 5·8장이 맞고, 이 장을 고친다. 말은 [13장](13-CompileDetail.ko.md)의 표를 따르고, 아래를 더한다.

| 말 | 뜻 |
|---|---|
| 연결 | 그래프 자료 하나와 메시 하나를 묶은 것(`AnimationGraphBinding`). 캐릭터끼리 함께 쓴다 |
| 노드의 공유 자료 | 노드가 연결을 만들 때 계산해 두는 것. 본별 가중처럼 메시마다 한 번만 구하면 되는 값이다 |
| 노드의 상태 | 캐릭터마다 다른 것. 재생 시간, 섞는 도중의 가중 |
| 진행 기록 | 갱신 도중에 재생 노드가 "이만큼 가고 싶다"고 적어 둔 것 |
| 버퍼 | pose와 커브 한 벌을 담는 자리 |
| 가산 pose | 다른 pose에 더하는 차이값 |
| root motion 비율 | 재생의 root motion에 곱하는 수. 누적 가중과 따로 내려간다(5.5절) |

## 14.1 범위

| AG2에 넣는 것 | 뒤로 미루는 것 |
|---|---|
| 연결, 인스턴스, 갱신, 진행, 평가 | 컴포넌트 연결, 이벤트 내기, root motion 적용(AG3) |
| 클립과 블렌드의 재생과 표본, 참조 pose, 움직임 없음 | 무작위 재생(AG5) |
| 둘 섞기, 여럿 섞기, 고르기 셋, 본별 섞기, 가산 더하기, 가산 만들기 둘 | 고르기의 관성(AG3)과 본별 프로필(AG5) |
| 저장한 pose | 슬롯, 관성 노드(AG3), 커브 바꾸기(AG5) |
| 섞는 가중의 입력(4.4절), 부드럽게 따라가기, 애니메이션 커브 값 | 상태 기계의 값(AG4), 동기 그룹의 값(AG6) |

조준 블렌드는 노드를 따로 만들지 않는다. 메시 공간 가산 블렌드를 내는 `Blend`를 `ApplyAdditive`에 이은 것과 pose가 같다. Strata의 메뉴에는 둘을 이어 놓는 항목을 둔다(AG9). UE와 다른 곳은 이벤트를 거르는 가중 하나다. UE는 조준의 `Alpha`를 넣지 않고, 여기서는 누적 가중이라 들어간다.

**옮기지 않는 UE 설정**

| UE | 대신 |
|---|---|
| 재생 배율의 기준(`PlayRateBasis`)과 배율의 곱하기·더하기·자르기 | 값 노드로 계산해 `PlayRate`에 잇는다 |
| 가산과 둘 섞기의 `AlphaScaleBias` | `weight`의 `scale`과 `bias` |
| 클립 표본의 시작 위치, 프레임 번호로 주는 시간, 다시 살아날 때의 동작 | 시간을 값으로 준다. 다시 살아나면 첫 갱신처럼 옮기기만 한다 |
| 관성에 맞춰 시작 자세를 고르는 것(`bStartFromMatchingPose`) | 없다. pose 검색과 함께 다른 스펙에서 다룬다 |
| root 공간 가산 | 없다. 클립의 가산 종류가 로컬과 메시 둘이다 |
| 본별 섞기의 `bBlendRootMotionBasedOnRootBone` 끄기 | 없다. 늘 루트 본의 가중을 쓴다 |
| 바탕을 먼저 갱신하기(`bUpdateBasePoseFirst`) | 없다. 갱신 순서는 표가 정한다 |

## 14.2 재생 자료와 연결

`AnimationGraphData`에 더하는 것:

| 필드 | 내용 |
|---|---|
| `skeleton` | 그래프의 스켈레톤 id. 메시의 것과 다르면 연결이 실패한다 |
| `clips` | `Array<SharedAnimationClip>`. 에셋의 `clips`와 같은 순서이고, 목록에 없는 가산 기준 클립이 뒤에 붙는다 |
| `blends` | `Array<SharedPtr<const AnimationBlendData>>`. 에셋의 `blends`와 같은 순서 |

- `ReadAnimationGraphData`는 `ReadAnimationBlendData`처럼 빈 자료를 채운다: `(registry, access, graph, out, nodes)`. AG1은 에셋이 마지막 자료를 기억했는데, 그 기억을 없앴다. 컴포넌트의 로더가 클립, 블렌드와 같은 방법으로 자료를 나누기 때문이다(AG3의 `AnimationGraphShared`). 기억이 두 곳에 있으면 클립을 다시 가져왔을 때 한쪽이 옛것으로 남는다.
- 프로그램에 적힌 pose의 가산 종류와 에셋의 가산 종류가 다르면 `InvalidArgument`다(13.7절에서 미룬 것). 어느 에셋인지 로그로 알리고 다시 컴파일하라고 적는다.
- 클립과 블렌드의 스켈레톤은 그래프의 것과 같아야 한다. 다르면 같은 오류다. 재생 규칙이 메시와 다른 스켈레톤의 클립을 받지 않으므로, 그런 클립은 어떤 메시에서도 재생되지 않는다. 컴파일러가 먼저 막는다(3.4절).

**연결.** `AnimationGraphBinding`은 그래프 자료와 메시에서 만들고 그 뒤 바꾸지 않는다. 같은 메시와 그래프를 쓰는 캐릭터가 하나를 함께 쓴다. 군중에서 클립 수 × 본 수의 표가 캐릭터마다 생기지 않게 하기 위해서다. 갖는 것은 넷이다.

- 클립마다의 `ClipBinding`, 블렌드마다의 `ClipBinding` 목록
- 노드의 공유 자료(14.3절)
- 메시의 본, 스켈레톤의 본 표
- 만들면서 생긴 경고. 클립 연결의 경고와 노드의 경고(없는 본, 없는 마스크)다. AG3이 로그로 낸다

```cpp
struct AnimationGraphMesh {
    SharedPtr<const PoseSkeleton> bones;
    SharedPtr<const SkeletonBoneTable> skeletonBones;
    // 메시 스켈레톤의 대표 에셋 id다.
    AssetId skeleton;
    // 본에 연결한 커브와 스켈레톤의 블렌드 마스크다. 연결을 만드는 동안만 읽는다.
    Span<const AnimationBoneCurve> boneCurves;
    Span<const AnimationBoneMask> masks;
};
```

`AnimationBoneCurve`는 예전의 `SkinnedMeshLinkedCurve`를 `AnimationRuntime`으로 옮기고 이름을 바꾼 것이다. 두 모듈이 함께 쓴다. `AnimationBoneMask`는 스켈레톤의 `BlendMask` 방식 프로필 하나(이름과 `BlendMaskEntry` 목록)이고, 메시의 공유 자료(`SkinnedMeshShared`)가 다른 프로필과 함께 만든다. 두 `SharedPtr`는 그 공유 자료를 함께 쥐는 포인터로 만들 수 있어 따로 할당하지 않는다.

## 14.3 pose 노드의 함수

`AnimationNodeType`의 `stateSize`, `stateAlign`을 없애고 `AnimationPoseFunctions pose`를 둔다. `Pose` 종류에는 `update`와 `evaluate`가 꼭 있어야 하고 다른 종류에는 아무것도 없어야 한다. `Output`, `SavePose`, `UsePose`는 실행기가 직접 다룬다.

| 함수 | 부르는 때 | 하는 일 |
|---|---|---|
| `bind`, `unbind` | 연결을 만들고 지울 때 | 공유 자료를 만든다. 메시에 없는 본과 마스크를 경고한다 |
| `create`, `destroy` | 인스턴스를 만들고 지울 때 | 상태를 만든다. 메시에 맞춘 자리를 여기서 모두 잡는다. 끝에 `reset`을 부른다 |
| `reset` | 초기화할 때 | 처음 상태로 되돌린다. 할당하지 않는다 |
| `update` | 갱신 | 입력의 가중을 정하고 진행 기록을 남긴다 |
| `evaluate` | 평가 | pose와 커브를 만든다 |

상태를 다루는 함수는 `AnimationPoseNodeData{settings, shared}`와 상태의 주소를 받는다. 설정은 프로그램의 것, `shared`는 연결의 것이고 둘 다 읽기만 한다. 메모리를 쓰는 `bind`와 `create`는 할당기도 받는다.

- 함수가 읽는 설정의 크기도 표에 있다(`settingsSize`, `settingsAlign`). 노드 종류가 만드는 설정과 다르면 등록하지 않는다.
- 공유 자료가 없는 노드는 `sharedSize`가 0이고 `bind`와 `unbind`를 비운다. 상태가 없는 노드는 `stateSize`가 0이고 `create`, `destroy`, `reset`을 비운다. 크기가 있으면 짝이 되는 함수가 모두 있어야 한다.
- 게임 코드는 함수 표를 손으로 채우지 않는다. `AnimationPoseFunctionsOf<Node>()`가 클래스 하나에서 만든다. `Node`는 상태 자체이고 `Settings`와(있으면) `Shared`를 타입 이름으로 갖는다.
- 인스턴스는 메시 하나에 묶인다. 메시가 바뀌면 연결과 인스턴스를 새로 만든다(UE도 다시 초기화한다). LOD가 바뀌는 것은 `RequiredBones`만 바뀌므로 상태가 남는다. 그래서 `create`는 본 전체를 기준으로 자리를 잡는다.
- `evaluate`는 작업 자리 때문에 상태를 바꿀 수 있게 받지만, 같은 갱신에서 두 번 불러도 결과가 같아야 한다.

값 노드의 상태는 더 단순하다. `AnimationNodeType::valueStateSize`와 `valueStateAlign`만 적는다. 만들 때 0으로 채우고 소멸자가 없어야 한다. 계산 함수는 문맥에서 얻는다: `State<T>()`, `DeltaSeconds()`, `IsRestarted()`(앞 갱신에 계산하지 않았으면 참), `PoseCurve(name)`. 상태가 있는 값 노드는 `placement`가 `PoseInputs`여야 한다. 조건은 한 갱신에 여러 번 계산하기 때문이다.

## 14.4 인스턴스

```cpp
AnimationGraphInstance instance(allocator);
instance.Initialize(binding);                     // 노드의 상태를 만든다

AnimationGraphStep step;                          // 프레임마다
step.deltaSeconds = deltaSeconds;
step.extractRootMotion = true;
instance.SetParameters(parameters);
if (auto updated = instance.Update(step); !updated) { ... }
instance.Evaluate(requiredBones, pose, curves);
```

| `AnimationGraphStep` | 뜻 |
|---|---|
| `deltaSeconds` | 0 이상. UE처럼 만든 뒤 0으로 한 번 갱신하는 것은 부르는 쪽(AG3)이 한다 |
| `worldSeconds`, `worldDeltaSeconds` | 지금의 월드 시간과, 이번 갱신이 다루는 월드 시간. 재생 배율을 곱하지 않는다. 전이 요청과 다시 들어가기의 시간에 쓴다 |
| `extractRootMotion` | 참이면 root motion을 뽑고, 평가할 때 클립의 root를 고정한다 |
| `events` | 이벤트를 모을지와 거르는 조건: 전용 서버, 예측 LOD, 난수. 비우면 모으지 않는다 |

- `Events()`는 이번 갱신에 모은 `QueuedClipEvent`다. `source`는 클립 자료의 주소다. 내는 일은 AG3이 한다.
- `RootMotion()`은 이번 갱신의 이동이다. 움직인 재생이 없으면 비어 있다.
- `Reset()`은 할당하지 않고 처음 상태로 되돌린다.
- `TakeInvalidValue()`는 13.4절의 잘못된 계산이 있었는지다.
- 갱신한 적이 없는 인스턴스를 평가하면 참조 pose와 빈 커브다.
- `Initialize`는 한 번만 부른다. 실패하면 인스턴스를 버린다.

노드의 상태는 메모리 한 덩어리에 놓는다. 자리는 프로그램을 연결할 때(`LinkAnimationProgram`) 정한다. `create`가 실패하면 앞에서 만든 상태를 거꾸로 지우고 실패를 돌려준다. 노드의 공유 자료도 같은 방법으로 연결 안에 놓는다.

스레드는 한 번에 하나만 인스턴스를 쓴다. 연결과 자료는 여러 스레드가 함께 읽는다. 인스턴스를 만들고 지우는 것은 게임 스레드에서 한다.

**안쪽 구조.** 그래프 하나의 실행 상태(노드의 상태, 값, 노드마다의 기록)는 `AnimationGraphUnit`이 갖고, 캐릭터 하나에 하나인 것(재생 목록, 동기 그룹, 이벤트, 버퍼, 갱신 번호)은 인스턴스가 갖는다(19.5절). 인스턴스의 `Update`는 단위의 갱신과 진행(`Advance`)을 차례로 부른다. 불린 그래프와 레이어(AG7)까지 갱신을 모두 마친 뒤에 그룹을 함께 진행해야 하기 때문이다.

## 14.5 갱신

pose 노드의 표를 앞에서 뒤로 한 번 훑는다. 표에서 받는 쪽이 주는 쪽보다 앞에 있으므로, 노드 차례가 오면 그것을 읽는 노드가 모두 끝나 있다.

노드마다 기억하는 것:

| 값 | 쓰임 |
|---|---|
| 이번에 갱신하라고 했는지 | 거짓이면 건너뛴다 |
| 누적 가중, 비활성 | 5.2절 |
| root motion 비율 | 5.5절 |
| 평가할지 | 위의 노드가 이 결과를 쓰고, 위의 노드도 평가될 때만 참이다 |
| 읽는 노드의 수 | 평가할 때 이 결과를 쓰는 노드의 수. 버퍼를 넘겨줄 때 본다(14.7절) |
| 초기화할지 | 위의 노드가 초기화를 부탁했다. 갱신될 때까지 남는다 |
| 마지막으로 갱신한 번호 | "다시 살아났는지"를 안다. 64 bit라 돌지 않는다 |

차례가 온 노드에서 하는 일:

1. 초기화 부탁이 있으면 `reset`을 부르고, 입력의 노드 모두에 부탁을 넘긴다.
2. 값 입력을 계산한다(`EvaluateInputs`).
3. `update`를 부른다. 노드가 입력마다 `UpdatePose(index, 비율, 선택)`를 부르면 그 입력의 노드에 누적 값을 적는다. 부르지 않은 입력은 갱신되지 않는다. 한 입력에 두 번 부르면 assert다.

`UpdatePose`의 선택은 셋이다: root motion 비율(적지 않으면 가중의 비율과 같다), 비활성, 평가할지(기본 참).

**초기화.** 노드는 `ResetPose(index)`로 입력의 초기화를 부탁한다. 이번에 갱신하지 않는 입력에도 부탁할 수 있고, 부탁은 그 입력이 갱신될 때까지 남는다. 그 자리에서 아래까지 초기화하지 않는 까닭은 갱신되지 않는 가지가 실제로 쓰일 때 초기화하기 위해서다. UE는 바로 한다. 밖에서 보이는 차이는 둘이다. 시작 위치에 이은 값을 쓰이기 시작할 때 읽는다. 부탁이 남은 재생은 자동 전이의 남은 시간에 세지 않는다(6.3절).

**다시 살아났는지**는 `한 번도 갱신하지 않음 또는 마지막으로 갱신한 번호 < 마지막으로 성공한 갱신의 번호`로 안다. 앞 갱신이 실패했어도 재생이 끊긴 것으로 보지 않는다.

**저장한 pose.** `UsePose`는 저장 노드를 가중 그대로 갱신한다. 저장 노드에 여러 번 적히면 이렇게 합친다.

- 누적 가중과 비활성은 가중이 가장 큰 것. 같으면 먼저 적힌 것(UE와 같다).
- root motion 비율은 **합**이고 1을 넘지 않는다. UE는 가장 큰 것 하나만 쓴다. 한 pose를 반씩 나눠 읽어 다시 섞으면 결과는 그 pose 그대로인데 이동은 반만 나온다.
- 평가할지는 하나라도 참이면 참이다.
- 초기화 부탁은 저장 노드가 다시 살아났을 때만 따른다(5.3절). 읽는 노드 하나가 부탁만 받고 아직 갱신되지 않은 동안 다른 읽는 노드가 저장한 가지를 먼저 살리면, UE는 처음부터 시작하고 여기서는 멈춘 시간에서 이어 간다.

**상태 기계.** 상태는 상태 기계 노드의 pose 입력이고, 상태 그래프의 노드도 이 표에 들어간다(16.2절). 표를 훑는 방법은 달라지지 않는다.

## 14.6 진행

재생 노드는 `AnimationClipPlayback`이나 `AnimationBlendPlayback`을 자기 상태에 둔다. 갱신에서는 시간을 옮기지 않고 문맥의 `Play`나 `Sample`로 기록만 남긴다. 둘의 인자는 `AnimationClipPlayStep`, `AnimationClipSampleStep`과 블렌드의 같은 짝이다. 표를 다 훑은 뒤 인스턴스가 기록을 순서대로 진행한다. AG6은 이 자리에서 그룹을 먼저 묶는다. 게임이 만든 노드도 같은 두 클래스를 쓰면 동기 그룹에 들어간다.

| 클래스 | 갖는 것 | 진행 |
|---|---|---|
| `AnimationClipPlayback` | 클립의 번호, 시간(`double`), 지난 구간 | `MoveClipTime`. 거리는 진행 시간 × 배율 × 클립의 `rateScale` |
| `AnimationBlendPlayback` | 블렌드의 번호, `AnimationBlendPlayer`, 작업 버퍼 | `AnimationBlendPlayer::Advance`. `Create(binding, blend)`에서 정한 블렌드 하나만 재생한다. 작업 버퍼가 그 블렌드에 맞기 때문이다 |

진행한 뒤 지난 구간에서 이벤트와 root motion을 뽑는다.

- 이벤트는 `ExtractClipEvents` 뒤 `QueueClipEvents`, 블렌드는 `ExtractAnimationBlendEvents` 뒤 `QueueAnimationBlendEvents`다. 거르는 가중은 누적 가중이다.
- `QueuedClipEvent`에 `fromInactive`를 더해 비활성 가지에서 나왔음을 적는다(UE `FAnimNotifyEventReference::IsActiveContext`). 같은 구간 이벤트를 활성 재생도 내면 활성으로 친다.
- root motion은 비율이 0.00001보다 큰 재생만 뽑아 `AccumulateWithBlend`로 더하고, 끝에 `MakeUpToFullWeight`를 한다.

**시작 위치.** 초기화한 뒤 첫 갱신에서 `Start`를 읽어 옮긴다. 재생하는 클립의 번호가 바뀐 때도 같다. 클립은 0에서 길이까지, 블렌드는 0에서 1까지로 자른다. `Start`가 0이고 배율이 음수면 끝에서 시작한다. 배율은 클립이면 노드의 배율에 클립의 `rateScale`을 곱한 것, 블렌드면 노드의 배율이다. 이 옮김은 지난 구간에 들어가지 않는다. `resetOnRelevant`를 켠 노드는 다시 살아나면 스스로 초기화한다.

**표본.** 준 시간으로 옮긴다. 진행 시간과 배율은 쓰지 않는다. 첫 갱신이나 다시 살아난 갱신이 아니고 `advance`가 참일 때만 지난 시간에서 그 시간까지 지나간 것으로 본다. 그 밖에는 움직임이 없으므로 그 자리에 걸친 구간 이벤트만 나고 root motion은 없다.

- `loop`면 가까운 쪽으로 간다. 두 시간의 차이가 길이의 절반보다 크면 끝을 돌아서 간 것으로 친다(UE `GetEffectiveDeltaTime`). 그래서 돈 횟수는 −1, 0, 1 가운데 하나다. 반복하는 클립에서 0과 길이는 같은 자리라 그 사이는 움직임이 없다. 이 계산은 `ClipTravel.h`의 `TravelClipTo`에 둔다.
- 블렌드에는 같은 일을 하는 `AnimationBlendPlayer::AdvanceTo(data, step, position, passes)`를 더한다. 입력과 표본 가중을 부드럽게 바꾸는 것은 `Advance`와 같다. 마커를 쓰는 블렌드는 이끄는 표본을 준 위치에 놓고 나머지를 거기에 맞춘다. `passes`가 거짓이면 마커의 기록을 버리고 새로 맞춘다. UE의 블렌드 표본은 옮긴 뒤 배율 1로 더 진행한다. 준 위치와 다른 자세가 나오므로 따르지 않는다.
- 표본은 동기 그룹을 이끌기만 한다. 그룹이 표본의 시간을 바꾸지 않는다(7.1절).

## 14.7 평가와 버퍼

먼저 이번 갱신에서 평가하기로 한 노드마다 읽는 노드의 수를 다시 센다. 그다음 표를 뒤에서 앞으로 훑으며 그 노드만 `evaluate`를 부른다. 입력의 결과는 이미 버퍼에 있다.

| 문맥의 함수 | 하는 일 |
|---|---|
| `IsInputEvaluated(index)` | 이 입력을 평가하기로 했는지. 거짓인 입력은 읽지 못한다 |
| `Input(index)` | 입력의 결과를 읽는다 |
| `TakeInput(index)` | 입력의 버퍼를 이 노드의 결과로 삼아 고쳐 쓴다. 그 뒤에는 같은 입력을 읽지 못한다 |
| `NewOutput()` | 새 버퍼를 결과로 삼는다. 계산할 본의 칸을 모두 써야 한다 |
| `Bones()`, `Required()` | 본과 계산할 본 |
| `Space()`, `InputSpace(index)` | 가산 종류. 움직임 없음끼리의 결과는 로컬로 본다 |
| `ExtractsRootMotion()` | 참이면 클립의 root를 고정한다 |
| `WorkPose()` | 이 함수를 부르는 동안만 쓰는 pose 한 벌 |

노드마다 `TakeInput`이나 `NewOutput`을 꼭 한 번 부른다. 넘겨받기만 하고 고치지 않으면 복사가 없다. 의미 있는 입력이 하나이고 가중이 1인 섞기가 이렇게 지나간다.

**버퍼의 수명.** 저장한 pose만 여럿이 읽는다. `TakeInput`은 자기가 마지막으로 읽는 노드면 그대로 가져가고, 아니면 새 버퍼에 복사한다. `SavePose`는 입력의 버퍼를, `UsePose`는 저장 노드의 버퍼를 그대로 결과로 삼는다. 노드의 `evaluate`가 돌아오면 그 노드가 읽기로 한 버퍼는 읽었든 아니든 모두 놓는다.

**버퍼의 수.** 필요할 때 풀에서 꺼내고, 놓은 것을 다시 쓴다. 풀은 줄지 않는다. 처음 몇 번의 평가에서 그래프가 실제로 쓰는 만큼 늘고, 그 뒤로는 할당하지 않는다. 연결할 때 최악의 수를 구해 미리 잡을 수도 있지만 하지 않는다. 고르기와 상태 기계는 대개 일부만 평가하므로 최악의 수는 실제보다 훨씬 크고, 군중에서는 그 차이가 캐릭터마다 생긴다.

**끝.** 출력의 회전을 정규화하고(`NormalizePoseRotations`), 계산할 본의 칸만 부르는 쪽의 pose에 쓴다. 나머지 칸은 기준 자세다(`Pose`의 칸 계약). 커브는 부르는 쪽에 쓰고, `PoseCurve`가 읽을 사본을 인스턴스에 남긴다. 할당은 모두 pose를 쓰기 전에 끝낸다. 그래서 실패하면 부르는 쪽의 것은 그대로다. 평가하지 않은 갱신 뒤에는 옛 사본이 남는다.

공용 클립 하나를 평가하는 코드가 지금 컴포지션과 블렌드에 따로 있다. `EvaluateSharedAnimationClip`과 `EvaluateSharedAnimationClipCurves`로 `AnimationRuntime`에 하나를 두고 셋이 함께 쓴다. 가산 클립도 여기서 다룬다.

## 14.8 노드

굵은 핀은 꼭 이어야 한다. AG1에서 등록한 노드의 핀은 13.5절 그대로다.

| 종류 | 핀 | 속성 |
|---|---|---|
| `ClipSample` | `Time` Float(0, 초), 출력 `Pose` | `clip`, `loop`(참), `advance`(거짓) |
| `BlendSample` | `X`, `Y` Float(0), `Position` Float(0, 0–1), 출력 `Pose` | `blend`, `loop`(참), `advance`(거짓) |
| `TwoWayBlend` | **`A`**, **`B`**, 가중(14.9절), 출력 `Pose` | `weight`, `resetOnActivate`(거짓), `alwaysUpdate`(거짓) |
| `MultiBlend` | **`Pose0`**…, `Weight0`… Float(0), 출력 `Pose` | `inputCount`(2), `normalize`(참), `scale`(1), `bias`(0) |
| `SelectByBool` | **`True`**, **`False`**, `Condition` Bool, 시간 둘, 출력 `Pose` | 고르기의 공통 속성 |
| `SelectByInt` | **`Pose0`**…, `Index` Int(0), 시간들, 출력 `Pose` | `inputCount`(2)와 공통 속성 |
| `SelectByName` | **`Default`**, **`Pose0`**…, `Value` Name, 시간들, 출력 `Pose` | `names`와 공통 속성 |
| `LayeredBlend` | **`Base`**, **`Layer0`**…, `Weight0`… Float(1), 출력 `Pose` | 아래 |
| `ApplyAdditive` | **`Base`**, **`Additive`**, 가중(14.9절), 출력 `Pose` | `weight` |
| `MakeAdditive`, `MakeMeshAdditive` | **`Base`**, **`Pose`**, 출력 `Additive` | |

입력의 수가 변하는 노드는 `describePins`로 핀을 낸다. `inputCount`는 1에서 64까지이고, 이름의 목록(`names`)과 층(`layers`)은 0에서 64까지다. 벗어나면 컴파일 오류다. 목록이 비면 `Default`나 `Base`만 있는 노드다. `AnimationPoseRule`에 `MakeLocalAdditive`와 `MakeMeshAdditive`를 더한다. 섞기와 고르기는 `SameAsInputs`, `LayeredBlend`는 `Pose`다.

**둘 섞기.** 가중은 0에서 1로 자른다. `A`는 가중이 1(0.00001 이내)이 아닐 때, `B`는 가중이 0.00001보다 클 때 의미가 있다. 하나만 의미가 있으면 그 입력을 가중 1로 갱신하고 그대로 지나간다. `alwaysUpdate`면 의미가 없는 입력도 0.00002로 갱신하되 평가하지 않고 root motion 비율은 0이다. `resetOnActivate`면 의미가 없다가 생긴 입력을 초기화한다.

**여럿 섞기.** 가중마다 `scale`을 곱하고 `bias`를 더해 0에서 1로 자른다. `normalize`면 먼저 합으로 나눈다. 합에 같은 계산을 한 값이 0.00001 이하면 참조 pose, 가산이면 움직임 없음이다(UE와 같다). `normalize`인데 합이 0이면 `bias`가 있어도 참조 pose다. 입력 하나만 남아 가중이 1보다 작아도 회전은 정규화해 내보낸다. root motion 비율은 가중을 `max(합, 1)`로 나눈 것이다. `normalize`를 끄고 합이 1을 넘어도 이동이 부풀지 않는다.

**고르기.** 공통 속성은 `easing`(`BlendEasing`, 기본 `Hermite`), `customCurve`, `updateMode`(`WhenRelevant`, `ResetOnActivate`, `Always`)다. `customCurve`는 `easing`이 `Custom`일 때만 읽고 참조로 알린다. 고르지 않았으면 컴파일 오류이고, 고른 커브에 키가 없으면 인스턴스를 만들 때 로그와 함께 실패한다. 시간 핀은 입력마다 하나(`Duration0`…, 0.1초)이고, 새로 고른 입력의 것을 쓴다. 0보다 작으면 0으로 본다.

1. 고른 입력이 바뀌면 `시간 × (1 − 새 입력의 지금 가중)` 동안 모든 입력이 지금 가중에서 1이나 0으로 간다. 곡선은 입력마다 자기 구간에 적용한다. 초기화한 뒤 첫 갱신이면 시간이 0이다.
2. 바뀐 갱신에서도 시간을 진행한다. 그 뒤 합이 1이 아니면 나눈다.
3. 의미 있는 입력을 갱신한다. 고른 입력이 아니면 비활성이다. `Always`면 나머지도 0.00002로 갱신하되 평가하지 않는다. `ResetOnActivate`는 새 입력의 가중이 0.00001 이하일 때만 초기화한다.

`SelectByInt`는 번호를 범위 안으로 자른다. `SelectByName`은 같은 이름이 없으면 `Default`다. `names`에 빈 이름이나 같은 이름이 있으면 컴파일 오류다. UE의 enum 고르기에 대응한다. 핀의 화면 이름은 그 이름이다.

**본별 섞기.** 속성은 `layers`(층마다 `branches`: `Array<BranchFilter>`, `mask`: Name), `mode`(`Branch`, `Mask`), `meshSpaceRotation`, `rootSpaceRotation`, `meshSpaceScale`(모두 거짓), `curveBlend`(`CurveBlendOption`, 기본 `Override`)다. `rootSpaceRotation`은 `meshSpaceRotation`을 켰을 때만 듣는다(UE와 같다).

- 본의 가중은 `bind`에서 `CreateBranchMaskWeights`나 `CreateBlendMaskWeights`로 만들고, 갱신마다 `UpdateDesiredBoneWeights`로 층의 가중을 곱한다. 층은 뒤의 것이 앞의 것을 덮는다. 한 본은 한 층만 받는다.
- 의미 있는 층만 갱신하고 평가한다. 하나도 없으면 바탕이 그대로 지나간다. 바탕은 늘 가중 1로 갱신한다.
- 평가는 `BlendPosesPerBoneFilter`와 `BlendCurvesPerBoneFilter`다. 평가하지 않은 층의 자리에는 바탕의 pose와 빈 커브를 넣는다. 가중이 0이라 읽히지 않지만 함수는 층의 수만큼 받는다.
- 본에 연결한 커브는 한 입력의 것만 남긴다. 본을 여럿 연결했으면 가중이 있는 첫 본의 층이 갖고, 그 층을 쓰지 않는 갱신에는 바탕이 갖는다. 어느 층도 덮지 않는 본의 커브는 연결하지 않은 커브처럼 합친다. 주인은 `bind`에서 정하고, 거른 커브는 노드의 상태에 둔다.
- 층의 root motion 비율은 층의 가중 × 루트 본의 가중이고, 바탕이 나머지를 갖는다. 두 가중은 먼저 0에서 1로 자른다. 루트 본을 갖지 않은 층은 0이다. UE는 부분 가중에서 층의 가중을 두 번 곱하고 바탕을 줄이지 않아 합이 1을 넘을 수 있다.
- 마스크 이름이 스켈레톤에 없으면 그 층의 가중은 0이고, 연결을 만들 때 경고한다. 스켈레톤에 없는 본도 같다.

**가산.** `ApplyAdditive`의 가중은 14.9절의 입력이 0에서 1로 자른 값이다. UE의 로컬 공간 노드는 커브로 준 가중만 자르지 않는다. `Additive`는 root motion 비율 0으로 갱신한다(10장). `MakeAdditive`는 `Pose`에서 `Base`를 뺀 차이다. 두 입력 모두 가중은 그대로, root motion 비율은 0이다. 커브도 뺀다.

## 14.9 섞는 가중의 입력

`TwoWayBlend`와 `ApplyAdditive`의 속성 `weight`는 `AnimationWeightInput`이다.

| 필드 | 쓰는 때 | 기본 |
|---|---|---|
| `source` | `Float`, `Bool`, `Curve` | `Float` |
| `curveName` | `Curve`. 비어 있으면 컴파일 오류 | |
| `mapRange`, `inMin`, `inMax`, `outMin`, `outMax` | `Float`, `Curve` | 거짓, 0, 1, 0, 1 |
| `scale`, `bias` | `Float`, `Curve` | 1, 0 |
| `clamp`, `clampMin`, `clampMax` | `Float`, `Curve` | 거짓, 0, 1 |
| `smooth`, `increaseSpeed`, `decreaseSpeed` | `Float`, `Curve` | 거짓, 10, 10 |
| `blendInDuration`, `blendOutDuration`(초), `easing`, `customCurve` | `Bool` | 0, 0, `Hermite` |

- 핀은 `source`에 따라 `Weight`(Float), `Enabled`(Bool), 없음이다. `describePins`가 낸다.
- 순서는 범위 바꾸기, 곱하고 더하기, 자르기, 부드럽게 따라가기(`FInterpTo`)다(UE `FInputScaleBiasClampState`). 범위 바꾸기는 자르지 않는다. 그 뒤에 노드가 0에서 1로 자른다.
- 참·거짓은 바뀔 때 지금 값에서 새 목표까지 정한 시간을 처음부터 다시 센다(UE `FAlphaBlend::SetDesiredValue`). 초기화한 뒤 첫 갱신은 바로 목표 값이다.
- 노드가 초기화되면 따라가기와 섞기도 처음으로 돌아간다.

이 속성은 AG1의 노드에 없던 것이지만 버전을 올리지 않는다. AG1의 문서를 만들고 저장하는 편집기가 아직 없다.

## 14.10 값 노드

| 종류 | 핀 | 규칙 |
|---|---|---|
| `Follow`(Float, Vec2, Vec3) | `Target`, `Speed` Float(10) → `Value` | 속성 `constantSpeed`(거짓). 거짓이면 남은 거리에 비례해 다가간다(UE `FInterpTo`, `VInterpTo`). 참이면 1초에 `Speed`만큼 간다(`FInterpConstantTo`). 앞 갱신에 계산하지 않았으면 `Target`에서 시작한다 |
| `PoseCurve` | → `Value` Float | 속성 `name`. 마지막으로 평가한 결과에 그 커브가 없으면 0이다. 부른 그래프 안에서는 주 그래프의 결과를 읽는다(AG7) |

`PoseCurve`의 이름이 비어 있으면 컴파일 오류다. 이미 있는 `Curve`는 커브 에셋을 읽는 노드다. 메뉴에는 `Curve Asset`과 `Animation Curve`로 보인다.

## 14.11 오류와 할당

| 곳 | 실패 |
|---|---|
| 연결, 인스턴스 만들기 | 스켈레톤이 다르거나 고른 곡선에 키가 없음 `InvalidArgument`, 할당 실패. 만들던 것은 버린다 |
| 갱신 | 할당 실패만. 일부 노드만 갱신했거나, 재생은 진행했지만 이벤트와 이동을 잃었을 수 있다. 다음 갱신이 성공할 때까지 평가는 `NotReady`로 실패한다 |
| 평가 | 할당 실패와 위의 `NotReady`. 부르는 쪽의 pose와 커브는 그대로다. 컴포넌트는 앞 pose를 보인다 |

| 메모리가 느는 곳 | 때 |
|---|---|
| 이벤트 목록 | 지금까지의 최대를 넘을 때 |
| 진행 기록 | 한 노드가 둘 이상을 재생할 때. 만들 때 pose 노드의 수만큼 잡아 둔다 |
| 버퍼, 커브 묶음 | 지금까지의 최대를 넘을 때. 평가에서만 |

## 14.12 파일

| 모듈 | 더하는 것 |
|---|---|
| `AnimationRuntime` | `EvaluateSharedAnimationClip`, `AnimationBoneCurve`, `AnimationBoneMask`, `TravelClipTo`, `AnimationBlendPlayer::AdvanceTo`, `QueuedClipEvent::fromInactive`, `NormalizePoseRotations`, `ResetToAdditiveIdentity` |
| `AnimationGraph` | `AnimationGraphBinding`, `AnimationGraphInstance`, `AnimationGraphUnit`, `AnimationPoseFunctions`, 문맥, `AnimationClipPlayback`, `AnimationBlendPlayback`, `AnimationWeightInput`, 노드 |
| `AnimationGraphTools` | 새 핀 규칙의 진단, 스켈레톤이 다른 에셋의 진단 |
| `WorldIntegration` | 이름을 바꾼 커브, 공유 자료의 블렌드 마스크 |

엔진 노드는 종류별 파일로 나눈다: 재생, 표본, 섞기, 고르기, 본별 섞기, 가산, 따라가기와 커브 값. 노드들이 함께 쓰는 것(가중 입력, 곡선, 여럿 섞기, 번호가 붙은 핀)은 따로 둔다.

## 14.13 시험

| 묶음 | 확인하는 것 |
|---|---|
| 재생 | 클립 노드 하나의 그래프가 `EvaluateSharedAnimationClip`의 결과를 정규화한 것과 bit까지 같다. 블렌드도 같다. 시작 위치, 음수 배율, 반복, 끝에서 멈춤 |
| 표본 | 바로 옮기기, 지나가기, 반복할 때 가까운 쪽, 첫 갱신, 다시 살아난 갱신, 진행 시간이 0일 때, 마커를 쓰는 블렌드가 준 위치에 놓이는 것 |
| 섞기 | 노드마다 직접 부른 섞기 함수와 같다. 가중 0과 1이 pose를 복사하지 않고 지나간다. 의미 없는 입력은 `update`가 불리지 않는다 |
| 고르기 | 첫 갱신, 섞는 도중에 되돌아가기의 시간, 시간 0, 세 갱신 방식, 번호와 이름의 범위 밖 |
| 본별 | 가지와 마스크, 공간의 세 설정, 의미 없는 층이 섞여 있을 때, 연결한 커브, 없는 마스크의 경고 |
| 저장한 pose | 두 곳에서 읽어도 `update`와 `evaluate`가 한 번. 가중은 큰 것, root motion은 합. 두 번째로 읽는 노드가 앞의 결과를 망가뜨리지 않는다. 한쪽이 읽지 않는 갱신에서도 버퍼가 풀로 돌아온다 |
| 초기화 | 부탁이 갱신될 때까지 남는다. 저장한 가지는 쓰이고 있으면 초기화되지 않는다. `resetOnRelevant` |
| root motion | 섞기의 합, 합이 1을 넘는 여럿 섞기, 본별 섞기의 루트 비율(합이 1), 가산은 0, 반씩 나눠 읽은 저장한 pose는 전부 |
| 이벤트 | 누적 가중으로 거르기, 비활성 표시와 활성이 이기는 것, 같은 구간 이벤트가 두 번 들어가지 않음 |
| 버퍼 | 같은 모양을 다시 평가하면 풀이 늘지 않는다. 평가가 끝나면 모든 버퍼가 풀에 있다. 무작위 그래프로 되풀이한다 |
| 값 | 따라가기의 다시 시작, 커브 값은 앞 평가의 것, 가중 입력의 순서와 자르기 |
| 실패 | 연결, 만들기, 갱신, 평가의 할당 위치마다 실패를 넣는다. 갱신이 실패하면 평가가 `NotReady`이고, 다시 갱신하면 재생이 이어진다. 평가가 실패하면 받은 pose와 커브가 그대로다. 몇 번 되풀이한 뒤에는 할당하지 않는다 |
| 수명 | `bind`나 `create`가 도중에 실패해도 만든 것만 지운다. 게임 노드의 생성자와 소멸자의 수가 같다 |

시험은 `AnimationGraph/Tests`의 `AnimationGraphPlayTestScene.h`를 함께 쓴다. 클립은 `AnimationRuntime`의 시험 장면으로, 프로그램은 표를 손으로 채워 만든다. 컴파일러를 거치는 것은 `AnimationGraphTools`의 시험이 본다. 에셋에서 자료를 읽는 시험은 쿠킹한 패키지를 쓴다. 에디터 패키지의 클립에는 재생 자료가 없기 때문이다.

## 14.14 구현 순서

1. 재생 자료, 연결, 노드의 함수, 인스턴스, 클립과 블렌드의 재생, 참조 pose, 움직임 없음, 저장한 pose.
2. 섞는 가중의 입력, 둘 섞기, 여럿 섞기, 고르기, 본별 섞기, 가산.
3. 표본, 따라가기, 애니메이션 커브 값.

단계마다 시험을 함께 넣고, 셋이 끝나면 리뷰를 받는다.
