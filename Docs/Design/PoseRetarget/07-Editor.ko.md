# 7. 편집기(RTG8)

[포즈 리타깃](README.ko.md)의 7장이다. 두 메시를 나란히 보며 선 자세를 맞추고, 사슬을 짝짓고, step의 값을 고치고, 결과를 새 클립으로 내보낸다. 화면의 배치와 조작은 UE `IK Retargeter Editor`를 그대로 따른다(UE 5.8.4 `Plugins/Animation/IKRig/Source/IKRigEditor/Private/RetargetEditor`).

예: 사람의 걷기를 로봇에 옮긴다. 두 rig를 고르고 `Add Default Steps`를 누르면 로봇이 따라 걷는다. 팔이 벌어져 있으면 `Editing Retarget Pose`로 바꿔 `Auto Align`을 누르고 손목만 손으로 돌린다. Asset Browser에서 클립을 골라 `Export Selected Animations`를 누르면 로봇의 클립이 생긴다.

## 7.1 나누는 곳

| 자리 | 하는 일 |
|---|---|
| `Runtime/PoseRetarget` | 에셋에 더하는 미리 보기 칸(7.2절), step까지 고치는 편집 함수(pose의 이름 바꾸기, 쓰는 곳 찾기) |
| `Developer/PoseRetargetTools` | 화면과 트랜잭션을 모르는 편집 함수: 리타깃 pose, 자동 맞추기, 프로필(7.3절, 7.4절) |
| `Editor/EditorAnimation`의 `Private/Retarget` | 창, 탭, 명령, 실행 취소, 미리 보기(7.5절–7.13절) |

함께 쓰는 것은 다음과 같다. 옮겨야 하는 것은 `Private/Rig`에서 `Private/RigShared`로 옮기고, IK Rig 창도 옮긴 것을 쓴다.

| 이미 있는 것 | 여기에서 |
|---|---|
| `AnimationPreviewPanel`, `AnimationPreview`, 재생 막대, `IkRigPreviewPlayer` | 원본 캐릭터의 재생(7.7절) |
| `SkeletonTreeView`, `SkeletonModel`, `SkeletonTreeFilter` | Hierarchy 탭(7.9절) |
| `IkRigTransformRows`의 행, `TransformRowNumbers`, `SharedRowNumbers`, `TransformSpaceButton` | 본의 Transforms(7.12절) |
| `IkRigMessages`와 Output Log 탭 | 잘못의 목록(7.13절) |
| `AssetStructEditing` | 사슬의 설정을 여러 개 함께 고치기(7.8절) |
| `IkRigTools`의 템플릿과 자동 만들기 | 리타기터를 스스로 만드는 창(7.11절) |

## 7.2 에셋에 더하는 칸

모두 편집기에서만 쓰고 쿠킹하지 않는다(`ROCKS_WITH_EDITOR_DATA`). 기본값은 UE와 같다.

`PoseRetarget::preview`는 `PoseRetargetPreview` 구조체 하나다. 칸이 열넷이라 에셋에 바로 늘어놓지 않는다(RTD51).

| 칸 | 기본 | 뜻 |
|---|---|---|
| `sourceOffset`, `targetOffset` | 0 | 두 메시를 놓는 자리(cm) |
| `targetScale` | 1 | 대상 메시의 크기. 끌기의 범위는 0.01–10이고 0.0001보다 작은 값은 받지 않는다. 화면에서만 쓴다 |
| `showsSourceMesh`, `showsTargetMesh` | 참 | 메시 보이기 |
| `showsSourceSkeleton`, `showsTargetSkeleton` | 참 | 뼈대 보이기 |
| `overridesSourceColor`, `sourceColor` | 거짓, 파랑 | 뼈대를 한 색으로 |
| `overridesTargetColor`, `targetColor` | 거짓, 빨강 | 위와 같다 |
| `ignoresRootLock` | 참 | 클립이 루트를 잠가도 미리 보기에서는 움직인다 |
| `showsDebug` | 참 | step의 디버그 그리기 |
| `timesSteps` | 거짓 | step마다 걸린 시간을 잰다 |

UE에서 가져올 때 이 칸도 옮긴다([교환 26장](../UnrealExchange/26-PoseRetarget.ko.md)). 본의 크기(UE `BoneDrawSize`)는 다른 애니메이션 창과 같은 사용자 설정을 쓴다. 에셋마다 두지 않는다.

골반의 높이를 고치지 않겠다고 한 메시(7.4절)는 창이 열려 있는 동안만 기억한다. 에셋에 적지 않는다.

## 7.3 리타깃 pose 고치기(`PoseRetargetTools`)

```cpp
// 대상의 지금 pose를 복제하고, 새 pose를 쓰게 한다. 지은 이름을 준다.
auto made = DuplicateRetargetPose(*retarget, RetargetSide::Target, currentPose, "APose_Copy", names);
```

| 함수 | 하는 일 |
|---|---|
| `AddRetargetPose(side, name)` | 빈 pose를 더하고 고른다. 이름이 겹치면 번호를 센다 |
| `DuplicateRetargetPose(side, from, name)` | 복제하고 고른다. `from`이 비면(기준 pose) 빈 pose를 만든다 |
| `RenameRetargetPose(side, from, name)` | 이름을 바꾼다. 그 이름을 쓰는 곳이 모두 따른다(아래) |
| `RemoveRetargetPose(side, name)` | 지운다. 고른 pose였으면 기준 pose를 고른다. step과 프로필의 것은 그대로 두고, 창이 지우기 전에 쓰는 곳을 찾아 알린다 |
| `ResetRetargetPose(side, pose, bones)` | 본의 회전을 지운다. 골반이 있으면 이동도 지운다. 목록이 비면 모두다 |
| `SetRetargetBoneRotation(side, pose, bone, rotation)` | 본 하나의 회전을 적는다. 0.05도보다 작으면 줄을 지운다 |
| `SetRetargetPelvisOffset(side, pose, offset)` | 골반의 이동을 적는다 |
| `EditableRetargetPose(side)` | 고칠 pose의 이름을 준다. 기준 pose를 골랐으면 만들어 고른다(아래) |
| `FindRetargetPoseUsers(side, pose)` | 쓰는 곳(에셋, step, 프로필)을 찾는다 |
| `CaptureRetargetPose(side, name, reference, captured)` | 재생 중인 자세(본마다의 부모 기준 변환)로 pose를 만든다 |

- **기준 pose.** UE에는 지울 수 없는 `Default Pose`가 늘 하나 있고 사용자가 그것을 고친다. Rocks는 이름이 비면 메시의 기준 pose다(2.2절). 기준 pose를 고른 채 본을 돌리거나 자동 맞추기를 누르면, 그 편집과 같은 실행 취소 단계에서 `Default Pose`라는 pose를 만들고 고른다(RTD52). 그래서 처음 열어 바로 본을 돌리는 흐름이 UE와 같다. 그 이름이 이미 있으면 번호를 센다. 있는 것에 적으면 앞에 맞춘 값을 잃는다. 콤보의 첫 줄은 `Reference Pose`다.
- **고치는 pose는 콤보의 것 하나다.** 화면에 세우는 pose, 맞추기가 읽는 pose, 적는 pose가 모두 같다. 프로필이 pose를 바꾸는 중이어도 pose를 고치는 모드에서는 콤보의 것을 세운다(7.7절).
- **이름이 쓰이는 곳.** 에셋의 `sourcePose`와 `targetPose`, 프로필의 두 칸, 대상 pose의 이름을 적는 step의 칸(`AdditivePose`의 `settings.pose`), 그 칸을 바꾸는 프로필의 `value`다. step은 그 칸의 경로와 자리를 `RetargetStepDefinition::TargetPoseField()`로 알린다. 기본은 없음이다. 다른 모듈의 step도 같은 길로 따라온다.
- 줄의 차례는 뼈대의 차례로 맞춘다. 메시에 없는 본의 줄은 지우지 않고 끝에 둔다.
- **클립에서 pose 만들기.** 본의 회전은 `기준 회전⁻¹ · 가져온 부모 기준 회전`이다. 골반만은 부모가 기준 pose에 있다고 보고 `기준 회전⁻¹ · (부모의 기준 component 회전⁻¹ · 가져온 component 회전)`으로 구한다. 리타깃 pose는 골반 위의 본을 옮기지 않기 때문이다. 골반 위의 본은 적지 않는다. 골반의 이동은 `가져온 component 자리 − 기준 component 자리`다(UE도 적는다). 그래서 루트가 움직인 만큼도 골반이 담는다. 본의 길이는 옮기지 않고, 가상 본은 적지 않는다. 프레임은 0에서 마지막 키까지다.
- 리타깃 pose의 값은 원본의 크기 설정(4.4절)을 곱하기 앞의 것이다. 이 절과 7.4절의 함수는 모두 크기를 곱하지 않은 메시 공간에서 잰다.

## 7.4 자동 맞추기

```cpp
RetargetAlignInput input{.align = target, .match = source, .pairs = pairs, .side = RetargetSide::Target};
auto pose = AlignRetargetPose(input, RetargetAlignMethod::Direction, bones, names, issues, allocator);
```

두 메시의 연결(`RetargetBinding`)에서 사슬의 짝과 지금의 리타깃 pose를 읽는다. 짝지은 사슬의 본만 뿌리에서 끝의 차례로 맞춘다. 앞 본을 돌린 결과가 뒤 본에 쓰인다.

| 방식(글) | 맞추는 것 |
|---|---|
| `Direction` | 사슬에서 그 본의 비율에서 재는 앞으로의 방향. 비율 `t`와 `min(t + 0.1, 1)`의 자리로 잰다. 사슬의 끝 본은 방향이 없어 건너뛴다 |
| `Local Rotation Axes` | 상대 사슬의 같은 비율에서 가장 가까운 본의, 부모에서 본 회전 |
| `Global Rotation Axes` | 위와 같은 본의 component 회전 |
| `Mesh` | 본에서, 그 본과 자손에 가장 많이 묶인 정점들의 무게중심으로 가는 방향. 정점은 지금의 리타깃 pose로 옮겨 잰다 |

- 방향 둘은 지금 방향을 맞출 방향으로 가장 짧게 돌리고, 이미 있던 회전에 더한다. 축 둘은 있던 회전을 버리고 새로 적는다.
- 적는 값은 `기준 회전⁻¹ · 맞출 회전`이다. 리타깃 pose의 회전은 기준 회전 뒤에 곱하기 때문이다(2.2절).
- **골반**은 어느 방식이든 척추 사슬의 방향(첫 본에서 끝 본)으로 맞춘다. 척추는 짝지은 사슬 가운데 두 쪽 모두 골반의 자손에서 시작하고 어느 쪽이든 이름에 `spine`이 든 짝이다. 여럿이면 첫 짝이다. 없으면 알리고 골반만 건너뛴다. UE는 쪽마다 이름의 비슷함으로 찾아, 척추가 `Torso`인 뼈대에서 `Pinky`(0.70)를 척추로 고른다.
- 짝이 없는 본과 방향이 없는 끝 본을 골랐으면 알린다. 모두 맞추기에서는 알리지 않는다.
- 상대의 pose도 콤보에서 고른 것이다. 짝은 에셋의 것이므로 rig나 메시가 한쪽이라도 없으면 단추가 꺼진다.
- `Align All Bones`는 먼저 pose를 비운다. 골반의 이동도 지운다(UE와 같다). 끝난 뒤 골반의 높이를 다시 본다(아래). `Align Selected`와 `Align Selected and Children`은 그 본만 바꾼다.
- 정점을 읽지 못하는 메시(원본 데이터를 지운 것)에서 `Mesh`를 고르면 까닭을 알리고 아무것도 바꾸지 않는다. 묶인 정점이 없는 본은 그 본만 건너뛰고 알린다.

**바닥에 맞추기**(`Snap Character to Ground`): 고른 첫 본이 메시의 기준 pose에서 가진 높이로 돌아오게 골반을 위아래로 옮긴다. 고른 본이 없으면 짝지은 본 가운데 가장 낮은 것이다. 이미 있던 이동에 더한다.

**골반이 바닥에 있는 메시.** 골반의 높이가 0에 가까우면 비율이 지나치게 커져 대상이 멀리 날아간다(3.1절). 리타깃 pose에서 높이가 1cm보다 낮으면 UE처럼 묻는다: "Add Height to Pelvis Pose", `Apply Offset`과 `No`.

- 1cm와 견주는 높이는 원본의 크기 설정을 곱한 것이다. 미터 단위의 메시를 100배로 쓰는 에셋에서 잘못 묻지 않는다.
- 더하는 높이는 메시의 경계 상자에서 가장 낮은 곳의 깊이다. 있던 이동의 X와 Y는 지킨다. 실행 취소 한 단계다.
- `No`를 누른 메시만 기억하고 다시 묻지 않는다. `Apply Offset`을 누른 뒤 pose를 비우거나 새로 만들거나 되돌려 높이가 다시 낮아지면 다시 묻는다.
- 읽기만 하는 에셋이면 묻지 않고 Output Log에 적는다.

## 7.5 창

배치는 UE와 같다. 비율은 처음 연 창의 것이다. UE의 값은 안쪽이 0.2와 0.8, 그 바깥이 1과 0.2라서 세 열은 1:4:1이다. 앞 탭은 UE 코드로 정했다(정하지 않은 묶음은 마지막에 더한 탭이 앞이다). 화면을 견줄 때(RTG8i) 다시 본다.

| 자리 | 탭 |
|---|---|
| 왼쪽 위(너비 1/6, 높이 0.6) | `Step Stack`, `Hierarchy`(앞) |
| 왼쪽 아래(높이 0.4) | `Asset Browser`, `Profiles`, `Game Values`(앞) |
| 가운데(너비 4/6, 높이 0.9) | `Viewport`(탭 줄을 숨김) |
| 가운데 아래(높이 0.1) | `Retarget Output Log` |
| 오른쪽(너비 1/6) | `Details`(앞), `Preview Scene Settings` |

툴바:

- **모드 단추.** 지금 모드의 아이콘과 이름을 보이고, 누르면 다른 모드로 간다. `Running Retarget`, `Editing Retarget Pose`.
- 오른쪽 끝: `Asset Settings`(세부 창에 에셋을 보인다), `Profiles`, `Game Values`(그 탭을 열거나 앞으로 가져온다).

UE 이름과의 대응은 1.2절의 표를 따른다. `Op Stack`은 `Step Stack`, `Override Sets`는 `Profiles`, `Variables`는 `Game Values`다.

## 7.6 모드와 상태

창 하나가 들고 있는 것(`RetargetEditorState`): 읽어 둔 에셋, 두 쪽의 메시와 본, 지금 쪽(원본·대상), 모드, 고른 것, 연결 결과와 잘못.

- 처음 쪽은 대상, 처음 모드는 `Running Retarget`이다.
- `Editing Retarget Pose`로 가면 재생을 멈추고 두 메시에 리타깃 pose를 보인다. 섞기는 1이다. 돌아오면 재생하던 에셋을 그 시간에서 잇는다.
- 같은 모드를 다시 고르면 아무 일도 없다.
- 고르는 것은 본(쪽마다 따로 기억), 사슬, step, 에셋 가운데 한 종류다. 종류를 바꾸면 앞의 것은 푼다. 쪽을 바꾸면 그쪽에서 고르던 본이 다시 보인다.
- 에셋, 두 rig, 두 메시 가운데 하나가 바뀌면 다시 읽고 연결한다. rig는 다른 창에서 고칠 수 있다.

**rig에서 사슬이 바뀌었을 때.** IK Rig 창에서 사슬을 더하거나 지우거나 이름을 바꾸면 리타깃의 짝과 step의 줄도 맞아야 한다. UE는 리타깃 창이 열려 있으면 콜백에서 이 에셋을 바로 고치고, 닫혀 있었으면 다음에 열 때 이름이 바뀐 사슬의 짝과 설정을 버린다.

Rocks는 창이 다른 에셋의 편집에 끼어들지 않는다(RTD53). 목록이 rig와 다르면 노란 띠에 "The IK Rig's chains have changed."와 `Update Chains`를 보인다. 누르면 이름 잇기 → `MapRetargetChains(None, Unmapped)` → `FillRetargetSteps`가 실행 취소 한 단계로 돈다. 차례가 중요하다. 먼저 맞추면 옛 이름의 줄이 지워져 이을 것이 없다.

- **줄을 지우는 것은 이 단추뿐이다.** 사라질 줄에 고친 값이 있으면 수를 보이고 묻는다: "{0} chains with changed settings will be removed." step을 더하거나 짝을 고치는 명령은 필요한 줄만 더하고, 남는 줄은 그대로 둔다. rig를 읽지 못해도 명령은 된다.
- **이름 잇기.** 창은 이 에셋과 맞았던 때의 rig(사슬의 이름, 시작 본, 끝 본)를 기준으로 들고 있다. 기준은 `Update Chains`를 누르거나 목록이 저절로 맞을 때만 바뀐다. rig를 다시 읽었다고 바꾸지 않는다. 그래서 여러 번 고친 뒤에 눌러도 처음의 이름을 안다.
- 기준의 사슬과 시작 본, 끝 본이 같은 지금의 사슬이 하나뿐이면 같은 사슬이다. 두 사슬의 이름을 맞바꾼 것도 이렇게 안다. 이름의 집합은 같아도 기준과 본이 다르면 띠를 보인다.
- 바꿀 이름이 여럿이면 모두 임시 이름으로 바꾼 뒤 새 이름으로 바꾼다. `RenameRetargetChain`은 새 이름의 옛 줄을 지우므로, 차례대로 부르면 맞바꾼 사슬 하나의 설정을 잃는다.
- 본도 함께 바뀐 사슬, 창이 닫힌 동안 바꾼 이름, `Update Chains`를 되돌린 뒤에 맞바꾼 이름은 알 수 없다. 이름으로만 본다.
- 두 쪽이 같은 rig면 쪽마다 부른다.

**rig를 바꿨을 때.** 그쪽의 미리 볼 메시를 새 rig의 것으로 바꾸고, 짝을 새 rig에 맞추고, 비슷한 이름(`SimilarName`, UE `Fuzzy`)으로 빈 줄만 잇는다. 모두 실행 취소 한 단계다. UE가 묻는 "Assign IK Rig to All Ops?"는 필요 없다. IK step의 `rig`가 비었으면 늘 대상 rig이기 때문이다(4.1절). 다른 rig를 적은 IK step이 있을 때만 그 rig도 바꿀지 묻는다.

## 7.7 미리 보기

캐릭터가 둘이다. 원본은 고른 에셋을 재생하고, 대상은 같은 프레임에 리타깃한 자세를 보인다.

```cpp
preview.SetSecond(AnimationPreview::SecondPose::CreateRaw(this, &RetargetPreview::Solve));
// Drive(원본) → 원본의 자세 → Solve(원본, 대상의 local 자세) → 대상. 한 프레임도 늦지 않는다.
```

- `AnimationPreview`에 둘째 캐릭터를 더한다. 첫째를 감추지 않는 것과 메시가 다른 것이 `SetPoseEdit`과 다르다. 둘은 함께 쓸 수 없다. 둘째는 `AnimationPreviewFollower`에 메시를 따로 주는 길과 배율을 주는 길을 더해 만든다. 바닥, 처음 카메라, 다시 그릴지 보기는 두 메시를 합한 경계를 쓴다.
- `AnimationPreviewSkeleton`은 viewport의 도구와 고르기 자리를 하나만 쓴다. 뼈대 둘(모델, 자세, 그리기)을 갖게 하고, 고를 수 있는 쪽을 정한다. 다른 쪽은 흐리게 그리고 누를 수 없다.
- `RetargetRunner`로 푼다. 프로필은 `Profiles` 탭에서 켠 것이다. 에셋을 고치면 실행 사본과 연결을 다시 만든다. 메시가 같으면 `SwitchProfiles`로 잇는다. `Bind`로 바꾸면 값을 끄는 동안 고정한 발과 필터의 기억이 매번 지워진다.
- 실행 사본은 경고하지 않고 만든다. 검사는 창이 따로 해 Output Log에 보인다. 값을 끄는 동안 엔진 로그에 같은 경고가 쌓이지 않는다. `RetargetVariants`에 그 선택(`warnsIssues`)을 더한다.
- 원본은 모든 본을 계산한다(LOD 0). step의 `lodLimit`과 견주는 것은 대상 메시가 그리는 LOD다. LOD를 고르면 두 메시에 함께 쓴다(UE와 같다).
- **루트 모션은 pose에 남긴다**(UE와 같다). component는 옮기지 않으므로 대상의 루트는 자기 비율만큼 간다. `RetargetInput::componentMotion`은 기본값이다. 그래서 화면의 결과가 내보낸 클립(6.2절)과 같다. Show 메뉴의 루트 모션 항목은 이 창에 없다.
- 자리는 `preview.sourceOffset`, `preview.targetOffset`이고, 대상에는 `targetScale`을 곱한다. 원본의 크기 설정이 1이 아니면 원본 메시의 component를 그만큼 키운다. 뼈와 스킨이 함께 커진다. 크기의 중심이 본이면 그 본의 자리가 지켜지게 옮긴다.
- 시간이 뒤로 가거나, 반복해 처음으로 돌아가거나, 재생 막대를 끌거나, 에셋을 바꾸거나, 한 프레임이 `0.25초 × 재생 빠르기`보다 길면 `Forget()`을 부른다. UE는 빠르기를 보지 않아 열 배로 틀면 발 고정이 프레임마다 지워진다. 멈춰 있는 동안은 `deltaSeconds`가 0이다.
- 본, 사슬의 자리를 묻는 쪽(고르기, 기즈모, 세부 창)은 `Side`를 준다. 화면에 놓인 자리와 크기까지 들어간 변환과, component 공간의 변환을 따로 준다.
- **테두리.** 연결하지 못하면 빨강, pose를 고치는 중이면 파랑, 아니면 없다. 까닭은 안내 글로도 보인다: 메시가 없음(어느 쪽인지), rig가 없음, step이 없음.

**pose를 고치는 모드.** 두 메시가 리타깃 pose로 선다. 섞기는 기준 pose(0)에서 리타깃 pose(1)까지 섞는다. 본마다 회전과 골반의 이동을 섞는다. 고치는 쪽만이 아니라 두 쪽에 함께 쓴다(UE와 같다). 세우는 pose는 콤보의 것이다. 켠 프로필이 그쪽의 pose를 바꾸는 중이면 위의 띠에 "Profile {0} replaces this pose while retargeting."을 보인다.

**끌기.** 기즈모는 고른 본이 있을 때만 있다. 자리는 마지막에 고른 본이다.

- 회전은 고른 본 모두에 준다. 기즈모의 축은 마지막 본의 local 축이나 World 축이다. 돈 각을 마지막 본의 축으로 바꾼 것을 본마다 자기 축으로 더 돌린다(UE와 같다). 손가락 셋을 골라 한 번에 굽힌다.
- 이동은 골반만 골랐을 때만 된다. 다른 본을 고르면 회전으로 바꾼다. 크기는 없다. 옮긴 거리는 화면에 놓인 크기(`targetScale`, 원본의 크기 설정)로 나누어 적는다.
- 끄는 동안 값은 창이 들고 있고 놓을 때 한 번 적는다. 끄는 동안 에셋이 바뀌거나 초점을 잃으면 버린다. Escape는 되돌린다. IK Rig 창의 끌기와 같다([IK Rig 6.8절, 6.9절](../IkRig/06-Editor.ko.md)).
- 미리 보기의 연결은 리타깃 pose가 바뀔 때마다 다시 만들어야 한다. 사슬의 비율이 pose에서 나오기 때문이다(2.3절). 끄는 동안에는 pose 고치는 모드라 리타깃을 풀지 않으므로, 두 메시에 pose만 세운다.
- 읽기만 하는 에셋에서도 본을 고르고 돌려 볼 수 있다. 놓은 값은 모드를 나가거나 에셋이 바뀔 때까지 남는다. 에셋에는 적지 않는다.

**고르기.** `Running Retarget`에서는 본, 짝지은 사슬의 선, 대상의 루트를 누른다. `Editing Retarget Pose`에서는 본만이다. 고를 수 있는 것은 지금 쪽뿐이다. Ctrl과 Shift는 IK Rig 창처럼 더하거나 뺀다(UE는 더하기만 한다). 빈 곳은 모두 푼다. F는 고른 본이나 사슬에, 없으면 두 메시를 함께 담는 구에 맞춘다.

**디버그 그리기.** `Running Retarget`에서만, `preview.showsDebug`이고 step의 표시가 켜져 있을 때 그린다. 그릴 것은 `RetargetRunInfo`와 pose다. 사슬의 선(고른 것은 밝게), 목표(꺼짐, 고정), 골반, 루트다. 게임의 디버그 표시(5.3절)와 그리는 코드를 함께 쓴다. 지금은 `PoseRetargetAnimation`의 서브시스템 안에 있으므로, 선과 상자의 목록을 만드는 공개 함수로 꺼낸다(RTG8d). 이 표시를 켜고 끄는 값은 창이 들고 있고 처음은 모두 켜져 있다. UE는 op의 설정에 넣어 에셋에 적는다.

## 7.8 Step Stack과 사슬 짝

위의 단추: `Add New Step`(종류의 메뉴, 도움말은 step 종류의 것), `Add Default Steps`(비슷한 이름의 사슬로 빈 짝을 먼저 잇는다), 오른쪽에 `Total: 0.123 ms`(`timesSteps`일 때).

행의 차례: 끌기 손잡이, 켜기 체크, 디버그 단추(그릴 것이 있는 종류만), 이름, 걸린 시간, 목표 step 더하기(IK step만), 지우기. IK step의 목표 step은 그 아래에 들여 쓴다.

- 하나만 고른다. 고르면 세부 창에 그 step이 보이고, 다시 빈 곳을 누르면 에셋이 보인다.
- 이름은 천천히 두 번 누르거나 F2로 바꾼다. 겹친 이름은 번호를 센다.
- 끌어서 차례를 바꾼다. 목표 step은 같은 IK step 안에서만 옮긴다. Delete로 지운다. 지우기 전에 프로필의 값도 지운다(`RemoveRetargetStepOverrides`).
- 쉬는 step은 이름 뒤에 까닭을 보인다: 연결 잘못(노랑, 도움말에 까닭), LOD로 쉼, 꺼짐.
- 연결하지 못했어도 목록은 고칠 수 있다. UE는 목록을 끄기 때문에, 잘못을 고칠 수 있는 곳이 잠긴다.
- 종류마다 하나뿐인 step은 이미 있으면 메뉴에서 꺼지고 도움말에 까닭을 보인다.
- 걸린 시간은 `RetargetRunner`가 잰 것이다. 재는 것은 `RetargetInput::timesSteps`를 준 프레임뿐이고, 결과는 `RetargetRunInfo::steps`에 담는다. 편집기 빌드에만 있다. 화면에는 0.25초마다 평균을 보인다. 프레임마다 바뀌는 글자는 읽을 수 없다.

**오른쪽 클릭: 프로필에 더하기.** 고른 프로필이 없으면 안내 글 하나만 있다. 있으면 `Add Changed Properties`(종류의 기본값과 다른 칸), `Add All Properties`, `Clear All Overrides`, 그리고 칸마다 체크하는 하위 메뉴다. 바꿀 수 없는 칸(5.2절)은 나오지 않는다.

**사슬 짝(`Chain Map`).** 사슬 step과 IK step을 고르면 세부 창의 첫 묶음에 있다.

- 열은 `Target Chain`, `Target IK Goal`(IK step만), `Source Chain`(검색이 되는 콤보, 첫 줄은 `None`), 되돌리기(50px)다. 높이는 300까지고 넘으면 스크롤한다.
- 위에 `Filter Chain List...`, 거르기 메뉴(`Hide Mapped Chains`, `Hide Unmapped Chains`, `Hide Chains Without IK`, `Clear Filters`), `Auto-Map Chains` 메뉴(`Map All (Fuzzy)`, `Map All (Exact)`, `Map Only Empty (Fuzzy)`, `Map Only Empty (Exact)`, `Clear All Mappings`)가 있다.
- 줄을 고르면 그 사슬들의 설정(`settings.chains`의 줄)이 아래에 보인다. 여러 줄을 함께 고친다(`AssetStructEditing`).
- 짝은 에셋에 하나다(RTD11). UE는 op마다 짝이 있어 같은 표를 op마다 맞춘다. 표의 제목 도움말에 "Shared by all steps."를 적는다.
- 되돌리기는 그 step의 줄 설정만 처음 값으로 돌린다. 짝은 그대로다. 이미 처음 값이면 보이지 않는다(UE와 같다).
- 짝을 비우면 짝이 있어야 하는 목록의 줄이 값과 함께 지워진다. `Clear All Mappings`는 그런 줄에 고친 값이 있으면 수를 보이고 묻는다.

## 7.9 Hierarchy

위에서부터: 쪽을 고르는 단추 둘(`Source`, `Target`), pose 줄, 검색과 거르기, 나무.

**pose 줄.** `Current Retarget Pose:` 콤보와 섞기 칸(0–1, 글 없이 도움말만). 섞기를 바꾸면 `Editing Retarget Pose`로 간다. 그 아래의 메뉴:

| 메뉴 | 항목 |
|---|---|
| `Reset` | `Reset Selected Bones`, `Reset Selected and Children Bones`, `Reset All` |
| `Auto Align` | `Align All Bones`, `Align Selected`, `Align Selected and Children`, 방식 콤보(7.4절), `Snap Character to Ground` |
| `Create` | `Create`, `Duplicate Current`, `Import from Animation Clip` |
| `Delete`, `Rename` | 단추. 기준 pose에서는 꺼진다 |

- `Create`, `Duplicate Current`, `Rename`은 이름을 묻는 창을 연다(제목 `Create New Retarget Pose`, `Duplicate Retarget Pose`, `Rename Retarget Pose`). 처음 이름은 `CustomRetargetPose`, `<지금 이름>_Copy`, 지금 이름이다.
- `Import from Animation Clip`은 그쪽 메시의 뼈대를 쓰는 클립 목록, 프레임(0에서 끝까지), pose의 이름을 묻는 창이다. 단추는 `Import New Retarget Pose`다.
- UE의 `Import Pose Asset`과 `Export Pose Asset`은 자세 에셋(`UPoseAsset`)이 Rocks에 생길 때 더한다. 그때까지 메뉴에 두지 않는다. 눌러도 되지 않는 항목은 없는 기능을 있는 것처럼 보인다. 남은 일로 적는다(7.15절).

**나무.** 열은 `Bone Name`(0.7)과 `Retarget Chain`(0.3)이다. 그 본이 드는 사슬의 이름, 골반이면 `Retarget Pelvis`다. 사슬 여럿에 들면 쉼표로 잇는다. 리타깃되지 않는 본(사슬에 없거나 그 사슬에 짝이 없음)은 흐리고 아이콘이 다르다. 검색은 본과 사슬의 이름을 함께 본다. 거르기: `Hide Bones Not in a Chain`, `Hide Bones Not Retargeted`, `Hide Retargeted Bones`, `Clear Filters`.

## 7.10 Asset Browser와 내보내기

원본 메시의 뼈대를 쓰는 AnimationClip과 AnimationComposition이다. 두 번 누르면 `Running Retarget`으로 가서 재생한다. 아래의 `Play Ref Pose`는 재생을 멈추고 기준 pose를 보인다. 오른쪽 클릭에 `Find in Content Browser`가 있다. AnimationBlend도 재생할 수 있으므로 함께 보인다(UE의 목록에는 없다). 내보낼 수는 없다(6장).

위의 `Export Selected Animations`는 고른 것이 있고 두 메시가 연결됐을 때 켜진다.

1. 폴더와 이름을 묻는다(`Export Animations`): 폴더, `Use Source Path`, `Prefix`, `Suffix`, `Search`, `Replace`, 결과 이름의 예. 마지막 값은 사용자 설정이 기억한다.
2. 옵션을 묻는다(`Batch Export Options`): `Overwrite Existing Files`, `Export Only Moved Bones`(6.1절의 `keepsOnlyMovedBones`. UE에는 없다).
3. 계획을 세운다(`PlanClipRetarget`). 만들 수 없는 것이나 쉬는 사슬과 step(`bindIssues`)이 있으면 보이고 계속할지 묻는다. 팔의 사슬이 메시에 없으면 팔이 굳은 클립이 나오는데, 줄은 모두 만들 수 있다고 나온다. 아무 문제가 없으면 묻지 않는다. 계획이 통째로 실패하면 막은 에셋의 경로와 할 일을 보인다(예: 쓰기 막힌 마운트의 대상 뼈대 → 프로젝트로 복제).
4. 덮어쓸 에셋과 대상 뼈대의 문서를 닫는다(6.3절, `AssetEditing::CloseDocument`). 닫으면 그 에셋의 실행 취소 기록이 사라진다. 남겨 두면 나중에 누른 실행 취소가 새 클립에 옛 값을 넣는다. 저장하지 않은 편집이 있으면 먼저 묻는다.
5. 진행 창을 띄우고 만든다. 취소하면 새로 만든 것을 지운다.
6. 끝나면 수를 알리고 Content Browser에서 새 에셋을 고른다.

- 켜 둔 프로필과 `Game Values` 탭의 값을 쓴다. 화면에서 본 것과 결과가 같다.
- UE의 `Include Referenced Assets`와 `Retain Additive Flags`는 없다. 늘 함께 옮기고 늘 지킨다(6.1절).

## 7.11 클립에서 시작하는 창(`Retarget Animations`)

Content Browser에서 클립이나 컴포지션의 오른쪽 클릭에 `Retarget Animations`가 있다. 에셋을 만들지 않고 두 메시만 골라 옮기는 창이다(UE `SRetargetAnimAssetsWindow`, 1280×720).

- 왼쪽은 미리 보기와 Output Log, 오른쪽은 설정, 에셋 목록, 단추다.
- 설정: `Source Skeletal Mesh`, `Target Skeletal Mesh`, `Auto Generate Retargeter`(처음은 참), `Retarget Asset`(거짓일 때), `Profile`.
- 자동이면 다음 차례로 만든다(UE `FProceduralRetargetAssets`). 저장하지 않는 객체다.
  1. 메시마다 맞는 템플릿을 찾아(`MatchRigTemplate`) rig의 사슬과 목표를 만든다(`ApplyRigTemplateChains`, `AddRigTemplateGoals`, `ApplyRigTemplateSolver`). 쓴 템플릿의 이름을 로그에 적는다. 맞는 것이 없으면 어느 쪽인지 알린다.
  2. 기본 step을 더하고 이름이 같은(`SameName`) 사슬만 잇는다. 비슷한 이름으로 이으면 발가락이 손가락에 이어진다.
  3. 대상의 pose를 `Direction`으로 맞춘 뒤, 템플릿이 뺀 본(발)을 되돌린다.
  4. IK step을 끈다. 스스로 만든 IK는 아직 믿을 만하지 않다(UE와 같다).
  5. 대상에 골반과 다른 루트가 있는데 원본에 없으면 루트 모션 step이 대상의 골반에서 루트를 만들게 한다. 대상의 골반이 루트면 그 step을 끈다.
  6. 템플릿의 짝대로 본 고정 step을 더해 IK 본을 새 자리에 붙인다.
- 3과 6의 표는 아직 `IkRigTools`의 템플릿에 없다. 같은 표에서 옮긴다.
- `Export Retarget Assets`는 만든 셋을 저장한다(`RTG_AutoGenerated`, `IK_AutoGeneratedSource`, `IK_AutoGeneratedTarget`). 이름이 겹치면 번호를 센다.
- `Export Animations`는 7.10절과 같다. 지금의 `ClipRetargetRequest`는 리타깃을 `AssetId`로만 받고 패키지로 연다. 같은 Registry의 객체를 바로 받는 길을 더한다(RTG8h).

**에셋 만들기.** Add 메뉴의 Animation 범주 아래 Retargeting에 "Pose Retarget"이 있다. 기본 이름은 `RTG_NewRetarget`이다. IK Rig의 오른쪽 클릭에 `Create Pose Retarget`이 있다. 이름은 `RTG_` + `IK_`를 뺀 rig의 이름이고, 그 rig를 두 쪽에 넣는다. 경로는 `SuggestSiblingAssetPath`가 짓는다. 저장하지 않은 rig도 된다.

**발 속도 커브.** 발 고정 step(4.2절)이 읽는 커브를 만든다. Asset Browser에서 클립의 오른쪽 클릭에 `Create Foot Speed Curves`가 있다. 에셋의 발 고정 step에 적힌 커브마다, 그 사슬의 끝 본이 움직인 빠르기를 키마다 적는다. 클립마다 실행 취소 한 단계다. 임포트한 클립에는 적지 않고 까닭을 보인다.

## 7.12 세부 창

| 고른 것 | 보이는 것 |
|---|---|
| 없음, `Asset Settings` | Source(rig, 미리 볼 메시), Target(같음), Preview(7.2절의 칸) |
| step | `Chain Map`(7.8절), 설정, `Enabled`, `LOD Limit` |
| `Additive Pose` step | 대상의 pose 이름은 콤보다 |
| 본 | Selection(이름) → Transforms |
| 사슬 | 이름(읽기만), 짝, 그 사슬을 쓰는 step마다의 설정으로 가는 단추 |
| 프로필 | 이름, 부모, `Active By Default`, 두 pose, 바꾸는 칸의 목록(7.13절) |

**Transforms.** 첫 행은 보일 자세를 고르는 여러 고름 단추다.

| 모드 | 단추 | 고칠 수 있는 것 |
|---|---|---|
| `Running Retarget` | `Current`, `Reference` | 없음 |
| `Editing Retarget Pose` | `Relative Offset`, `Bone`, `Reference` | 앞의 둘 |

- `Relative Offset`은 에셋에 적힌 값(기준에서 더 돌린 회전)이고, `Bone`은 부모에서 본 회전이다. 이동은 골반만 고칠 수 있고, 크기는 `Running Retarget`에서만 보인다.
- 여러 본을 고르면 같은 값만 보인다. 0.01까지는 같은 값으로 본다. 친 값은 모두에 적고, 끌기는 꺼진다.
- 회전을 골반에 적을 때 이동은 그대로고, 거꾸로도 같다. 붙이기는 그 본에 쓸 수 있는 성분만 받는다.
- 칸을 끄는 일과 기즈모를 끄는 일은 끌기 객체 하나를 함께 쓴다.

## 7.13 Profiles, Game Values, Output Log

**Profiles.** `Add Profile`과 검색, 세로로 나눈 나무(0.3)와 세부(0.7)다.

- 나무의 열은 켜기, `Profile Name`, `Steps`(값을 바꾸는 step의 수), `Properties`(칸의 수)다. `parent`로 들여 쓴다.
- 켜기는 이 창의 미리 보기와 내보내기에만 쓴다. 처음은 `isActiveByDefault`를 따른다(RTD54). UE의 체크는 에셋에 적혀 게임의 기본이 된다. 미리 보려고 켠 것이 게임에 남는다. 게임의 기본은 세부의 `Active By Default`로 고친다.
- 켜는 차례는 누른 차례가 아니라 에셋의 차례다. 게임이 기본 프로필을 켜는 것과 같다.
- 이름을 바꾸면 자식의 `parent`도 따른다. 창이 든 켜기와 게임 값은 이름으로 들되, 이름 바꾸기나 그 실행 취소로 이름이 바뀌면 같은 자리의 줄로 잇는다. 이을 수 없으면 켜기를 끄고 알린다. 말없이 꺼진 채 내보내지 않는다.
- 끌어서 부모와 차례를 바꾼다. 자기와 자손의 아래로도, 자손의 옆으로도 놓을 수 없다. 놓으면 부모가 돌아 나무에서 사라진다. 오른쪽 클릭: `Rename`, `Duplicate`, `Add Child`, `Unparent`, `Remove All Overrides`, `Delete`. 부모를 지우면 자식은 그 위의 부모에 붙는다.
- 빈 이름과 겹친 이름은 받지 않고 칸에 까닭을 보인다.
- 세부의 바꾸는 칸은 step과 사슬로 묶어 보인다. 행마다 칸의 이름, 값, 잇기(커브나 게임 값), 지우기가 있다. 값의 칸은 그 타입의 것이다(수, 체크, 열거형, 색이 아닌 글자). 벡터와 회전은 한 행이다. 값과 커브는 성분마다 줄 하나로 적고, 게임 값은 칸 전체에 줄 하나로 적는다(5.2절). 이을 수 없는 칸에는 잇기가 꺼지고 도움말에 까닭이 있다. 이을 수 있는 것은 `DrivenFields`의 칸과 `isEnabled`다.
- `value`에 글자로 적은 사슬이나 본이 없어졌으면 그 행을 노랗게 보인다.

**Game Values.** `Add Game Value`와 행의 목록이다. 행은 이름, 종류, 미리 보기 값, 지우기다.

- 미리 보기 값은 창이 들고 있고 에셋에 적지 않는다. 처음은 0, 거짓, 기본 회전이다. UE의 변수에는 에셋에 적힌 기본값이 있다. Rocks는 게임이 주지 않은 프레임에 `RetargetOverride::value`를 쓴다(5.2절).
- 행마다 "주지 않음"을 고를 수 있다. 게임이 그 값을 주지 않을 때의 결과를 본다.
- 지우면 같은 단계에서 프로필의 `gameValue` 칸을 비운다. `value`와 `curve`도 없는 줄은 함께 지우고 수를 알린다. 남겨 두면 줄 전체를 쓰지 않아(5.2절) 적어 둔 `value`까지 듣지 않는다.
- 이름을 바꾸면 모든 프로필의 `gameValue`가 따른다. 종류를 바꿔 잇지 못하게 된 칸은 검사가 알린다.

**Retarget Output Log.** `ValidatePoseRetarget`, 연결의 `Issues()`, 마지막 실행이 찾지 못한 커브와 게임 값, 자동 맞추기의 글이다. 줄을 두 번 누르거나 Enter를 치면 그 step, 사슬, 프로필, 본을 고른다. 실행의 글은 같은 것을 한 번만 보이고, 없어지면 지운다.

## 7.14 UE와 다른 점

| UE | 생기는 일 | Rocks |
|---|---|---|
| `Local Rotation Axes`가 `기준 · 맞출 것⁻¹`을 적는다 | 회전은 기준 뒤에 곱하므로 두 축이 맞지 않는다. 거의 모든 본이 틀어진다 | `기준⁻¹ · 맞출 것`을 적는다(7.4절) |
| 자세 에셋에서 pose를 가져올 때 골반 위의 본을 무시한다 | 루트가 돌아 있으면 골반이 틀어진다 | 기준 pose의 부모에서 본 회전을 구한다(7.3절) |
| 클립에서 가져올 때 골반에 `가져온 것 · 기준⁻¹`을 적는다 | 적용은 기준 뒤에 곱하는 것이라 골반의 회전이 틀린다 | 다른 본과 같이 `기준⁻¹ · 가져온 것`을 적는다(7.3절) |
| 가져올 프레임의 상한이 키의 수다 | 마지막 다음 프레임을 고를 수 있다 | 마지막 키까지다 |
| `Direction`이 비율 0.9 이상인 본을 모두 건너뛴다 | 긴 사슬의 마지막 마디 여럿이 맞지 않는다 | 끝 본만 건너뛴다(7.4절) |
| 척추를 쪽마다 이름의 비슷함으로 찾는다 | 척추의 이름이 다르면 손가락의 방향으로 골반을 돌린다 | 짝과 골반의 자손인지를 본다(7.4절) |
| 골반을 고른 채 맞추면 맞추면서 "지원하지 않는다"고 알린다 | 된 것을 안 됐다고 본다 | 맞추고 알리지 않는다 |
| 골반 높이 고치기가 실행 취소에 남지 않는다 | 되돌릴 수 없다 | 한 단계다 |
| 원본 사슬을 지우면 첫 op의 짝만 고친다 | 나머지 op에 없는 사슬이 남는다 | 짝이 에셋에 하나다 |
| `Mesh` 맞추기가 본마다 모든 정점의 가중치를 다시 모은다 | 본의 수만큼 같은 일을 한다 | 정점마다의 주인 본을 한 번만 구한다 |
| rig의 사슬이 바뀌면 열려 있는 창이 이 에셋을 고친다 | 말없이 바뀐다. 창이 닫혀 있었으면 이름이 바뀐 사슬의 설정을 버린다 | 알리고, 누르면 한 단계로 고친다(7.6절) |
| 연결하지 못하면 op 목록이 꺼진다 | 잘못을 고칠 곳이 잠긴다 | 늘 고칠 수 있다 |
| override set의 체크를 에셋에 적는다 | 미리 보려고 켠 것이 게임에 남는다 | 창에만 둔다 |
| 디버그 그리기를 에셋에 적는다 | 표시만 바꿔도 에셋이 바뀐다 | 창에만 둔다 |
| 0.25초가 넘는 프레임이면 재생 빠르기와 상관없이 기억을 지운다 | 열 배로 틀면 발 고정이 없는 것처럼 보인다 | 빠르기를 곱해 견준다(7.7절) |
| override set을 자기 자식의 옆으로 끌 수 있다 | 부모가 돌아 나무에서 사라진다 | 막는다(7.13절) |
| override set을 지우면 자식에 없는 부모가 남는다 | 자식이 나무에서 사라진다 | 그 위의 부모에 붙인다 |
| 내보내기에서 이름이 겹치면 번호를 붙인다 | 어느 것이 새것인지 모르는 에셋이 쌓인다 | 만들지 않고 까닭을 보인다(6.1절) |

## 7.15 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| RTG8a | 에셋의 칸(7.2절), `TargetPoseField`, pose 고치기(7.3절), 프로필과 게임 값 고치기(이름, 부모, 지우기) | — |
| RTG8b | 자동 맞추기, 바닥, 골반 높이(7.4절), 클립에서 pose 만들기 | RTG8a |
| RTG8c | 함께 쓸 것을 `RigShared`로 옮기기, `AnimationPreview`의 둘째 캐릭터, 뼈대 둘 그리기, `RetargetVariants`의 경고 끄기 | IK6 |
| RTG8d | 상태, 고름, 기록(실행 취소), 창과 툴바, 에셋 세부, Output Log, 에셋 만들기, 재생과 Asset Browser, 디버그 그리기 | RTG8a, RTG8c |
| RTG8e | Step Stack, 사슬 짝, rig가 바뀐 뒤의 `Update Chains`, step 세부, step의 시간 | RTG8d |
| RTG8f | pose 고치는 모드, 고르기와 끌기, Hierarchy, pose 메뉴와 물음 창, 본의 Transforms | RTG8b, RTG8d |
| RTG8g | Profiles, Game Values | RTG8e |
| RTG8h | 내보내기(7.10절), 객체를 받는 `ClipRetargetRequest`, 템플릿의 뺄 본과 고정할 본, `Retarget Animations` 창, 발 속도 커브(7.11절) | RTG8g |
| RTG8i | 영어 문구 표, 아이콘, 창의 자기 점검, 화면을 UE와 견주기 | 모두 |

`EditorAnimation`은 `PoseRetarget`, `PoseRetargetTools`, `MeshTools`에 기대게 된다. 메시의 정점은 `SectionSourceOf(mesh, 0)`이 고른 원본을 `MeshSource::Load`로 열어 `Positions()`와 `SkinWeights` 속성에서 읽는다.

남는 일: 자세 에셋이 생기면 pose 가져오기와 내보내기, AnimationBlend 옮기기(6장), 리타깃 에셋의 썸네일(두 메시를 그린다).

## 7.16 시험

- **자동 맞추기.** 방식마다: 같은 뼈대에서 한쪽을 무작위로 돌려 두고 맞추면 재는 것(방향, 축)이 상대와 같다. `Local`과 `Global`은 기준 축이 서로 다르고 서로 바꿔 곱할 수 없는 두 뼈대로 시험한다. 척추의 이름이 `Torso`이고 `Pinky`가 있는 뼈대에서 골반이 손가락을 보지 않는다. 원본의 크기 설정이 100일 때와 1일 때 적는 값이 같다. 사슬의 끝 본, 길이가 0인 사슬, 본 수가 다른 짝, 짝이 없는 본, 척추가 없는 골반, 묶인 정점이 없는 본, 정점이 없는 메시.
- 골라 맞추기는 고르지 않은 본의 줄을 바꾸지 않는다. 모두 맞추기를 두 번 해도 결과가 같다. 바닥 맞추기를 두 번 해도 같다.
- **pose 고치기.** 이름이 겹칠 때, 프로필과 `AdditivePose` step과 그 칸을 바꾸는 프로필의 `value`가 따르는 이름, `Default Pose`가 이미 있는데 기준 pose를 골라 고칠 때, 기준 pose에서 시작한 편집이 한 단계인지, 메시에 없는 본의 줄이 남는지, 루트가 돌아 있는 클립에서 만든 pose로 선 자세가 그 프레임과 같은지.
- **미리 보기.** 대상의 자세가 `RetargetRunner`를 바로 부른 것과 같다. 원본의 프레임과 대상의 프레임이 같다. 되감기, 반복, 재생 막대 끌기에서 기억이 지워지고, 열 배로 틀어도 지워지지 않는다. 루트 모션 클립의 미리 보기가 내보낸 클립의 같은 프레임과 같다. 값을 끄는 동안 고정한 발이 이어지고 로그에 경고가 쌓이지 않는다. 메시를 바꾸는 중, 메시의 본이 바뀐 뒤, 한쪽 메시가 없을 때, 프로필 바꾸기.
- **모드.** 오간 뒤 재생 시간이 이어진다. 섞기의 0, 0.5, 1. 끄는 동안 에셋이 바뀌거나 지워지거나 창이 닫힌다.
- **고르기와 끌기.** 쪽마다의 기억, 부모와 자식을 함께 돌리기, 골반이 아닌 본의 이동은 회전으로 바뀜, 배율이 있는 대상에서 기즈모의 자리, 읽기만 하는 에셋.
- **목록.** step을 더하기, 옮기기(경계 밖, 다른 IK step 안), 지우기, 이름 바꾸기가 프로필과 함께 한 단계다. 사슬 짝의 여러 줄 고치기, 거르기, 자동 잇기 넷.
- **rig의 사슬.** 이름 바꾸기, 두 사슬의 맞바꾸기, A→B와 C→A를 함께, 두 번 바꾼 뒤 한 번 누르기, 본도 바뀐 사슬, 지운 사슬에 고친 값이 있을 때의 물음, 두 쪽이 같은 rig, rig를 읽지 못할 때 다른 명령이 되는지, 다른 step을 고쳐도 사슬의 줄이 그대로인지.
- **프로필.** 부모를 바꾸기(자기, 자손의 아래, 자손의 옆), 부모 지우기, 켠 채 이름을 바꾸고 되돌리기, 게임 값을 지운 뒤 남는 `value`, pose를 바꾸는 프로필을 켠 채 pose를 고칠 때 적히는 곳, 벡터와 회전의 한 행이 성분마다 적힘, 잇기, 바꿀 수 없는 칸이 메뉴에 없음, 미리 보기의 켜기가 에셋을 바꾸지 않음.
- **내보내기.** 화면에서 본 프로필과 게임 값이 요청에 들어간다. 까닭마다의 글, 취소, 저장하지 않은 rig와 메시, 쉬는 사슬이 있을 때의 물음, 열려 있는 클립을 덮어쓴 뒤의 실행 취소, 저장하지 않는 리타깃 객체.
- 자기 점검: 예제 에셋으로 창을 열고 탭마다, 모드마다 화면을 그린다(`NewAsset.PoseRetarget`, `Sample.PoseRetarget`).
