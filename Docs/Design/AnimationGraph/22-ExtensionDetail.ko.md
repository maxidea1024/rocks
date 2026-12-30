# 22. 다른 모듈의 노드

`AnimationGraph`는 IK나 리타깃을 모른다. 그런 노드는 자기 모듈이 `EngineAnimationNodes().Register`로 더한다. 이 장은 그런 노드가 쓰는 자리 셋을 정한다. 처음 쓰는 것은 [IK Rig 노드](../IkRig/05-AssetGame.ko.md)이고, 다음은 [포즈 리타깃 노드](../PoseRetarget/05-AssetGame.ko.md)다.

| 필요한 것 | 자리 |
|---|---|
| 자기 모듈의 에셋을 가리킨다 | `AnimationNodeType::assetFields`(22.1절) |
| 컴포넌트가 준 값을 평가할 때 읽는다 | `AnimationGraphEvaluation::inputs`(22.2절) |
| 엔진 노드와 같은 가중 입력과 LOD 상한을 쓴다 | `<AnimationGraph/Nodes/...>`의 도우미(22.3절) |

## 22.1 에셋 참조

노드의 서술에 에셋을 담는 속성마다 `AnimationNodeAssetField` 하나를 적는다.

```cpp
struct AnimationNodeAssetField {
    // 속성 struct에서 에셋의 id를 담은 AssetId 필드다. 편집기가 고르게 하려면 Edit과 AllowedTypes를 적는다.
    StringView field;
    // 고를 수 있는 에셋의 타입이다. 파생 타입은 받지 않는다.
    TypeId (*assetType)() noexcept = nullptr;
    // 에셋에서 실행 자료를 만든다. 에셋 객체를 쥐지 않는, 바꾸지 않는 자료여야 한다.
    AnimationReadNodeAssetFn read = nullptr;
};
```

- 참조의 종류는 `AnimationReferenceKind::NodeAsset`(4) 하나다. 에셋은 그래프의 `nodeAssets` 배열에 다른 배열과 같은 규칙으로 들어간다(id 순, 겹치지 않음). 엔진 종류의 배열에 있는 에셋이 `nodeAssets`에 또 있는 것은 된다. 커브 노드와 다른 모듈의 노드가 같은 커브를 고른 그래프다. 프로그램에는 번호와 id만 적히므로 형식의 버전은 그대로고, 옛 프로그램도 읽힌다.
- 참조를 모으는 일은 `assetFields`만으로 된다. 노드가 `collectReferences`를 따로 적으면 둘 다 모은다(가중의 사용자 곡선처럼 엔진 종류의 참조).
- 에셋 하나의 실행 자료는 하나다. 그래서 타입이 같은 칸은 노드가 달라도 `read`가 같아야 하고, 다르면 등록이 `InvalidArgument`로 실패한다. 파생 타입을 받지 않는 것도 같은 까닭이다. 받으면 바탕을 고르는 칸과 파생을 고르는 칸 가운데 어느 `read`를 쓸지 정할 수 없다.
- **타입 검사는 세 번 한다.**
  1. 참조 배열을 맞출 때(`SyncAnimationGraphReferences`): 등록한 노드 가운데 그 에셋의 타입을 받는 필드가 하나도 없으면 배열에 넣지 않는다. 컴파일이 `UnresolvedAsset`으로 알린다.
  2. 컴파일할 때: 배열의 에셋 타입을 노드의 필드와 견준다. 다른 노드가 받는 타입의 에셋을 고른 경우가 여기서 걸린다.
  3. 연결할 때: 노드가 `AnimationBindContext::NodeAsset<T>(번호)`로 받는다. 타입이 다르면 `nullptr`이고, 노드는 `InvalidArgument`로 끝낸다. 컴파일한 뒤 에셋이 바뀐 경우다.
- `ReadAnimationGraphData`는 배열의 에셋마다 실제 타입에 맞는 `read`를 등록표에서 찾아 한 번 부르고, 결과를 `AnimationGraphData::nodeAssets`에 같은 순서로 둔다. 맞는 필드가 없으면(모듈이 빠졌음) `NotFound`와 로그다. 스켈레톤은 보지 않는다. 에셋이 뼈대를 가리키면 그 모듈이 `read`나 연결할 때 본다.
- 실행 자료는 `AnimationNodeAsset`을 상속한다. RTTI를 쓰지 않으므로 타입은 `NativeTypeKey`로 가린다.

```cpp
// 이 모듈의 실행 자료. 헤더에 ROCKS_DECLARE_NATIVE_TYPE_KEY, cpp에 DEFINE을 둔다.
class IkRigNodeAsset final : public AnimationNodeAssetOf<IkRigNodeAsset> { ... };

Result<void> Bind(AnimationBindContext& context, const Settings& settings) noexcept {
    const IkRigNodeAsset* rig = context.NodeAsset<IkRigNodeAsset>(settings.rig);
    if (rig == nullptr) { return Result<void>::Failure(ErrorCode::InvalidArgument); }
    ...
}
```

- 편집기의 에셋 고르기는 `assetFields`의 타입으로 거른다. 화면은 AG9의 편집기 단계에서 클립을 고르는 칸과 함께 만든다.

## 22.2 컴포넌트가 주는 값

목표의 위치나 원본 메시의 자세처럼, 파라미터로 줄 수 없는 값이다.

- `AnimationGraphEvaluation::inputs`는 `AnimationNodeInputs`다. 타입 키와 `const` 포인터의 목록이고 많아야 여덟 개다(`MaxInputs`). 할당하지 않는다. 노드는 `context.Options().inputs.Find<T>()`로 자기 타입을 찾는다. 없으면 `nullptr`이다.
- **포인터는 `Evaluate` 한 번 동안만 유효하다.** 노드는 담아 두지 않는다. 다음 평가에 필요한 것은 복사한다.
- 불린 그래프와 레이어, 전이의 양쪽 안에 있는 노드도 같은 값을 받는다. 질의 평가(`isQuery`)도 같은 값을 받는다. 노드가 상태를 바꾸지 않을 뿐이다.
- 값이 없는 것은 오류가 아니다. 노드마다 없을 때의 뜻을 정한다. IK는 노드의 핀만 쓰고, 핀도 없으면 본의 자리다.
- 갱신하는 동안에는 볼 수 없다. 시간에 따라 값을 부드럽게 바꾸는 일은 값을 주는 컴포넌트가 한다.
- 값을 모으는 데 비용이 들므로 쓰는 그래프에서만 모은다. 노드는 서술의 `usesInputs`를 참으로 두고, `AnimationGraphInstance::UsesInputs()`가 불린 그래프와 지금 놓인 레이어까지 합쳐 답한다.

스킨 메시 컴포넌트가 평가하기 전에 소유 Actor의 컴포넌트에서 모은다.

```cpp
ROCKS_INTERFACE(NativeOnly)
class IAnimationInputSource {
public:
    // mesh의 그래프를 평가하기 직전에 부른다. out에 넣은 포인터는 평가가 끝날 때까지 살아 있어야 한다.
    virtual void ProvideAnimationInputs(const SkeletalMeshComponent& mesh,
                                        AnimationNodeInputs& out) noexcept = 0;
    // 준 값이 다른 컴포넌트의 이번 프레임 상태이면 그 컴포넌트를 넣는다. 기본은 아무것도 넣지 않는다.
    virtual void ProvideTickPrerequisites(const SkeletalMeshComponent& mesh,
                                          AnimationTickPrerequisites& out) noexcept;
};
```

- 같은 타입을 두 컴포넌트가 주면 컴포넌트를 더한 순서로 앞의 것을 쓰고, `Add`가 거짓을 돌려준다. 컴포넌트가 한 번 알린다.
- 평가할 때마다 찾으므로 중간에 더하거나 지운 컴포넌트도 바로 듣는다. UE의 IK 노드는 처음 한 번만 찾아, 나중에 더한 컴포넌트를 모른다.
- 메시는 `ProvideTickPrerequisites`로 받은 컴포넌트와 붙은 부모 메시의 Tick을 자기 Tick의 선행으로 건다(`TickEdgeSource::Framework`). 선행은 여덟 개까지다. 넘으면 넘는 것은 기다리지 않고 메시마다 한 번 경고한다. `ProvideTickPrerequisites`는 `ProvideAnimationInputs` 바로 뒤에 부르므로, 컴포넌트는 준 값이 받아들여졌는지 알고 답한다. 다음 평가에서 목록에 없는 것은 푼다. 컴포넌트가 사라져도 따로 풀 것이 없다(AGD93). 처음 넣은 프레임에는 이미 정한 순서대로 돌므로 앞 프레임의 값일 수 있다. pose를 계산하지 않는 동안(화면 밖)에는 목록을 새로 만들지 않으므로 마지막 목록을 그대로 기다린다. 갱신을 건너뛰는 프레임마다 풀면 다시 계산하는 프레임의 순서를 잃기 때문이다. 걸다가 메모리가 모자라면 다음 평가에서 다시 건다.
- 후처리 그래프도 자기 인스턴스의 `UsesInputs()`를 보고 같은 방법으로 받는다. 평가마다 따로 모으므로, 두 그래프가 모두 쓰면 컴포넌트는 한 프레임에 두 번 불린다. 본 자리의 질의도 따로 부른다. 컴포넌트는 그때마다 같은 값을 준다.
- 질의 평가도 `componentToWorld`를 받는다. world 공간의 값을 쓰는 노드가 화면과 같은 자리를 답한다. 붙은 부모와 순간 이동 거리는 상태를 바꾸는 평가에만 있다.
- 다른 본의 값으로 어떤 본을 옮기는 노드(IK, 리타깃)는 서술의 `needsEveryBone`을 참으로 둔다. `EvaluateAnimationBones`는 보통 물은 본과 조상만 계산하지만, 그래프나 후처리 그래프에 그런 노드가 있으면(`AnimationGraphInstance::NeedsEveryBone()`) LOD에서 빠진 본까지 모두 계산한다(AGD92).
- 커브에 따라 자세를 바꾸는 노드는 `readsCurves`를 참으로 둔다. 질의는 보통 커브를 구하지 않지만, 그런 노드가 있으면 두 그래프의 커브와 단일 클립의 커브를 구해 화면과 같은 답을 낸다.
- 부르는 동안 컴포넌트를 더하거나 지우지 않고, 그 메시의 자세를 묻지 않는다.

## 22.3 함께 쓰는 노드 도우미

`AnimationNodeWeight.h`(가중 입력), `AnimationNodeEasing.h`, `AnimationNodeLod.h`(`maxLod`), `AnimationPropertyFields.h`, `AnimationPoseNodeTable.h`(서술을 줄이는 함수)를 `Private/Nodes`에서 `Public/AnimationGraph/Nodes`로 옮긴다. 이름공간 `rocks::animation_nodes`와 내용은 그대로다.

핀의 이름을 만들어 쓰는 노드를 위해 `AnimationNodePinList::JoinText(앞, 뒤)`를 더한다. 두 글자를 이은 글을 목록이 갖고, 목록이 없어질 때까지 유효하다. 지금까지 핀의 글자는 정적 자료나 속성 바이트만 가리킬 수 있어서, `LeftHand.Position`처럼 속성의 이름에서 나온 키를 만들 수 없었다. `Clear`하면 함께 비운다.

다른 모듈의 노드가 읽는 것을 다섯 더한다. 첫 소비자는 [Control Rig 노드](../ControlRig/11-AnimationDetail.ko.md)다.

- `AnimationUpdateContext::WorldSeconds()`: 지금의 월드 시간이다. 갱신에서만 읽는다. 평가에서 쓰려면 노드가 적어 둔다.
- `AnimationBindContext::CurveNames()`: 스켈레톤의 커브 이름이다. 주는 쪽은 `AnimationGraphMesh::curveNames`에 넣는다. 스킨 메시 컴포넌트는 스켈레톤에 적힌 차례로 채운다. 연결하는 동안만 유효하다.
- `AnimationValueSlot::FindName(names)`: 이름 칸의 값을 원문이 있는 `Name`으로 되찾는다. 칸은 번호만 담는다. 이름 풀을 한 번 잠그므로 값이 바뀐 때만 부른다.
- `AnimationGraphEvaluation::shownBones`: 물어볼 때, 화면에 나갈 평가가 계산하는 본이다. `needsEveryBone`인 노드가 있으면 질의는 모든 본을 계산하므로, LOD로 빠진 본까지 읽는 노드는 화면과 다른 답을 한다. 화면과 같은 입력으로 답하려면 이 목록의 본만 읽는다. 비면 `Required()`와 같다.
- `AnimationGraphEvaluation::collision`: World의 충돌을 묻는 상대다(`CollisionQuery`). `nullptr`이면 노드는 닿지 않은 것으로 본다. 스킨 메시 컴포넌트가 두 그래프의 평가와 질의에 자기 Actor를 무시하는 `ActorCollisionQuery`를 준다. 평가하는 동안만 유효하고, 게임 스레드에서만 묻는다. 타입은 [충돌 데이터 2.5절](../CollisionData.ko.md), 규칙은 [Control Rig 17장](../ControlRig/17-WorldNodes.ko.md)에 있다.

## 22.4 시험

- 에셋: 커브 에셋과 스켈레톤을 다른 모듈의 에셋처럼 쓰는 시험용 노드로 저장·컴파일·읽기·연결·쿠킹. 타입이 다른 에셋, 등록하지 않은 타입, 없는 에셋, 고르지 않은 칸, 한 에셋을 두 노드가 쓰는 것(실행 자료 하나), 실행 자료의 타입이 다를 때의 연결, 읽기 실패, 할당 실패, 같은 타입에 다른 `read`를 등록하는 것.
- 값: 없음, 있음, 같은 타입 둘, 상한, 불린 그래프와 레이어 안의 노드, 질의 평가, 쓰지 않는 그래프. 컴포넌트가 주는 쪽(후처리 그래프, 중간에 더하고 지운 컴포넌트, 쓰지 않는 그래프에서는 묻지 않음)은 처음 주는 컴포넌트인 `IkRigComponent`의 시험에서 본다.
- 핀: 이은 글의 키로 저장한 간선과 값이 다시 읽힌다. 목록이 커져도 앞의 글이 살아 있다.

## 22.5 연결할 때의 경고

노드가 고른 에셋이 메시와 맞지 않아도 그래프를 막을 일은 아닐 때가 많다. 예: rig의 목표가 가리키는 본이 이 메시에 없다. 그런 것을 노드의 `Shared::Bind`가 `AnimationBindContext::WarnProblem(problem, name, item)`으로 남긴다.

- 경고의 종류는 `AnimationGraphWarningKind::NodeProblem`이다. `problem`은 정적인 영어 문장, `name`은 걸린 이름(없으면 빈 이름), `item`은 에셋 안의 번호(없으면 `NoItem`)다.
- 스킨 메시 컴포넌트가 그래프를 연결할 때 다른 경고와 함께 로그에 한 번 적는다.
- 재생할 수 없는 것은 경고가 아니라 오류다. `Bind`가 실패를 돌려준다. 예: 고른 에셋의 실행 자료가 다른 타입이다.

## 22.6 노드의 상태를 들여다보기

다른 모듈의 노드가 디버그 표시나 편집기에 자기 상태를 보이는 길이다. 그래프는 상태의 타입을 모른다. `CollectTrace`(20.3절)는 모든 노드에 있는 것만 모으므로, 노드마다 다른 것은 여기로 읽는다.

```cpp
// 노드
PoseRetargetDebugView Describe() const noexcept;      // 있으면 AnimationPoseFunctionsOf가 표에 넣는다

// 읽는 쪽
mesh.ForEachAnimationDebugView<PoseRetargetDebugView>(
    SkeletalMeshGraphRole::Main, [&](const PoseRetargetDebugView& view) noexcept { ... });
```

- 타입으로 고른다. 그 타입을 돌려주는 노드만 부르고, 없으면 한 번도 부르지 않는다. 타입의 키는 `TypeKeyOf`다. 다른 모듈이 읽는 타입에는 `ROCKS_DECLARE_NATIVE_TYPE_KEY`가 있어야 한다.
- 마지막 갱신에 돈 노드만 부른다. 불린 그래프와 지금 끼운 레이어도 본다. 갱신한 적이 없거나 마지막 갱신이 실패했으면 부르지 않는다.
- `AnimationGraphInstance::ForEachDebugView`가 본체이고, 컴포넌트의 함수는 도는 그래프의 것을 부른다. 받는 함수의 타입은 `AnimationDebugVisitor`가 감춘다. 그래서 컴포넌트의 헤더가 그래프의 헤더를 끌어오지 않는다. 후처리 그래프는 역할로 고른다.
- 받은 값과 그 안의 포인터는 부르는 동안만 유효하다. 부르는 동안 그래프를 갱신하거나 평가하지 않는다. 읽지 않으면 비용이 없다(AGD94).
- 상태가 없는 노드에는 `Describe`를 둘 수 없다.

시험: 도는 노드와 돌지 않는 노드, 다른 타입, 불린 그래프와 레이어 안의 노드, 갱신 전, 실패한 갱신, `Reset` 뒤, 후처리 그래프.
