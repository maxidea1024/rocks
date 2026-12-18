# 머티리얼 에디터(MaterialEditor) 설계

## 3. 그래프 화면 시각 정돈

사용자 지시(2026-12-13): 그래프 화면이 NodeGraphProcessor(github.com/alelievr/NodeGraphProcessor — Unity GraphView 기반)처럼 전반적으로 깔끔하게 정돈되어야 한다. 지금 기본 모양(UE 값 — 굵은 10pt 제목, 9pt 핀, 밝은 청회색 제목 칸, 좁은 줄)은 작고 촘촘하다는 지적이다.

이 장은 GraphView 기본 모양을 바꾼다. 머티리얼만이 아니라 모든 그래프 편집기가 같은 모양을 쓴다.

- 대상은 `GraphNodeStyle`·`GraphCanvasStyle` 기본값, 새 모양 필드, 그리기·배치다.
- 동작(적중·몸짓·메뉴)은 바꾸지 않는다.
- 그라데이션·흐린 그림자는 계속 없다(NodeGraph GD-V31·GD-V32).

### 3.1 레퍼런스 실측

README 개요 스크린샷(`user-images.githubusercontent.com/6877923/83576832-…png`, 930×655, 1:1 확대)의 ForLoop 노드를 화소로 쟀다. 저장소 USS(`Editor/Resources/GraphProcessorStyles/*.uss`) 값도 함께 적는다.

| 항목 | 값 |
|---|---|
| 캔버스 바탕 | #101010(`BaseGraphView.uss`), 격자선은 보이지 않음 |
| 노드 테두리 | 1px #191919 |
| 제목 칸 | 높이 36px, 바탕 #363636, 아래 구분선 1px #222222 |
| 제목 글자 | 보통 굵기, 밝은 회색(가장 밝은 화소 #B4B4B4 — 글자색 약 #C4C4C4) |
| 입력 열 | 바탕 #363636 |
| 출력 열 | 바탕 #282828, 입력 열과 사이 구분선 1px #222222 |
| 핀 줄 | 높이 24px(`PortView.uss`), 좌우 안쪽 여백 4px |
| 핀 | 8×8 고리(테두리 1px, 종류 색), 연결되면 가운데 4×4 점(`PortView.uss` `#connector`·`#cap`) |
| 값 칸 | 바탕 #2A2A2A, 높이 15–19px, 반경 1–4px(`BaseNodeView.uss`) |
| 연결선 | 두께 2(hover 4), 선택 #44C0FF(`EdgeView.uss`) |
| 선택 노드 | 하늘색 테두리(#44C0FF 계열) |

### 3.2 결정(MEG1–MEG8)

- **MEG1 캔버스.**
  - 바탕은 `GraphCanvasStyle::background` 고정 색 sRGB #141414다. UE `Graph.Panel.SolidBackground`도 테마 색이 아니라 고정 그림이다(테마 칸 `ThemeSlot`은 UE `EStyleColor` 목록 그대로라 더하지 않는다). 레퍼런스 #101010보다 한 단계 밝게 해, 패널 #1E1E1E 옆에서 구멍처럼 보이지 않게 한다.
  - 격자는 남긴다(snap 격자 16 — UE와 같은 편집 기준). 선 색은 sRGB로 일반 #1A1A1A, 규칙(8칸마다) #202020, 원점 #262626이다. 가까이 봐야 보이는 정도다.
- **MEG2 노드 본문.**
  - 반경 4, 테두리 1px sRGB #191919이다.
  - 열: 입력 열 바탕 #363636(기존 `bodyColor`가 입력 열 바탕이 된다), 출력 열 바탕 #2C2C2C(레퍼런스 #282828보다 한 단계 밝게 — 캔버스를 한 단계 밝힌 것과 맞춤), 열 사이 구분선 1px #222222다.
    - 출력 핀이 없는 노드는 입력 열 바탕 하나, 입력 핀이 없는 노드는 출력 열 바탕 하나다.
  - 노드 최소 폭은 120이다. 제목이 짧은 노드끼리 폭이 들쭉날쭉하지 않게 한다.
  - 열 경계:
    - 출력 열 폭은 출력 줄 내용의 최대 폭이다(오른쪽 붙임).
    - 입력 열이 나머지를 갖는다. 그래서 제목이 두 열 합보다 넓거나 최소 폭이 더 크면 남는 폭은 입력 열에 들어간다.
- **MEG3 제목 줄.**
  - 높이는 글자 높이 + 위아래 여백 10씩이다(13pt에서 약 36). 제목 여백은 왼쪽·위·오른쪽·아래 10이다(지금 10·5·30·3 — 오른쪽 30은 UE 제목 오른쪽 아이콘 자리이고 Rocks 제목 줄에는 아이콘이 없다).
  - 바탕은 #363636 단색이고, 아래 구분선은 1px #222222다.
  - 글자는 Regular 13, 색 sRGB #C8C8C8, 왼쪽 여백 10이다.
  - 도메인 제목색(분류 색 — UE 노드 제목색)은 제목 줄 위 가장자리 2px 띠로만 보인다. 평면 단색 띠이고 제목 칸 전체를 칠하지 않는다.
  - 비활성 노드의 글자 알파는 지금 값(`disabledTitleTextAlpha` 0.3 — UE)이고, 띠는 같은 알파를 곱한다.
  - LowestDetail(멀리 축소)에서도 제목 칸 단색·위 띠·구분선은 그리고 글자만 숨긴다.
  - 위 띠와 아래 구분선은 화면에서 최소 1 장치 픽셀 두께다(개정 16 — 배율 0.3 안팎에서 2 단위 띠가 0.6px가 되어 픽셀 중심을 덮지 못하면 노드 위치에 따라 띠가 사라졌다). 노드 단위 두께가 1 장치 픽셀보다 두꺼우면 노드 단위 값을 그대로 쓴다.
- **MEG4 핀 줄.**
  - 줄 높이는 최소 24다. 값 편집기가 더 높거나 이름 아래로 내린 줄(GD-V53)은 그만큼 높다.
  - 글자는 Regular 12 sRGB #C4C4C4다. 핀–글자 간격 6, 열 안쪽 여백 좌우 8이다. 간격은 `pinLabelGap` 하나라 GD-V53의 이름–편집기 간격도 6이 된다(의도 — 간격 하나로 통일).
  - 데이터 핀은 바깥 지름 11 고리(두께 1.5 — 연결 여부와 상관없이 고리)이고, 연결되면 가운데 점(지름 4 — 배율 0.73에서도 고리와 떨어진다)이 있다.
  - 흐름 핀 그림(UE exec 화살표)은 9×12(폭×높이 — 지금 12×16과 같은 비율)로 줄인다. 끊기면 외곽선, 연결되면 채움이다.
  - 핀 그림은 SVG 아이콘에 핀 색을 칠해 그린다(NodeGraph 11.4.10절 ME0b — 도형으로 그리던 핀이 소수 확대에서 찌그러졌다).
  - 고아 핀 글자는 빨강 그대로다.
- **MEG5 값 칸.**
  - 핀 값 편집기 칸은 바탕 sRGB #262626, 테두리 1px #1A1A1A, 반경 3, 높이 18, 글자 Regular 11(`pinValueFont`)이다.
  - 칸 brush는 그래프 전용 값 칸 brush다(GraphView가 부품에 넘김 — 테마 "NormalEditableTextBox"의 보통·올림·읽기 전용 바탕과 반경을 바꾸고, 초점 외곽선 색은 테마 그대로). 높이는 글꼴 11 + 칸 여백에서 나온다(18 안팎 — 따로 고정하지 않는다).
  - 색 견본은 14×14다(지금 `pinValueSwatchSize` 16×16).
- **MEG6 선택·hover.**
  - 선택 테두리는 본문 바깥 1 간격에 2px sRGB #44C0FF(하늘색)다. UE 주황 선택(NG5c)에서 바뀌고, 다른 점으로 기록한다.
  - hover 노드는 1px #5A5A5A 테두리다. 노드 hover 상태(포인터가 노드 위)를 노드 Element에 새로 둔다. 노드는 포인터를 받지 않으므로 캔버스가 capture 없는 이동의 적중(노드·핀)으로 정해 넘긴다. 그리기만 바뀌고 배치는 그대로다.
  - 연결선 hover 강조는 NG5b2 규칙(GD-V15) 그대로다: 강조 선은 흰색 쪽으로 0.25 섞고 두께를 키우며, 나머지 선은 (0, 0, 0, 0.5) 쪽으로 섞는다(시간 곡선 그대로). 머티리얼 선은 이미 흰색이라 강조는 두께로 보인다.
- **MEG7 연결선.**
  - 두께는 데이터 2(지금 1.5 → 레퍼런스 2, `GraphDataWireThickness`), 흐름 2.5(그대로)다.
  - 색은 도메인 시각이 정한다. 기본은 출력 핀 색이고, 머티리얼은 흰색 고정이다(`GraphWireColorMode::Fixed` — UE `ActivePinColor`, 1.7절).
  - Curve 기본·Line 선택(NG5b4)은 그대로다.
- **MEG8 띠·말풍선.**
  - 오류·경고 줄은 높이 20, 글자 Regular 11(`issueFont`), 왼쪽 정렬이다. 앞에 아이콘을 둔다. 아이콘은 UiCore 공용 알림 아이콘(`ui::icons::Error`·`Warning` — `Common/Error`·`Common/Warning`, UE `Icons.Error`·`Icons.Warning`)을 줄 글자색으로 칠한다.
  - 말풍선은 바탕 #2A2A2A, 테두리 #3A3A3A, 글자 Regular 11(`bubbleFont`) #C8C8C8이다.

### 3.3 ME0 구현 범위

모양 값만 바꾸는 일이 아니다. ME0이 하는 일은 아래와 같다.

- **`GraphNodeStyle` 새 필드:**

  | 필드 | 쓰는 곳 |
  |---|---|
  | `outputColumnColor` | MEG2 출력 열 바탕 |
  | `columnDividerColor`·`columnDividerWidth` | MEG2 열 구분선 |
  | `titleDividerColor`·`titleDividerWidth` | MEG3 제목 아래 구분선 |
  | `titleStripeHeight` | MEG3 위 띠 |
  | `titleBackgroundColor` | MEG3 제목 단색(도메인 색 곱하기 `titleColorScale` 대신) |
  | `minNodeWidth` | MEG2 최소 폭 |
  | `pinRowMinHeight` | MEG4 줄 최소 높이 |
  | `hoverOutlineColor`·`hoverOutlineWidth` | MEG6 hover 테두리 |
  | `pinValueBackgroundColor`·`pinValueBorderColor`·`pinValueCornerRadius`·`pinValueFont` | MEG5 값 칸 brush·글꼴 |
  | `issueIconSize`·`issueRowHeight`·`issueFont` | MEG8 오류 줄 |
  | `bubbleFont` | MEG8 말풍선 글꼴 |

  `titleColorScale`는 지운다. 기존 필드 가운데 값이 바뀌는 것: `titleFont`·`pinFont`·`titleTextColor`·`pinTextColor`·`titlePadding`·`inputPinPadding`·`outputPinPadding`·`pinLabelGap`·`flowPinIconSize`·`dataPinIconSize`(ME0b)·`selectionOutlineGap`·`selectionColor`·`pinValueSwatchSize`·`bubbleColor`·`bubbleBorderColor`·`bubbleTextColor`.
- **`GraphCanvasStyle`:** `background`를 테마 칸에서 고정 색으로 바꾸고 격자 기본 색을 바꾼다(MEG1).
- **그리기:**
  - 열 바탕 둘과 구분선, 제목 위 띠와 아래 구분선
  - hover 테두리, 데이터 핀 고리 + 연결 점, 오류 줄 아이콘
  - LowestDetail 제목 모양
- **아이콘:** 오류 줄은 공용 `ui::icons::Error`·`Warning`을 쓴다. 핀 그림은 GraphView SVG 넷이다(ME0b).
- **배치:** 최소 폭, 열 경계(MEG2), 줄 최소 높이, 오류 줄 높이다.
- **노드 hover 상태:** 캔버스가 capture 없는 이동의 적중으로 hover 노드를 정해 노드 Element에 넘기고(`SetHovered`), 노드는 다시 그린다. 적중 규칙은 그대로다.
- **NodeGraph 문서 개정(3.4절):** 코드보다 먼저 한다.

### 3.4 대체되는 NodeGraph 결정

ME0 착수 때 NodeGraph 11.4절 문서를 먼저 고친다(스펙 먼저). 바뀐 결정에는 "MaterialEditor MEG가 대체"를 적고 새 값을 적는다.

| NodeGraph 결정 | 바뀌는 것 | 근거 |
|---|---|---|
| GD-V5 | 격자 색(UE 기본 → MEG1 값), 바탕 테마 칸 → 고정 색 | MEG1 |
| NG5b "GraphNodeStyle UE 값 그대로" 목록(11.4.2-NG5b.ko.md 21–25행) | 글꼴(제목 Bold 10 → Regular 13, 핀 9 → 12), 제목·핀 글자색(흰색 → #C8C8C8·#C4C4C4), 여백(제목 10·5·30·3 → 10·10·10·10, 핀 slot 10·4·10·4 → 8·4·8·4), 핀 그림–이름 간격 5 → 6, 흐름 핀 12×16 → 9×12 | MEG3·MEG4 |
| GD-V13 | 근사 값 가운데 본문 색·반경, 제목 모양, LowestDetail 제목 | MEG2·MEG3 |
| NG5c 선택 테두리 문단(11.4.3-NG5c.ko.md 34행) | 간격 2 → 1, 색 주황 → #44C0FF | MEG6 |
| GD-V31 | 본문 단색 하나 → 열 바탕 둘, 제목색 곱하기 → 단색 제목 + 위 띠 | MEG2·MEG3 |
| GD-V32 | 끝 문장(선택은 주황 외곽선) | MEG6 |
| GD-V33 | 핀 원 지름 10 → 고리 9 + 연결 점 4 | MEG4 |
| GD-V34 | 오류·경고 줄 높이·아이콘 | MEG8 |
| GD-V35 | 말풍선 색 | MEG8 |
| GD-V53 | 줄 최소 높이 24(내린 줄 높이 규칙은 그대로), 이름–편집기 간격 5 → 6, 글 상자 brush(테마 "NormalEditableTextBox" → 그래프 값 칸)·글꼴(핀 글꼴 → `pinValueFont`) | MEG4·MEG5 |
| GD-V54 | 색 견본 16×16 → 14×14 | MEG5 |
| GD-V15·NG5b 두께 | 데이터 연결선 두께 1.5 → 2(시간 곡선·흐림 규칙은 그대로) | MEG7 |

GD-V36·GD-V37(연결선 모양 Curve·Line)은 그대로다.

### 3.5 확인

- 갤러리 `--snapshot`과 머티리얼 에디터 캡처를 레퍼런스 스크린샷과 같은 1:1 확대로 찍어 나란히 직접 본다. 확인 항목:
  - 노드 폭 고름·제목 줄 높이·열 구분
  - 핀 고리·선택 테두리·hover 테두리
  - 격자가 눈에 거슬리지 않음
- GraphView 시험의 크기·자리 기대값(노드 측정 크기·핀 끝점)은 새 값으로 고친다. 기대값은 상수에서 계산하고, 시험에 숫자를 박지 않는다.
- UE와 다른 점(기록): 글꼴 크기·선택 색·제목 칸 색·열 바탕 둘(UE는 본문 하나)·제목색은 위 띠로만.
