# 10. AR7 — 애니메이션 속성

클립에 든, 본마다 이름이 있는 값이다. 커브는 이름과 실수 하나지만 속성은 본에 딸리고 정수, 벡터, 회전, 변환, 글도 된다. UE의 animation attribute에 해당한다.

예: 검을 휘두르는 클립에 손 본의 `GripTarget`(변환)과 `ComboStep`(정수)이 있다. 두 클립을 섞으면 `GripTarget`도 섞이고, rig는 섞인 값을 읽어 왼손을 칼자루에 붙인다. 게임은 컴포넌트에서 `ComboStep`을 읽는다.

독립 설계, 반례, 사실 확인의 셋으로 교차 검증하고 반영했다.

## 10.1 값과 묶음

| 타입 | 기본값 | 키 사이 | 섞기 |
|---|---|---|---|
| `Float` | 0 | 선형 | 됨 |
| `Int` | 0 | 앞 키 | 됨. 끝에 한 번 반올림 |
| `Vector` | 0 | 선형 | 됨. 정규화하지 않음 |
| `Quaternion` | 단위 | 가까운 쪽 nlerp | 됨 |
| `Transform` | 단위 | 이동과 크기는 선형, 회전은 nlerp | 됨 |
| `Text` | 빈 글 | 앞 키 | 안 됨 |

- 속성 하나는 (본, 이름, 타입)으로 가린다. 같은 본에 이름이 같아도 타입이 다르면 다른 속성이다.
- 수는 pose처럼 `float`이고 정수는 `int32`다.
- 글은 공유하는 문자열(`SharedPtr<const String>`)이다. 복사할 때 할당하지 않고, 클립을 내려도 보이는 pose의 글이 남는다. 그래서 글은 클립보다 오래 살고 어느 스레드에서나 쓸 수 있는 할당기로 만든다. `Name`으로 두지 않는다. 대소문자만 다른 글이 같아지고, 빈 글과 `None`을 가리지 못하고, 프레임마다 다른 글이 든 클립 몇십 개가 이름 풀을 채운다.
- 사용자가 만든 struct는 받지 않는다. 가져올 때 이름을 들어 경고한다.

`AnimationAttributeSet`은 (본, 이름, 타입) 순으로 정렬한 배열이고 겹치지 않는다. 본은 메시의 본 번호다. 이름의 순서는 실행 중의 순서라 저장하지 않는다. 섞은 결과는 이 순서에 기대지 않는다. 섞는 규칙은 `AnimationAttributeAccumulator` 한 곳에 있고 두 pose의 섞기와 여러 pose의 섞기가 함께 쓴다. 보간은 가중을 거르지 않는 선형이다.

**커브와 함께 나른다.** `CurveSet&`를 받는 곳은 속성도 날라야 한다. 인자를 하나 더 두면 보관, 맞바꾸기, 비우기에서 빠뜨린다. 둘을 묶은 타입으로 바꾼다.

```cpp
// pose와 함께 나르는 값이다.
class PoseChannels {
public:
    // 둘 다 비운다. 커브만 끄는 곳은 curves.Clear()를 부른다.
    void Clear() noexcept;
    // 실패하면 내용은 그대로다.
    Result<void> TryAssign(const PoseChannels& other) noexcept;

    CurveSet curves;
    AnimationAttributeSet attributes;
};
```

`Curves()`처럼 커브만 내주던 접근자는 없앤다. 남겨 두면 고치지 않은 곳이 그대로 컴파일된다. 속성이 없는 캐릭터의 비용은 크기 0을 견주는 것뿐이다.

## 10.2 클립

키는 시각과 함께 둔다. 본 트랙과 달리 프레임마다 있지 않다.

```cpp
ROCKS_STRUCT()
struct ClipAttributeTrack {
    ROCKS_PROPERTY() Name bone;
    ROCKS_PROPERTY() Name name;
    ROCKS_PROPERTY() AnimationAttributeType type;
    // 초다. 엄격히 커진다.
    ROCKS_PROPERTY() Array<float> times;
    // 키마다 Float 1개, Vector 3개, Quaternion 4개, Transform 10개(이동, 회전, 크기)다.
    ROCKS_PROPERTY() Array<float> numbers;
    ROCKS_PROPERTY() Array<int32> integers;
    ROCKS_PROPERTY() Array<String> texts;
};
```

- 원본(`ClipSourceData::attributes`)과 쿠킹한 것(`ClipPlaybackData::attributes`)에 둔다. 두 곳이 같은 구조체를 쓴다. 쿠킹한 것도 본을 이름으로 두고, 메시에 묶을 때(`BuildClipBinding`) 메시의 본 번호를 찾는다. 스켈레톤에 번호가 없는 가상 본도 같은 길로 다루기 위해서다. 본 트랙의 bulk에는 넣지 않는다. 그 bulk는 끝까지 본 트랙으로 읽는다.
- 스켈레톤에 없는 본의 속성은 본 트랙처럼 원본에 남기고 쿠킹에서 빼며 `UnknownBoneTrack` 경고를 낸다. 가상 본의 속성은 쓴다.
- 순서는 규칙이 아니다. 가져온 것은 본 이름, 속성 이름, 타입 순으로 둔다(AR7e). 메시에 묶은 것은 (메시 본, 이름, 타입) 순으로 정렬해 두므로 평가는 정렬하지 않는다.
- **끝의 키.** 길이는 `double`이고 키의 시각은 `float`이다. 10프레임, 30fps면 끝 키가 길이보다 조금 크다. 검증은 `float(길이)`와 견주고, 평가는 시각을 `float`로 바꾼 뒤 키를 찾는다.
- 검증: 이름과 본이 None이 아님, 중복 없음, 키 하나 이상, 시각이 유한하고 `[0, float(길이)]` 안이고 엄격히 커짐, 값의 수가 키의 수와 맞고 다른 배열은 빔, 수가 유한, 회전이 정규화됨, 속성 수가 1024 이하, 키 수가 `ClipMaxFrames + 1` 이하, 글 하나가 4096 byte 이하.
- 쿠킹은 키를 그대로 옮긴다. 이어지는 같은 값의 가운데 키만 빼고, 모두 같으면 하나만 남긴다. 표본 비율을 바꿔도 키의 시각은 그대로다.
- 다시 가져오면 속성을 모두 새것으로 바꾼다. 커브와 달리 편집기에서 만든 것이 없다. 클립을 리타깃하면 속성은 그대로 옮긴다.
- 불러온 데이터도 같은 규칙으로 보고, 어기면 `CorruptPackage`다.
- 저장 형식이 바뀌므로 클립을 다시 쿠킹한다.

**평가.** 첫 키 앞은 첫 키, 끝 키 뒤는 끝 키다. 클립의 `Step`은 따르지 않는다. UE와 같다. 평가할 본(`RequiredBones::Evaluate`)에 없거나 메시에 없는 본의 속성은 뺀다. LOD에서 본이 빠지면 속성도 없으므로, 늘 필요한 값은 뿌리 본에 둔다.

**가산 클립.** 클립에 있는 속성만 본다. 기준 클립에 같은 속성이 있으면 차이고, 없거나 기준이 기준 자세면 값 그대로다. 기준에만 있는 것은 생기지 않는다. 나오는 속성의 목록은 UE가 구운 결과와 같다.

## 10.3 섞기

**여러 pose.** 속성마다 그 본의 가중 w를 쓴다. 가중이 1e-5 이하인 pose는 섞지 않는 것으로 보고 가중의 합에도 넣지 않는다. 가진 pose가 하나도 없으면 결과에도 없다.

- `Blend`(기본): Σ 값 · w + 기본값 · (없는 pose들의 w의 합). 회전은 가까운 쪽으로 더하고 끝에 정규화한다. 기본값은 맨 뒤에 더한다. 정수는 `double`로 더해 끝에 한 번 반올림하고 `int32`의 범위로 자른다. 가중의 합이 1과 1e-5 안에서 다르면 정수는 그 합으로 나눈다. `float` 가중의 오차 때문에 같은 큰 정수를 섞은 값이 달라지지 않게 한다.
- `Override`와 `Text`: w가 가장 큰 pose의 값이다. 같으면 앞의 것이다. 하나만 가지면 그 값이다.

두 pose도 가중 (1 − alpha, alpha)로 이 규칙을 쓴다. 상태 전이가 여기에 든다. 셋을 섞을 때는 둘씩 거푸 하지 않고 한 번에 한다. 블렌드 스페이스처럼 표본을 하나씩 더하는 곳을 위해 속성마다 가중의 합과 가장 큰 가중을 갖는 `AnimationAttributeBlender` 하나를 두고, 위의 모두가 이것을 쓴다.

**차이.** 크기의 차이는 비율 그대로 둔다(변화 없음 = 1). pose의 차이는 비율 − 1이지만, 속성은 기본값이 곧 "변화 없음"이 되어야 한다. 그래야 차이가 아닌 값과 없는 값이 섞여도 크기가 두 배나 0이 되지 않는다.

| 연산 | 수 | `Text` |
|---|---|---|
| 차이 만들기 | 없는 쪽을 기본값으로 보고 값 − 기준. 회전은 값 · 기준⁻¹ | 값이 있으면 그 값 |
| 차이 더하기(w) | 없는 쪽을 기본값으로 보고 값 + 차이 · w. 크기는 값 · lerp(1, 차이, w), 회전은 nlerp(단위, 차이, w) · 값 | 값이 없거나 w > 0.5면 차이 쪽 |

`Make Additive` 노드는 기준에만 있는 속성도 기본값 − 기준으로 만든다. 그래야 기준에 더했을 때 처음으로 돌아온다. 기준에만 있던 수는 기본값으로, 글은 기준의 글로 남는다. 기준의 크기가 0인 축과 `int32`의 범위를 넘는 차이는 돌아오지 않는다. 가산 클립(10.2절)만 클립에 있는 속성을 본다.

**건너뛴 프레임의 보간.** 수는 보간하고 `Int`와 `Text`는 alpha > 0.5에서 바뀐다. 한쪽에만 있으면 없는 쪽을 기본값으로 본다. 다만 `Text`는 목표에 없으면 alpha > 0.5에서 지우고, 목표에만 있으면 그때까지 만들지 않는다. 따라잡으면 목표와 같은 묶음이 된다.

**방식을 정하는 곳.** 프로젝트 설정에 기본 방식과 이름별 방식을 둔다. UE와 같다. 속성이 묶음에 들어올 때(클립의 평가, rig, 게임이 준 pose) 표에서 찾아 값에 적는다. 프레임마다 다시 찾으므로 설정을 바꾸면 다음 평가부터 따른다. 방식은 여러 pose를 섞을 때만 쓴다. 번호로 쓰는 정수(`ComboStep`)는 이름별로 `Override`를 적는다.

```json5
// Engine.json5
{ "AnimationAttributes": { "defaultBlendMode": "Blend",
                           "blendModes": [{ "name": "ComboStep", "mode": "Override" }] } }
```

- 이름이 비었거나 겹치면(대소문자는 가리지 않는다) 그 설정 층을 쓰지 않고 경고한다.
- `AnimationRuntime`은 설정을 모른다. 표(`AnimationAttributeBlendModeTable`)를 인자로 받고, 없으면 모두 `Blend`다. 슬롯은 `AnimationSlotOptions::attributeModes`, 그래프는 `AnimationGraphEvaluation::attributeModes`로 받는다.
- 설정의 이름은 글이고 표의 이름은 메시와 클립을 읽은 이름 풀에 있다. `SkeletalMeshComponent`가 바꿔 두고 설정이나 풀이 바뀌었을 때만 다시 만든다. 설정이 기본값이면 표를 만들지 않는다. 설정의 자리는 컴포넌트가 처음 쓸 때 한 번 찾는다.
- 이름 `None`은 빈 이름이다. 게임이 준 pose(`GivePose`)의 속성에 적힌 방식은 쓰지 않고 설정의 것으로 바꾼다.

## 10.4 지나는 곳

| 곳 | 속성 |
|---|---|
| 단일 클립, 블렌드 스페이스, 층 섞기, 섞는 노드 | 10.3절 |
| 슬롯, 상태 전이 | 10.3절. 본별 가중이 있으면 그것을 쓴다 |
| 가지만 덮는 슬롯 레이어 | 줄인 본 목록 밖의 본은 바탕의 속성을 그대로 둔다. 가중 배열의 그 칸에는 앞 프레임의 값이 남아 있으므로 읽지 않는다 |
| 가산 노드, 편집기의 가산 미리 보기 | 차이 더하기 |
| 관성 블렌드 | 새 동작의 값을 그대로 낸다 |
| 저장한 pose, 입력 pose, 후처리의 입력, 버퍼의 재사용 | 묶음째 옮기고 묶음째 비운다 |
| 갱신을 건너뛴 프레임 | 건너뛴 프레임의 보간 |
| 자세를 묻는 것 | 화면과 같은 속성을 준다 |
| 게임이 준 pose(`GivePose`) | 준 것. 주지 않으면 없다. `ControlRigComponent`가 준 자세에도 없다 |
| 다른 메시의 pose 복사 | 노드를 만들 때 정한다(10.5절) |
| 리타깃 노드 | 대상의 입력에서 온 것만 남는다 |
| Control Rig 노드 | 입력의 것이 그대로 지나간다. rig가 속성을 읽고 쓰게 되면(10.7절) 기억한 답(`ControlRigAnswer`)의 입력 비교와 출력에도 넣는다 |
| IK Rig 노드 | 입력의 것이 그대로 지나간다. 참조 자세에서 시작하게 했으면 입력을 받지 않으므로 없다 |
| 물리 섞기 | 바꾸지 않는다 |
| 컴포지션의 자체 커브 | 속성은 없다 |

`allowAnimCurveEvaluation`과 `evaluatesCurves`는 커브만 끈다. 이 조건으로 일찍 돌아오는 곳은 속성을 먼저 옮긴다.

| 비우는 곳 | 비우는 것 |
|---|---|
| `AnimationPoseBufferPool`, `AnimationGraphEvaluation`, `SkeletalMeshSingleNode`, 참조 자세로 돌아갈 때 | 둘 다 |
| 커브의 평가를 끈 `SkeletalMeshClipPlayback`, `SkeletalMeshBoneQuery`, `SlotAnimationNode` | 커브만 |

메시가 바뀌면 보관한 묶음의 속성을 버린다. 본 번호가 옛것이다. LOD가 바뀌면 빠진 본의 속성을 버린다. 슬롯이 바탕을 완전히 가려 바탕을 평가하지 않은 프레임에는 바탕의 속성을 비운다. 그러지 않으면 앞 LOD의 것이 남는다.

`GivePose`가 받은 속성의 본 번호가 메시의 본 수 이상이면 `InvalidArgument`다.

거울은 아직 없다. 만들 때 UE처럼 짝인 본의 값을 맞바꾼다.

## 10.5 읽기

`SkeletalMeshComponent`의 함수 하나로 읽는다. 후처리까지 끝난, 화면에 보이는 pose의 속성이다.

```cpp
// 없으면 nullptr이다. Tick, 재생의 시작과 정지, 등록 해제, 메시의 변경 뒤에는 무효다.
const AnimationAttributeValue*
FindAnimationAttribute(Name bone, Name attribute, AnimationAttributeType type,
                       AnimationAttributeLookup lookup = AnimationAttributeLookup::BoneOnly) const noexcept;

if (const auto* step = mesh.FindAnimationAttribute(hand, comboStep, AnimationAttributeType::Int)) {
    PlayCombo(step->Get<int32>());
}
```

- Sparks에는 타입마다 하나씩 둔다: `AnimationAttributeFloat`, `Int`, `Vector`, `Quaternion`, `Transform`, `Text`. 본과 속성의 이름을 글자로 받고 없으면 값이 없다. 그래프 파라미터를 읽는 함수와 같은 모양이다. 모르는 이름을 만들지 않는다. 리플렉션 함수에는 기본 인자가 없으므로 스크립트는 `lookup`을 늘 적는다.
- `AnimationAttributeLookup`은 그 본만(`BoneOnly`), 바로 위 본까지(`ImmediateParent`), 뿌리까지(`ParentHierarchy`) 셋이다. 가장 가까운 본의 것을 쓴다. 타입이 다른 것은 지나친다.
- 거슬러 찾는 규칙은 `AnimationRuntime`의 `FindAnimationAttribute(attributes, bones, key, lookup)`에 있다. 그래프의 노드도 쓸 수 있다.
- leader의 pose를 따라가는 메시는 자기 속성이 없다. 게임이 leader에 묻는다. UE와 같다.
- 다른 메시의 pose를 복사하는 그래프 노드는 아직 없다([애니메이션 그래프](../AnimationGraph/01-Summary.ko.md) 1장). 만들 때 속성을 옮기는 옵션을 두고 기본은 끈다. 값은 `SkeletalMeshPoseView::attributes`에서 읽어 본 이름으로 옮긴다. `PoseableMeshComponent`의 pose 복사는 속성을 옮기지 않는다. 그 메시는 속성을 갖지 않는다.

## 10.6 가져오기

UE 교환 묶음에 타입, 본, 이름, 키의 시각과 값을 싣는다([Unreal 교환](../UnrealExchange/07-AnimationClip.ko.md) 7.1절 10번, 7.2절 9번). 여섯 타입이 아닌 UE struct는 옮기지 않고 이름을 알린다. 프로젝트의 섞는 방식은 옮기지 않는다. 프로젝트 설정 `AnimationAttributes`(10.3절)에 직접 적는다. glTF와 USD의 속성은 가져오지 않는다.

가져온 속성은 본, 이름, 타입 순으로 둔다. 이름은 글자의 byte로 견준다.

## 10.7 rig 노드(CTR9b)

`ControlRig` 모듈은 pose를 모르므로 충돌을 물을 때(Control Rig 17.1절)처럼 인터페이스를 두고 `ControlRigAnimation`이 답한다.

| 노드 | 핀 |
|---|---|
| `Get Animation Attribute` | `Name`, `Bone`, `Default` → `Value`, `Found` |
| `Set Animation Attribute` | `Name`, `Bone`, `Value` → `Success` |

- 타입은 속성으로 고른다. `Bone`은 메시의 본 이름이고 비면 뿌리 본이다. 메시가 없으면 `Found`와 `Success`가 거짓이다. 오류는 [Control Rig](../ControlRig/17-WorldNodes.ko.md) 17.7절의 표를 따른다.
- 작업 사본에 적는다. 이벤트를 모두 마치면 rig의 가중으로 입력과 섞어 낸다. 쓰지 않은 속성은 bit까지 그대로다. 도중에 멈추면 모두 버린다. 적은 값은 다음 프레임에 남지 않는다.
- 평가하지 않는 본에 적은 값은 그 실행 안에서는 읽히고 결과에서는 빠진다.
- rig에는 글 타입이 없으므로 `Text`는 `Name` 핀으로 읽고 쓴다. 이름은 처음 보는 글일 때만 만든다. 이름이 될 수 없는 글이거나 이름의 한도에 닿으면 알리고 `Default`를 준다.

## 10.8 단계

| 단계 | 내용 |
|---|---|
| AR7a | (구현) 타입, `AnimationAttributeSet`, `AnimationAttributeBlender`, 차이, 보간, 방식의 표 |
| AR7b | (구현) 클립의 원본, 검증, 쿠킹, 연결, 평가, 가산 클립, 재쿠킹 |
| AR7c | (구현) `PoseChannels`로 바꾸고 10.4절의 모든 곳을 지나게 하기, 프로젝트 설정 |
| AR7d | (구현) 컴포넌트의 읽는 함수와 Sparks |
| AR7e | (구현) UE 교환. UE 쪽 플러그인의 빌드와 자기 시험은 남았다 |
| CTR9b | (구현) rig의 두 노드, 기억한 답의 비교와 출력 |

속성으로 정하는 root motion과 속성의 편집기는 이 뒤에 따로 정한다.

## 10.9 UE와 다른 점

| UE | 여기 |
|---|---|
| 정수를 더할 때마다 0 쪽으로 자른다. 1과 1을 반씩 섞으면 0이다 | 끝에 한 번 반올림한다 |
| 둘 이상이 가지면 모자란 가중을 채우지 않는다. 아주 작은 가중의 pose 하나로 크기와 회전이 튄다 | 늘 기본값으로 채운다 |
| 덮는 속성은 가중이 0인 pose에서도 나온다 | 1e-5 이하는 없는 것으로 본다 |
| 없던 변환에 차이를 더하면 회전은 가중과 상관없이 전부, 크기는 0에 가깝다 | 기본값에 더한다 |
| 슬롯과 상태 전이는 본별 가중이 있어도 속성에는 전체 가중을 쓴다 | 그 본의 pose와 같은 가중을 쓴다 |
| 건너뛴 프레임에서 한쪽에만 있는 타입은 alpha가 뒤집힌다 | 뒤집지 않는다 |
| rig의 가중이 1보다 작으면 차이를 만들어 더한다 | 두 pose로 보고 섞는다 |
| 가산 클립의 차이를 표본 프레임마다 구워 두고 그 사이를 보간한다 | 평가하는 시각에 두 클립을 읽어 뺀다. 프레임 사이에 있는 키도 그 시각에 바뀐다 |

## 10.10 시험

- 묶음: 정렬, 찾기, 바꾸기, 지우기, 할당 실패. 난수로 만든 묶음의 모든 연산을 하나씩 찾아 계산하는 단순한 구현과 견준다.
- 섞기: 타입마다 가진 pose의 수, 가중 0과 1, 합이 1이 아닌 것, 1e-5의 앞뒤, 서로 반대 부호의 회전, `INT32_MAX`. 같은 정수끼리 섞으면 그대로인지. 가진 pose의 가중이 0으로 갈 때 값이 이어지는지.
- 차이: 네 경우(둘 다, 값만, 기준만, 없음), 만들고 더하면 처음으로 돌아오는지, 크기.
- 클립: 검증의 규칙마다 하나씩, 저장과 읽기의 왕복, 30fps의 1–300프레임에서 끝 키의 검증과 평가, 키 하나, 없는 본, 줄인 키의 평가가 원본과 같은지, 가산 기준의 종류마다, 묶은 뒤 두 번째 평가부터 할당하지 않는지.
- 지나는 곳: 10.4절의 줄마다 하나. 길마다 커브를 끄고 속성만 남는지, 재사용한 버퍼에 옛 속성이 없는지.
- 할당: 두 번째 프레임부터 할당하지 않는지. 성능: 속성이 없는 pose 섞기의 시간이 전과 같은지 잰다.
