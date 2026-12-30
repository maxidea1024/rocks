# 7. 슬롯 블렌드

## 7.1 슬롯 하나의 결과

```cpp
struct AnimationSlotPlayback {
    const AnimationCompositionData* composition = nullptr;
    const AnimationCompositionBinding* binding = nullptr;   // 메시 하나와의 연결
    uint32 track = 0;                // 이 슬롯을 쓰는 트랙
    float position = 0.0f;           // 타임라인 위치
    bool atSectionEnd = false;       // 위치가 지금 섹션의 끝과 같은지
    float weight = 0.0f;
    AnimationCompositionBlendSteps blendSteps;   // 본별 블렌드를 쓸 때의 블렌드 단계(7.3절)
    AnimationCompositionHandle handle;           // 재생기의 재생. 평가는 쓰지 않는다
};

Result<void> EvaluateAnimationSlot(
    const PoseSkeleton& bones, const RequiredBones& required,
    Span<const AnimationSlotPlayback> playbacks, const AnimationSlotOptions& options,
    Span<const Transform3f> source, const PoseChannels& sourceChannels,
    Span<Transform3f> out, PoseChannels& outChannels, AnimationSlotScratch& scratch) noexcept;
```

`PoseChannels`는 커브와 애니메이션 속성을 묶은 것이다([애니메이션 런타임](../AnimationRuntime/10-Attributes.ko.md) 10장). `options`에는 root motion을 뽑는지와 속성을 섞는 방식의 표가 있다.

`EvaluateAnimationSlot`은 바탕 pose와 그 슬롯을 쓰는 재생들을 받아 새 pose를 낸다. 규칙은 UE와 같다.

1. 그 슬롯을 쓰는 모든 재생의 가중을 더한다. 가산 재생도 넣는다. 합이 1을 넘으면 모든 가중을 합으로 나눈다.
2. 바탕 pose의 가중은 1에서 가산이 아닌 재생의 가중 합을 뺀 값이다. 바탕과 가산이 아닌 재생을 이 가중으로 블렌드한다.
3. 가산 재생을 시작한 순서대로 그 위에 더한다. `playbacks`는 시작한 순서로 준다.
4. 커브도 같은 가중으로 블렌드한다. 한 재생 안에서 컴포지션과 클립에 같은 이름의 커브가 있으면 컴포지션의 값을 쓴다. 컴포지션의 커브는 타임라인 위치에서 읽으므로 짧은 트랙이 끝난 뒤에도 계속 변한다.
5. 클립의 속성은 그 본의 가중으로 블렌드한다. 본별 블렌드를 쓰면 본마다 다르다. 컴포지션 자신에는 속성이 없다.

예를 들어 가산 재생과 가산이 아닌 재생의 가중이 모두 1이면 각각 0.5가 되고 바탕도 0.5가 된다.

가중의 합이 0.00001 이하면 바탕을 그대로 복사한다. 가중이 그 이하인 재생은 합에만 넣고 평가하지 않는다. 가산이 아닌 재생이 모두 그러면 바탕을 복사하고, 바탕의 가중이 그러면 바탕을 읽지 않는다.

**위치에서 클립 시간 찾기.** `FindAnimationCompositionClip(track, position, atSectionEnd)`이 세그먼트, 반복, 클립 시간을 준다. 두 세그먼트나 두 반복이 만나는 시간에는 뒤의 것을 쓰고, `atSectionEnd`면 앞의 것을 쓴다(4.2절). 재생 위치가 float이므로 경계도 float로 바꿔 비교한다. 그러지 않으면 세그먼트가 바뀌는 자리에서 시작하는 섹션의 첫 프레임에 앞 세그먼트의 마지막 pose가 나올 수 있다. 트랙이 끝난 뒤에는 마지막 세그먼트의 끝이다. 세그먼트가 없는 트랙은 그 슬롯을 쓰지 않는 것으로 보고, 가중의 합에도 넣지 않는다. UE와 같다.

`atSectionEnd`는 위치가 지금 섹션의 끝과 같을 때 참이다. 끝에 머물러 있을 때만이 아니다. 경과 시간은 아직 섹션 안인데 float로 바꾼 위치가 섹션 끝이 되는 프레임이 있고, 역재생은 섹션 끝에서 들어간다. 이때 뒤 세그먼트를 쓰면 다음 동작의 첫 pose가 한 프레임 보인다. 역재생으로 섹션의 시작에 멈춘 경우는 거짓이다. 그 자리는 이 섹션에 있는 세그먼트의 시작이기 때문이다.

`atSectionEnd`면 위치보다 허용 오차(4.3절) 안쪽으로 앞서 시작한 것도 아직 시작하지 않은 것으로 본다. 섹션의 끝은 저장된 float이고 세그먼트의 시작은 길이를 double로 더한 값이라, 같은 자리로 만든 둘이 마지막 자리에서 어긋날 수 있다. 그대로 비교하면 섹션의 끝에서 다음 동작의 첫 pose가 나온다.

**root 고정.** `extractRootMotion`이 참이면 `rootMotion.enable`을 켠 클립의 root를 고정한다. `RootMotionMode`가 `None`이 아닐 때 켠다(8.3절).

**버퍼.** 재생마다 필요한 pose와 커브는 `AnimationSlotScratch`에 둔다. 컴포넌트가 하나를 계속 쓰면 프레임마다 할당하지 않는다. `source`와 `out`은 다른 버퍼다. 가지 마스크를 쓰는 레이어(7.2절)는 둘 다 필요하기 때문이다. 필요 본의 평가 목록 밖 칸은 건드리지 않는다.

**유효하지 않은 가산.** 기준 클립이 비어 있는 가산 클립은 pose를 바꾸지 않는다(4.3절). 평가 함수는 매번 알리지 않는다. 재생하는 쪽이 로드가 끝났을 때 `IsValidAdditive`로 보고 한 번 Warning을 낸다.

`BlendPoses`, `AccumulateAdditive`, `EvaluateClipPose`, `EvaluateAdditiveClipPose`를 그대로 쓴다. 새로 만드는 것은 가중 계산과 세그먼트 찾기다.

## 7.2 그래프가 없을 때의 슬롯 레이어

컴포넌트의 `slotLayers`가 슬롯을 어떤 순서로, 어느 본에 덮을지 정한다.

```cpp
struct AnimationSlotLayer {
    Name slot;
    Array<BranchFilter> branches;    // 비어 있으면 온몸
};
```

- `slotLayers`가 비어 있으면 온몸을 덮는 `DefaultSlot` 레이어 하나로 본다. 기본값은 빈 목록이다.
- 상체만 재생하려면 `UpperBody` 레이어를 만들고 `branches`에 척추 본을 넣는다. 기본 레이어도 함께 쓰려면 `DefaultSlot`을 목록에 직접 적는다.
- 바탕은 단일 클립 결과이고, 클립이 없으면 참조 pose다. 첫 레이어는 바탕 위에, 다음 레이어는 앞 레이어의 결과 위에 덮는다.
- 슬롯 하나를 여러 레이어가 써도 된다. 그때는 재생을 레이어마다 평가한다.
- 애니메이션 그래프를 쓰는 컴포넌트는 `slotLayers`를 읽지 않는다. 그래프의 슬롯 노드가 `EvaluateAnimationSlot`을 부른다.

**본 마스크.** `branches`는 UE의 Layered blend per bone 노드(Branch Filter 방식)와 같은 계산이다. 필터를 순서대로 적용해 본마다 가중을 정하고, 앞 결과와 슬롯 결과를 그 가중으로 블렌드한다. 슬롯 결과의 바탕도 앞 결과이므로, 재생의 가중이 0이면 가지 안에서도 아무것도 바뀌지 않는다. 노드의 기본 설정처럼 회전과 scale을 local 공간에서 블렌드하고, 커브는 슬롯의 값이 덮는다. 커브에는 본별 가중을 적용하지 않는다. mesh 공간 회전 같은 다른 설정은 그래프에서 쓴다.

마스크는 메시 스켈레톤의 본 표로 만든다. 본 표는 메시의 로드 사본에 있어 여러 컴포넌트가 나눠 쓴다(EngineRuntime 38.5절). 메시나 `slotLayers`가 바뀌면 다음 평가 때 다시 만들고, 그 밖에는 프레임마다 할당하지 않는다. 스켈레톤에 없는 본은 Warning을 내고 건너뛴다.

**평가하는 때.** 단일 클립과 같은 자리에서 같은 조건으로 평가한다. 단일 클립을 재생하지 않아도 진행 중인 컴포지션이 있으면 평가한다. 마지막 재생이 끝난 프레임에는 바탕만 남는다. 단일 클립도 없으면 참조 pose로 돌아간다. `forceRefPose`가 켜져 있으면 컴포지션도 보이지 않는다. 시간과 이벤트는 그대로 진행한다. 즉시 이벤트의 처리기가 leader pose를 걸면 그 프레임부터 평가하지 않고 leader의 pose를 따른다.

**계산하지 않는 것.** 화면에 보이지 않는 결과는 계산하지 않는다. 결과는 모두 계산했을 때와 같다.

- 온몸 레이어의 재생이 바탕을 모두 덮으면(7.1절의 바탕 가중이 0.00001 이하) 단일 클립의 pose와 커브, 그 앞의 레이어를 평가하지 않는다. UE의 슬롯 노드도 이때 바탕을 평가하지 않는다. 여러 레이어가 그러면 가장 뒤의 것부터 평가한다. 단일 클립의 시간과 이벤트는 그대로 진행한다(9장).
- 가지 레이어는 마스크 가중이 있는 본과 그 조상만 계산한다. 가상 본이면 가리키는 본도 계산한다. mesh 공간 가산과 가상 본이 이 본들의 변환을 읽기 때문이다. UE는 모든 본을 계산한 뒤에 섞는다. 커브는 모두 계산한다.
- `EvaluateAnimationBones`도 같은 규칙으로 건너뛴다.

단일 노드 재생을 끝내면 진행 중인 컴포지션을 참조 pose 위에 바로 다시 평가한다. `noSkeletonUpdate`가 켜져 있거나 컴포넌트를 해제하는 중이면 평가하지 않는다.

**가지 레이어의 커브.** UE 노드처럼 스켈레톤 커브 정보의 `linkedBones`를 쓴다.

- **연결한 커브:** `linkedBones` 중 하나라도 가지 안에 있고 지금 LOD에서 평가하는 본이면 그 커브는 슬롯 결과의 값만 쓴다. 슬롯 결과에 없으면 레이어 결과에도 없다.
- **그 밖의 커브:** 슬롯 결과에 있으면 그 값이 덮고, 없으면 앞 결과의 값이 남는다. 재생하는 클립에 그 커브가 없으면, 블렌드하는 동안에는 앞 결과의 값이 가중만큼 줄고 가중이 1이 되면 원래 값으로 돌아온다. UE와 같은 동작이다. 값이 튀지 않게 하려면 가지에 속한 커브를 스켈레톤에서 본에 연결한다.

**커브의 쓰임.** 컴포지션까지 합친 커브가 morph target을 움직이고, `propagateCurvesToFollowers`로 따르는 컴포넌트에 전해진다. `allowAnimCurveEvaluation`을 끄면 커브를 쓰지 않는다.

**알림.** 다음은 에셋마다 한 번 Warning을 낸다. 레이어가 없는 슬롯은 에셋과 슬롯마다 한 번이다. `slotLayers`를 바꾸거나 에셋을 다시 읽으면 다시 본다.

- 재생한 컴포지션의 슬롯이 어느 레이어에도 없다. 시간, 이벤트, 통지는 정상으로 진행하고 pose만 바뀌지 않는다.
- 가산 클립의 기준 클립이 비어 있다(7.1절). 이것은 메시와 연결할 때마다 한 번이다.

**오류.** `SetSlotLayers`는 슬롯이나 본의 이름이 비어 있으면 `InvalidArgument`다. 평가하다 할당에 실패하면 Warning을 내고, 끝난 레이어까지의 결과를 그 프레임의 pose로 쓴다. 바탕을 건너뛴 프레임이면 바탕만 계산해 쓴다.

`BranchFilter`는 저장하는 값이므로 `Animation` 모듈에 두고 리플렉션 타입으로 만든다. 그래프의 노드도 같은 타입을 쓴다.

## 7.3 본별 블렌드

몸통은 천천히, 팔은 빨리 새 동작으로 넘어가게 한다. UE의 Blend Profile이다. 스켈레톤이 이름 있는 프로필을 갖고, 컴포지션의 블렌드가 그 이름을 고른다.

```cpp
enum class BoneBlendProfileMode : uint8 { TimeFactor = 0, WeightFactor = 1, BlendMask = 2 };

struct BoneBlendScale { Name boneName; float scale = 1.0f; };

struct BoneBlendProfile {
    Name name;
    BoneBlendProfileMode mode = BoneBlendProfileMode::WeightFactor;
    Array<BoneBlendScale> bones;     // 적지 않은 본은 1이다(BlendMask면 0). 자식에게 물려주지 않는다
};
```

`Skeleton::blendProfiles`에 둔다. 이름은 비어 있지 않고 대소문자를 가리지 않고 겹치지 않는다. 한 프로필 안에서 본이 겹치지 않고 `scale`은 유한하며 0 이상이다. 본 이름은 가상 본이어도 된다. 스켈레톤이나 메시에 없는 본은 쓸 때 건너뛴다. 메시와 스켈레톤을 연결할 때(`BuildPoseSkeleton`) 프로필마다 본 번호 순서의 `scale` 배열을 한 번 만들고, 같은 메시를 쓰는 컴포넌트가 함께 쓴다. `BlendMask`는 본마다의 세기를 적는 방식이다. 애니메이션 블렌드의 본별 속도([AnimationBlend](../AnimationBlend/05-Smoothing.ko.md) 5.2절)가 쓰고, 뒤에 그래프의 레이어 노드도 쓴다. 컴포지션의 블렌드는 이 방식을 고를 수 없다. 에셋의 검증이 거부하고, 재생 설정으로 주면 메시에 없는 프로필과 같이 다룬다. 그래서 `scale` 배열도 만들지 않는다.

**본의 가중.** 블렌드 하나가 가중 b로 간다고 하자. t는 지난 시간의 비율(0~1), ease는 블렌드 곡선, w는 프로필이 없을 때의 가중, v는 이 블렌드를 시작하는 순간 그 본의 가중이다(UE `UBlendProfile::CalculateBoneWeight`).

| 방식 | 본의 가중 |
|---|---|
| `TimeFactor` | 블렌드 시간에 `scale`을 곱한 것처럼 앞서간다. 0.5면 절반의 시간에 끝나고 0이면 바로 끝난다. v에서 b로 `ease(t ÷ scale)`만큼 간다. 1보다 큰 `scale`은 1로 본다 |
| `WeightFactor` | w × `scale` |

0.00001보다 작은 값은 0.00001로 올린다. 나눌 때 합이 0이 되지 않게 하려는 것이다. 어느 단계에서도 앞서가지 않은 본(프로필이 없거나 `TimeFactor`의 `scale`이 1 이상)은 w를 그대로 쓴다.

**이어지는 블렌드.** 블렌드를 도중에 바꾸면 본마다 와 있는 곳이 다르다. 그래서 재생기는 끝나지 않은 앞 블렌드들을 단계로 기억하고, 본마다 첫 단계부터 차례로 계산해 v를 구한다.

```cpp
struct AnimationCompositionBlendStep {
    Name boneProfile;                // 비어 있으면 v에서 to로 ease(alpha)만큼 간다
    float from = 0.0f, to = 1.0f;    // 재생 가중
    float alpha = 1.0f;              // 이 단계에서 지난 시간의 비율
    BlendEasing easing = BlendEasing::Hermite;
    const TangentCurve* customCurve = nullptr;   // 재생이 소유한다
};
using AnimationCompositionBlendSteps = InlineArray<AnimationCompositionBlendStep, 5>;   // 마지막이 지금 블렌드
```

- 첫 단계의 v는 그 단계의 `from`이다. 다음 단계의 v는 앞 단계를 `alpha`까지 진행한 값이다. `WeightFactor`인 단계는 v를 쓰지 않는다.
- 끝난 블렌드 뒤에 시작한 블렌드는 앞 단계가 없다. 프로필을 쓰는 단계가 없으면 단계도 기억하지 않는다.
- 앞 단계는 넷까지 기억하고 넘치면 가장 오래된 것부터 버린다. 그러려면 끝나지 않은 블렌드를 다섯 번 이어서 바꿔야 한다.
- 이어받은 재생(6.1절)에는 앞 단계가 없다. 도중에 바뀐 블렌드를 이어받으면 그 블렌드가 끝날 때까지 본의 가중이 원래 재생과 크게 다를 수 있다. 재생의 가중은 같다.

UE는 앞 블렌드의 시간 비율만 기억하고 지금 블렌드의 곡선과 프로필로 v를 다시 구한다. 곡선이나 프로필이 바뀌거나 도중에 다시 끊으면 본의 가중이 한 프레임에 튄다. 블렌드 인 도중에 같은 곡선과 프로필로 정지할 때와, 끝난 뒤에 정지할 때는 결과가 같다.

**슬롯의 결과.** 그 슬롯을 쓰는 재생 가운데 하나라도 프로필을 쓰고 있으면 본마다 따로 블렌드한다(UE `SlotEvaluatePoseWithBlendProfiles`). 7.1절과 다른 점은 다음과 같다.

- 바탕을 쓸지는 7.1절의 바탕 가중으로 정한다. 0.00001 이하면 바탕을 쓰지 않는다. 그래서 바탕을 평가하지 않는 규칙(7.2절)은 그대로다.
- 본마다 가산이 아닌 재생의 가중을 더한다. 바탕을 쓰면 합이 1을 넘을 때만, 쓰지 않으면 늘 합으로 나눈다. 바탕의 가중은 1에서 그 합을 뺀 값이다.
- 같은 그룹의 재생을 끊지 않고 함께 재생하면, 재생 가중의 합이 1에 닿아 바탕을 쓰지 않게 되는 순간 본의 합이 아직 1보다 작을 수 있다. 그 본은 그때 한 번에 바뀐다. UE와 같다.
- 가산 재생의 가중은 나누지 않는다. 가산이 아닌 재생의 합에도 넣지 않는다.
- 프로필을 쓰는 재생은 가중이 0.00001 이하여도 평가한다. `TimeFactor`에서 `scale`이 0인 본은 블렌드를 시작하는 순간에 이미 1이기 때문이다. 다만 7.1절의 가중 합이 0.00001 이하면 바탕을 그대로 복사한다.
- 커브에는 본이 없으므로 프로필을 적용하지 않는다. 가산이 아닌 재생의 가중만 더해 1을 넘을 때 나눈다. 바탕의 가중은 1에서 그 합을 뺀 값이다. 가산 재생은 나누지 않은 가중으로 더한다.

root motion과 이벤트의 가중에는 프로필을 적용하지 않는다. UE와 같다. 가산 재생이 함께 있고 가중의 합이 1을 넘으면 프로필을 쓰기 시작하거나 끝낼 때 모든 재생과 바탕의 가중이 한 번에 바뀐다. 7.1절은 가산까지 넣은 합으로 나누고 여기서는 넣지 않기 때문이다. 본은 UE와 같다. 커브는 9장을 본다.

**프로필을 쓰는 동안.** 블렌드의 남은 시간이 0.0001초보다 짧아지면 그 블렌드의 프로필을 쓰지 않는다(UE `FAnimMontageInstance::UpdateWeight`). 그래서 `WeightFactor`로 낮추거나 높인 본은 블렌드가 끝나는 순간 w로 바뀐다. 끊김 없이 넘어가려면 `TimeFactor`를 쓴다. 블렌드 시간이 0이면 프로필은 아무 일도 하지 않는다. 정지하거나 블렌드 아웃을 시작하면 그 블렌드의 프로필로 바꾼다. 다른 재생이 끊으면 가중처럼 새 재생의 블렌드 인에 있는 프로필을 쓴다(6.3절). 이미 내려가는 재생을 다시 끊을 때는 프로필을 바꾸지 않는다(6.4절). `WeightFactor`는 블렌드를 시작하는 순간에도 w에 `scale`을 곱한 값으로 바로 바뀐다. UE와 같다.

**없는 프로필.** 에셋의 `boneProfile`은 검증이 본다(4.3절). 재생이나 정지에 준 이름이 스켈레톤에 없으면 `InvalidArgument`이고 아무것도 바꾸지 않는다. 메시를 기다리는 재생은 시작할 때 보고, 없으면 `NotStarted`(`InvalidOptions`)다.

## 7.4 관성 블렌드

보통의 블렌드는 두 동작을 함께 평가해 섞는다. 관성 블렌드는 새 동작으로 바로 바꾸고, 바꾸는 순간의 자세 차이와 속도를 짧은 시간에 0으로 줄인다. 앞 동작을 더 평가하지 않으므로 싸고, 움직이던 방향이 이어진다. UE의 `EMontageBlendMode::Inertialization`과 그것을 처리하는 Inertialization 노드다.

- 블렌드의 `mode`가 `Inertial`이면 재생의 가중은 바로 1(정지면 0)이 되고, 컴포넌트에 블렌드 시간만큼의 관성 블렌드를 요청한다. 정지면 재생은 그 프레임에 끝난다. 상태의 `blendTime`은 0이다.
- 스스로 블렌드 아웃할 때는 5.3절의 시작 시각에 재생이 끝나고, 5.3절의 걸리는 시간을 요청한다. 그 뒤에 놓인 이벤트는 나지 않는다. UE는 같은 프레임에 지난 이벤트까지 낸다(9장).
- 슬롯 그룹마다 마지막 요청만 남긴다. 그룹이 다르면 본마다 짧은 시간을 쓴다. UE와 같다.
- 이미 내려가는 재생을 다시 끊을 때는 `mode`를 보지 않는다. 새 시간이 남은 시간보다 짧으면 그 시간으로 줄여 계속 내려간다(6.4절).
- UE는 그래프 끝에 둔 노드가 요청을 처리한다. 그래프가 없는 컴포넌트에서는 모든 슬롯 레이어를 덮은 뒤의 pose에 적용한다. 물리 블렌드보다 앞이다.
- 재생의 슬롯이 레이어에 있는지는 보지 않는다. 레이어가 없는 재생은 새 자세 차이를 만들지 않지만, 진행 중이던 다른 관성 블렌드는 새 시간으로 다시 시작한다(9장). 그런 재생에는 Warning이 나온다(7.2절).
- 이어받은 재생(`resume`)은 `mode`를 보지 않고 받은 시간대로 블렌드한다. 시작한 순간의 자세 차이를 모르기 때문이다. 관성 블렌드로 시작한 재생은 상태의 `blendTime`이 0이므로 가중도 그대로 맞는다.
- 컴포지션의 root motion에는 적용하지 않는다. 가중이 바로 바뀌므로 움직임도 바로 새 재생의 것이 된다. UE의 AnimMontage와 같다.
- `easing`과 `customCurve`는 쓰지 않는다. UE의 노드도 읽지 않는다.
- 프로필이 있으면 본마다 시간이 다르다. `TimeFactor`는 시간에 `scale`을 곱하고 `WeightFactor`는 나눈다(0은 건너뛴다).

**계산.** `AnimationRuntime`의 `PoseInertializer`가 한다. 그래프의 노드도 같은 타입을 쓴다. 컴포넌트의 것은 비공개 클래스 `SkeletalMeshInertialPose`에 있고, 컴포지션과 그래프가 함께 쓴다(AnimationGraph 15.8절).

```cpp
class PoseInertializer {
public:
    // 다음 Apply에서 시작할 요청이다. 한 프레임에 여럿이면 본마다 가장 짧은 시간을 쓴다. 프로필마다
    // 가장 짧은 요청 하나만 남긴다.
    Result<void> Request(float duration, Name boneProfile) noexcept;
    void AddTime(float seconds) noexcept;
    // 기록이 없을 때 지금 보이는 pose를 첫 기록으로 넣는다.
    Result<void> Seed(const PoseInertializerFrame& frame, Span<const Transform3f> local,
                      const CurveSet& curves) noexcept;
    Result<void> Apply(const PoseInertializerFrame& frame, Span<Transform3f> local,
                       CurveSet& curves) noexcept;
    bool IsActive() const noexcept;      // 진행 중이거나 요청이 있으면 참
    bool HasHistory() const noexcept;
    void Reset() noexcept;
    void ForgetHistory() noexcept;       // 진행 중인 것과 기록만 지우고 요청은 남긴다
};
```

1. 앞의 두 프레임에 낸 pose와 커브, 컴포넌트의 변환, 프레임 시간을 기억한다.
2. 요청이 있으면 본마다 앞 프레임의 pose와 새 pose의 차이를 구한다. 이동과 scale은 방향과 크기, 회전은 축과 각이다. 앞의 두 프레임으로 그 크기가 변하던 속도를 구한다. 앞 프레임이 하나뿐이면 속도는 0이고, 하나도 없으면 요청을 버린다.
3. 차이는 5차 다항식으로 0이 된다. 시작의 크기와 속도를 지키고, 끝에서 속도와 가속도가 0이며, 0을 지나치지 않는다. 멀어지던 속도는 0으로 본다(UE `CalcInertialFloat`의 식 그대로다).
4. 커브도 같은 식으로 줄인다. 한쪽에만 있는 커브는 없는 쪽을 0으로 본다. 속도는 앞의 두 프레임의 값으로 구한다. UE의 식은 새 pose의 커브 값이 섞여 속도가 틀리므로 따르지 않는다(9장).
5. 진행 중에 다시 요청하면 지금 보이는 pose에서 다시 시작한다. 연달아 끊기면 남아 있던 시간을 새 요청에서 뺀다. 그러지 않으면 목표가 계속 바뀌어 자세가 무너진다.
6. root 본의 월드 위치가 텔레포트 거리(`GetTeleportDistanceThreshold`)보다 멀리 옮겨졌으면 그 프레임의 요청을 버리고, 속도도 쓰지 않는다.
7. 붙은 Actor가 바뀌었으면 root 본의 차이를 월드 공간에서 구한다. 붙어 있지 않고 컴포넌트가 두 프레임 안에 크게 돌았으면(반각의 코사인 0.999 미만) root의 회전만 월드 공간에서 구한다.

**평가하는 때.** 진행 중이면 재생이 없어도 pose를 평가한다. 참조 pose로 돌아가는 중에도 그렇다. 시간이 흐르지 않은 평가(Tick 밖에서 다시 평가할 때)는 가장 최근 기록만 바꾼다. 그러지 않으면 같은 자세가 두 번 기록되어 속도를 잃는다. 그때 자세가 달라졌으면(단일 클립을 바꿨을 때 등) 순간 이동이므로 속도를 0으로 본다. LOD가 바뀌어 새로 나타난 본에는 적용하지 않는다. 메시가 바뀌거나 leader pose를 걸고 떼면 지운다. 뗀 뒤에는 참조 pose에서 시작한다. 아직 시작하지 않은 요청은 leader를 따르는 동안에도 남는다. 그동안 재생의 시간이 흐르지 않으므로 뗀 뒤에 관성 블렌드로 이어진다. pose를 계산하지 않는 컴포넌트에는 기록이 없으므로 적용하지 않고, `EvaluateAnimationBones`도 관성 블렌드를 더하지 않은 목표 자세를 준다.

**비용.** pose를 기록하는 것은 관성 블렌드를 쓰는 재생이나 미리 로드가 있었던 컴포넌트뿐이다. 이미 로드된 에셋을 처음 재생할 때는 컴포넌트가 갖고 있는 마지막 pose 하나로 시작하므로 속도는 0이다. 진행 중에는 본마다 다항식 셋을 계산하고, 프레임마다 할당하지 않는다.
