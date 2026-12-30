# Rocks Strata — 56. 클래스 고르기 창(CP1 상세 설계)

[목차](README.ko.md)

## 56. 클래스 고르기 창(CP1 상세 설계)

기반 타입의 하위 클래스 하나를 고르는 모달 창이다. 어느 에디터 모듈이나 쓴다. 첫 사용자는 지형의 edit layer 더하기다([지형](../Terrain/08-EditLayerTools.ko.md) 8.11.3절 TN9b).

상태: 개정 1(2026-12-24 — 설계와 구현).

### 56.1 확인한 UE 5.8 사실

| 사실 | 근거 |
|---|---|
| `SClassPickerDialog::PickClass(제목, 옵션, 고른 클래스, 에셋 타입)`이 모달 창을 열고 고른 결과를 돌려준다. 폭 610, 클래스 목록의 높이 상한 320이다 | `UnrealEd/Private/SClassPickerDialog.cpp:141, 212, 220` |
| 단추는 Select(강조)와 Cancel이다. 고른 것이 없으면 Select가 숨는다. Enter는 Select, Esc는 Cancel이다 | 같은 파일 `183–199, 399–430` |
| 목록은 Class Viewer다. 검색 상자가 있고, 거르기(`IClassViewerFilter`)로 후보를 정한다. Deprecated와 Hidden 클래스는 빠진다 | `ClassViewer/Private/SClassViewer.cpp:1088` |
| 이름은 옵션 `NameTypeToDisplay`에 따라 표시 이름이나 C++ 이름이다 | `ClassViewer/Public/ClassViewerModule.h` |

### 56.2 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| STD406 | 결과는 콜백으로 준다. 창을 닫거나 취소하면 부르지 않는다 | Rocks의 모달 창은 부르는 쪽을 멈추지 않는다(`CustomDialog`) |
| STD407 | 목록은 나무가 아니라 표시 이름 순서의 한 줄 목록이다 | 고를 수 있는 것만 보인다. UE의 나무는 고를 수 없는 부모를 자리로 보인다. 기반이 정해진 고르기에서는 후보가 적다 |
| STD408 | 후보 모으기(`CollectClassChoices`)를 창과 나눈다 | 메뉴나 Inspector도 같은 규칙의 목록을 쓸 수 있다 |
| STD409 | 고른 것이 없으면 Select를 숨기지 않고 끈다 | 단추의 자리가 움직이지 않는다 |
| STD410 | "Common" 묶음은 두지 않는다 | UE에서도 에셋 만들기의 프로젝트 설정에서만 온다. 쓰는 곳이 생기면 더한다 |

### 56.3 후보

`CollectClassChoices(types, base, filter, out)`(`EditorFramework/ClassPicker/ClassChoices.h`).

- `base`와 그 하위 클래스 가운데 `Abstract`, `Deprecated`, `HiddenInPicker`가 아닌 것이다. `base` 자신도 구체 클래스면 든다.
- `filter`는 더 거르는 함수다. 묶지 않으면 모두 받는다.
- `ClassChoice {type, name, help, icon}`: 표시 이름, 도움말(없으면 빈 글), 클래스 아이콘(`ClassIcons`)이다.
- 차례는 원문 표시 이름(ASCII 대소문자 무시), 같으면 `TypeId`다. 화면의 언어를 바꿔도 차례가 그대로다.

### 56.4 창

`ClassPickerDialog::Open(from, types, {title, base, filter}, picked)`. `from`이 붙은 창 위에 연다. 객체 하나로 한 번만 연다.

- 위에서부터 검색 상자, 목록, 단추 줄이다. 폭 610, 목록의 높이 320이다. 목록은 걸러도 높이가 그대로라 창이 움직이지 않는다.
- 줄은 아이콘과 표시 이름이고, 툴팁은 도움말이다(없으면 이름).
- 처음 초점은 검색 상자다. 글자를 칠 때마다 거른다. 문법은 UE와 같은 필터 식의 글자 방식(`TextFilterExpression` Basic — AND, OR, NOT, 괄호, 따옴표)이고, 보이는 이름과 원문 이름을 본다. 읽을 수 없는 식은 맞는 것이 없고 상자에 까닭을 보인다.
- 고른 줄은 걸러도 보이면 그대로다. 걸러져 없어졌으면 맞는 첫 줄을 고른다. 검색 글이 비어 있으면 고르지 않은 채다.
- 위, 아래 키는 검색 상자에서 바로 고른 줄을 옮긴다. 초점은 검색 상자에 남는다.
- 줄 두 번 누르기와 Enter는 고른 클래스로 닫는다. Esc, Cancel, 창 X는 고르지 않고 닫는다.
- 후보가 하나여도 연다. 후보가 없으면 빈 목록이고 Select가 꺼진 채다.

### 56.5 시험

| 시험 | 보는 것 |
|---|---|
| `ClassChoices_*` | 추상, Deprecated, 숨김, 다른 갈래가 빠짐. 구체 `base`가 듦. `filter`. 차례. 표시 이름과 도움말. 등록되지 않은 `base` |
| `ClassPickerDialog_*` | 처음 상태(초점, 꺼진 Select), 누르기와 두 번 누르기, 검색과 고른 줄의 유지, 읽을 수 없는 식, 위아래 키, Enter와 Esc와 창 X, 콜백은 한 번, 두 번 열기 |
