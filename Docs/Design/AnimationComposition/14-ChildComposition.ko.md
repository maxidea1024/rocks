# 14. 파생 컴포지션

[목차](README.ko.md)

파생 컴포지션은 다른 컴포지션(부모)의 구성을 그대로 쓰고 클립만 바꾼 컴포지션이다. 무기마다 동작은 다르고 섹션, 이벤트, 블렌드는 같은 공격을 만들 때 쓴다. UE 5.8의 Child Montage에 대응한다.

부모에서 섹션을 더하거나 이벤트를 옮기면 자식도 바뀐다. 자식에서 고칠 수 있는 것은 "이 클립 대신 저 클립"뿐이다.

## 14.1 무엇을 저장하는가

자식은 `AnimationComposition` 에셋이고 **연결만** 저장한다(ACD33). 편집기에만 있는 필드 둘을 더한다.

```cpp
// 부모의 클립 하나를 무엇으로 바꾸는지다. EditorOnly 필드 안에만 놓인다.
ROCKS_STRUCT()
struct AnimationCompositionSubstitution {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() SoftObjectRef<AnimationClip> source;   // 부모가 쓰는 클립
    ROCKS_PROPERTY() ObjectRef<AnimationClip> target;       // 대신 쓸 클립
};

// AnimationComposition에 더하는 필드
#if ROCKS_WITH_EDITOR_DATA
    // 구성을 가져오는 컴포지션이다(UE ParentAsset). 비어 있으면 독립된 컴포지션이다.
    ROCKS_PROPERTY(EditorOnly) ObjectRef<AnimationComposition> parent;
    ROCKS_PROPERTY(EditorOnly) StructRefArray<AnimationCompositionSubstitution> substitutions;
#endif
```

자식이 따로 갖는 것은 `skeleton`, `previewMesh`, 위의 두 필드다. 나머지 필드는 비어 있고 아무도 읽지 않는다. 필요한 곳은 14.2절의 함수로 부모와 합친 것을 읽는다. 쿠킹한 자식은 합친 내용을 가진 보통 컴포지션이다. 런타임, 네트워킹, Sparks는 파생을 모른다.

UE는 합친 사본을 자식에 저장하고 로드할 때와 부모를 고칠 때 맞춘다. 사본을 저장하면 낡은 사본이 생긴다. 부모만 저장한 뒤에는 자식의 파일, 태그, 의존이 모두 옛것이고, 레벨을 열기만 해도 손대지 않은 자식이 저장할 목록에 나온다. 연결만 저장하면 이런 상태가 없다.

규칙은 넷이다.

- 부모는 한 단계다. 부모가 있는 컴포지션은 부모가 될 수 없다(UE와 같다).
- 부모와 자식은 같은 스켈레톤을 쓴다.
- `source` 하나에 항목은 하나다. 같은 클립을 쓰는 세그먼트는 모두 함께 바뀐다(UE와 같다).
- `source`와 `target`은 스켈레톤이 같고, 가산인지가 같고, 서로 다르다. 길이와 배율은 0이 아니어야 한다.

`source`는 부모를 열 때 함께 열리므로 Soft로 충분하다. 부모가 더는 쓰지 않는 클립을 지워도 자식이 그 클립을 붙들지 않는다. 부모가 쓰지 않는 `source`의 항목은 결과에 영향을 주지 않는다. 지우지 않고 남긴다(ACD34). 부모의 편집을 실행 취소하면 자식이 고른 클립도 돌아온다.

## 14.2 부모와 합치는 계산

`AnimationTools`에 둔다. 편집기, 쿠킹, 리타깃, 이름과 슬롯 도구가 모두 이것을 쓴다.

```cpp
// child의 부모와 바꾸기를 합친 내용을 target에 쓴다. target은 임시 객체이거나 child 자신이다.
// parent, substitutions, skeleton, previewMesh는 쓰지 않는다. 합치면서 찾은 문제(14.4절)를
// issues에 더한다. 오류: 쓸 수 없는 부모는 InvalidArgument다.
ROCKS_ANIMATIONTOOLS_API Result<void>
MergeChildAnimationComposition(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle child, ObjectHandle target,
                               Array<AnimationCompositionDiagnostic>& issues) noexcept;

// 합친 필드를 모두 새 객체의 값으로 되돌린다. 자신에게 합친 자식을 원래대로 만든다.
ROCKS_ANIMATIONTOOLS_API Result<void>
ClearMergedAnimationComposition(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle composition) noexcept;

// composition을 재생할 때의 내용으로 read를 부른다. 독립 컴포지션은 그대로, 자식은 합친 임시
// 객체를 준다. 임시 객체는 돌아오기 전에 없어진다.
ROCKS_ANIMATIONTOOLS_API Result<void>
ReadMergedAnimationComposition(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle composition, const AnimationCompositionReader& read,
                               Array<AnimationCompositionDiagnostic>* issues = nullptr) noexcept;
```

1. 부모의 필드를 모두 복사한다. 복사하지 않는 것은 위의 네 필드뿐이다. 필드가 늘었을 때 빠뜨리지 않게, 스키마의 필드를 모두 돌며 "복사했거나 이 목록에 있다"를 보는 시험을 둔다. UE는 블렌드 방식과 프로필, 자동 블렌드 아웃, 시간 늘이기 커브를 복사하지 않는다. 사본의 누락으로 보고 따르지 않는다.
2. `clips`는 부모의 순서대로 만들고 `source`를 `target`으로 바꾼다. 바꾼 결과 같은 클립이 둘이 되면 하나로 합치고 세그먼트의 번호를 맞춘다. 바꾸기는 한 번만 한다(A→B, B→C가 있어도 A는 B가 된다).
3. 바뀐 클립의 세그먼트는 타임라인 길이를 지키게 환산한다.

```
L = target 길이 / source 길이
clipStartTime' = clipStartTime × L
clipEndTime'   = clipEndTime × L     (source의 끝과 1e-4초 안이면 target의 길이, 길이를 넘지 않음)
playRate'      = playRate × |source rateScale / target rateScale| × (새 범위 / 옛 범위)
```

세그먼트의 타임라인 길이는 `loopCount × 범위 / |rateScale × playRate|`(4.2절)이고, 위 값을 넣으면 원래 길이가 된다. 섹션, 이벤트, 커브의 시간을 옮길 필요가 없다. `playRate'`는 float로 줄인 범위에서 구하므로 끝을 길이에 맞춘 때에도 길이가 지켜진다. 계산은 double로 한다. 보통의 경우 UE의 식과 같다.

클립의 길이나 배율이 0이거나 유한하지 않으면 그 세그먼트의 시간은 부모의 값 그대로 둔다. 검증이 세그먼트의 문제로 알린다. UE는 이때 0을 곱해 세그먼트를 잃는다.

환산은 클립 전체의 길이를 기준으로 한다. `source`를 더 긴 클립으로 다시 가져오면 부모의 세그먼트는 앞부분만 쓰게 되고, 자식도 `target`의 같은 비율만큼만 쓴다. UE와 같다.

이벤트는 설정 객체가 든 `settings`가 있으므로 `CopyClipEvents`로 깊이 복사한다.

## 14.3 쿠킹

쿠킹 처리기는 `MergeChildAnimationComposition(child, child)`로 자식에 합친 내용을 쓰고, 검증하고, `WriteCookedPackage`를 부른 뒤 `ClearMergedAnimationComposition`으로 합친 필드를 다시 비운다. 성공하든 실패하든 비운다. 비우지 못하면 그 오류를 먼저 알린다. 애니메이션 그래프의 `SwapProgram`과 같은 방식이다. 편집기에만 있는 필드는 쿠킹에 남지 않으므로 부모와 바뀐 클립은 자식을 따라 들어가지 않는다.

**다시 쿠킹할 때를 아는 것.** 자식의 Build 의존에 부모와 `target`을 더한다. 키는 Build 의존을 끝까지 따라가고 부모는 자기 클립을 Build 의존으로 적으므로, 부모와 부모의 클립을 고쳐도 자식의 키가 바뀐다. `ClassifyBuildDependency`는 고치지 않는다. `Through`로 답하면 바뀐 `source`까지 게임에 들어간다.

**쿠킹할 대상.** Build와 EditorOnly 의존은 대상을 늘리지 않는다. 자식은 태그를 쓴다.

| 태그 | 값 |
|---|---|
| `Animation.CompositionParent` | 부모의 에셋 id |
| `Animation.CompositionSource.<번호>` | 항목의 `source` id |
| `Animation.CompositionTarget.<번호>` | 항목의 `target` id |

값은 `AssetTagSink::AddAsset`으로 쓴다. 부모와 자식을 함께 복제할 때 id가 새것으로 바뀐다.

처리기의 `AppendIndexedCookDependencies`가 부모의 색인 항목에서 Hard와 Soft 의존을 읽고, `source`를 `target`으로 바꿔 더한다. 패키지를 열지 않는다. 부모에 새로 더한 클립도 자식을 다시 저장하지 않고 들어간다. 이벤트 설정이 Soft로 가리키는 에셋은 자식의 파일에 적히지 않으므로 여기에서 함께 더한다. 색인에 없는 Soft 의존은 뺀다. 이 함수는 쿠킹 결과보다 많이 답해도 된다.

## 14.4 쓸 수 없는 부모

검증 규칙을 더한다. 편집기의 문제 목록에 보이고, 쿠킹은 다른 문제와 같이 실패한다.

| 규칙 | 경우 |
|---|---|
| `AnimationCompositionIssue::Parent` | 부모에 부모가 있다. 스켈레톤이 다르다. 자기 자신이다 |
| `AnimationCompositionIssue::Substitution` | 부모가 쓰는 `source`의 항목이 14.1절의 규칙을 어긴다. `source`가 겹친다 |

바꾸기 하나가 규칙을 어기면 그 클립은 바꾸지 않고 합친다. 문제는 남으므로 쿠킹은 실패한다.

UE는 로드할 때 스켈레톤이 다른 부모를 경고하고 지운다. 스켈레톤을 잠깐 잘못 바꿨다가 되돌려도 파생 관계가 사라진다. Rocks는 지우지 않는다(ACD35).

**부모의 파일이 없을 때.** 편집기는 풀리지 않은 참조를 null로 열고 따로 기록한다(AssetSystem 7.1절 33). `parent`가 null이면 독립 컴포지션과 구별되지 않으므로, 창은 이 기록에 `parent`의 자리가 있는지 본다. 있으면 문제로 알리고 편집을 막는다. 파일이 돌아오면 그대로 이어진다. 자식을 저장하려면 끊긴 참조를 버릴지 묻는다. 버리면 구성이 없는 컴포지션이 된다.

부모를 지우려 하면 자식이 쓰는 곳으로 나온다. 자식을 남기려면 먼저 자식을 부모에서 뗀다(14.5절). 강제로 지우면 자식은 구성을 잃는다. UE는 마지막 사본이 남는다.

## 14.5 편집기

UE의 배치와 흐름을 따른다.

- **만들기:** Asset Browser에서 부모가 없는 컴포지션의 메뉴에 `Create Child Composition`이 있다. 이름은 `<부모>_Child`에서 시작한다. 고른 것 가운데 자식이 있으면 보이지 않는다.
- **창:** 타임라인의 이름이 `Child Composition`이 되고, 툴팁이 구성은 부모에서 고친다고 알린다. 메뉴의 `Parent` 묶음에 `Find Parent`(Asset Browser에서 보이기), `Edit Parent`(부모의 창 열기), `Detach From Parent`가 있다. 부모를 쓸 수 없어도 창은 열린다. 타임라인이 비고 상태에 `Parent` 문제가 보인다.
- **막히는 것:** 섹션, 이벤트, 커브, 타이밍, 슬롯, 세그먼트의 자리와 길이, Details의 값을 모두 고칠 수 없다. `AnimationCompositionEdits::CanEdit`이 거짓이 되어 지금의 명령이 모두 꺼진다. 미리 보기 메시는 고칠 수 있다.
- **바꾸기:** 세그먼트에 클립을 끌어 놓거나 메뉴의 `Replace Animation…`으로 고른다. 끌어 놓기는 클립 하나만, 세그먼트 위에서만 받는다. 쓸 수 없는 클립은 까닭을 알린다. 부모의 클립을 고르면 `Revert To Parent`와 같이 항목을 지운다. 둘 다 실행 취소 단계 하나다. 이 명령들은 `CanSubstitute()`를 본다.
- **보이기:** 부모와 다른 클립을 쓰는 세그먼트는 색이 다르고, 툴팁에 부모의 클립 이름이 있다. 클립만 바뀐 세그먼트는 같은 것으로 이어 고른 것이 풀리지 않는다. `Asset Details`와 `Details`는 부모의 값을 꺼진 채로 보인다. 자식의 필드는 비어 있어 그대로 보이면 틀린 값이 된다. 창이 부모 패키지를 담은 읽기 전용 문서를 갖고 속성 화면의 대상으로 준다.
- **쓰지 않는 항목:** 부모가 더는 쓰지 않는 `source`가 있으면 상태 메뉴에 노란 알림으로 보이고, 누르면 지운다. 재생과 쿠킹을 막지 않는다.
- **떼기:** `Detach From Parent`는 합친 내용을 자식에 쓰고 `parent`와 `substitutions`를 비운다. 실행 취소 단계 하나이고 그 뒤로 모든 편집이 열린다. UE에는 없다. 자식을 바탕으로 구성까지 바꾸거나 부모를 지울 때 쓴다(ACD36).

`AnimationCompositionEdits`는 합친 내용을 읽어 초안을 만든다. `AssetSources`에 자식, 부모, 부모의 클립과 블렌드 커브, `target`을 더하므로 부모의 편집과 실행 취소가 자식의 창에 바로 보인다. 자식의 에셋은 바뀌지 않는다. 미리 보기는 지금처럼 자식의 쿠킹 결과를 재생하고, 부모의 저장하지 않은 편집은 부모의 사본이 바뀌면서 자식을 다시 쿠킹하게 한다.

## 14.6 다른 도구

자식의 이벤트, 커브, 슬롯 이름은 모두 부모의 것이다. 자식의 필드와 이름 태그는 비어 있다.

| 도구 | 하는 일 |
|---|---|
| 슬롯을 쓰는 곳 찾기(13.17.5절) | 고치지 않는다. 부모가 쓰는 곳으로 나온다. 자식은 슬롯이 없다는 태그를 쓴다 |
| 이름 찾기와 바꾸기 | 고치지 않는다. 부모의 이름을 바꾼다 |
| 저장할 때 슬롯을 묻는 것(13.17.8절) | 합친 내용을 읽는다. 부모를 쓸 수 없으면 묻지 않는다 |
| 관련 에셋 | 고치지 않는다. 스켈레톤과 미리 보기 메시만 보고, 둘 다 자식에 있다 |
| 리타깃(PoseRetarget) | 합친 내용에서 클립과 슬롯을 모은다. 결과는 부모가 없는 독립 컴포지션이다. UE와 같다. 저장하지 않는 새 패키지에 합친 뒤 그것을 복제하므로 원본은 바뀌지 않고 파일은 한 번만 쓴다. 쓸 수 없는 바꾸기가 있으면 옮기지 않는다 |
| 에셋 복제 | 부모와 항목도 복제된다 |
| `asset-set`과 텍스트 편집 | `parent`와 `substitutions`를 고칠 수 있다. 다음에 읽을 때 합치므로 따로 할 일이 없다 |

합친 내용을 읽어야 하는 곳에서 자식의 필드를 바로 읽으면 빈 컴포지션으로 보인다. ACM11d2에서 `AnimationComposition`을 읽는 모든 곳을 확인한다.

## 14.7 단계

| 단계 | 내용 |
|---|---|
| ACM11d1 | 필드, 합치는 계산, 검증 규칙, Build 의존과 태그, 쿠킹 |
| ACM11d2 | 합친 내용을 읽는 도구: 리타깃, 저장할 때의 물음 |
| ACM11d3 | 편집기: 만들기, 창, 바꾸기와 되돌리기, 떼기 |
| ACM11d4 | UnrealExchange: 임포터가 UE의 `ParentAsset`과 `AssetMappingTable`로 파생 컴포지션을 만든다. UE가 복사하지 않는 설정이 부모와 다르면 경고한다([UnrealExchange 21.9절](../UnrealExchange/21-AnimationComposition.ko.md)) |

## 14.8 시험

- **환산:** 길이와 배율이 다른 클립(음수 배율, 반복, 잘린 범위, 거꾸로)에서 세그먼트마다 타임라인 길이가 같은지, 섹션과 이벤트가 그대로인지. 부모의 끝이 허용 오차 안에서 `source`를 넘을 때 `target`이 아주 길어도 검증을 통과하는지.
- **복사:** 스키마의 모든 필드, 설정이 있는 이벤트의 깊은 복사, 두 `source`가 같은 `target`인 때, `target`이 부모에도 있는 때, 이어지는 바꾸기(A→B, B→C), 부모가 쓰지 않는 항목.
- **쓸 수 없는 부모:** 14.4절의 경우마다 알리고, 바로잡으면 다시 이어진다. 부모의 파일을 치웠다가 되돌린다.
- **쿠킹:** 쿠킹한 자식이 손으로 만든 같은 컴포지션과 같다. 부모만 고쳐 저장한 뒤, 부모에 새 클립을 더해 저장한 뒤 자식만 쿠킹해도 맞다. 바뀐 `source`는 들어가지 않는다. 부모, 부모의 클립, `target`을 고치면 키가 바뀐다. 쿠킹 뒤 자식의 필드가 비어 있다(검증 실패, 쓰기 실패 포함). 부모와 자식을 함께 복제해도 맞다.
- **편집기:** 바꾸기, 되돌리기, 떼기의 실행 취소와 다시 실행. 부모를 고치고 실행 취소하는 동안 열린 자식의 창. 부모만 고친 뒤 자식이 저장할 목록에 나오지 않는다. 막힌 명령. 부모의 저장하지 않은 편집이 자식의 미리 보기에 보인다.
