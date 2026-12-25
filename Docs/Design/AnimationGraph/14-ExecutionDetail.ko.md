# 14. AG2 세부: 실행

5장과 8장을 구현하는 방법이다. 규칙이 5·8장과 다르면 5·8장이 맞고, 이 장을 고친다. 말은 [13장](13-CompileDetail.ko.md)의 표를 따르고, 아래를 더한다.

| 말 | 뜻 |
|---|---|
| 연결 | 그래프 자료 하나와 메시 하나를 묶은 것. 캐릭터끼리 함께 쓴다 |
| 진행 기록 | 갱신 도중에 재생 노드가 "이만큼 가고 싶다"고 적어 둔 것 |
| 결과 버퍼 | pose와 커브 한 벌을 담는 자리 |
| 가산 | 다른 pose에 더하는 차이값 |

## 14.1 범위

| AG2에 넣는 것 | 뒤로 미루는 것 |
|---|---|
| 인스턴스, 갱신, 진행, 평가 | 컴포넌트 연결, 이벤트 내기, root motion 적용(AG3) |
| 클립과 블렌드의 재생과 표본, 참조 pose, 움직임 없음 | 무작위 재생(AG5) |
| 둘 섞기, 여럿 섞기, 고르기 셋, 본별 섞기, 가산 더하기, 가산 만들기 둘 | 고르기의 관성(AG3)과 본별 프로필(AG5) |
| 저장한 pose | 슬롯, 관성 노드(AG3), 커브 바꾸기(AG5) |
| 섞는 가중의 입력(4.4절), 부드럽게 따라가기, 애니메이션 커브 값 | 상태 기계의 값(AG4), 동기 그룹의 값(AG6) |

조준 블렌드는 노드를 따로 만들지 않는다. 메시 공간 가산 블렌드를 내는 `Blend`를 `ApplyAdditive`에 이은 것과 계산이 같다. Strata의 메뉴에는 둘을 이어 놓는 항목을 둔다(AG9).

## 14.2 재생 자료와 연결

`AnimationGraphData`에 더하는 것:

| 필드 | 내용 |
|---|---|
| `skeleton` | 그래프의 스켈레톤 id. 메시의 것과 다르면 연결이 실패한다 |
| `clips` | `Array<SharedAnimationClip>`. 에셋의 `clips`와 같은 순서이고, 목록에 없는 가산 기준 클립이 뒤에 붙는다 |
| `blends` | `Array<SharedPtr<const AnimationBlendData>>`. 에셋의 `blends`와 같은 순서 |
| `masks` | 스켈레톤의 `BlendMask` 방식 프로필. 이름과 `BlendMaskEntry` 목록 |

- `ReadAnimationGraphData`는 `ReadAnimationBlendData`처럼 빈 자료를 채운다: `(registry, access, graph, out, nodes)`. AG1은 에셋이 마지막 자료를 기억했는데, 그 기억을 없앤다. 컴포넌트의 로더가 클립, 블렌드와 같은 방법으로 자료를 나누기 때문이다(AG3의 `AnimationGraphShared`). 기억이 두 곳에 있으면 클립을 다시 가져왔을 때 한쪽이 옛것으로 남는다.
- 프로그램에 적힌 pose의 가산 종류와 에셋의 가산 종류가 다르면 `InvalidArgument`다(13.7절에서 미룬 것). 어느 에셋인지 로그로 알리고 다시 컴파일하라고 적는다.
- 클립과 블렌드의 스켈레톤은 그래프의 것과 같아야 한다. 다르면 같은 오류다.

**연결.** `AnimationGraphBinding`은 그래프 자료와 `PoseSkeleton`에서 만들고 그 뒤 바꾸지 않는다. 클립마다의 `ClipBinding`과 블렌드마다의 `ClipBinding` 목록을 갖는다. 같은 메시와 그래프를 쓰는 캐릭터가 하나를 함께 쓴다. 군중에서 클립 수 × 본 수의 표가 캐릭터마다 생기지 않게 하기 위해서다. 본별 섞기가 쓰는 `SkeletonBoneTable`과 본에 연결한 커브의 목록도 여기에 넣는다.

```cpp
struct AnimationGraphMesh {
    SharedPtr<const PoseSkeleton> bones;
    SharedPtr<const SkeletonBoneTable> skeletonBones;
    // 메시 스켈레톤의 대표 에셋 id다.
    AssetId skeleton;
    // 본에 연결한 커브다. 연결을 만들 때 복사한다.
    Span<const AnimationBoneCurve> boneCurves;
};
```

`AnimationBoneCurve`는 지금의 `SkinnedMeshLinkedCurve`를 `AnimationRuntime`으로 옮기고 이름을 바꾼 것이다. 두 모듈이 함께 써야 한다. 두 `SharedPtr`는 메시의 공유 자료(`SkinnedMeshShared`)를 함께 쥐는 포인터로 만들 수 있어 따로 할당하지 않는다.

## 14.3 pose 노드의 함수

`AnimationNodeType`의 `stateSize`, `stateAlign`을 없애고 아래를 둔다. `Pose`에는 `update`와 `evaluate`가 꼭 있어야 하고 다른 종류에는 없어야 한다. `Output`, `SavePose`, `UsePose`는 실행기가 직접 다룬다.

```cpp
struct AnimationPoseFunctions {
    uint32 stateSize = 0;
    uint32 stateAlign = 1;
    // 상태를 만든다. 메시에 맞춘 자리를 여기서 모두 잡는다.
    Result<void> (*create)(AnimationPoseCreateContext&, const void* settings, void* state) noexcept;
    void (*destroy)(void* state) noexcept;
    // 처음 상태로 되돌린다. 할당하지 않는다.
    void (*reset)(const void* settings, void* state) noexcept;
    Result<void> (*update)(AnimationPoseUpdateContext&, const void* settings, void* state) noexcept;
    Result<void> (*evaluate)(AnimationPoseEvaluateContext&, const void* settings, void* state) noexcept;
};
```

- 상태가 없는 노드는 `create`, `destroy`, `reset`을 비운다. 상태가 있으면 셋이 모두 있어야 한다.
- 게임 코드는 함수 표를 손으로 채우지 않는다. `AnimationPoseFunctionsOf<Node, Settings>()`가 클래스 하나에서 만든다. `Node`는 `Create`, `Reset`, `Update`, `Evaluate`를 갖는다.
- 인스턴스는 메시 하나에 묶인다. 메시가 바뀌면 인스턴스를 새로 만든다(UE도 다시 초기화한다). LOD가 바뀌는 것은 `RequiredBones`만 바뀌므로 상태가 남는다. 그래서 `create`는 본 전체를 기준으로 자리를 잡는다.
- `evaluate`는 작업 버퍼 때문에 상태를 바꿀 수 있게 받지만, 같은 갱신에서 두 번 불러도 결과가 같아야 한다.

값 노드의 상태는 더 단순하다. `AnimationNodeType::valueStateSize`와 `valueStateAlign`만 적는다. 만들 때 0으로 채우고 소멸자가 없어야 한다. 계산 함수는 문맥에서 얻는다: `State<T>()`, `DeltaSeconds()`, `IsRestarted()`(앞 갱신에 계산하지 않았으면 참), `PoseCurve(name)`. 상태가 있는 값 노드는 `placement`가 `PoseInputs`여야 한다. 조건은 한 갱신에 여러 번 계산하기 때문이다.

## 14.4 인스턴스

```cpp
AnimationGraphInstance instance(allocator);
instance.Initialize(binding);                     // 노드의 상태와 버퍼를 잡는다

AnimationGraphStep step;                          // 프레임마다
step.deltaSeconds = deltaSeconds;
step.extractRootMotion = true;
instance.SetParameters(parameters);
if (auto updated = instance.Update(step); !updated) { ... }
instance.Evaluate(requiredBones, pose, curves);
```

| `AnimationGraphStep` | 뜻 |
|---|---|
| `deltaSeconds` | 0 이상. 만든 뒤 처음에는 0으로 한 번 갱신한다 |
| `extractRootMotion` | 참이면 root motion을 뽑고, 평가할 때 클립의 root를 고정한다 |
| `events` | 이벤트를 모을지와 거르는 조건: 전용 서버, 예측 LOD, 난수. 비우면 모으지 않는다 |

- `Events()`는 이번 갱신에 모은 `QueuedClipEvent`다. `source`는 클립 자료의 주소다. 내는 일은 AG3이 한다.
- `RootMotion()`은 이번 갱신의 이동이다. 움직인 재생이 없으면 비어 있다.
- `Reset()`은 할당하지 않고 처음 상태로 되돌린다.
- `TakeInvalidValue()`는 13.4절의 잘못된 계산이 있었는지다.
- 진행한 적이 없는 인스턴스를 평가하면 참조 pose다.

노드의 상태는 메모리 한 덩어리에 놓는다. 자리는 프로그램을 연결할 때(`LinkAnimationProgram`) 정한다. `create`가 실패하면 앞에서 만든 상태를 거꾸로 지우고 실패를 돌려준다.

스레드는 한 번에 하나만 인스턴스를 쓴다. 연결과 자료는 여러 스레드가 함께 읽는다. 인스턴스를 만들고 지우는 것은 게임 스레드에서 한다.

## 14.5 갱신

pose 노드의 표를 앞에서 뒤로 한 번 훑는다. 표에서 받는 쪽이 주는 쪽보다 앞에 있으므로, 노드 차례가 오면 그것을 쓰는 노드가 모두 끝나 있다.

노드마다 기억하는 것:

| 값 | 쓰임 |
|---|---|
| 이번에 갱신하라고 했는지 | 거짓이면 건너뛴다 |
| 누적 가중, 비활성 | 5.2절 |
| root motion의 비율 | 5.5절. 누적 가중과 따로 곱한다 |
| 평가할지 | 위의 노드가 이 결과를 쓰고, 위의 노드도 평가될 때만 참이다 |
| 초기화할지 | 위의 노드가 초기화를 부탁했다. 갱신될 때까지 남는다 |
| 마지막으로 갱신한 번호 | "다시 살아났는지"를 안다. 64 bit라 돌지 않는다 |

차례가 온 노드에서 하는 일:

1. 초기화 부탁이 있으면 `reset`을 부르고, 입력의 노드 모두에 부탁을 넘긴다.
2. 값 입력을 계산한다(`EvaluateInputs`).
3. `update`를 부른다. 노드가 입력마다 `UpdatePose(index, 비율, 선택)`를 부르면 그 입력의 노드에 누적 값을 적는다. 부르지 않은 입력은 갱신되지 않는다.

`UpdatePose`의 선택은 셋이다: root motion의 비율(적지 않으면 가중의 비율과 같다), 비활성, 평가할지(기본 참).

초기화를 그 자리에서 아래까지 하지 않고 부탁으로 남기므로, 갱신되지 않는 가지는 실제로 쓰일 때 초기화된다. UE는 바로 한다. 밖에서 보이는 차이는 시작 위치에 이은 값을 언제 읽느냐뿐이고, 쓰이기 시작할 때 읽는 쪽이 맞다.

**저장한 pose.** `UsePose`는 저장 노드를 가중 그대로 갱신한다. 저장 노드에 여러 번 적히면 이렇게 합친다.

- 누적 가중과 비활성은 가중이 가장 큰 것. 같으면 먼저 적힌 것(UE와 같다).
- root motion의 비율은 **합**이고 1을 넘지 않는다. UE는 가장 큰 것 하나만 쓴다. 한 pose를 반씩 나눠 읽어 다시 섞으면 결과는 그 pose 그대로인데 이동은 반만 나온다.
- 평가할지는 하나라도 참이면 참이다.
- 초기화 부탁은 앞 갱신에 갱신되지 않았을 때만 따른다(5.3절).

## 14.6 진행

재생 노드는 `AnimationClipPlayback`이나 `AnimationBlendPlayback`을 자기 상태에 둔다. 갱신에서는 시간을 옮기지 않고 문맥의 `Play`로 기록만 남긴다. 표를 다 훑은 뒤 인스턴스가 기록을 순서대로 진행한다. AG6은 이 자리에서 그룹을 먼저 묶는다. 게임이 만든 노드도 같은 두 클래스를 쓰면 동기 그룹에 들어간다.

| 클래스 | 갖는 것 | 진행 |
|---|---|---|
| `AnimationClipPlayback` | 클립의 번호, 시간(`double`), 지난 구간 | `MoveClipTime`. 거리는 진행 시간 × 배율 × 클립의 `rateScale` |
| `AnimationBlendPlayback` | 블렌드의 번호, `AnimationBlendPlayer`, 작업 버퍼 | `AnimationBlendPlayer::Advance` |

진행한 뒤 지난 구간에서 이벤트와 root motion을 뽑는다.

- 이벤트는 `ExtractClipEvents` 뒤 `QueueClipEvents`, 블렌드는 `ExtractAnimationBlendEvents` 뒤 `QueueAnimationBlendEvents`다. 거르는 가중은 누적 가중이다. `QueuedClipEvent`에 `fromInactive`를 더해 비활성 가지에서 나왔음을 적는다(UE `FAnimNotifyEventReference::IsActiveContext`).
- root motion은 비율이 0.00001보다 큰 재생만 뽑아 `AccumulateWithBlend`로 더하고, 끝에 `MakeUpToFullWeight`를 한다.
- 표본 노드의 구간은 노드가 정한다(14.8절). 진행 시간과 배율을 쓰지 않는다.

**시작 위치.** 초기화한 뒤 첫 갱신에서 `Start`를 읽어 옮긴다. 클립은 0에서 길이까지, 블렌드는 0에서 1까지로 자른다. `Start`가 0이고 배율이 음수면 끝에서 시작한다. 이 옮김은 지난 구간에 들어가지 않는다. `resetOnRelevant`를 켠 노드는 앞 갱신에 갱신되지 않았으면 스스로 초기화한다.

## 14.7 평가와 버퍼

표를 뒤에서 앞으로 훑으며 평가할 노드만 `evaluate`를 부른다. 입력의 결과는 이미 버퍼에 있다.

| 문맥의 함수 | 하는 일 |
|---|---|
| `Input(index)` | 입력의 결과를 읽는다 |
| `TakeInput(index)` | 입력의 버퍼를 이 노드의 결과로 삼아 고쳐 쓴다 |
| `NewOutput()` | 새 버퍼를 결과로 삼는다. 내용은 정하지 않는다 |
| `Bones()`, `RequiredBones()` | 본과 계산할 본 |
| `Space()`, `InputSpace(index)` | 가산 종류. 움직임 없음끼리의 결과는 로컬로 본다 |
| `ExtractsRootMotion()`, `Scratch()` | 클립 평가에 넘길 것 |

노드마다 `TakeInput`이나 `NewOutput`을 꼭 한 번 부른다. 넘겨받기만 하고 고치지 않으면 복사가 없다. 의미 있는 입력이 하나이고 가중이 1인 섞기가 이렇게 지나간다.

**버퍼의 수명.** 버퍼는 그것을 읽을 노드의 수를 센다. 저장한 pose만 여럿이 읽는다. `TakeInput`은 자기가 마지막으로 읽는 노드면 그대로 가져가고, 아니면 새 버퍼에 복사한다. 노드의 `evaluate`가 돌아오면 그 노드가 읽기로 한 버퍼는 읽었든 아니든 모두 놓는다.

**버퍼의 수.** 프로그램을 연결할 때 구한다. 모든 노드를 평가한다고 치고 표를 뒤에서 앞으로 훑으며, 아직 읽을 노드가 남은 결과의 수에 지금 노드의 결과 하나를 더한 값의 최댓값이다. 한 노드의 결과가 살아 있는 구간은 표의 자리로만 정해지므로, 일부만 평가하면 이보다 적게 쓴다. `UsePose`의 결과도 하나로 센다. 인스턴스를 만들 때 이만큼 잡고, 평가하는 동안에는 pose 버퍼를 할당하지 않는다. 커브 묶음은 지금까지의 최대보다 커질 때만 는다.

끝으로 출력의 회전을 정규화하고, 계산할 본의 칸만 부르는 쪽의 pose에 쓴다. 나머지 칸은 기준 자세로 둔다(`Pose`의 칸 계약). 커브는 부르는 쪽에 쓰고, `PoseCurve`가 읽을 사본을 인스턴스에 남긴다. 평가하지 않은 갱신 뒤에는 옛 사본이 그대로다.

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

입력의 수가 변하는 노드는 `describePins`로 핀을 낸다. 수는 1에서 64까지이고 벗어나면 컴파일 오류다. `AnimationPoseRule`에 `MakeLocalAdditive`와 `MakeMeshAdditive`를 더한다. 섞기와 고르기는 `SameAsInputs`, `LayeredBlend`는 `Pose`다.

**표본.** `advance`가 거짓이면 그 시간으로 바로 옮긴다. 지난 구간이 없으므로 그 자리에 걸친 구간 이벤트만 나고 root motion은 없다. 참이면 지난 시간에서 그 시간까지 지나간 것으로 보고 이벤트와 root motion을 낸다. `loop`면 가까운 쪽으로 돈다(길이의 절반보다 멀면 반대쪽, UE `GetEffectiveDeltaTime`). 초기화한 뒤 첫 갱신은 옮기기만 한다. 블렌드에는 이 일을 하는 `AnimationBlendPlayer::AdvanceTo(data, step, position)`를 더한다. UE의 블렌드 표본은 옮긴 뒤 배율 1로 더 진행한다. 준 위치와 다른 자세가 나오므로 따르지 않는다.

**둘 섞기.** 가중은 0에서 1로 자른다. `A`는 가중이 1(0.00001 이내)이 아닐 때, `B`는 가중이 0.00001보다 클 때 의미가 있다. 하나만 의미가 있으면 그 입력을 가중 1로 갱신하고 그대로 지나간다. `alwaysUpdate`면 의미가 없는 입력도 0.00002로 갱신하되 평가하지 않는다. `resetOnActivate`면 의미가 없다가 생긴 입력을 초기화한다.

**여럿 섞기.** 가중마다 `scale`을 곱하고 `bias`를 더해 0에서 1로 자른다. `normalize`면 먼저 합으로 나눈다. 합에 같은 계산을 한 값이 0.00001 이하면 참조 pose, 가산이면 움직임 없음이다(UE와 같다).

**고르기.** 공통 속성은 `easing`(`BlendEasing`, 기본 `Hermite`), `customCurve`, `updateMode`(`WhenRelevant`, `ResetOnActivate`, `Always`)다. 시간 핀은 입력마다 하나(`Duration0`…, 0.1초)이고, 새로 고른 입력의 것을 쓴다. 0보다 작으면 0으로 본다.

1. 고른 입력이 바뀌면 `시간 × (1 − 새 입력의 지금 가중)` 동안 모든 입력이 지금 가중에서 1이나 0으로 간다. 곡선은 입력마다 자기 구간에 적용한다. 초기화한 뒤 첫 갱신이면 시간이 0이다.
2. 바뀐 갱신에서도 시간을 진행한다. 그 뒤 합이 1이 아니면 나눈다.
3. 의미 있는 입력을 갱신한다. 고른 입력이 아니면 비활성이다. `Always`면 나머지도 0.00002로 갱신하되 평가하지 않는다.

`SelectByInt`는 번호를 범위 안으로 자른다. `SelectByName`은 같은 이름이 없으면 `Default`다. `names`에 빈 이름이나 같은 이름이 있으면 컴파일 오류다. UE의 enum 고르기에 대응한다. 핀의 화면 이름은 그 이름이다.

**본별 섞기.** 속성은 `layers`(층마다 `branches`: `Array<BranchFilter>`, `mask`: Name), `mode`(`Branch`, `Mask`), `meshSpaceRotation`, `rootSpaceRotation`, `meshSpaceScale`(모두 거짓), `curveBlend`(`CurveBlendOption`, 기본 `Override`)다.

- 본의 가중은 `create`에서 `CreateBranchMaskWeights`나 `CreateBlendMaskWeights`로 만들고, 갱신마다 `UpdateDesiredBoneWeights`로 층의 가중을 곱한다. 층은 뒤의 것이 앞의 것을 덮는다. 한 본은 한 층만 받는다.
- 의미 있는 층만 갱신하고 평가한다. 하나도 없으면 바탕이 그대로 지나간다. 바탕은 늘 가중 1로 갱신한다.
- 평가는 `BlendPosesPerBoneFilter`와 `BlendCurvesPerBoneFilter`다. 본에 연결한 커브는 그 본을 가진 층(없으면 바탕)의 것만 남긴다.
- root motion의 비율은 루트 본의 가중이다. 루트 본을 가진 층이 그 가중만큼, 바탕이 나머지를 갖고, 다른 층은 0이다. UE는 층의 가중을 두 번 곱하고 바탕을 줄이지 않아 합이 1을 넘을 수 있다.
- 마스크 이름이 스켈레톤에 없으면 그 층의 가중은 0이고, 연결을 만들 때 경고한다. 스켈레톤에 없는 본도 같다.

**가산.** `ApplyAdditive`의 가중은 14.9절의 입력이 0에서 1로 자른 값이다. UE는 커브로 준 가중만 자르지 않는다. `Additive`는 root motion의 비율 0으로 갱신한다(10장). `MakeAdditive`는 `Pose`에서 `Base`를 뺀 차이다. 두 입력 모두 가중은 그대로, root motion의 비율은 0이다. 커브도 뺀다.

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
| `blendInDuration`, `blendOutDuration`(초), `easing`, `customCurve` | `Bool` | 0.2, 0.2, `Hermite` |

- 핀은 `source`에 따라 `Weight`(Float), `Enabled`(Bool), 없음이다. `describePins`가 낸다.
- 순서는 범위 바꾸기, 곱하고 더하기, 자르기, 부드럽게 따라가기(`FInterpTo`)다. 끝에 늘 0에서 1로 자른다(UE `FInputScaleBiasClampState`).
- 참·거짓은 바뀔 때 지금 값에서 새 목표까지 정한 시간을 처음부터 다시 센다(UE `FAlphaBlend::SetDesiredValue`). 초기화한 뒤 첫 갱신은 바로 목표 값이다.
- 노드가 초기화되면 따라가기와 섞기도 처음으로 돌아간다.

이 속성은 AG1의 노드에 없던 것이지만 버전을 올리지 않는다. AG1의 문서를 만들고 저장하는 편집기가 아직 없다.

## 14.10 값 노드

| 종류 | 핀 | 규칙 |
|---|---|---|
| `Follow`(Float, Vec2, Vec3) | `Target`, `Speed` Float(10) → `Value` | 속성 `constantSpeed`(거짓). 거짓이면 남은 거리에 비례해 다가간다(UE `FInterpTo`, `VInterpTo`). 참이면 1초에 `Speed`만큼 간다(`FInterpConstantTo`). 앞 갱신에 계산하지 않았으면 `Target`에서 시작한다 |
| `PoseCurve` | → `Value` Float | 속성 `name`. 마지막으로 평가한 결과에 그 커브가 없으면 0이다 |

`PoseCurve`의 이름이 비어 있으면 컴파일 오류다. 이미 있는 `Curve`는 커브 에셋을 읽는 노드다. 메뉴에는 `Curve Asset`과 `Animation Curve`로 보인다.

## 14.11 오류와 할당

| 곳 | 실패 |
|---|---|
| 연결, 인스턴스 만들기 | 스켈레톤이 다름 `InvalidArgument`, 할당 실패. 만들던 것은 버린다 |
| 갱신 | 할당 실패만. 일부 재생만 진행했을 수 있다. 다음 갱신은 거기서 이어 간다 |
| 평가 | 할당 실패만. 부르는 쪽의 pose와 커브는 그대로다 |

갱신에서 할당하는 것은 이벤트 목록과 진행 기록이 지금까지의 최대를 넘을 때뿐이다. 진행 기록은 만들 때 pose 노드의 수만큼 잡아 둔다. 한 노드가 둘 이상을 재생하지 않으면 늘지 않는다.

## 14.12 파일

| 모듈 | 더하는 것 |
|---|---|
| `AnimationRuntime` | `EvaluateSharedAnimationClip`, `AnimationBoneCurve`, `AnimationBlendPlayer::AdvanceTo`, `QueuedClipEvent::fromInactive` |
| `AnimationGraph` | `AnimationGraphBinding`, `AnimationGraphInstance`, `AnimationPoseFunctions`, 문맥 셋, `AnimationClipPlayback`, `AnimationBlendPlayback`, `AnimationWeightInput`, 노드 |
| `AnimationGraphTools` | 새 핀 규칙의 진단. 컴파일러는 바뀌지 않는다. 서술에서 핀과 규칙을 읽는다 |

엔진 노드는 종류별 파일로 나눈다: 재생, 표본, 섞기, 고르기, 본별 섞기, 가산.

## 14.13 시험

| 묶음 | 확인하는 것 |
|---|---|
| 재생 | 클립 노드 하나의 그래프가 `EvaluateClipPose`와 bit까지 같다. 블렌드도 같다. 시작 위치, 음수 배율, 반복, 끝에서 멈춤 |
| 표본 | 바로 옮기기, 지나가기, 반복할 때 가까운 쪽, 첫 갱신, 진행 시간이 0일 때 |
| 섞기 | 노드마다 직접 부른 섞기 함수와 같다. 가중 0과 1이 pose를 복사하지 않고 지나간다. 의미 없는 입력은 `update`가 불리지 않는다 |
| 고르기 | 첫 갱신, 섞는 도중에 되돌아가기의 시간, 시간 0, 세 갱신 방식, 번호와 이름의 범위 밖 |
| 본별 | 가지와 마스크, 공간의 세 설정, 연결한 커브, 없는 마스크의 경고 |
| 저장한 pose | 두 곳에서 읽어도 `update`와 `evaluate`가 한 번. 가중은 큰 것, root motion은 합. 두 번째로 읽는 노드가 앞의 결과를 망가뜨리지 않는다 |
| 초기화 | 부탁이 갱신될 때까지 남는다. 저장한 가지는 쓰이고 있으면 초기화되지 않는다. `resetOnRelevant` |
| root motion | 섞기의 합, 본별 섞기의 루트 비율(합이 1), 가산은 0, 반씩 나눠 읽은 저장한 pose는 전부 |
| 이벤트 | 누적 가중으로 거르기, 비활성 표시, 같은 구간 이벤트가 두 번 들어가지 않음 |
| 버퍼 | 무작위 그래프에서 쓴 수가 구한 수를 넘지 않는다. 메시 크기와 상관없이 평가가 pose를 할당하지 않는다 |
| 값 | 따라가기의 다시 시작, 커브 값은 앞 평가의 것, 가중 입력의 순서와 자르기 |
| 할당 실패 | 만들기, 갱신, 평가의 할당 위치마다 실패를 넣는다. 실패한 뒤 다시 하면 된다 |
| 상태의 수명 | `create`가 도중에 실패해도 만든 것만 지운다. 게임 노드의 생성자와 소멸자의 수가 같다 |

## 14.14 구현 순서

1. 재생 자료, 연결, 노드의 함수, 인스턴스, 클립과 블렌드의 재생, 참조 pose, 움직임 없음, 저장한 pose.
2. 섞는 가중의 입력, 둘 섞기, 여럿 섞기, 고르기, 본별 섞기, 가산.
3. 표본, 따라가기, 애니메이션 커브 값.

단계마다 시험을 함께 넣고, 셋이 끝나면 리뷰를 받는다.
