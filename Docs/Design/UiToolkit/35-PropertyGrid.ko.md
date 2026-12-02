## 35. 이름·값 격자 — 디테일 패널 부품(UW4d3 — 9.1절)

- 상태: 설계 개정 2(2026-12-02 — 교차 검증 지적 24건 반영, 35.9). 이 장이 UW4d3의 기준이다. RocksStrata 선행 SP-UI6(디테일 패널 부품 — 이름·값 행, 범주 접기, 열 나눔)을 채운다.
- 목표: UE 디테일 패널(`SDetailsView`)의 겉모습과 행 동작을 Object 모델 없이 Element로 만든다. 리플렉션 필드 → 행 생성, `FieldHandle`, Transaction 연결은 Rocks Strata ST6 `Inspector`가 이 부품 위에 얹는다. RocksStrata 13장 SO2(겉모습을 ToolElements에 둘지)는 이 장에서 "겉모습은 ToolElements, Object 연결은 Inspector"로 확정한다 — CVar·설정 화면도 같은 격자를 쓴다.
- 위치: Developer `ToolElements`(RocksStrata 05장 5.1 — 게임 화면이 쓰지 않고 Object 모델에 닿지 않는다). 목록·분할선 보강(35.2)은 UiFramework. rocks-e8 ToolElements 이동 push 뒤 시작한다.
- 바탕: `TreeView`·`TableRowSource`(UW4w·UW4c), `Splitter`(UW4w), `SearchBox`, `ResetToDefaultButton`·`RotatorInputBox`·`TransformInputBox`(34장), 값 부품 전부(CheckBox·NumericEntryBox·VectorInputBox·ComboBox·EditableTextBox·ColorPickerButton).

### 35.1 대응표

UE 경로 접두 `PE` = `Engine/Source/Editor/PropertyEditor/Private`, `SS` = `Engine/Source/Editor/EditorStyle/Private/StarshipStyle.cpp`.

| UE | Rocks | 출처(UE 5.8) |
|---|---|---|
| `SDetailsView`(검색·보기 설정·트리) | `PropertyGrid` | `PE/SDetailsView.cpp` 104–535·1641–1650행, `PE/SDetailsViewBase.cpp` |
| `FDetailColumnSizeData` + 행마다 `SSplitter` | `PropertyGridColumns` | `PropertyEditor/Public/DetailColumnSizeData.h` 15–74행, `DetailsViewArgs.h` 165–166행, `PE/SDetailSingleItemRow.cpp` 456–461·773–777행 |
| `SDetailCategoryTableRow` | 범주 행 | `PE/SDetailCategoryTableRow.cpp` 25–221·268–293·699–719행 |
| `SDetailSingleItemRow` | 속성 행 | `PE/SDetailSingleItemRow.cpp` 430–890·917–944·1222–1420행 |
| `FDetailAdvancedDropdownNode` | 고급 펼침 행 | `PE/DetailAdvancedDropdownNode.cpp` 15–200행 |
| `SDetailRowIndent` | `PropertyGridRowIndent` | `PE/UserInterface/.../SDetailRowIndent.cpp` 28–66행 |
| `SPropertyEditorArray`·배열 버튼 | 배열 머리 행 | `PE/UserInterface/PropertyEditor/SPropertyEditorArray.cpp` 54–63행, `PE/PropertyCustomizationHelpers.cpp` 134–172·635–667행 |
| `IDetailCustomization`·`FDetailWidgetRow` | 이름 칸·값 칸·한 행 전체 공장(35.2) — 연결은 Inspector ST6 | — |

- `SDetailsSplitter`는 좌우 비교(diff) 패널용이라 이 장과 관계없다(15장 135행 정정).

### 35.2 자료 모델과 목록 보강

- **선행 d3a0 — 가변 높이 행(UiFramework `ListView`·`TreeView`).** 지금 목록은 고정 높이 행이다(`ListView.h` 17·32·119행). UE 26은 최소 높이일 뿐이고 여러 줄 값·배열 행이 더 높다. 보이는 행을 측정한 뒤 배치하고, 측정하지 않은 행은 추정 높이(`ListEstimatedRowHeight` — 최근 측정 평균)로 스크롤 범위를 잡고 측정이 들어오면 스크롤 위치를 앞쪽 행 기준으로 보정한다(15장 196·214·229행이 적은 막힘을 푼다). 고정 높이 모드는 그대로 두고 소스가 고른다.
- **행 종류별 생성:** `TableRowSource`에 `RowKind(item) → uint32`와 `CreateRow(kind, allocator)`를 더하고 목록은 종류별로 반납 행을 모은다(종류마다 spare 풀). 범주·속성·고급·배열 행이 서로 다른 Element다.
- **선행 d3a1 — 공유 분할선(UiFramework `Splitter`):** 칸 값을 바깥에서 받는 모드(`SetSlotValueSource` — Arrange 때 읽음)와 올린 손잡이 번호를 바깥에서 지정(`SetHoveredHandleOverride`)을 더한다. `PropertyGridColumns`가 값 열 비율·오른쪽 열 폭·올린 손잡이를 갖고, 한 행에서 끌면 값을 바꾸고 보이는 행 전부를 무효화한다. 손잡이는 둘(이름|값, 값|오른쪽)이고 둘 다 끌 수 있다(UE OnSlotResized).
- `PropertyGridSource`(호출자가 구현): 행 나열과 `PropertyGridItem`을 준다. Inspector는 리플렉션, 설정 화면은 CVar, 갤러리는 견본 자료에서 만든다.
- `PropertyGridItem` 필드:
  - 정체: `key`(uint64 — 뷰 안에서 유일, 소스 계약 — 중복이면 Refresh가 InvalidArgument와 Error 로그), `persistId`(StringView — 펼침 저장용 안정 이름, 경로 형식 "Category/Field/Sub").
  - 종류: `kind`(Category·Group·Property·AdvancedToggle·ArrayHeader·ArrayElement), `containerKind`(Array·Set·Map — 머리 문구), `arrayIndex`, `depth`, `hasChildren`·`expanded`, `advanced`, `categoryColor`(Optional — 왼쪽 2px 띠).
  - 표시: `displayName`, `internalName`(검색·"Copy Internal Name"), `toolTip`, `valueText`(검색용 값 글자 — 컨테이너·자식 있는 구조체는 비움), `filterText`(사용자 정의 행 검색용).
  - 상태: `enabled`, `editConditionToggle`(`Optional<bool>`), `differsFromDefault`, `customResetVisible`(사용자 정의 되돌리기 — Show Only Modified 판정), `undetermined`(여러 대상 값이 다름 — 배열 머리는 "Multiple Values"), `readOnly`, `valueMinWidth`·`valueMaxWidth`(Optional — UE ValueContent 폭).
- 공장(행이 가상화로 다시 쓰일 때 다시 만든다 — UE도 보일 때 OnGenerateRow): `MakeValueElement(item, allocator)`(필수), `MakeNameElement(item, allocator)`(선택 — 없으면 기본 이름 칸), `MakeWholeRowElement(item, allocator)`(선택 — 이름·값 대신 한 행 전체, UE WholeRowContent). 행을 반납할 때 그 안에 초점이 있으면 지운다(UE `ClearKeyboardFocusIfWithin`, `SDetailsViewBase.cpp` 180–183행). 값 바꿈·커밋은 값 부품 콜백이 호출자에게 바로 간다 — 격자는 값을 모른다.
- 콜백: `OnResetToDefault(key)`, `OnEditConditionChanged(key, bool)`, `OnArrayAdd`·`OnArrayClear`·`OnArrayInsert`·`OnArrayDelete`·`OnArrayDuplicate(key)`·`CanArrayDuplicate(key)`, `OnCopy`·`OnPaste`·`CanPaste(key)`(클립보드가 맞지 않으면 비활성 — 동적), `OnCopyCategory`·`OnPasteCategory(key)`, `customMenuItems(key, MenuBuilder&)`, `OnExpansionChanged(key, bool)`(AdvancedToggle 항목이면 고급 펼침).
- `HighlightItem(key)`: 조상을 펼치고 그 행으로 스크롤한 뒤 강조 테두리(35.3 `PropertyGridHighlight`)를 보인다(UE `HighlightProperty` — 검증 오류에서 그 속성으로 이동).

### 35.3 모양(UE 5.8 값 — 이름 있는 상수)

| 상수 | 값 | 출처 |
|---|---|---|
| `PropertyGridValueColumnRatio` | 0.6(기본 — 저장값이 있으면 그것) | `DetailsViewArgs.h` 165행, `PE/SDetailsView.cpp` 78–80·104행 |
| `PropertyGridRightColumnMinWidth` | 22(오른쪽 열 비율 0 + 최소폭, 이름 열 = 1 − 값 − 오른쪽) | `DetailColumnSizeData.h` 16·74행, `DetailsViewArgs.h` 166행 |
| `PropertyGridRowMinHeight` | 26(범주·속성·고급 공통) | `PropertyEditorConstants.h` 28행, `SDetailSingleItemRow.cpp` 835행, `SDetailCategoryTableRow.cpp` 179행 |
| `PropertyGridRowSeparator` | 행 아래 1px GridLine(Recessed) | `SDetailSingleItemRow.cpp` 829–831행, `SS` 3791행 |
| `PropertyGridIndentWidth` | 16 × (깊이 − 1), 범주 바로 아래 0 | `SDetailRowIndent.cpp` 39·66행, `SDetailTableRowBase.cpp` 58–79행 |
| 들여쓰기 띠 | 단계마다 단계색 칠 + 그림자(32×2 `ArrayDropShadow`) | `SDetailRowIndent.cpp` 28–50행, `SS` 3846행 |
| 행 바탕 | 기본 Panel, 올림 Header, 단계마다 sRGB {0, 4, 6, 10} 더함(0→3→0 왕복) | `PropertyEditorConstants.cpp` 25–57행 |
| 펼침 화살표 | 최소폭 12, 왼쪽 2, TreeArrow subdued(+hover), 누름에 반응, Shift면 재귀, 자식 없으면 Hidden | `SDetailExpanderArrow.cpp` 15–30·44·96–105행 |
| 이름 | 왼쪽 2, Regular 8, 넘치면 말줄임 | `SDetailSingleItemRow.cpp` 563행, `SS` 3657행 |
| 값 칸 여백 | (12, 0, 2, 0), 확장 위젯 왼쪽 5 | `SDetailSingleItemRow.cpp` 40·588·596행 |
| 분할선 | 손잡이 두께 1, 판정 5, 보통·올림 모두 Recessed(색 안 바뀜) | `SDetailSingleItemRow.cpp` 456–461행, `SS` 3786–3789행 |
| 범주 행 | 화살표 왼쪽 2, 이름 왼쪽 4, Bold 8 `ForegroundHeader`, 바탕 Header, 여백 (0, 0, 0, 1) — 범주 사이 간격 없음(Card 스타일 8은 미룸) | `SDetailCategoryTableRow.cpp` 73–104행, `PE/DetailsViewStyle.cpp` 233–237·294–303행 |
| 범주 색 띠 | 왼쪽 2px | `SDetailSingleItemRow.cpp` 859–875행 |
| `PropertyGridHighlight` | 1px AccentBlue 테두리 + Hover 바탕 | `SS` 3780행, `SDetailSingleItemRow.cpp` 812–848행 |
| 복사·붙여넣기 맥박 | 0.5초 CubicInOut, Hover2 → 원래 색 | `PropertyEditorConstants.h` 14행, `SDetailSingleItemRow.cpp` 1015–1020행 |
| 스크롤 막대 | 폭 16, 보이면 표 여백 (0, 0, 16, 1) | `SDetailsView.cpp` 441–447·476–480행 |
| 검색 줄 | 여백 6, 힌트 "Search" | `SDetailsView.cpp` 314–319행 |
| 배열 값 칸 폭 | 170 고정 | `SPropertyEditorArray.cpp` 54–58행 |

- 범주 행: 행 어디든 왼쪽 누름·두 번 누름이면 펼침 토글(Shift는 넘김). 펼침 기본 켬, advanced만 가진 범주는 접힘(UE `DetailCategoryBuilderImpl.cpp` 1080행).
- 속성 행: 들여쓰기 띠 → 펼침 화살표 → 편집 조건 체크 상자(있을 때, 왼쪽 2 — 없으면 Collapsed) → 이름 | 값 칸 | 오른쪽 열(되돌리기). 편집 조건이 false면 이름·값 모두 비활성이고 체크 상자만 활성(UE 436–453·548–557행). `enabled=false`도 이름·값 흐림.
- 되돌리기 열은 늘 자리를 둔다: 기본과 같으면 빈 아이콘 + 비활성(모든 행 열 맞춤 — UE 739–757행), 값이 비활성이면 누를 수 없다(733–736행). 툴팁 "Reset this property to its default value."(34.4 `ResetToDefaultButton`의 행 모드). 읽기 전용 행도 자리 유지·비표시, Copy만 되고 Paste 비활성(UE 1157–1161행).
- 고급 펼침 행: TreeArrow(subdued) + 글자 "Advanced"(범주 글자 스타일, 높이 26), 툴팁 "Show Advanced"/"Hide Advanced", 행 어디든 누르면 토글. 일반 행 바로 뒤에 놓이고 펼치면 advanced 행이 그 아래 붙는다. 보이는 advanced 자식이 있을 때만 행이 보이고, 검색 중·"Show All Advanced Details" 켬·advanced만 가진 범주에서는 강제로 펼치고 버튼 비활성(UE `DetailAdvancedDropdownNode.cpp` 41–193행, `DetailCategoryBuilderImpl.cpp` 751–758·1305–1336행).
- 배열 머리 행: "{n} Array element(s)" — 한 개면 "element", 아니면 "elements"(Set·Map은 "Set"·"Map"), 대상마다 다르면 "Multiple Values". 더하기(툴팁 "Add Element", 아이콘 `PlusCircle` — 없으면 이 단계에서 그림), 비우기(툴팁 "Remove All Elements", 아이콘 `Delete`). 원소 행 이름은 "Index" "[" n "]"("Index"와 괄호는 subdued, 사이 3)이고 값 칸 뒤 원소 메뉴(아래 화살표 SimpleCombo, 여백 2 — Insert·Delete·Duplicate, Duplicate는 `CanArrayDuplicate`).

### 35.4 검색·보기 설정

- 위 줄: `SearchBox`(여백 6, 힌트 "Search"), 오른쪽 보기 설정 버튼(톱니 아이콘 `Settings` — 거르는 옵션이 켜져 있으면 수정 배지, UE `DetailsView.ViewOptions`·`Icons.BadgeModified`).
- 보기 메뉴(UE 5.8 `SDetailsView.cpp` 127–284행 중): "Show" 묶음 — "Show Only Modified Properties", "Show All Advanced Details", "Show Child On Category Match". 다음 묶음 — "Collapse All", "Expand All". 상태는 `OnViewOptionsChanged`로 호출자가 저장한다. 미룸(ST6a에서 확정): Show Only Differing·Keyable·Animated Properties, Show Hidden Properties while Playing, Show Sections·Helper Sections, 사용자 정의 필터.
- 검색 규칙(UE `SDetailsViewBase.cpp` 1175–1192행, `DetailItemNode.cpp` 131–147·572–586·731–764·1084–1112행):
  - 앞뒤 공백을 지우고 공백으로 나눈 낱말 전부가 들어 있어야 맞는다(AND, 대소문자 무시).
  - 대상: 표시 이름, 내부 이름, `valueText`, `filterText`, 묶음 이름, 범주 이름("Show Child On Category Match" 켬일 때).
  - 맞은 행은 자식 전부를 거르지 않고 보이고 조상은 펼친다. 검색 중 advanced는 강제로 펼친다.
  - 검색을 시작할 때 펼침 상태를 저장하고 검색이 끝나면 되돌린다.
  - 검색 중에는 트리 전체에 검색 테두리(UE `Searching.SearchActiveBorder`).
  - 결과가 없으면 "All results have been filtered.\nTry changing your active filters above."
- Show Only Modified Properties: `differsFromDefault` 또는 `customResetVisible` 행과 그 조상만.
- Rocks 추가(UE보다 낫게 — UE에는 검색어 글자 강조가 없다): 이름 칸에서 맞은 글자 범위를 강조한다. 선행: 레이블 강조 범위(`TextBlock::SetHighlightRanges` — UiFramework, d3c 앞에 넣음, 강조 색은 UE 텍스트 검색 강조 `SearchHighlight` 계열에서).

### 35.5 동작

- 단축키(UE `PropertyEditorCommands.cpp` 21–22행): Ctrl+Shift+X Expand All, Ctrl+Shift+C Collapse All.
- UE 목록은 선택 없음·방향키 이동 없음이다(`SDetailsView.cpp` 534–535행 — 이동은 값 위젯 사이 Tab). Rocks 추가: 선택 모드는 None 그대로 두고, 행 초점 이동 ↑/↓(초점 줄 표시 `PropertyGridFocusRowBrush` — Rocks 초점 표시 색), ←/→ 접기·펼치기(자식 없으면 부모로), Enter·F2 값 칸 첫 초점, Escape 값 칸에서 행으로. 값 칸 안에서 먼저 처리되는 키(편집 글자 Escape 되돌리기, 숫자 칸 화살표)가 이긴다 — 처리되지 않은 키만 격자가 받는다.
- 행 오른쪽 클릭 메뉴(UE `PropertyEditorModule.cpp` 776–783행 묶음 순서):
  - Expansion: Collapse All·Expand All(자식 있을 때만).
  - Edit: Copy, Paste(묶음 행이면 "Copy All Properties in Group"·"Paste All Properties in Group"), "Copy Display Name", "Copy Internal Name", `customMenuItems`.
  - 범주 행: "Copy All Properties in Category"·"Paste All Properties in Category".
  - Reset to Default는 메뉴에 없다(UE와 같음 — 되돌리기는 오른쪽 열).
  - 미룸: Favorites 묶음(UE 기본 끔), Select Actors by Property(ST6).
- 마우스 단축: Shift+오른쪽 누름 = Copy, Shift+왼쪽 누름 = Paste(맥박 효과 — UE 917–944행).
- 저장(호출자 콜백, 키에 보기 식별자 `viewId`를 붙인다 — UE `DetailCategories`·`DetailCategoriesAdvanced`·`DetailPropertyExpansion`·`DetailsView.ValueColumnWidth`, `SDetailsViewBase.cpp` 29–35·1317–1319행): 범주 펼침, 범주별 고급 펼침, 속성 펼침(`persistId`), 값 열 비율.
- 접근성: 격자는 Tree, 행 이름은 표시 이름, 값 칸은 값 부품 그대로, 범주·고급 행은 펼침 상태(AccessibleState).

### 35.6 TransformInputBox와 격자(34.3과 함께)

- UE 디테일 패널은 Location·Rotation·Scale이 각각 디테일 행이다. 그래서 `TransformInputBox`는 행별 값 부품 API(`MakeRowValue(TransformRow, allocator)` — 그 행의 VectorInputBox·RotatorInputBox·잠금 버튼, 되돌리기는 격자 오른쪽 열)를 주고, 격자 안에서는 세 행으로 놓는다(이름은 격자 공유 분할선을 따른다). 격자 밖에서 혼자 쓸 때만 자기 이름 칸(`TransformNameMinWidth`)을 그린다.
- 34.3이 미룬 행별 Relative/World 전환과 배율 축 Mirror는 대상 객체·Transaction이 필요해 Strata ST6c로 다시 미룬다(34장 문구도 같이 고침).

### 35.7 갤러리·self-test·단계

- Editor Parts 탭 "Details Panel" 행: 견본 구조체 하나로 범주 Transform(TransformInputBox 세 행), Rendering(bool·enum 콤보·실수 슬라이더, advanced 둘), Appearance(색·문자열·편집 조건 행·범주 색 띠), Arrays(배열 머리·원소 셋·두 줄 값 행 — 가변 높이), 읽기 전용 행, 여러 대상 흉내 토글(undetermined·"Multiple Values"), "Go to error" 버튼(HighlightItem). 분할선 끌기, 검색, 보기 설정을 그대로 만져 본다.
- self-test 268–272(16.8 표에 더함):
  - 268 PropertyGridLayoutFailed: 범주·들여쓰기, 두 손잡이 공유 끌기, 가변 높이 행 위치.
  - 269 PropertyGridSearchFailed: AND 낱말 거르기, 조상 펼침·자식 보임, 검색 끝 펼침 복원, 빈 결과 문구, 맞은 글자 강조(Rocks 추가).
  - 270 PropertyGridResetFailed: 되돌리기 열 자리 유지, 다를 때 활성·누름 → 콜백, 편집 조건 끔 → 이름·값 비활성.
  - 271 PropertyGridAdvancedFailed: 고급 행 토글·검색 중 강제 펼침·비활성, Show Only Modified Properties.
  - 272 PropertyGridArrayFailed: 머리 문구 복수형, 더하기·비우기, 원소 메뉴.
- 단위 시험: 가변 높이(측정·추정·스크롤 보정), 종류별 spare 풀, 키 중복 거부, 분할 비율 공유·범위, 반납 행 초점 지움, 검색 규칙 전부, 펼침 저장·복원, 편집 조건, 읽기 전용 Paste 비활성, 메뉴 항목·CanPaste, 단축키, HighlightItem, Rocks 키보드 이동.
- 순서: UW4d3a0 목록 가변 높이·행 종류(UiFramework — ToolElements 없이 가능) → d3a1 Splitter 바깥 값·올림 지정(UiFramework) → d3a 격자 골격(열·범주·속성 행·들여쓰기 띠·공장) → d3b 묶음·고급·배열·편집 조건·읽기 전용·되돌리기 열 → d3c 레이블 강조 범위 → 검색·보기 설정·키보드·메뉴·저장·HighlightItem → d3d 갤러리 행·self-test. 리뷰어 한 명은 UW4d3 끝에.
- 미룸(Strata ST6a에서 확정): Set·Map 키 이름 칸, instanced 하위 객체 안 범주(UE `bIsInnerCategory`), 배열 원소 끌어 순서 바꾸기("Place Row Here"), 즐겨찾기, 여러 최상위 객체(Project Settings 식), Property Matrix, Keyable·Animated 필터, Select Actors, Card 스타일.
- 사람 확인(끝에 모아서): UE 디테일 패널과 나란히 행 모양·분할선 끌기·검색 느낌.

### 35.8 Rocks 추가 요약(UE보다 낫게)

- 검색어 글자 강조, 행 초점 키보드 이동, 가변 높이 행이 고정 높이 모드와 같은 목록에서 선택 가능.

### 35.9 교차 검증 반영(2026-12-02, 개정 2)

1. 값 열 0.6(35.3). 2. 범주 간격 0·Card 미룸(35.3). 3. 고급 행 모양·위치·강제 펼침(35.3). 4. 배열 문구 복수형·버튼·원소 이름·`arrayIndex`(35.2·35.3). 5. 편집 조건 이름·값 비활성·위치(35.3). 6. 되돌리기 열 자리 유지·읽기 전용 Paste 비활성(35.3). 7. 톱니 아이콘·배지(35.4). 8. 검색어 강조는 Rocks 추가·선행 레이블 강조, UE 검색 테두리(35.4). 9. 키보드 이동은 Rocks 추가, Ctrl+Shift+X/C(35.5). 상수 표(35.3). 10. 보기 메뉴 확정·미룸(35.4). 11. 검색 규칙·펼침 저장 복원·빈 결과 문구·검색용 필드(35.2·35.4). 12. 메뉴 묶음·Reset 없음·Shift 누름 단축·CanPaste·범주 복사·반납 행 초점(35.2·35.5). 13. 펼침·열 폭 저장 키와 viewId(35.5). 14. 가변 높이 선행 d3a0(35.2). 15. 행 종류별 생성(35.2). 16. `key`·`persistId` 분리(35.2). 17. 공유 분할선 선행 d3a1·손잡이 둘(35.2). 18. `PropertyGridRowIndent`(35.1·35.3). 19. TransformInputBox 행별 API·Relative/World·Mirror를 ST6c로(35.6, 34.3 고침). 20. 이름·한 행 공장·값 폭·HighlightItem·Multiple Values 넣음, 나머지 ST6a 미룸(35.2·35.7). 21. 268–272 확인·설명 고침(35.7). 22. 15장 SDetailsSplitter 정정(35.1). 23. 출처 경로·줄(35.1). 24. 값 칸 재생성 규칙 유지·초점 처리(35.2).
