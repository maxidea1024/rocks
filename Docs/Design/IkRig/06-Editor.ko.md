# IK Rig — 6. 편집기(IK6)

메시를 보며 본을 골라 목표를 만들고, 목표를 끌면 결과가 바로 보인다. 솔버의 차례를 바꾸고 켜고 끄며, 리타깃이 쓸 사슬을 만든다. 화면의 배치와 조작은 UE `IK Rig Editor`를 그대로 따른다(UE 5.8.4 `Plugins/Animation/IKRig/Source/IKRigEditor/Private/RigEditor`).

예: 사람 메시를 미리 보기로 고르고 `Auto Create Retarget Chains`를 누르면 팔, 다리, 척추의 사슬이 생긴다. `Auto Create IK`를 누르면 손과 발에 목표가 생기고 전신 솔버가 이어진다. 손의 목표를 끌면 몸 전체가 따라온다.

## 6.1 나누는 곳

| 자리 | 하는 일 |
|---|---|
| `Runtime/IkRig` | 솔버 정의가 본과 목표를 적는 칸의 표(6.2절), 목표의 미리 보기 값(6.3절) |
| `Developer/IkRigTools`(새 모듈) | 화면과 트랜잭션을 모르는 편집 함수, 사슬 이름 짐작, 대칭 본, 템플릿, 자동 만들기(6.4절, 6.5절) |
| `Editor/SkeletonView` | 본 아래에 다른 행을 거는 자리, 본마다의 강조색, 본 고르는 판(6.7절) |
| `Editor/EditorAnimation`의 `Private/Rig` | 창, 탭, 명령, 실행 취소, 미리 보기(6.6절–6.12절) |

리타깃 편집기(RTG8)는 `IkRigTools`의 템플릿, SkeletonView, 미리 보기의 pose 고치기(6.8절)를 함께 쓴다.

## 6.2 솔버의 칸

UE의 솔버는 목표 더하기, 빼기, 이름 바꾸기, 본 바꾸기, 시작 본 정하기를 저마다 가상 함수로 만든다. 늘이기 솔버의 본 바꾸기가 시작 본을 고치는 흠(1.5절)이 여기에서 나왔다. Rocks의 정의는 본과 목표를 적는 칸을 표 하나로 알린다(IKD24).

```cpp
// 팔다리 솔버다. 목표를 이으면 끝 본이 목표의 본이 된다.
IkSolverLinks LimbIkSolverDefinition::Links() const noexcept {
    static constexpr IkSolverLink fields[] = {
        IkSolverLink::StartBone("settings.startBone"),
        IkSolverLink::Goal("settings.goal", "settings.endBone"),
    };
    return {.fields = fields, .reach = IkSolverReach::BelowStart};
}
```

| 종류 | 뜻 | 쓰는 솔버 |
|---|---|---|
| `StartBone(경로)` | 시작 본 하나 | 팔다리, 늘이기, 무릎 방향, 몸통 옮기기(`bodyBone`), 전신(`rootBone`) |
| `EndBone(경로)` | 사용자가 고르는 끝 본 | 무릎 방향 |
| `Goal(경로)` | 목표 하나 | 무릎 방향 |
| `Goal(경로, 본의 경로)` | 목표 하나와, 그 목표의 본을 따르는 칸 | 팔다리, 늘이기(`endBone`), 본 정하기(`bone`) |
| `Goals(경로)` | 목표마다 한 줄인 목록. 줄에 `goal`이 있다 | 몸통 옮기기, 전신 |
| `Bones(경로)` | 본마다 한 줄인 목록. 줄에 `bone`이 있다 | 늘이기, 전신 |

- 경로는 속성 경로다. 세부 창이 같은 경로로 행을 놓으므로(6.11절) 칸이 어긋날 수 없다. 도구는 리플렉션으로 읽고 쓴다.
- `IkSolverReach`는 강조할 본을 정한다. `BelowStart`는 시작 본과 그 아래 모두다. `StartToGoals`는 시작 본 아래이면서 목표의 본이 자기 아래(자기 포함)에 있는 본이다. 전신 솔버만 뒤의 것이다. 본 정하기는 시작 본이 없으므로 `Goal`의 본에서 센다.
- `StartBone`, `EndBone`, `Goals`, `Bones`는 표에 하나씩만 둔다. `Goal`은 여럿일 수 있다.
- 표를 만들지 않은 정의(기본값은 빈 표)는 목표와 본을 잇는 명령이 꺼지고, 세부 창에서 칸을 직접 고친다. 이런 솔버가 쓰는 목표의 이름을 바꾸거나 지우면 따라 고칠 수 없다. 바꾼 뒤의 검사(6.6절)가 없는 목표를 쓴다고 알린다.
- 시험이 등록된 모든 정의의 경로를 스키마와 견준다. 게임이 더한 정의도 같은 함수(`CheckIkSolverLinks`)로 확인한다.

## 6.3 목표의 미리 보기 값

`IkRigGoal`에 편집기 전용 값 `preview`를 더한다(IKD23). 목표의 이름을 바꾸거나 지워도 따로 맞출 것이 없다.

| 칸 | 기본 | UE |
|---|---|---|
| `positionOffset`, `rotationOffset` | 0, 항등 | `CurrentTransform`과 `InitialTransform`의 차이 |
| `positionAlpha`, `rotationAlpha` | 1 | `PositionAlpha`, `RotationAlpha` |
| `mode`(`Additive`, `Absolute`) | `Additive` | `PreviewMode` |
| `sizeMultiplier`, `thicknessMultiplier` | 1, 0.7 | 같은 이름 |

- 자리는 기준 pose의 본에서 잰 차이다. component 축으로 적는다. UE는 component 자리 둘을 적고 메시를 바꿀 때마다 에셋을 고쳐 차이를 지킨다. 차이를 적으면 메시를 바꿔도 에셋이 바뀌지 않는다. 세부 창은 UE처럼 `Current`(기준 + 차이)와 `Reference`를 보인다.
- `Additive`는 지금 애니메이션의 본에 차이를 더하고, `Absolute`는 기준 자리에 차이를 더한 곳에 머문다.
- 비율은 미리 보기에만 쓴다. 게임의 비율은 값을 주는 쪽이 정한다(IKD12).
- 에셋에는 `previewSettings`(목표를 그릴지, 목표의 크기 7, 선의 굵기 0.7)를 더한다. 본의 크기는 애니메이션 창들과 같이 메시 에셋의 `boneDrawSize`를 쓴다.
- 에디터 데이터가 없는 빌드에는 칸이 없다. 쿠킹한 에셋에도 들어가지 않는다.
- UE 에셋을 다시 가져올 때는 이름이 같은 목표의 미리 보기 값과 `previewSettings`를 남긴다.

## 6.4 편집 함수(`IkRigTools`)

객체 하나를 고치고 바뀌었는지 돌려주는 함수다. 에셋을 고치는 것(`IkRigEdit.h`)과 솔버 하나를 고치는 것(`IkSolverLinkEdit.h`)으로 나눈다. 트랜잭션은 부르는 쪽이 연다. commandlet과 임포터도 쓸 수 있다.

| 일 | 에셋 | 모든 솔버 |
|---|---|---|
| 목표 더하기 | `goals`에 더한다. 이름을 고르고(아래) 본을 적는다 | 고른 솔버에 잇는다 |
| 목표 이름 바꾸기 | 목표와 그것을 쓰는 사슬 | 옛 이름을 새 이름으로 |
| 목표의 본 바꾸기 | 목표. 미리 보기의 차이는 0으로 | `Goal`이 따르는 본 칸과 `EndBone`. 목표의 옛 본과 같은 것만 |
| 목표 지우기 | 목표와 사슬의 목표 칸 | 잇기를 푼다 |
| 잇기, 풀기 | — | `Goal`에 적거나 `Goals`에 줄을 더한다. 푼 `Goal`은 따르는 본 칸도 비운다. 목표의 본과 다르면 사용자가 고른 본이므로 둔다 |
| 시작 본, 끝 본, 본 설정 | — | 칸에 적거나 `Bones`에 줄을 더하고 뺀다 |
| 본 빼기, 다시 넣기 | `excludedBones` | — |
| 골반, 루트 | `pelvisBone`, `rootBone` | — |
| 사슬 더하기, 이름, 본, 목표, 지우기, 차례, 대칭 | `chains` | — |

- 이름: 겹치면 `_1`, `_2`로 센다. 대소문자를 가리지 않고 견준다. 자기 자신은 겹친 것으로 보지 않는다. 대소문자만 바꾼 것도 바뀐 것이다(보이는 글로 견준다).
- 이름이 겹치거나 빈 목표(가져온 에셋에 있을 수 있다)를 고칠 때, 사슬과 솔버는 그 이름을 가진 첫 목표만 따른다. 둘째 것을 바꾸거나 지우면 목록의 그 줄만 바뀐다. 빈 이름은 아무것도 따르지 않는다.
- 목표의 이름은 영문자, 숫자(첫 글자 아님), `_`, `-`, `.`만 쓰고 나머지는 `_`로 바꾼다. 100자에서 자른다. 사슬의 이름은 앞뒤 빈칸만 지운다. 빈 이름은 거절한다.
- 빈 `Goal` 칸에 먼저 잇는다. 모두 찼으면 첫 칸의 목표가 바뀐다(UE와 같다).
- 사슬의 차례 맞추기(`Sort Chains`): 시작 본의 계층 차례, 같으면 이름. 메시에 없는 본은 앞으로 간다(UE와 같다).
- 사슬 여럿을 한 번에 지울 수 있다. UE는 첫 것만 지운다.

### 고른 본에서 사슬 찾기

고른 본 가운데 자식이 골라지지 않은 것이 끝 본이다. 부모가 골라져 있는 동안 위로 올라간 마지막 것이 시작 본이다. 끝 본마다 사슬 하나다.

### 사슬의 이름 짐작

1. 낱말 표로 종류를 고른다: Head, Neck, Leg(leg, hip, thigh, calf, knee, foot, ankle, toe), Arm(arm, clavicle, shoulder, elbow, wrist, hand), Spine, Jaw, Tail(tail, tentacle), Thumb, Index, Middle, Ring, Pinky, Root. 사슬의 본 이름에 가장 많이 든 종류다. 같으면 표의 앞이고, 하나도 없으면 `NewRetargetChain`이다.
2. 본 이름의 절반 넘게 `left`나 `right`가 들었으면 그쪽을 앞에 붙인다. 아니면 기준 pose에서 본들의 X의 평균으로 본다. ±1cm 안은 가운데고, 양수가 왼쪽이다.

### 대칭 본

기준 pose에서 X를 뒤집은 자리의 둘레를 넓혀 가며 본을 찾고, 그 가운데 이름이 가장 비슷한 것이다. 둘레는 뼈대를 감싸는 구의 1%에서 시작해 2%씩, 10%까지 넓힌다. 다음 가운데 하나면 그 사슬은 대칭을 만들지 않고 알린다: 본 하나라도 찾지 못했다, 찾은 본이 자기 자신이다, 두 본이 한 본으로 모인다, 찾은 시작 본이 찾은 끝 본의 조상이 아니다. UE는 구의 반지름까지 넓혀서 팔이 하나뿐인 뼈대에도 사슬을 만든다.

가운데 사슬은 건너뛴다. 이름은 Left와 Right를 바꾼다(없으면 짐작한 이름). 끝 본에 목표가 있으면 그 목표를 붙인다.

## 6.5 템플릿과 자동 만들기

알려진 뼈대 22가지의 본 이름, 부모, 사슬, 골반, 전신 솔버에 줄 본 설정을 표로 둔다(UE `IKRigAutoCharacterizer`와 같은 목록: UE4·UE5 Mannequin, Daz, Mixamo, CC4, Xsens, mGear, HumanIK, Vicon, OptiTrack, Mocopi, Advanced Skeleton, Move One, Qualisys, Fortnite의 사람과 동물 여섯, Rokoko, Rigify). 표는 `IkRigTools/Private/Templates`에 뼈대마다 파일 하나다.

UE의 표에는 잘못 적힌 곳이 있다. 시험이 표마다 본의 이름과 이어짐을 확인하므로 옮기지 않았다.

- Meshcapade: 본의 이름과 부모가 UE4 Mannequin과 모두 같아 UE에서도 골라지지 않는다. 넣지 않았다.
- Fortnite Quadruped: 꼬리의 끝 본 이름이 틀려 꼬리 사슬이 생기지 않는다. 고쳤다.
- Rokoko: 발의 뻣뻣한 정도가 손에 적혀 있다. 고쳤다. 무릎의 선호 각도는 없는 본에 적혀 있어 뺐다.
- mGear: 루트가 없는 본이다. 첫 본으로 고쳤다.
- Fortnite Amphibian의 손등 사슬 여섯, Move One의 뺄 본 하나: 없는 본이라 뺐다.

**고르기.** 본 이름에서 모두에 든 앞부분(`mixamorig:` 등)을 뺀 이름으로 견준다. 이름과 부모가 모두 맞는 본이 가장 많은 템플릿이다. 같으면 표의 앞이다(UE와 같다). 점수는 템플릿의 본 가운데 메시에 있는 비율과 부모까지 맞는 비율의 평균이고, 0.1 이하면 쓰지 않는다. UE는 메시에 없는 본도 부모가 맞다고 세어 점수가 늘 0.5를 넘는다. 그래서 모르는 뼈대도 아는 것으로 본다.

**사슬(`Auto Create Retarget Chains`).** 템플릿의 사슬마다 메시에 있는 첫 본과 끝 본으로 줄여 만든다. 하나도 없는 사슬은 뺀다. Spine, Neck, Tail은 끝 본 아래로, 이름이 0.9 이상 비슷한 자식이 있는 동안 늘린다. 골반과 루트를 함께 정한다. 루트가 없으면 첫 본이다. 있던 사슬은 모두 바뀐다. 사슬에 이어 둔 목표는 끝 본이 같은 새 사슬에 옮긴다.

**IK(`Auto Create IK`).** 템플릿의 목표가 있는 사슬마다 목표 하나를 정한다: rig의 같은 이름 사슬에 이어 둔 목표, 그 끝 본에 있는 첫 목표, 새 목표(템플릿의 이름, 겹치면 번호) 차례다. 정한 목표를 rig의 사슬에 적는다. 전신 솔버를 하나 더하고 목표를 모두 잇는다. 시작 본이 골반인 전신 솔버가 이미 있으면 더하지 않고 그 값을 맞춘다. 본 설정과 뺄 본도 있는 줄을 고친다. 값은 UE와 같다: 시작 본은 골반, `rootBehavior`는 `Free`, `pullChainAlpha` 0, `subIterations` 10, 목표마다 `chainDepth` 2, 템플릿의 본 설정(뻣뻣한 정도, 선호 각도, 뺄 본).

사슬을 만들지 않았어도 목표와 솔버는 만든다(UE와 같다). 이어 둘 사슬이 없는 목표는 Output Log에 한 줄씩 적는다. 골반이 없으면 시작 본과 그 뒤의 값을 적지 않고 알린다.

**알림.** UE와 같은 문구다.

| 때 | 글 |
|---|---|
| 사슬을 만듦 | Using {템플릿} template. Skeletal structure matches with {점수}% accuracy. |
| 맞는 템플릿 없음 | No matching skeletal template found. Characterization skipped. |
| 메시 없음(사슬 / IK) | No mesh to auto-characterize. Operation cancelled. / No mesh to create IK for. Auto FBIK skipped. |
| IK를 만듦 | Auto FBIK Successfully Setup. |
| 모르는 뼈대 | Unknown skeleton type. Auto FBIK skipped. |
| 골반이 없음 | Auto FBIK setup, but root bone was missing. Please assign a root bone manually. |

메시에 없는 템플릿 본, 부모가 다른 본, 늘린 사슬은 Output Log 탭에 한 줄씩 적는다.

## 6.6 창

```text
┌ 메뉴, 툴바: 저장·찾기 | Reset | Auto Create Retarget Chains | Auto Create IK        Asset Settings ┐
│ Hierarchy       │ Viewport                                     │ Details, Preview Scene Settings   │
│  (0.6)          │  (0.6)                                       │  (0.6)                            │
├─────────────────┤                                              ├───────────────────────────────────┤
│ Solver Stack    ├──────────────────────────────────────────────┤ Asset Browser, IK Retargeting     │
│  (0.4)          │ IK Rig Output Log (0.2)                      │  (0.6)                            │
└─────────────────┴──────────────────────────────────────────────┴───────────────────────────────────┘
       0.2                            0.8                                        0.2
```

- 숫자는 UE가 적은 비율이다. 겹친 탭은 앞에 적은 것이 처음에 보인다. Viewport의 탭 줄은 숨긴다.
- 클래스는 블렌드 창(`AnimationBlendWindow`)과 같은 모양으로 나눈다: 등록, 창, 명령, 편집, 세부.
- `Reset`: 재생을 멈추고 기준 pose를 보이며 모든 목표의 차이를 0으로 한다("Reset All Goal Transforms").
- `Asset Settings`: 세부 창에 에셋을 보인다. 에셋을 보는 동안 눌린 모양이다.
- 메시가 없으면 `Auto` 둘은 눌리고, 까닭을 알린다(UE와 같다).

**실행 취소.** 사용자의 동작 하나가 기록 하나다. 에셋과 솔버 여럿을 고치는 동작은 한 Transaction에 넣는다. 솔버를 만들고 지우는 것은 [63장](../RocksStrata/63-AssetSubobjects.ko.md)의 진입점을 쓴다: 목록을 먼저 고치고 지우기는 마지막이다. 중간에 실패하면 모두 되돌린다. 실행 취소 뒤에는 고른 것 가운데 없어진 것만 뺀다.

**읽기만 하는 에셋.** 엔진의 것처럼 고칠 수 없는 에셋이면 고치는 명령, `Auto` 둘, 이름 바꾸기, 끌어 놓기, 지우기가 처음부터 꺼진다. 묻고 나서 실패하지 않는다. 목표를 끌어 rig를 시험하는 것은 된다. 이 창에서만 보이고 적지 않는다. 놓은 값은 `Reset`을 누르거나 에셋이 바뀔 때까지 남는다.

**검사.** 에셋이나 메시가 바뀔 때마다 `ValidateIkRig`와 연결 결과(`IkRigBinding::Issues`)를 본다. 솔버의 것은 솔버 목록에, 모두는 Output Log에 보인다. 저장은 막지 않는다. 창이 사본을 만들 때는 엔진 로그에 적지 않는다(`BuildIkRigTemplate`에 적지 않는 길을 더한다). 값을 끄는 동안 같은 경고가 쌓이기 때문이다. Output Log 탭도 목록이 바뀔 때만 다시 적는다.

## 6.7 SkeletonView에 더하는 것

| 더하는 것 | 내용 |
|---|---|
| 본 아래의 다른 행 | `SkeletonItemKind::Extra`. 이름 대신 번호(`uint32`)로 가린다. `SkeletonItemRef`, 행의 키, `KeepIn`이 모두 번호를 본다. 번호는 쓰는 쪽이 나눠 준다. `SkeletonModel::SetExtras`가 부모(본이나 다른 Extra, 없으면 맨 위), 글과 함께 받는다. 찾기, 펼치기, 여러 개 고르기, 보이게 하기는 본과 같은 길이다. 행의 모양과 메뉴는 지금 있는 이어받기 자리에서 정한다 |
| 거르기 | `SkeletonTreeView`에 항목마다 감출지 묻는 가상 함수(`IsItemHidden`)를 더한다. 답은 `SkeletonTreeFilter`의 `hidden`으로 넘어가고, 보이는 자손이 있으면 자리는 남는다. 지금은 본과 소켓의 정해진 거르기뿐이다 |
| 찾기 | 항목이 찾는 글에 맞는지 묻는 가상 함수(`IsItemFound`)를 더한다. 답은 `SkeletonTreeFilter`의 `found`로 넘어간다. 기본은 지금과 같이 이름에서 찾는다. 목표를 본 이름으로도 찾으려면 이것이 있어야 한다 |
| 이름 열 | 머리글과 폭 비율을 `SkeletonTreeView::Args`로 받는다(비면 "Name", 0.5) |
| 강조색 | 본마다의 색을 `SkeletonViewFrame`에서 `SkeletonViewPainter`를 거쳐 `DrawSkeletonJoints`까지 넘긴다(비면 지금과 같다). 차례는 고른 본, 강조, 고른 본의 자손이다. 강조한 본은 "고른 본만 그리기"에서도 그린다. 이것이 처음 값이라 그러지 않으면 강조가 보이지 않는다 |
| 본 고르는 판 | `EditorMesh`의 `SkeletonBonePicker`와 행을 옮긴다. `SkeletonState` 대신 모델과 바뀜 알림만 주는 `SkeletonModelSource`를 받는다. `SkeletonTreeSource`도 이것을 이어받는다. 스켈레톤에 없고 메시에만 있는 본을 보일지 고른다(rig는 보인다). 메시 편집기도 이것을 쓴다 |

메시 편집기와 지금의 애니메이션 창들은 `Extra`를 넣지 않으므로 달라지지 않는다.

## 6.8 미리 보기

`AnimationPreviewPanel`을 쓴다. 기본은 기준 pose이고, Asset Browser에서 고른 에셋을 재생한다.

**한 프레임.** 재생하는 캐릭터는 보이지 않게 두고 애니메이션만 계산한다. 그 자세를 복사해 `IkRigRunner`로 풀고, 푼 자세를 화면의 캐릭터에 보인다(IKD27). 지금 다른 World의 캐릭터를 따라 하는 길(`AnimationPreviewFollower`, `DebugShowPose`)과 같으므로 컴포넌트에 새 함수가 필요 없다.

```cpp
preview.SetPoseEdit(AnimationPreview::PoseEdit::CreateRaw(this, &IkRigPreview::Solve));
// Drive → 숨긴 캐릭터의 자세 복사 → Solve(pose) → 화면의 캐릭터. 한 프레임도 늦지 않는다.
```

- `Solve`는 부모 기준 자세를 받아 고친다. component 기준으로 바꾸어 보이는 일은 `AnimationPreview`가 한다.
- 숨긴 캐릭터는 늘 LOD 0으로 계산한다. 화면의 캐릭터는 고른 LOD를 보인다. 낮은 LOD를 골라도 손가락의 목표가 쉬지 않는다.
- 화면의 캐릭터는 숨긴 캐릭터의 자리(root motion)를 따라간다.
- 본의 수나 차례가 바뀐 메시(다시 가져오기)에는 옛 연결을 쓰지 않는다. 메시의 세대가 바뀌면 그 프레임에 다시 연결한다.

- 메시를 고르고 에셋에 적는 것은 그대로 된다. `SetFollowing`으로 다른 캐릭터를 볼 때와 다르다.
- 뼈대 그리기, 본 고르기, 카메라 맞추기는 푼 자세를 쓴다.
- rig를 고치면 사본을 다시 만들고 연결한다. 값만 바뀌었는지 가리지 않는다. 만드는 값은 사람이 끄는 속도에서 충분히 작다. 솔버의 기억은 지워진다.
- 목표를 끄는 동안에는 차이를 창이 들고 있고 에셋은 그대로다. 사본을 다시 만들지 않고 목표의 값만 준다. 놓을 때 한 번 적는다(블렌드 창의 `BeginEdit`, `EndEdit`과 같다). 끄는 동안 에셋이 바뀌었으면 적지 않고 알린다. 창을 닫거나, 메시를 바꾸거나, 초점을 잃으면 그만둔다.
- 끄는 동안 Delete와 rig를 고치는 명령은 듣지 않는다.
- 메시에 없는 본은 그 솔버만 쉰다(IKD5). UE는 그런 메시를 거절한다.
- 메시를 바꾸면 재생하던 에셋, 자리, 재생 여부를 잇는다. 새 메시의 스켈레톤과 맞지 않는 에셋이면 기준 pose로 돌아간다.
- `IkRig`에는 스켈레톤이 없다. 지금의 미리 보기 판은 스켈레톤이 비면 메시를 보이지도 고르지도 못한다. `AnimationPreviewAsset`에 "스켈레톤을 가리지 않음"을 더하고 메시를 찾는 곳, 고를 수 있는지 보는 곳, 모으는 곳이 모두 이것을 본다. Asset Browser는 지금 메시의 스켈레톤으로 거른다.
- 에셋의 `previewMesh`가 바뀌면(세부 창, 실행 취소) 화면의 메시도 바뀐다. 가운데의 `Select Preview Mesh`는 에셋에도 적는다.

**테두리.** 메시나 쓸 수 있는 솔버가 없으면 빨강, 잘못이 있으면 노랑, 아니면 없다. 까닭은 안내 글로도 보인다.

**Preview Scene Settings.** UE가 숨기는 것(Animation, 메시, 더 붙인 메시, 물리)은 처음부터 이 탭에 없다.

## 6.9 뷰포트에서 고르고 끌기

- 본은 목표보다 먼저 그리고, 목표는 선 상자다. 고른 목표는 초록, 아니면 노랑이다. 크기는 에셋의 크기 × 목표의 배율이다.
- 상자와 기즈모는 비율을 곱하기 전의 자리에 있다. `Additive`는 입력 자세(풀기 전)의 본 + 차이, `Absolute`는 기준 자세의 본 + 차이다. 푼 자세는 쓰지 않는다.
- 본의 강조: 솔버 목록을 마지막으로 만졌으면 첫째로 고른 솔버가 움직이는 본(6.2절)이 파랑이다. 사슬 목록이면 고른 사슬의 본이 파랑이고, 잇지 못하는 사슬은 찾은 본이 빨강이다.
- 왼쪽 클릭은 본이나 목표를 고른다. Ctrl과 Shift는 뒤집는다. 빈 곳은 모두 지우고 세부 창에 에셋을 보인다.
- 기즈모는 목표를 골랐을 때만 있다. 이동과 회전이고 크기는 없다. 자리는 마지막에 고른 목표, 로컬 축은 첫 목표의 회전이다. 고른 목표 모두를 함께 옮긴다. 새 차이 = 끌기 시작할 때의 차이 + 기즈모가 옮겨진 양이다. 재생하는 동안 본이 움직인 양은 들어가지 않는다. 끌기 하나가 기록 하나다. Escape는 되돌린다.
- F는 고른 목표와 본, 그 자식을 담는 구에 맞춘다. 고른 것이 없으면 메시다.
- Delete와 Backspace는 고른 목표를 지우고, 고른 목표 설정은 잇기를 풀고, 고른 본 설정은 지운다. Hierarchy 탭에서도 같다.

## 6.10 탭

### Hierarchy

`SkeletonTreeView` 위에 만든다. 열은 `Rig Element`(0.7)와 `Retarget Chain`(0.3 — 사슬의 이름, 골반이면 `Pelvis`).

| 행 | 부모 | 글 |
|---|---|---|
| 본 | 부모 본 | 본 이름. 뺀 본은 다른 아이콘 |
| 본 설정 | 본 | {솔버} bone settings. |
| 목표 | 목표의 본 | 목표 이름 |
| 목표 설정 | 목표 | {솔버} goal settings. |

- 본 설정과 목표 설정은 `Bones`와 `Goals`의 줄이다.
- 행의 번호는 창이 (종류, 솔버, 이름)마다 하나씩 나눠 준다. 본과 목표의 이름이 같아도(`hand_l`에 놓은 목표 `hand_l`) 섞이지 않는다. 이름을 바꾸면 번호를 새 이름으로 옮긴다. 실행 취소로 이름이 돌아가면 같은 순서의 목표에 번호를 잇는다. 그래서 고른 것과 기즈모가 남는다.
- 메시에 없는 본이나 빈 본에 붙은 목표와 설정은 맨 위에 경고 색으로 보인다. 고치고 지울 수 있다. 뷰포트에는 상자가 없다.
- 고른 솔버가 움직이는 본과 이어진 것은 보통 색 기울임꼴이고, 아니면 흐린 색이다. 솔버를 고르지 않았으면 아무 솔버에나 이어진 것이 기울임꼴이다.
- 위에는 `+` 단추(문맥 메뉴와 같은 메뉴), 찾기(`Filter Hierarchy Tree...`), 거르기: Show All Types, Show Only Bones, Show Only Goals, Show Only Bone Settings, Hide Unaffected Bones, Clear Filters.
- 처음에는 모두 펼친다. 두 번 누르면 아래까지 모두 펼치거나 접는다. F2는 목표의 이름을 바꾼다.
- 목표를 본에 끌어 놓으면 목표의 본이 바뀐다.
- Hide Unaffected Bones와 종류의 거르기는 함께 걸 수 있다. Clear Filters는 둘 다 푼다. 찾는 글은 그대로다.
- 이름을 바꾸려는 목표가 숨어 있으면 찾는 글과 거르기를 풀고 이름 칸을 연다.
- 메시가 없으면 맨 위에 초록 `Select Preview Mesh` 단추만 보인다(UE `Import Hierarchy`). 누르면 스켈레탈 메시의 목록이 열리고, 고르면 rig의 `previewMesh`로 적는다.
- Delete와 Backspace는 고른 목표와 설정을 지운다. 문맥 메뉴에는 지우기와 이름 바꾸기가 없다(UE와 같다).
- 고른 것이 없으면 메뉴의 맨 위에 `Nothing selected.`를 보인다. Set End Bone은 쓸 수 있을 때만 보인다.
- 시작 본이나 끝 본을 정하면 세부 창이 그 솔버를 보인다. 본 설정을 더하거나 지우면 고른 본을 보인다.
- Refresh Hierarchy는 미리 보기 메시의 본을 다시 읽는다. 에셋은 바뀌지 않는다.

문맥 메뉴:

| 묶음 | 항목 | 켜지는 때 |
|---|---|---|
| Goals | New IK Goal(Ctrl+N) | 고른 것이 모두 본이다 |
| Connect Goals To Solvers | Connect Goal to Selected Solver / Disconnect Goal from Selected Solver | 목표와 솔버를 골랐고, 잇지 않은(이은) 것이 있다 |
| Bone Settings | Set Start Bone, Set End Bone on Selected Solver | 본 하나와 그 칸이 있는 솔버를 골랐다 |
| | Add Settings to Selected Bone / Remove Settings on Selected Bone | 본과 `Bones`가 있는 솔버를 골랐다 |
| Exclude Bones | Exclude Selected Bone From Solve / Include Selected Bone In Solve | 넣은(뺀) 본을 골랐다 |
| Retargeting | Set Pelvis, Clear Pelvis, New Retarget Chain... | 본을 골랐다(첫 것) / 골반이 있다 / 본을 골랐다 |
| Hierarchy | Refresh Hierarchy | 메시가 있다 |

### 새 목표

1. 솔버가 하나도 없으면 "Add Default Solver" 창이 묻는다. 콤보(전신 솔버가 처음 값), `Add Solver`, `Skip`. 창을 닫으면 모두 그만둔다.
2. 고른 본마다 `<본>_Goal`을 만든다.
3. 끝 본이 그 본인 사슬이 있고 목표가 비었으면 묻는다: Assign goal, {목표} to retarget chain, {사슬}? (`Assign Goal`, `Skip Goal`).
4. 고른 솔버(1에서 만든 것 포함)에 잇고, 마지막 목표를 고른다.

물음은 기록을 열기 전에 모두 마친다. 기록은 "Add New Goals" 하나다.

물음 창은 `ui::OpenModalWindow`로 만든다. 답은 콜백으로 오므로 물음을 차례로 잇고 마지막에 적는다. 적을 때 사슬과 목표를 다시 찾아 없어진 것은 뺀다. 이름은 만드는 함수가 돌려준 것을 쓴다. 편집기 창을 닫으면 물음도 닫히고 모두 버린다. 솔버를 새로 만들었으면 그 솔버도 고른다.

### 새 사슬

"Add New Retarget Chain" 창: Chain Name(고칠 수 있음), Start Bone, End Bone, Goal(읽기만), 단추 `Add Chain`, `Cancel`, 그리고 끝 본에 목표가 있으면 `Add Chain using Goal`, 없으면 `Add Chain and Goal`. 새 목표의 이름은 `{사슬}_Goal`이다. 고른 본에서 찾은 사슬마다 한 번 묻는다. `Cancel`은 그 사슬만 뺀다. 모두 묻고 나서 기록 하나로 적는다. 고른 본이 없으면(사슬 탭의 단추) 이름이 `NewRetargetChain`이고 본이 빈 창으로 묻는다. 끝 본이 비면 `Add Chain and Goal`은 꺼진다.

목표를 새로 만들려는데 솔버가 하나도 없으면 "Add Default Solver" 창이 묻는다. 창을 닫으면 그 사슬은 목표 없이 만든다. 만든 뒤에도 고른 본은 그대로다(UE와 같다).

Mirror Chain은 고른 사슬마다 반대쪽 본의 사슬을 같은 창으로 묻는다. 이름과 본은 좌우를 바꾼 것이다. 반대쪽 본이 없는 사슬은 묻지 않고, 하나도 없으면 알린다. 새 목표는 원래 목표가 이어진 솔버에 잇는다. 목표를 하나만 쓰는 솔버에는 잇지 않고 알린다.

### Solver Stack

- 위에 `Add New Solver` 메뉴. 등록된 `IkSolverDefinition`의 파생을 표시 이름으로 늘어놓는다. 메시가 없으면 꺼진다.
- 줄: 끄는 손잡이, 켜기 체크, 굵은 `N - 이름`, 잘못의 글, 지우기 단추. 잘못이 있어도 체크는 누를 수 있다(UE는 꺼진다 — 끄고 싶은 솔버를 끌 수 없게 된다).
- 잘못의 글은 에셋의 검사가 먼저이고, 없으면 연결 결과의 첫 것이다(본의 이름을 괄호에 적는다). 꺼졌거나 잘못이 있으면 이름이 흐리다.
- 여러 개 고르기, 끌어서 차례 바꾸기, Delete와 Backspace. 새 솔버는 고르고 세부 창에 보인다. 지우면 그 자리의 다음 것(없으면 앞의 것)을 고른다. 고르지 않은 줄의 지우기 단추는 고른 것을 바꾸지 않는다.
- 끄는 것은 하나만 골랐을 때다. 줄의 위 반에 놓으면 그 앞, 아래 반이면 그 뒤로 간다. 놓을 자리에 선이 보이고, 차례가 그대로인 자리에는 놓을 수 없다.

### IK Retargeting

- 맨 위에 `Pelvis:`와 `Root Motion:` 본 고르개.
- `Add New Chain` 단추, 찾기(`Filter Chain List...` — 이름, 본, 목표), 거르기: Hide Single Bone Chains, Show Only IK Chains, Show Only Chains Missing Bones, Clear Filters.
- 열: Chain Name(고치는 칸. Enter나 초점을 잃을 때 확정하고 Escape는 되돌린다), Start Bone, End Bone(본 고르개), IK Goal(콤보. 첫 항목 None), Delete Chain.
- 문맥 메뉴 Chains: Mirror Chain, Sort Chains. Mirror는 사슬마다 새 사슬 창을 열고, 목표를 새로 만들면 원래 목표가 이어진 솔버 가운데 `Goals`가 있는 것에 잇는다. 목표가 하나뿐인 솔버에 이으면 원래 팔다리의 목표가 바뀌므로 잇지 않고 알린다. 묻는 법과 기록은 새 사슬과 같다.
- 메시에 없는 본과 잇지 못하는 두 본은 경고 색과 툴팁으로 보인다.
- 본 고르개는 단추 안의 이름과 아래 화살표이고, 누르면 `SkeletonBonePicker`가 열린다. 미리 보기 메시의 본을 보인다(스켈레톤에만 있는 본과 가상 본은 없다). 메시가 없으면 고르개, 목록, `Add New Chain`이 꺼진다.
- 처음에 고른 사슬은 없다. 거르기가 감춘 사슬은 고른 채로 남고, 다시 보이면 고른 줄로 보인다. 그래서 세부 창이 바뀌지 않는다.
- 오른쪽 단추는 고르지 않은 줄이면 그 줄만 고르고 메뉴를 연다.

사슬의 이름을 바꾸면 이 rig를 쓰는 리타깃 에셋의 짝과 어긋난다. 열려 있는 리타깃 편집기가 `RenameRetargetChain`을 부르는 일은 RTG8이 한다. 닫혀 있는 에셋은 다음에 열 때 검사가 알린다(UE와 같다).

### Asset Browser와 Output Log

- Asset Browser: 지금 메시의 스켈레톤을 쓰는 AnimationClip, AnimationComposition, AnimationBlend. 두 번 누르면 재생한다.
- Output Log: `MessageLogListView`에 이 창의 글만 보인다. 잘못의 목록과 자동 만들기의 글이다. 줄을 두 번 누르거나 Enter를 치면 그 솔버, 목표, 사슬을 고른다.

## 6.11 세부 창

같은 종류만 함께 보인다. 여러 종류를 골랐으면 첫째와 같은 것만이다.

| 고른 것 | 보이는 것 |
|---|---|
| 본 | Selection(Selected Bone, 읽기만) → Transforms(읽기만. 상대·월드, 복사) |
| 목표 | Goal Settings(이름, 본, 비율, 미리 보기 방식) → Transforms(Current는 고칠 수 있다) → Viewport Goal Settings(크기, 굵기) |
| 솔버 | `isEnabled`와 `settings`의 칸. 목표와 본의 목록은 접어 둔다 |
| 목표 설정, 본 설정 | `settings.goals[i]`, `settings.bones[i]`. 이름 칸은 읽기만 한다 |
| 사슬 | 이름(고칠 수 있다)과 본, 목표(읽기만) |
| 에셋 | Preview Mesh, 목표 그리기, 목표의 크기와 굵기 |

솔버와 에셋은 객체이므로 Inspector가 바로 보인다. 목표, 사슬, 설정은 배열의 줄이라 여러 개를 고르면 대상마다 경로가 다르고, Inspector의 행은 경로 하나를 모든 객체가 함께 쓴다. 그래서 둘로 나눈다.

- **목표 설정, 본 설정**: 줄마다 대리 객체를 만들어 보인다(`AssetStructEditing`, EditorBackend. UE의 `UIKRigStructWrapperBase`). 그래프 노드의 대리 문서(`GraphNodeDocument`, MaterialEditor 7장)를 함께 쓴다. struct가 무엇이든 되므로 게임의 솔버와 리타깃 연산(RTG8)에도 쓴다. 여러 개 함께 고치기, 범위, `EnableIf`, 되돌리기 화살표(기준은 struct의 기본값)가 그대로 된다. 대리 값을 고치면 에셋 명령 하나로 쓰고, 끄는 동안에는 열린 Transaction 하나에 계속 쓴다. 에셋이 다른 길로 바뀌면 다시 읽는다.
- **목표, 사슬, 본**: 이름을 바꾸거나 본을 옮기면 다른 객체도 바뀌고 Transforms 칸도 있어서, 컴포지션의 세부 창처럼 칸을 따로 짓는다(`AnimationCells`).

둘 다 번호가 아니라 이름(설정은 솔버와 이름)을 들고 있다가 읽고 쓸 때 번호를 찾는다. 초점을 잃으며 늦게 오는 값도 다른 줄에 적히지 않고, 줄이 없어졌으면 버린다. 이름은 하나를 골랐을 때만 고칠 수 있다.

이름과 본의 칸을 고치면 6.4절의 함수를 부른다. 보통 쓰기로는 솔버와 사슬이 옛 이름을 가리키게 된다. 목표의 `bone`과 솔버의 본 칸은 본 고르개로 보인다.

### Transforms

UE `FIKRigGenericDetailCustomization`의 행이다(`IkRigTransformRows`).

- 첫 행은 보일 자세를 고르는 여러 고름 단추 Current와 Reference다. 처음은 Current만이고, 창이 열려 있는 동안 남는다. 켜진 것마다 펼침 행 하나와 Location, Rotation, Scale 행이 있다.
- 목표의 값은 메시 공간이다. Current는 기준 자세의 본에 차이를 더한 자리이고(6.3절, 끄는 동안에는 끄는 값), 자리와 회전을 고칠 수 있다. 칸에 친 값은 차이로 바꿔 적는다. 바꾸지 않은 성분은 시작할 때의 값을 그대로 쓴다. 이미 그 값이면 적지 않는다.
- 목표의 배율은 에셋에 없으므로 본의 배율을 보이기만 한다. UE는 고칠 수 있는 것처럼 보이고 아무 데도 쓰지 않는다.
- 본의 Current는 화면에 보이는 캐릭터의 푼 자세다. 메시가 로드되기 전에는 기준 자세다. 행마다 이름 뒤의 단추로 부모에서 본 값과 메시 공간의 값을 오간다. 처음은 부모에서 본 값이고 Current와 Reference가 따로 기억한다. Shift, Ctrl, Alt와 함께 누르면 세 행이 함께 바뀐다.
- 여러 개를 고르면 같은 값만 보이고, 친 값은 모두에 적는다. 이때 끌기는 꺼진다. 모두 한 자리에 모이기 때문이다.
- 되돌리기 화살표는 차이가 있을 때 나오고 차이를 지운다. 복사와 붙이기는 행과 펼침 행에 있고 글은 메시 편집기의 본과 같다. 붙일 때 배율은 무시한다.
- 메시에 없는 본의 목표는 빈 칸이고 꺼진다.

칸을 끄는 일과 기즈모를 끄는 일은 창의 `IkRigGoalDrag` 하나를 함께 쓴다. 한쪽이 끄는 동안 다른 쪽은 잡히지 않는다. 끄는 동안에는 미리 보기만 바뀌고 놓을 때 기록 하나를 남긴다. 끄는 동안 rig나 고른 것이 바뀌면 버린다.

변환 행의 셈, 복사하는 글, 공간 단추는 메시 편집기(MeshEditor 17.13절)의 것을 SkeletonView로 옮겨 함께 쓴다: `TransformRowNumbers`, `SharedRowNumbers`, `BoneTransformText`, `TransformSpaceButton`. 이름 뒤의 단추와 펼침 행의 도움말은 Inspector의 `InspectorCustomRow::makeNameExtension`과 `InspectorCustomGroup::toolTip`으로 준다.

## 6.12 에셋 만들기

- Add 메뉴의 Animation 범주 아래 Retargeting에 "IK Rig". 기본 이름 `IK_NewIKRig`. 묻지 않고 빈 에셋을 만든다.
- SkeletalMesh의 문맥 메뉴 Create 아래 "IK Rig": 이름은 `IK_` + `SK_`를 뺀 메시 이름이고 `previewMesh`를 채운다.
- 아이콘은 SVG로 새로 그린다: 본(뺀 것, 설정이 있는 것), 목표, 솔버, 자동 사슬, 자동 IK, 에셋.

## 6.13 UE와 다른 점

| UE | Rocks |
|---|---|
| 목표를 본에 끌어 놓아도 바뀌지 않는다(끌고 온 목표가 올바른지 거꾸로 본다) | 바뀐다 |
| `Sort Chains`를 실행 취소할 수 없다 | 기록한다 |
| Delete가 고른 사슬 가운데 첫 것만 지운다 | 모두 지운다 |
| 고른 사슬이 없으면 목록을 맞출 때마다 첫 사슬을 스스로 골라 세부 창을 빼앗는다 | 사용자가 고른 것만 고른다 |
| 본이 모자란 메시를 거절한다 | 열고, 쉬는 솔버를 알린다 |
| 경고가 있는 솔버는 켜기 체크가 꺼진다 | 누를 수 있다 |
| 무릎 방향 솔버가 움직이는 본을 번호의 크기로 정해 옆 가지의 본이 섞인다 | 계층으로 정한다 |
| 모르는 뼈대에도 템플릿의 점수가 0.5를 넘어 엉뚱한 사슬을 만든다 | 만들지 않고 알린다 |
| 솔버를 위로 끌면 한 칸 덜 올라간다 | 놓은 자리로 간다 |
| 본 여러 개에 한 일이 실행 취소 기록 여러 개가 된다 | 하나다 |
| 본의 크기를 rig 에셋에 적는다 | 애니메이션 창들과 같이 메시 에셋에 적는다 |
| 세부 창에서 목표의 배율을 고칠 수 있는 것처럼 보인다 | 꺼진 칸이다 |
| 목표의 자리를 component 자리로 적는다 | 기준 pose와의 차이로 적는다 |
| 목표의 본을 바꾸면 목표가 옛 본의 자리에 남아 몸을 끈다 | 새 본의 자리로 간다 |
| 목표의 본을 바꾸거나 잇기를 풀면 사용자가 따로 고른 본도 덮는다 | 목표의 본과 같을 때만 따라간다 |
| 대칭 사슬의 목표를 팔다리 솔버에 이어 원래 팔의 목표를 바꾼다 | 목표가 여럿인 솔버에만 잇는다 |
| `Auto Create IK`를 다시 누르면 같은 목표를 푸는 솔버가 또 생긴다 | 있는 것을 맞춘다 |
| 본에 `<본>_Goal`이 이미 있으면 새 목표를 만들지 않는다 | 번호를 붙여 만든다 |
| 물음 창을 기록 가운데에서 열어, 그만두면 반만 남을 수 있다 | 모두 묻고 나서 적는다 |
| 목표마다 게임에 내보일 칸을 고른다(`Expose Position` 등) | 노드가 핀을 고른다(IKD15) |

## 6.14 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| IK6a | 솔버의 칸(6.2절), 미리 보기 값(6.3절), 모듈 `IkRigTools`의 편집 함수, 사슬 이름, 대칭(6.4절) | — |
| IK6b | 템플릿과 자동 만들기(6.5절) | IK6a |
| IK6c | SkeletonView에 더하는 것(6.7절) | — |
| IK6d | 편집기의 기록, 에셋 종류와 만들기, 창이 함께 쓰는 고름(본, 목표, 솔버, 사슬, 마지막으로 만진 목록), 창과 툴바, 세부 창, Output Log | IK6b, IK6c |
| IK6e | 미리 보기와 뷰포트 조작(6.8절, 6.9절), `Reset`, 연결 결과의 검사, Asset Browser, Preview Scene Settings | IK6d |
| IK6f | Solver Stack, IK Retargeting 탭 | IK6d |
| IK6g | Hierarchy 탭, 새 목표와 새 사슬의 물음 창 | IK6e, IK6f |
| IK6h | 영어 문구 표, 아이콘, 창의 자기 점검, 화면을 UE와 견주기 | 모두 |

## 6.15 시험

- 솔버의 칸: 등록된 모든 정의의 경로가 스키마에 있고 종류가 맞다. 다른 모듈(`IkRigTestFixtures`)의 정의도 같다.
- 편집 함수: 솔버 여섯마다 잇기, 풀기, 이름, 본 바꾸기. 늘이기 솔버에서 목표의 본을 바꿔도 시작 본은 그대로다. 겹친 이름, 쓸 수 없는 글자, 100자.
- 겹친 이름과 빈 이름의 목표: 둘째 것을 바꾸거나 지워도 사슬과 솔버가 그대로다. 대소문자만 바꾸기.
- 사슬: 가지가 갈라진 고르기, 본 하나, 가운데·왼쪽·오른쪽 이름, 대칭(같은 자리에 돕는 본이 여럿인 뼈대, 팔이 하나뿐인 뼈대).
- 템플릿: 22가지의 표로 만든 뼈대마다 자기가 뽑히고 점수가 1이다. 앞부분이 붙은 이름, 본이 빠진 뼈대, 척추가 하나 더 있는 뼈대, 아무것도 아닌 뼈대. 만든 rig에 `ValidateIkRig`의 잘못이 없고 손의 목표를 옮기면 손이 닿는다.
- 실행 취소: 동작마다 한 번 되돌리면 에셋 전체가 처음과 같고, 다시 실행하면 같다. 솔버 지우기는 같은 handle로 되살아난다. 가운데에서 실패시키면 그대로다.
- 미리 보기: 푼 자세가 `IkRigRunner`를 바로 부른 것과 같고 같은 프레임에 보인다. 메시 바꾸기, 본이 없는 메시, 본이 하나 늘어난 메시를 다시 가져오기, 낮은 LOD, 재생하는 동안 끌기(놓아도 튀지 않는다), 끄는 동안 다른 곳에서 에셋을 고치기.
- 세부 창: 늦게 온 값이 다른 목표에 적히지 않는다. 여러 개를 고른 목표의 비율과 자리를 함께 바꾼다. Transforms의 값, 끌기 하나에 기록 하나, 끊긴 끌기, 되돌리기, 복사와 붙이기, 메시에 없는 본, 본의 상대와 월드.
- Solver Stack: 메뉴로 더하기, 켜기, 지운 뒤 고르는 것, 끌어서 차례 바꾸기, 그대로인 자리와 다른 rig의 솔버를 거절하기.
- IK Retargeting: 본과 목표 고르기, 이름 바꾸기와 겹친 이름, 열마다 찾기, 거르기, 감춘 사슬, 쓸 수 없는 본, 메뉴. 두 탭 모두 메시가 없을 때와 창이 닫힌 뒤.
- 읽기만 하는 에셋: 고치는 명령이 모두 꺼지고 에셋이 그대로다.
- 창: 탭의 자리, 메뉴가 켜지는 때, 물음 창을 닫을 때 바뀐 것이 없음, 키. 창은 별도 데스크톱에서 연다.

**self-test.** RocksStrata의 셸 self-test가 창을 실제로 띄운다. 두 번 본다.

1. `NewAsset.IkRig`: 빈 rig를 만들어 연다. 탭 일곱이 열려 있고, Hierarchy와 미리 보기가 메시를 고르라고 한다. 화면은 `IkRigWindowEmpty.ppm`이다.
2. `Sample.IkRig`(`makeSample`, [애니메이션 그래프](../AnimationGraph/24-EditorWindowDetail.ko.md) 24.9절): self-test 프로젝트에 임포트한 스킨 메시를 미리 보기 메시로 적은 rig를 만든다. Set Transform 솔버, 마지막 본의 목표, 그 목표를 쓰는 사슬을 하나씩 만들고 목표를 60도 돌린다. 저장하고 다시 열어 한 번 더 본다.

둘째 검사는 먼저 목표의 차이를 0으로 쥐고(`HoldGoals`) 본이 기준 자세인지 본다. 그다음 놓아서 본이 45도 넘게 도는지 본다. 테두리나 안내 글만 보면 푼 자세가 캐릭터에 닿지 않아도 통과하기 때문이다. 화면은 `IkRigWindowSolved.ppm`, 다시 연 창의 것은 `IkRigWindowResolved.ppm`이다. 기다림의 끝은 상태가 정하고, 300초를 넘으면 실패다.
