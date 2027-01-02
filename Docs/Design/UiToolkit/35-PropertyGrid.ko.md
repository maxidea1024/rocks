## 35. 이름·값 격자 — 디테일 패널 부품(UW4d3 — 9.1절)

- 상태: 개정 21(2027-01-03 — 행 간격·깊이·열 폭·아이콘 크기를 UE 값으로, 35.25). 개정 20(2027-01-02 — 구획 단추 줄, 35.24 — RocksStrata 29장 ST6d32). 개정 19(2027-01-02 — 범주 이름과 그 자식 이름의 가로 위치, 35.23). 개정 18(2027-01-02 — 행을 떠난 초점 알림, 35.22 — RocksStrata 29장 STD113). 개정 17(2026-12-31 — 경고를 행 전체 폭으로, 35.21 — RocksStrata 29장 ST6d30). 개정 16(2026-12-30 — 이름의 툴팁, 35.20 — RocksStrata 29장 ST6d29). 개정 15(2026-12-29 — 이름 아래 경고가 있는 행의 이름 칸 위아래 여백 4px, RocksStrata 29장 ST6d26). 개정 14(2026-12-28 — 열을 채우는 값 칸, 35.19 — RocksStrata 29장 ST6d23). 개정 13(2026-12-27 — 이름 아래 경고의 줄바꿈). 개정 12(2026-12-24 — 편집 조건 체크 상자의 툴팁과 읽기 전용 행의 체크 상자, 35.18 — RocksStrata 29장 ST6d14). 개정 11(2026-12-26 — 사용자 정의 거르기 `Args::customFilter`, 35.4). 개정 10(2026-12-11 — 값 칸 폭 리뷰 반영 35.17: InstancedStruct 250 이상, 배열·Map 원소 struct 130·500, 빈 Optional 170, Guid 325, 배열 머리 170을 SizeBox 하나로, 최대 NaN도 Error, "고정" 표현 정정). 개정 9(2026-12-11 — 값 칸 폭을 UE 규칙으로: 왼쪽 정렬·종류별 최소·최대 폭, 35.16 — 사용자 지적). 개정 8(2026-12-11 — Set·Map 원소 행, 35.15 — RocksStrata 29장 ST6b3b3). 개정 7(2026-12-11 — 고정 길이 컨테이너 `fixedCount`, 35.14 — RocksStrata 29장 ST6b3b2). 개정 6(2026-12-04 — 스크롤 막대를 트리 목록 막대로, 35.13 — LS1 38장). 개정 5(2026-12-04 — 편집 조건 세 상태, 35.12 — rocks-e8 요청, EditorMetadata 3.4절). 개정 4(2026-12-04 — UW4d3 리뷰 반영 23건, 35.11). 개정 3(2026-12-04)은 UW4d3 구현 완료(구현 중 정한 것 35.10). 개정 2(2026-12-02)는 교차 검증 지적 24건 반영(35.9). 이 장이 UW4d3의 기준이다. RocksStrata 선행 SP-UI6(디테일 패널 부품 — 이름·값 행, 범주 접기, 열 나눔)을 채운다.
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
  - 종류: `kind`(Category·Group·Property·AdvancedToggle·ArrayHeader·ArrayElement), `containerKind`(Array·Set·Map — 머리 문구·원소 행 모양, 35.15), `arrayIndex`, `fixedCount`(35.14), `depth`, `hasChildren`·`expanded`, `advanced`, `categoryColor`(Optional — 왼쪽 2px 띠).
  - 표시: `displayName`, `internalName`(검색·"Copy Internal Name"), `toolTip`, `valueText`(검색용 값 글자 — 컨테이너·자식 있는 구조체는 비움), `filterText`(사용자 정의 행 검색용), `subduedName`(이름을 흐리게), `nameNote`(이름 아래의 흐린 글 — 여러 줄이 된다, 검색하지 않는다), `nameWarning`·`nameWarningIsError`(열 아래에 행 전체 폭으로 보이는 경고와 아이콘 — 길면 줄을 바꾸고 행이 높아진다, 검색하지 않는다, 35.21).
  - 상태: `enabled`, `editConditionToggle`(`Optional<CheckState>` — 꺼짐·켜짐·섞임, 35.12), `differsFromDefault`, `customResetVisible`(사용자 정의 되돌리기 — Show Only Modified 판정), `undetermined`(여러 대상 값이 다름 — 배열 머리는 "Multiple Values"), `readOnly`, `valueWidth`(Optional `PropertyGridValueWidth` — UE ValueContent 최소·최대 폭, 35.16).
- 공장(행이 가상화로 다시 쓰일 때 다시 만든다 — UE도 보일 때 OnGenerateRow): `MakeValueElement(item, allocator)`(필수), `MakeNameElement(item, allocator)`(선택 — 없으면 기본 이름 칸), `MakeWholeRowElement(item, allocator)`(선택 — 이름·값 대신 한 행 전체, UE WholeRowContent). 행을 반납할 때 그 안에 초점이 있으면 지운다(UE `ClearKeyboardFocusIfWithin`, `SDetailsViewBase.cpp` 180–183행). 값 바꿈·커밋은 값 부품 콜백이 호출자에게 바로 간다 — 격자는 값을 모른다.
- 콜백: `OnResetToDefault(key)`, `OnEditConditionChanged(key, bool)`, `OnArrayAdd`·`OnArrayClear`·`OnArrayInsert`·`OnArrayDelete`·`OnArrayDuplicate(key)`·`CanArrayDuplicate(key)`, `OnCopy`·`OnPaste`·`CanPaste(key)`(클립보드가 맞지 않으면 비활성 — 동적), `OnCopyCategory`·`OnPasteCategory(key)`, `customMenuItems(key, MenuBuilder&)`, `OnExpansionChanged(key, bool)`(AdvancedToggle 항목이면 고급 펼침), `OnRowFocusLeft(key)`(35.22).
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
| 범주 행 | 화살표 왼쪽 2, 이름 왼쪽 4, Bold 8 `ForegroundHeader`, 바탕 Header, 여백 (0, 0, 0, 1) — 범주 사이 간격 없음(Card 스타일 8은 미룸). 원본이 `MakeCategoryHeader`로 준 머리 내용은 화살표 뒤 폭을 이름과 반씩 나눈다(RocksStrata 29장 ST6d6) | `SDetailCategoryTableRow.cpp` 73–115행, `PE/DetailsViewStyle.cpp` 233–237·294–303행 |
| 범주 색 띠 | 왼쪽 2px | `SDetailSingleItemRow.cpp` 859–875행 |
| `PropertyGridHighlight` | 1px AccentBlue 테두리 + Hover 바탕 | `SS` 3780행, `SDetailSingleItemRow.cpp` 812–848행 |
| 복사·붙여넣기 맥박 | 0.5초 CubicInOut, Hover2 → 원래 색 | `PropertyEditorConstants.h` 14행, `SDetailSingleItemRow.cpp` 1015–1020행 |
| 스크롤 막대 | 칸 폭 16(막대 8 가운데), 보이면 행 영역이 16 준다 — 트리 목록 막대(35.13) | `SDetailsView.cpp` 441–447·476–480행 |
| 검색 줄 | 검색 상자 둘레 여백 6, 뒤 단추는 여백 없이 줄 끝, 힌트 "Search" | `SDetailsView.cpp` 314–319행 |
| 값 칸 폭 | 왼쪽 정렬, 종류별 최소·최대(배열 머리 170 고정, 기본 125) — 35.16 | `SDetailSingleItemRow.cpp` 424–429·586행, `SPropertyEditorArray.cpp` 54–58행 |

- 범주 행: 행 어디든 왼쪽 누름·두 번 누름이면 펼침 토글(Shift는 넘김). 펼침 기본 켬, advanced만 가진 범주는 접힘(UE `DetailCategoryBuilderImpl.cpp` 1080행).
- 속성 행: 들여쓰기 띠 → 펼침 화살표 → 편집 조건 체크 상자(있을 때, 왼쪽 2 — 없으면 Collapsed이지만 칸의 여백은 남는다, 35.22) → 이름 | 값 칸 | 오른쪽 열(되돌리기). 편집 조건이 꺼짐(Unchecked)이면 이름·값 모두 비활성이고 체크 상자만 활성(UE 436–453·548–557행). 섞임(Indeterminate — 여러 대상의 값이 갈림)이면 체크 상자는 미정 모양이고 이름·값은 편집 가능으로 보인다(35.12). `enabled=false`도 이름·값 흐림.
- 되돌리기 열은 늘 자리를 둔다: 기본과 같으면 빈 아이콘 + 비활성(모든 행 열 맞춤 — UE 739–757행), 값이 비활성이면 누를 수 없다(733–736행). 툴팁 "Reset this property to its default value."(34.4 `ResetToDefaultButton`의 행 모드). 읽기 전용 행도 자리 유지·비표시, Copy만 되고 Paste 비활성(UE 1157–1161행).
- 고급 펼침 행: TreeArrow(subdued) + 글자 "Advanced"(범주 글자 스타일, 높이 26), 툴팁 "Show Advanced"/"Hide Advanced", 행 어디든 누르면 토글. 일반 행 바로 뒤에 놓이고 펼치면 advanced 행이 그 아래 붙는다. 보이는 advanced 자식이 있을 때만 행이 보이고, 검색 중·"Show All Advanced Details" 켬·advanced만 가진 범주에서는 강제로 펼치고 버튼 비활성(UE `DetailAdvancedDropdownNode.cpp` 41–193행, `DetailCategoryBuilderImpl.cpp` 751–758·1305–1336행).
- 배열 머리 행: "{n} Array element(s)" — 한 개면 "element", 아니면 "elements"(Set·Map은 "Set"·"Map"), 대상마다 다르면 "Multiple Values". 더하기(툴팁 "Add Element", 아이콘 `PlusCircle` — 없으면 이 단계에서 그림), 비우기(툴팁 "Remove All Elements", 아이콘 `Delete`). 원소 행 이름은 "Index" "[" n "]"("Index"와 괄호는 subdued, 사이 3)이고 값 칸 뒤 원소 메뉴(아래 화살표 SimpleCombo, 여백 2 — Insert·Delete·Duplicate, Duplicate는 `CanArrayDuplicate`).

### 35.4 검색·보기 설정

- 위 줄: `SearchBox`(여백 6, 힌트 "Search"), 오른쪽 보기 설정 버튼(톱니 아이콘 `Settings` — 거르는 옵션이 켜져 있으면 수정 배지, UE `DetailsView.ViewOptions`·`Icons.BadgeModified`).
- 보기 메뉴(UE 5.8 `SDetailsView.cpp` 127–284행 중): "Show" 묶음 — "Show Only Modified Properties", "Show All Advanced Details", "Show Child On Category Match", 그리고 구획을 주는 원본에서만 "Show Sections", "Show Helper Sections"(35.24절). 다음 묶음 — "Collapse All", "Expand All". 상태는 `OnViewOptionsChanged`로 호출자가 저장한다. 미룸(ST6a에서 확정): Show Only Differing·Keyable·Animated Properties, Show Hidden Properties while Playing.
- 사용자 정의 거르기(개정 11, UE `IDetailsView::SetCustomFilterLabel`·`SetCustomFilterDelegate`): `PropertyGrid::Args::customFilter`(`PropertyGridCustomFilter{label, isActive, toggle}`)를 주면 "Show Only Modified Properties" 바로 뒤에 체크 항목 하나가 온다. 켜져 있으면 보기 설정 버튼에 수정 배지가 붙는다. 격자는 행을 스스로 거르지 않는다. 거르고 상태를 저장하는 것은 준 쪽이다.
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
- **행 두 번 누르기.** `SetOnItemDoubleClicked(Delegate<void(uint64)>)`가 그 항목 키로 알린다(고급 펼침 행 제외). 묶여 있으면 모든 행에 접근성 동작 `Invoke`가 생기므로 쓰는 화면만 묶는다(RocksStrata 29장 ST6d11).

### 35.6 TransformInputBox와 격자(34.3과 함께)

- UE 디테일 패널은 Location·Rotation·Scale이 각각 디테일 행이다. 그래서 `TransformInputBox`는 행별 값 부품 API(`MakeRowValue(TransformRow, allocator)` — 그 행의 VectorInputBox·RotatorInputBox·잠금 버튼, 되돌리기는 격자 오른쪽 열)를 주고, 격자 안에서는 세 행으로 놓는다(이름은 격자 공유 분할선을 따른다). 격자 밖에서 혼자 쓸 때만 자기 이름 칸(`TransformNameMinWidth`)을 그린다.
- 34.3이 미룬 행별 Relative/World 전환과 배율 축 Mirror는 대상 객체·Transaction이 필요해 Strata ST6c로 다시 미룬다(34장 문구도 같이 고침).

### 35.7 갤러리·self-test·단계

- Editor Parts 탭 "Details Panel" 행: 견본 구조체 하나로 범주 Transform(TransformInputBox 세 행), Rendering(bool·enum 콤보·실수 슬라이더, advanced 둘), Appearance(색·문자열·편집 조건 행·범주 색 띠), Arrays(배열 머리·원소 셋·두 줄 값 행 — 가변 높이), Collision(깊이 4 중첩 — 구조체 안 구조체 안 배열, 편집 조건 행: 깊이와 상관없는 열 경계를 본다, 35.11.31), 읽기 전용 행, 여러 대상 흉내 토글(undetermined·"Multiple Values"), "Go to error" 버튼(HighlightItem). 분할선 끌기, 검색, 보기 설정을 그대로 만져 본다.
- self-test 268–272(16.8 표에 더함):
  - 268 PropertyGridLayoutFailed: 범주·들여쓰기, 두 손잡이 공유 끌기, 깊이 1–4·체크 상자 행의 같은 열 경계, 색 견본 채움, 가변 높이 행 위치.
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

### 35.10 구현 반영(2026-12-04, 개정 3)

1. **행 안 콜백의 갱신.** (개정 4에서 고침 — 35.11.1) `Refresh`는 노드를 바로 다시 짓고 행은 다음 배치에서 다시 묶으므로(`ListView::Refresh`가 다시 채우기를 배치로 미룬다) 행 안 콜백에서 불러도 된다 — `RequestRefresh`는 없앴다. 값 칸을 그대로 두는 가벼운 길은 `UpdateItemStates()`(서술을 다시 읽어 행 상태 — 되돌리기 다름·편집 조건·활성·읽기 전용 — 만 고친다, 값 칸은 그대로라 값 콜백 안에서 불러도 된다. UE가 `IsResetToDefaultVisible`·`IsEnabled`를 매 프레임 묻는 것과 같은 결과). 배열 더하기·비우기·원소 메뉴(Insert·Delete·Duplicate)는 격자가 원본 콜백 뒤 `Refresh`를 스스로 부른다. `UpdateItemStates`는 Show Only Modified 거름을 다시 하지 않는다(편집 중인 행이 사라지지 않게).
2. **되돌리기 열.** `ResetToDefaultButton` 자리 유지 모드(다르지 않으면 빈 아이콘·비활성)를 그대로 쓴다. 읽기 전용 행은 `SetDiffers(false)`로 같은 모양이다(UE 1157–1161행의 숨김과 같은 결과 — 격자가 단추 보임을 덮지 않는다). 다를 때도 편집할 수 없으면 끈다.
3. **들여쓰기.** 깊이 1(범주 바로 아래) 속성 이름은 범주 이름과 같은 x다(UE). 깊이 2부터 `PropertyGridRowIndent` 띠가 16씩 민다 — self-test 272가 배열 원소 "Index"와 머리 이름으로 확인한다.
4. **이름 칸**은 행 높이 가운데(UE NameContent VAlign Center — 여러 줄 값 행에서도). 여백·자리용 Frame은 모두 투명 brush다(Frame 기본 brush는 흰 사각형).
5. **행 초점 표시**는 Application이 Navigation 초점에만 켜는 외곽선이다 — 행이 스스로 켜지 않는다.
6. **행 초점 키(35.5).** ↑/↓·←/→는 `TreeView` 이동 그대로다. 격자는 Enter·F2(행 → 값 칸 첫 초점 — 값 칸에 없을 때만 행 전체, 35.11.15)와 Escape(값 칸 → 행)만 더한다. 고급 행은 Enter·Space 토글, → 펼침, ← 접힘(35.11.17).
7. **저장 키.** `MakePersistKey(item, advanced)` = "{viewId}/{persistId}"(고급은 "/Advanced"). 원본이 `OnExpansionChanged`·`InitialExpansion`에서 이 키로 저장·복원한다.
8. **팝업.** 행 메뉴·보기 설정 메뉴는 창 루트(Overlay)의 팝업 층에 붙는다 — 격자를 Overlay 없는 루트에 바로 두면 메뉴가 NotFound다(시험은 Overlay로 감싼다).
9. **원본 서술 수명.** `PropertyGridItem`의 글자(StringView)는 원본이 다음 `Refresh`·`UpdateItemStates`까지 유지한다. 격자는 그 뒤에 쓰지 않는다 — 툴팁 글자는 복사하고(`UpdateItemStates`가 다시 단다), 행 메뉴의 이름 복사·붙여넣기 가능 여부는 누를 때 그 키의 지금 서술로 본다(35.11.5).
10. **갤러리 견본**(`DetailsPanelSample`)과 self-test 268–272는 35.7대로다. 268 분할선 끌기는 이름 칸 오른쪽 끝(손잡이 가운데)을 끌어 두 행의 이름 칸 폭이 같은지 본다.

### 35.11 리뷰 반영(2026-12-04, 개정 4)

UW4d3 리뷰어 한 명의 지적 23건을 모두 반영했다.

1. **Refresh 실패.** 새 노드 표를 다 지은 뒤에만 바꾼다. 실패하면 격자를 비운다(노드·루트·보이는 루트 — 옛 서술 글자는 원본이 이미 바꿨을 수 있다) — 다음 배치가 옛 키를 묶어 매 프레임 실패하지 않는다. Error 로그. `RequestRefresh`·예약 타이머는 없앴다(35.10.1).
2. **검색 끝 복원**은 검색이 끝나는 순간(검색 중 → 아님)에 늘 한다 — 모두 접은 채 검색해도 되돌린다. 저장은 키 → 펼침 표이고 검색 중 새로 생긴 키는 그대로 둔다.
3. **펼침 저장 알림은 한 길이다.** `TreeView::SetOnExpansionChanged`(26.10)를 더해 화살표·범주 누름·키보드·모두 펼치기/접기·행 메뉴·HighlightItem이 모두 `OnExpansionChanged`로 간다. 고급 펼침은 격자의 `SetAdvancedState` 하나로 알린다. 검색 중(검색이 펼친 것)·검색 끝 복원·처음 펼침은 알리지 않는다.
4. **종류 자리 검사.** 범주는 루트에만, 원소는 배열 머리 아래에만(어기면 InvalidArgument·Error 로그). 고급 펼침 행 노드는 Refresh가 미리 만들고 거르기는 표에 넣지 않는다(재귀 중 포인터 무효 없음). 노드는 원본 자식 목록(`sourceChildren`)을 갖고 거르기·메뉴는 그것만 본다.
5. **원본 글자 수명**(35.10.9) — 툴팁 복사, 메뉴는 누를 때 조회.
6. **붙여넣기 가능 여부**는 읽기 전용·비활성·편집 조건 끔·`CanPaste`를 모두 본다(UE `CanPasteProperty`) — 메뉴와 Shift+왼쪽 누름이 같다.
7. **원소 메뉴**는 편집할 수 없는 행에서 꺼진다.
8. **범주 행에는 Shift 누름 단축이 없다**(UE) — Shift+오른쪽은 메뉴를 연다.
9. **값 열 비율 저장 알림**은 분할선 끌기를 놓을 때(`Splitter::SetOnFinishedResizing`) 비율이 실제로 바뀌었을 때만이다. 올림·끌기 걸음은 다시 배치만 한다.
10. **모두 펼치기는 합집합**이다(걸러진 마디의 펼침이 남는다 — 26.10).
11. **측정 높이**에 구분선 1 px을 더한다(배치가 빼는 만큼).
12. **고급 행 키**는 `SetExpanded`·`SetAdvancedExpanded`가 NotFound다. HighlightItem은 범주 바로 아래 고급 항목일 때만 고급을 펼친다.
13. 예약 Refresh가 남는 문제는 1로 없어졌다.
14. **고급 항목만 가진 범주**는 처음 접힘(UE `DetailCategoryBuilderImpl.cpp` 1080행)이고 펼치면 고급 강제(1336행) — 둘 다 UE 5.8 그대로다. `InitialExpansion(item, advanced, defaultExpanded)`로 바꿔 격자가 기본값(범주 펼침·고급만 가진 범주 접힘·나머지 접힘)을 정하고 원본은 저장값이 있을 때만 바꾼다(UE `GConfig` 기본값과 같은 모양). 처음 펼침은 자식까지 다 읽은 뒤 묻는다.
15. **Enter·F2**는 값 칸 안 첫 초점이 먼저다(편집 조건 체크 상자·이름 공장 요소보다).
16. **빠졌던 모양**: 검색 중 트리 전체 검색 테두리(Primary 1 px — UE `Searching.SearchActiveBorder`, `IsSearchBorderShown`), 넘칠 때 스크롤 막대(칸 폭 16, 표 여백 (0, 0, 16, 1) — 없으면 (0, 0, 0, 1), UE `DetailsViewStyle.h` 306–311행), 행 올림 바탕 Header(범주 행은 늘 Header), 빈 결과 문구 여백 (2, 24, 2, 2)(UE `SDetailsView.cpp` 490행).
17. **고급 행 키보드**: Enter·Space 토글, → 펼침, ← 접힘(접혀 있으면 트리가 부모로) — 토글 뒤 초점은 고급 행에 남는다.
18. **원소 이름**은 "Index"·"["·"]" subdued, 번호는 보통 색. 더하기 아이콘은 `PlusCircle`(Rocks가 그림 — `Common/PlusCircle.svg`).
19. **행 메뉴**는 오른쪽 누름 자리에 열린다(키보드·시험은 행 왼쪽 아래).
20. 이유 없는 `(void)`·조용한 실패를 없앴다(실패는 경고·Error 로그 또는 오류 반환).
21. 사용자용 주석을 실제와 맞췄다(`PropertyGridColumns` 예, 검색 상자 알림, 비율 알림 시점, 시험 절 번호).
22. `PropertyGridViewOptions`를 자기 파일로 옮겼다.
23. **시험**: 단위 시험 14개 — 종류 자리·실패 뒤 빈 격자, 저장값 처음 펼침·알림 없음, 원소 메뉴 실행·`CanArrayDuplicate`·읽기 전용 배열, 범주·키보드 펼침 알림, 묶음 이름 검색·모두 접은 채 검색 복원·검색 중 알림 없음·검색 테두리, 고급만 가진 범주의 HighlightItem, 비활성 행 붙여넣기 거부·범주 행 Shift 누름, 행 메뉴 항목(Paste 비활성·in Group·in Category·Expansion)·클립보드·커서 자리, 분할선 끌기 놓을 때 한 번 알림, 모두 펼치기 합집합·알림, 값 칸 우선 Enter·고급 행 키보드, 스크롤 막대·표 여백, 반납 행 초점 지움, 이름·한 행 공장. TreeView 펼침 알림 시험(UiFramework). self-test 268은 두 손잡이(이름|값·값|되돌리기)를 모두 끌고, 272는 원소 메뉴 Duplicate와 비우기를 누른다.

사용자 확인(2026-12-04 — 갤러리 화면)으로 더 고친 것:

24. **열 경계는 모든 행이 같다.** 들여쓰기 띠·펼침 화살표·편집 조건 체크 상자를 분할 막대 밖(행 앞)에 두어 깊은 행·체크 상자 행의 구분선이 밀렸다. UE처럼 분할 막대가 행 전체를 차지하고 [들여쓰기·화살표·편집 조건·이름·이름 뒤 확장]은 이름 칸 안이다(UE `SDetailSingleItemRow.cpp` NameColumnBox 473–565행). self-test 268이 깊이 1–4(Collision 중첩)·체크 상자 행의 값 칸·오른쪽 칸 시작 x가 모두 같은지 본다.
25. **칸 잘림·말줄임.** 이름 칸·값 칸·오른쪽 칸은 자기 칸 밖에 그리지 않는다(UE Clipping OnDemand 474·584행). 이름·범주 이름·배열 머리 문구는 넘치면 "…"(격자 공용 표 `EllipsisMarker` — 35.3 "넘치면 말줄임"이 표지가 없어 동작하지 않던 것).
26. **오른쪽 열 내용은 오른쪽 끝**(UE 773–786행 HAlign_Right). 값|되돌리기 손잡이로 오른쪽 열을 넓힐 수 있는 것은 UE와 같다(`DetailColumnSizeData` 오른쪽 비율). 되돌리기 단추는 양옆 여백 2를 둔다(UE `DetailsView.ExtensionToolBar.Button` NormalPadding (2,2,2,2) — 열 끝에 붙지 않게, 2026-12-08 사람 확인, "PropertyGrid.RightPadding" 키 — 42.7절 UWS3b2).
27. **이름 뒤 확장** `MakeNameExtension`(원본 공장 — 격자는 값 칸을 먼저 만든 뒤 부른다). 변환 배율 잠금은 UE처럼 이름 칸에 두고(왼쪽 여백 4 — "PropertyGrid.NameExtensionPadding" 키), 변환 값 칸은 375 고정 대신 값 칸을 채운다(다른 행과 오른쪽 끝 맞춤 — Rocks 개선, UE는 min = max 375). 이름 위젯은 왼쪽 정렬이라 확장은 이름 글자 바로 뒤에 온다(UE `FDetailWidgetRow` NameWidget `HAlign_Left` — 열 오른쪽 끝에 붙던 것을 고침, 2026-12-08 사람 확인). 이름 칸은 남는 폭으로 늘지 않고(FillContent 늘림 계수 0) 좁으면 줄어 말줄임한다.
28. **글자 크기**는 UE `PropertyWindow.NormalFont`·`BoldFont` = Small·SmallBold 8(96 DPI 포인트)이다. `PropertyGridFontSize`가 11(px로 잘못 읽은 값 — 실제로는 약 14.7 px)이라 글자가 답답했다. 갤러리 견본 값 부품도 `GetDetailFont`(Small 8)로 맞췄다.
29. **색 견본**은 UE 디테일 색 속성 모양(25.6)에 1 px 띠를 더했다.
30. **스크롤 막대 칸**의 숨김은 Hidden이다(Collapsed면 측정에서 빠져, 보이게 바꾼 첫 배치에서 폭 0으로 그려지지 않았다). 개정 6에서 막대는 트리 목록 막대로 옮겼다(35.13).
31. **갤러리 견본**에 Collision 범주를 더했다: Body Setup(구조체) → Mass·Response(구조체) → Profile Name·Notify Hits(편집 조건)·Channels(배열) → 원소(깊이 4), Generate Overlaps. 중첩 구조체는 처음 펼침(저장값 흉내)이고 패널 높이는 펼친 행 전부가 한 화면에 드는 940이다.
32. **위 줄 숨김**(PGM — 16.11): `Args::showFilterArea`(기본 참). 거짓이면 검색 상자·보기 설정 단추를 만들지 않고 호출자가 자기 검색 상자 글자를 `SetSearchText`로 넘긴다(UE `bCustomFilterAreaLocation` — 프로젝트 설정 창).
33. **처음 펼침은 처음 보는 항목마다 묻는다**(PGM): 자식이 없어도 묻는다 — 처음엔 빈 범주(폴더를 고른 Content Browser Details의 셋째 범주)에 나중에 자식이 생겨도 처음 펼침을 따른다. 원본 키는 항목의 정체라 다른 대상의 같은 자리 속성에 같은 키를 다시 쓰지 않는다(속성 키에 대상 id를 넣는 원본이 그 예다 — 같은 키가 처음엔 잎, 나중엔 배열이면 이미 본 키라 펼침을 다시 묻지 않는다. 처음 이 규칙을 쓴 Content Browser 견본은 Rocks Strata ST8a6에서 지웠고, 동작은 `PropertyGridTests`가 덮는다).
34. **배열 더하기는 펼친다**(PGM 리뷰): 머리의 더하기는 원본 `OnArrayAdd` 뒤 다시 읽고 그 머리와 조상을 펼쳐 새 원소를 보인다(UE `FPropertyEditor::OnAddItem` "Expand containers when an item is added to them" — `PropertyGrid::ArrayElementAdded`).
35. **복사·붙여넣기는 원본이 켠다**(PGM 리뷰): `CanCopy`를 더하고 `CanCopy`·`CanPaste` 기본을 거짓으로 바꿨다 — 구현하지 않은 원본의 행 메뉴 Copy·Paste(범주 메뉴 포함)는 꺼지고 Shift 누름 단축은 맥박 없이 아무것도 하지 않는다(아무 일도 하지 않으면서 성공처럼 보이지 않게). 원소 메뉴 Insert는 `CanArrayInsert`(기본 참 — 원소 수 한도가 있는 원본이 끈다).
36. **값 부품 콜백은 키로 다시 찾는다**(원본 쪽 규칙 — PGM 리뷰): 행은 다음 배치에서 풀리므로(초점 잃음 확정이 그때 온다) 값 콜백이 원본 저장소 포인터를 잡으면 자산이 바뀌거나 배열이 재할당된 뒤 옛 자리에 쓴다. 견본 원본은 콜백이 키를 잡고 부를 때 다시 찾으며, 없으면 경고하고 버린다.

### 35.12 편집 조건 세 상태(개정 5 — 2026-12-04, rocks-e8 요청)

- 근거: 편집 메타데이터(Docs/Design/EditorMetadata 3.4절)에서 여러 대상의 편집 조건 값이 갈리면 Indeterminate다. `Optional<bool>`로는 섞임을 나타낼 수 없었다.
- `PropertyGridItem::editConditionToggle`은 `Optional<CheckState>`다(없으면 체크 상자 없음). `CheckState`는 UiFramework `Controls/CheckState.h`로 떼어(체크 상자 전체를 끌어오지 않게) `CheckBox.h`가 include한다.
- 섞임: 체크 상자는 미정 모양(`CheckState::Indeterminate`), 이름·값은 편집 가능으로 보인다(꺼짐만 비활성 — 붙여넣기 가능 여부도 같다).
- 누름: 섞임에서 누르면 켜짐이다 — 원본 콜백 `OnEditConditionChanged(key, true)`(모든 대상에 true를 쓰는 것은 원본 몫). UE `FPropertyNode::ToggleEditConditionState`(PropertyNode.cpp 1617–1625행)는 대상을 돌며 누적 AND를 뒤집어 그 자리에서 쓰므로 섞임이 남을 수 있다(예: 참·거짓 → 거짓·참) — Rocks는 모두 켬으로 정해 그 결함을 따르지 않는다. 켜짐 → 꺼짐, 꺼짐 → 켜짐은 그대로다.
- 시험: `ToolElements_PropertyGridEditConditionIndeterminate`(섞임 모양·편집 가능·누르면 true).

### 35.13 스크롤 막대는 트리 목록 막대(개정 6 — LS1, 38장)

- 격자가 달던 막대(`scrollBar_`·`scrollSlot_`·`SyncScrollBar`, 보이면 표 여백을 (0, 0, 16, 1)로 바꾸기)를 지우고 `TreeView` 막대를 쓴다. 표 여백은 늘 (0, 0, 0, 1)이다.
- 모양은 같다: 막대는 앱 스타일 "Scrollbar" 두께이고, `ApplyStyles`가 좌우 여백 (16 − 두께) ÷ 2를 줘 Reserve 칸 16 가운데에 둔다(`PropertyGridScrollBarWidth` — UE SBox WidthOverride 16 안 스타일 두께 막대). 넘치면 행 영역이 16 준다(UE 표 여백 오른쪽 16과 같은 결과). 두께가 16보다 두꺼우면 여백 0이다.
- 막대 보임이 바뀔 때 다시 배치하던 격자 쪽 두 번 배치도 목록이 맡는다(38.5 4번).
- `VerticalScrollBar()`는 트리 목록 막대다(첫 배치 전이면 nullptr).

### 35.14 고정 길이 컨테이너(개정 7 — RocksStrata 29장 ST6b3b2)

- `PropertyGridItem::fixedCount`(기본 거짓)를 더한다. 배열 머리에서 참이면 원소 수 글자만 보이고 더하기·비우기 단추를 만들지 않는다. 배열 원소에서 참이면 원소 메뉴(Insert·Delete·Duplicate)를 만들지 않는다. 정적 배열(UE C 배열 — 단추 없음)과 원소 수를 바꿀 수 없는 원본이 쓴다.

### 35.15 Set·Map 원소 행(개정 8 — RocksStrata 29장 ST6b3b3)

- `containerKind`는 원소 행에도 쓴다(원본이 머리와 같은 값을 준다). Map 원소 이름은 원본 `displayName`(키 글자 — UE Map 원소 행은 키가 이름 칸)의 보통 이름 레이블이고, Array·Set 원소 이름은 "Index" "[" n "]" 그대로다.
- Set·Map 원소 메뉴는 Delete만이다(Insert·Duplicate는 배열만 — 키가 원소 자리를 정한다, UE도 배열만). 시험: `ArrayElementMenuAndReadOnlyArrays`가 Map 원소 이름·Set·Map 메뉴 항목을 본다.

### 35.16 값 칸 폭 — UE 규칙(개정 9 — 2026-12-11, 사용자 지적)

- 근거: 사용자 지적 "디테일 패널(인스펙터) 값 칸이 너비를 꽉 채운다. 특히 색·글자 입력이 그렇다. UE 디테일 패널은 그렇지 않으니 UE 체계를 확인해 같게 하라". 행 값 칸 슬롯이 Fill이었고 `valueMinWidth`·`valueMaxWidth`는 슬롯 크기만 묶었다. 그래서 값 부품이 값 열 끝까지 늘었다.
- UE 5.8 규칙(로컬 클론 release 5.8.4 `f45729c0b`, `Engine/Source/Editor/PropertyEditor` 아래):
  - 값 칸 내용은 `SConstrainedBox`(MinWidth·MaxWidth)로 감싼다(`Private/SDetailSingleItemRow.cpp` 424–429행). 원하는 폭은 max(최소, 내용 폭)이다. 최대가 최소보다 클 때만 min(최대, ·)을 한다. 둘 다 0이면 내용 폭 그대로다(`Private/SConstrainedBox.cpp` 21–41행). 그래서 최소 = 최대(예 125·125)는 "적어도 125"이고 내용이 넓으면 더 넓다.
  - 값 열 가로 상자 슬롯은 남는 폭을 받는다. 그 안 정렬은 `ValueWidget.HorizontalAlignment`이고 기본 `HAlign_Left`다(`Public/DetailWidgetRow.h` 113행, `Private/DetailPropertyRow.cpp` 1118행). 값은 원하는 폭으로 왼쪽에 붙는다. 열이 더 좁으면 열 폭으로 줄고 넘친 쪽은 잘린다(`SDetailSingleItemRow.cpp` 582–590행, Clipping OnDemand).
  - 사용자 정의 행의 기본 폭은 125·125다(`Private/DetailWidgetRow.cpp` 6–7행). 사용자 정의가 없는 속성 행은 값 위젯 종류의 `GetDesiredWidth`를 쓴다(`DetailPropertyRow.cpp` 1159–1160행, `PropertyEditorHelpers.cpp` 150–358행).
  - 필수 단추(배열 원소 메뉴 등)는 값 위젯과 같은 가로 상자의 Auto 칸(왼쪽 4)이다. 그래서 제한 폭 안에 든다(`DetailPropertyRow.cpp` 1125–1178·1199–1206행).
- 종류별 폭(최소·최대, 이름 있는 상수 — ToolElements `PropertyGrid/PropertyGridValueWidth.h`):

| 상수 | 최소·최대 | 쓰는 곳 | 출처 |
|---|---|---|---|
| `PropertyGridDefaultValueWidth` | 125·125 | 폭을 주지 않은 행(사용자 정의 행 기본) | `DetailWidgetRow.cpp` 6–7행 |
| `PropertyGridNumericValueWidth` | 125·125 | 숫자 | `UserInterface/PropertyEditor/SPropertyEditorNumeric.h` 376–392행 |
| `PropertyGridByteValueWidth` | 75·75 | 열거가 아닌 uint8 | 같은 곳 382–386행 |
| `PropertyGridBitmaskValueWidth` | 125·400 | 비트 마스크 | 같은 곳 390행 |
| `PropertyGridTextValueWidth` | 125·600 | 한 줄 글자·이름·읽기 전용 글자 | `SPropertyEditorText.cpp` 158–171행 |
| `PropertyGridMultiLineTextValueWidth` | 250·600 | 여러 줄 글자 | 같은 곳 |
| `PropertyGridComboValueWidth` | 125·400 | 열거·콤보 | `SPropertyEditorCombo.cpp` 12–16행 |
| `PropertyGridBoolValueWidth` | 0·0(체크 상자 폭) | bool | `SPropertyEditorBool.cpp` 36–41행 |
| `PropertyGridAssetValueWidth` | 250·350 | 자산·객체 참조 | `SPropertyEditorAsset.cpp` 935–938행 |
| `PropertyGridClassValueWidth` | 200·400 | 클래스 참조 | `SPropertyEditorClass.cpp` 92–96행 |
| `PropertyGridStructPickerValueWidth` | 125·400 | 구조체 형 고르기(UScriptStruct* 고르기) | `SPropertyEditorStruct.cpp` 51–55행 |
| `PropertyGridInstancedStructValueWidth` | 250·250 | InstancedStruct 형 콤보(35.17) | `StructUtilsEditor/Private/InstancedStructDetails.cpp` 510행(최소 250, 최대는 행 기본 125라 "적어도 250") |
| `PropertyGridArrayItemValueWidth` | 130·500 | 공장 없는 struct인 배열·Map 원소(35.17) | `SPropertyEditorArrayItem.cpp` 119–122행 |
| `PropertyGridGuidValueWidth` | 325·325 | Guid(35.17) | `DetailCustomizations/Private/GuidStructCustomization.cpp` 77–78행 |
| (대응 없음) | 250·600 | UE instanced UObject inline 행 | `SPropertyEditorEditInline.cpp` 212–215행 — Rocks에 instanced UObject 행이 아직 없다 |
| `PropertyGridStructHeaderValueWidth` | 0·130 | 값이 없는 구조체 머리 | `SPropertyEditor.cpp` 26–40행 |
| `PropertyGridContainerValueWidth` | 170·170 | 배열·Set·Map 머리 | `SPropertyEditorArray.cpp` 54–58행, `SPropertyEditorSet.cpp` 49–53행, `SPropertyEditorMap.cpp` 49–53행 |
| `PropertyGridColorValueWidth` | 125·125 | 색 | `DetailCustomizations/Private/ColorStructCustomization.cpp` 116–143행(최소 125, 최대는 행 기본 125) |
| `PropertyGridVectorValueWidth(n)` | 125n·125n | 성분 n개 벡터·회전·사원수 | `DetailCustomizations/Private/MathStructCustomizations.cpp` 149–150행, Transform 행 `ComponentTransformDetails.cpp` 506–507·570–571·629–630행(375) |

- Rocks 구현:
  - `PropertyGridValueWidth { float min; float max; }`와 위 상수를 둔다. `PropertyGridItem::valueMinWidth`·`valueMaxWidth`를 `Optional<PropertyGridValueWidth> valueWidth`로 바꾼다(하위호환 없음). 비우면 종류 기본이다: 배열 머리 `PropertyGridContainerValueWidth`, Group(값 칸 없음) 0·0, 그 밖 `PropertyGridDefaultValueWidth`.
  - 행: 값 부품과 원소 메뉴를 담은 가로 쌓기를 `SizeBox`로 감싼다. 범위는 최소 min이고, 최대는 max > min이면 max, 아니면 무한이다(UE `SConstrainedBox`와 같은 규칙). 값 칸 Frame이 그것을 왼쪽(Start)에 둔다. 값 부품은 쌓기 안 Fill이라 제한 폭을 채운다(UE 값 위젯 칸과 같다). 열이 좁으면 열 폭으로 줄고 잘린다(지금 잘림 그대로).
  - 원본은 값 부품 종류대로 폭을 준다.
    - 갤러리 Details 견본: Transform 세 행 375, bool, 숫자, Mobility 콤보, Tint 색, 글자, Notes 여러 줄, 구조체 머리(Body Setup·Response) 0·130, 원소 글자.
    - Project Settings: 글자·체크·콤보·숫자, 지도 고르기는 자산(UE 지도 자산 고르기), 원소 글자.
    - Inspector(RocksStrata 29장): `Describe`가 행 값 형식으로 고른다. bool·숫자(uint8은 byte)·글자·이름·열거·클래스·객체 참조·InstancedStruct는 위 표를 쓴다. Text·Guid·Digest256 읽기 전용은 글자 폭이고 AssetId·Soft 참조는 에셋 칸 폭이다(RocksStrata 29장 ST6b3d3 — AssetId가 에셋 칸이 됐다). Vec2·IntVec2는 250, Vec3·IntVec3·Rotator는 375, Vec4·Quat는 500이다. Color·LinearColor는 125이고, 공장 없는 struct 머리는 0·130이다. Set 원소 키 글자는 글자 폭이다. Optional은 안쪽 형식 폭이다. 등록부에 사용자 struct 공장만 있는 형식은 기본 125·125다(UE 사용자 정의 행 기본과 같다). 공장이 폭을 직접 고르는 것은 후속이다(UE `ValueContent().MinDesiredWidth`).
- 시험:
  - `ToolElements_PropertyGridValueWidth`: 넓은 열에서 기본 행 값은 왼쪽 125 폭이다. 글자 행은 내용 따라 125–600 사이다. 최소 ≥ 최대면 최대를 무시한다. 좁은 열에서는 열 폭으로 준다. 배열 머리는 170이다.
  - Inspector `Describe` 폭 표 시험이 있다.
- 갤러리 확인: Editor Parts의 Details 견본과 Project Settings 스냅샷에서 값이 왼쪽에 붙고 열 끝까지 늘지 않는지 본다.

### 35.17 값 칸 폭 리뷰 반영(개정 10 — 2026-12-11)

리뷰(22ec2e38e·Strata 237d86de4)의 지적을 이렇게 고친다. 중요 지적은 없었다.

1. **InstancedStruct.** UE는 `FInstancedStructDetails`가 `MinDesiredWidth(250)`만 준다(최대는 행 기본 125라 "적어도 250"). `PropertyGridInstancedStructValueWidth` 250·250을 Inspector `Instanced` 노드와 `InstancedStruct` 값에 쓴다. 35.16 표의 StructPicker 출처 설명을 UScriptStruct* 고르기로 고친다.
2. **배열·Map 원소인 struct.** UE는 단일 선택의 배열·Map 원소를 `SPropertyEditorArrayItem`(130·500, 값 칸에 "{N} members")이 맡는다. 공장 없는 struct 원소 행(`node.element`가 있고 Struct이며 공장 없음)은 `PropertyGridArrayItemValueWidth` 130·500이다. "members" 글자는 후속이다. Set 원소는 UE도 키 편집기라 그대로다.
3. **빈 Optional.** UE는 값이 없는 Optional을 170·170으로 둔다(`SPropertyEditorOptional.cpp` 86–97행). 빈 Optional은 `PropertyGridContainerValueWidth` 170이고, 찬 Optional은 안쪽 형식 폭이다.
4. **Guid.** UE는 325·325다. `PropertyGridGuidValueWidth`를 쓴다.
5. **배열 머리 170 두 겹.** 값 칸 Frame의 `SetDesiredSize({PropertyGridArrayValueWidth, 0})`와 SizeBox 기본 폭이 같은 170을 두 번 걸어, 원본이 준 `valueWidth`가 170 아래로 줄지 않았다. Frame 크기를 지우고 SizeBox 하나로 둔다. 상수 `PropertyGridArrayValueWidth`는 지운다(`PropertyGridContainerValueWidth` 하나).
6. **최대 NaN.** `{125, NaN}`이 비교 거짓으로 "적어도 125"가 되었다. 행 짓기가 먼저 최소·최대가 유한하고 0 이상인지 보고, 아니면 같은 Error 경로(Log::Error·행 짓기 실패)다.
7. **"고정" 표현.** 최소 = 최대는 "적어도"다(원소 메뉴가 붙거나 내용이 넓으면 더 넓다). 주석을 고친다.
8. **시험.**
   - `ToolElements_PropertyGridValueWidth`: 원소 메뉴가 제한 안에 들고 값 부품이 그만큼 줄어든다(글자 125·600 원소 행), 최소 > 최대(250·125 — 최대 무시), 좁은 열에서 375 벡터 행이 열 폭으로 준다, 배열 머리에 원본이 0·0을 주면 170 아래로 준다.
   - `ToolElements_PropertyGridValueWidthRejects`: 음수 최소·NaN 최대는 행 짓기 실패와 Error다.
   - Inspector: Set 원소 키, Optional(빈·찬), InstancedStruct, 클래스·객체 참조, struct 배열 원소, 사용자 struct 공장이 있으면 비움(공장을 등록할 때 폭을 줄 수 있다 — RocksStrata 33.13절 11), Guid.

### 35.18 체크 상자의 툴팁과 읽기 전용 행(개정 12 — RocksStrata 29장 ST6d14)

- `PropertyGridItem::editConditionToolTip`은 편집 조건 체크 상자의 툴팁이다. 원본이 글을 쥐고, 없으면 툴팁이 없다. 행을 묶을 때 단다.
- `editConditionWhenReadOnly`가 참이면 읽기 전용 행에서도 체크 상자와 되돌리기를 누를 수 있다. 체크 상자가 그 잠금을 여닫는 행에 쓴다(지형 region의 덮어쓰기). 값 칸과 배열 단추, 붙여넣기는 그대로 잠긴다. 행이 `enabled=false`면 이것과 상관없이 모두 꺼진다.
- 시험: `ToolElements_PropertyGridEditConditionWhenReadOnly`.

### 35.19 열을 채우는 값 칸(개정 14 — RocksStrata 29장 ST6d23)

- `PropertyGridValueWidth::fills`가 참이면 값 칸이 열을 채운다(UE `ValueContent().HAlign(HAlign_Fill)`). 최대와 내용 폭은 보지 않고, 최소는 그대로다. 넓을수록 좋은 칸에 쓴다(곡선 화면).
- 원소 메뉴는 채운 폭 안에 든다. 열이 최소보다 좁으면 열 폭으로 준다(35.16절과 같다).
- 시험: `ToolElements_PropertyGridValueWidthFills`.

### 35.20 이름의 툴팁(개정 16 — RocksStrata 29장 ST6d29)

- 이름 위에 커서를 두면 도움말이 뜬다. 이름 레이블이 포인터를 받지 않아, 이름 아래에 글이 붙은 행이 아니면 도움말이 한 번도 뜨지 않았다. 이름 레이블만 포인터를 받게 한다. 누름은 처리하지 않으므로 행으로 올라간다.
- 이름이 줄어들어 있으면 툴팁 맨 위에 전체 이름을 쓰고, 빈 줄 뒤에 도움말을 쓴다. 도움말이 없으면 이름만 쓴다. UE는 도움말만 보여, 앞부분이 같은 긴 이름들을 구분할 수 없다.
- 줄었는지는 툴팁을 여는 순간에 본다. 열 폭은 분할선이 바꾼다. 다 보이고 도움말도 없으면 열지 않는다.
- 배열과 Set 원소의 이름("Index [n]")에는 전체 이름을 붙이지 않는다. 짧은 번호라 말줄임하지 않는다. 도움말만 뜬다.
- 접근성 설명은 도움말 그대로다. 이름은 접근성 이름이 이미 전한다.
- 상태만 다시 적용할 때(`UpdateItemStates`) 이름과 도움말이 앞서 단 것과 같으면 툴팁을 다시 달지 않는다. 다시 달면 기다리던 툴팁과 떠 있는 툴팁이 모두 닫힌다. World가 도는 동안 Inspector는 거의 프레임마다 상태를 다시 적용하므로, 그대로 두면 툴팁이 뜨지 못한다. 문구가 바뀌면 새로 단다.
- 시험: `ToolElements_PropertyGridNameToolTipOpensOnHover`, `ToolElements_PropertyGridNameToolTipShowsTheWholeName`, `ToolElements_PropertyGridNameToolTipSurvivesStateUpdates`.

### 35.21 행 전체 폭의 경고(개정 17 — RocksStrata 29장 ST6d30)

경고(`nameWarning`)가 이름 칸 안에 있어 좁은 패널에서 한 단어씩 줄이 바뀌고, 칸보다 긴 단어는 중간에서 끊겼다. UE 5.8의 상세 창은 경고를 행 전체 폭(`WholeRowContent`의 `SWarningOrErrorBox`, 자동 줄바꿈)에 둔다(`AnimMontageSegmentDetails.cpp`, `ObjectDetails.cpp`). 우리는 경고가 어느 값의 것인지 보이도록 별도 행이 아니라 그 값의 행 안, 열 아래에 둔다.

- **배치.** 행은 위의 열 부분(이름 | 값 | 오른쪽)과 아래의 경고 줄이다. 경고 줄은 행의 폭을 다 쓰고, 열 폭을 바꿔도 그대로다. 글이 폭을 넘으면 줄을 바꾸고 행이 높아진다. 모양은 아이콘과 색 글자다(상자를 두르지 않는다).
- **왼쪽 맞춤.** 아이콘은 이름이 시작하는 자리에서 시작한다. 자리는 이름 앞 칸들(들여쓰기 띠, 화살표, 편집 조건 체크 상자)의 실제 폭과 여백을 더해 얻는다. 깊은 행과 체크 상자가 있는 행도 맞는다.
- **높이.** 열 부분은 경고가 없을 때와 같은 높이(적어도 `PropertyGridRowMinHeight`)이고, 화살표·이름·값·되돌리기는 그 안에서 가운데다. 경고 줄의 높이는 그 아래에 더한다. 개정 15의 이름 칸 위아래 여백은 없앤다. 분할선도 열 부분에만 있다.
- **들여쓰기 띠.** 경고 줄까지 이어진다. 띠 위의 그림자는 행의 맨 위에만 있다(`PropertyGridRowIndent::SetContinued`).
- **여백은 테마 키다**(42.7절 UWS3b2 표): "PropertyGrid.WarningIconGap"(아이콘과 글 사이, small 4), "PropertyGrid.WarningPadding"(0, 0, small, small — 경고 줄의 오른쪽과 아래). 아래 여백 때문에 글이 행 경계에 닿지 않는다.
- **어느 행에나 보인다.** 배열·Set 원소, 원본이 `MakeNameElement`로 이름을 만든 행, `MakeWholeRowElement`의 행(요소 아래, 요소가 시작하는 자리에 맞춤)도 같다. 전에는 앞의 둘이 경고를 버렸다. 범주와 고급 펼침 행에는 없다.
- **`nameNote`는 이름 칸에 남는다.** 이름 바로 아래의 짧은 설명이라 이름과 함께 읽는다. 경고는 그 아래다.
- **상태와 입력.** 꺼진 행에서는 아이콘과 글이 이름처럼 흐려진다. 경고 위에서도 이름의 툴팁이 뜬다(전체 폭 행은 이름이 없어 뜨지 않는다). 누름은 행으로 올라가므로 고르기와 오른쪽 누름 메뉴가 행과 같다.
- **알려진 한계: 오른쪽에서 왼쪽 언어.** 열의 순서(`Splitter`)와 경고 줄은 뒤집히지 않지만, 이름 칸의 내용과 전체 폭 행의 요소는 `StackPanel`이 이미 뒤집는다. 그래서 띠와 이름은 이름 칸의 오른쪽 끝에서 시작하고 경고 줄의 띠와 아이콘은 행의 왼쪽에 남는다. 띠가 이어지지 않고 맞춤도 어긋난다. 지금 에디터는 영어만 쓰므로 미룬다. `Splitter`를 뒤집을 때 `PropertyGridRowIndent`와 경고 줄을 함께 맞춘다.
- **파일.** 경고 줄은 `PropertyGridRowWarning`(비공개 Element)이다.
- 시험: `ToolElements_PropertyGridNameWarnings`, `ToolElements_PropertyGridNameWarningWraps`, `ToolElements_PropertyGridWarningUsesTheWholeRow`, `ToolElements_PropertyGridWarningAlignsWithTheName`, `ToolElements_PropertyGridWarningShowsOnEveryRowShape`, `ToolElements_PropertyGridWarningFollowsTheRow`, `ToolElements_PropertyGridWarningFollowsCollapsing`(접었다 펴기), `ToolElements_PropertyGridWarningShowsWithMixedValues`(여러 대상의 값이 갈린 행).

### 35.22 행을 떠난 초점(개정 18 — RocksStrata 29장 STD113)

초점을 가진 값 칸은 원본이 새 값을 덮지 않는다. 그래서 초점이 떠난 뒤 다시 보일 때를 원본이 알아야 한다. `PropertyGridSource::OnRowFocusLeft(key)`가 그 알림이다.

- 키보드 초점이 속성 행(이름, 값 칸, 단추)의 밖으로 나갈 때 한 번 온다. 같은 행 안에서 옮긴 초점은 알리지 않는다.
- 글 칸의 초점 잃음 확정이 먼저 오므로, 원본은 확정한 뒤의 값을 읽는다.
- 초점을 옮기는 중에 온다. 원본은 이 안에서 행을 다시 짓거나 초점을 옮기지 않고 다음 프레임으로 미룬다.
- 반납된 행은 알리지 않는다. 다시 보이는 행은 새 값으로 칸을 만든다. 범주 행과 고급 펼침 행은 값 칸이 없어 알리지 않는다.
- 시험: `ToolElements_PropertyGridRowFocusLeft`.

### 35.23 범주 이름과 프로퍼티 이름의 가로 위치(개정 19)

범주 행과 그 바로 아래 프로퍼티 행의 이름은 같은 x(22)에서 시작한다. 전에는 1px 어긋났다.

- 까닭: UE는 편집 조건 체크 상자를 접어도 그 칸의 여백은 남긴다(`SDetailSingleItemRow`). 우리는 칸까지 없앴다.
- 이름 앞 자리는 `NameLead(grid)` 하나로 얻는다. 단축키 표(`CommandBindingTable`)도 같은 규칙이다.
- 시험: `ToolElements_PropertyGridNamesAlignWithTheirCategory`(배율 1·1.25·1.5·2).

### 35.24 구획 단추 줄(개정 20)

검색 줄 아래에 UE처럼 구획 단추를 둔다(`SDetailsView.cpp` 413행, `RebuildSectionSelector`, `OnSectionCheckedChanged`). 단추를 누르면 그 구획에 든 범주만 보인다.

- **원본이 구획을 준다.** `PropertyGridSource::OffersSections`, `ListSections`, `IsInSection`, `SelectedSections`, `OnSectionsSelected`. 기본은 구획이 없다. 어느 범주가 어느 구획인지와 고름의 기억은 원본의 몫이다.
- **단추 차례**: 원본이 준 구획, All, (도움 단추를 켰으면) Modified. 구획이 하나도 없으면 줄 전체를 숨긴다.
- **누르기**: 그 구획만 남는다. 같은 단추를 다시 눌러도 그 하나가 남는다. Ctrl과 함께 누르면 더하거나 뺀다. All은 고름을 비운다. 아무것도 고르지 않으면 All이 켜진 모양이다.
- **거르기**: 맨 위 범주만 가린다. 검색 낱말이 있으면 구획으로 거르지 않는다(UE `FDetailCategoryImpl::FilterNode`). Modified는 모든 구획에서 바뀐 속성만 보인다. 보기 메뉴의 "Show Only Modified Properties" 값은 바꾸지 않는다.
- **고른 구획이 지금 목록에 하나도 없으면** All과 같다. 기억은 지우지 않으므로 그 구획이 다시 나타나면 다시 거른다.
- **보기 설정**: `PropertyGridViewOptions::showSections`, `showHelperSections`. 둘 다 처음에는 꺼져 있다. 줄을 끄면 거르기도 꺼진다.
- **단추를 다시 만드는 때**: 보이는 구획의 목록이 바뀐 때뿐이다. `Refresh`마다 만들면 누르는 중인 단추를 잃는다.
- **모양**: 단추는 `BasicFilterButtonStyleName`("FilterBar.BasicFilterButton", UE `DetailsView.SectionButton`과 같은 값), 글은 작은 글꼴 8이다. 줄 여백은 "PropertyGrid.SectionPadding"(8, 2, 8, 7), 단추 사이는 "PropertyGrid.SectionGap"(4)이다. 폭이 모자라면 줄을 바꾼다.
- **UE와 다른 것**: 즐겨찾기 구획(Favorites)은 없다. 우리 격자에 즐겨찾기가 없다.
- 시험: `ToolElements_PropertyGridSectionsFilterCategories`, `ToolElements_PropertyGridSectionHelpersAndMenu`, `ToolElements_PropertyGridSectionRowSpacing`, `UiCore_BasicFilterButtonStyleMatchesUe`.

### 35.25 UE 값과 다시 대조(2027-01-03)

근거는 UE 5.8.4의 `SDetailsView`, `DetailPropertyRow`, `SDetailNameArea`, `SActorDetails`다. 코드만 적었고 빌드와 화면 확인은 하지 않았다.

1. **행 간격 27.** 범주·속성·고급 행은 칸 26(`PropertyGridRowMinHeight`)에 구분선 1(`PropertyGridRowSeparator`)을 더한다. 전에는 구분선이 칸 안에 들어 26이었다.
2. **깊이.** 범주 바로 아래 행의 깊이는 0이다. 첫 속성 행의 바탕은 Panel 그대로이고 그 자식부터 밝아진다.
3. **오른쪽 열.** `PropertyGrid::Args::rightColumnWidth`로 최소 폭을 정한다. Inspector 44, 설정 창 50이고 나머지는 `PropertyGridRightColumnMinWidth`다.
4. **바탕.** 스크롤 막대 칸과 마지막 행 아래는 구분선과 같은 Recessed다.
5. **아이콘 16.** 배열 단추, 원소 메뉴 화살표, 값 단추의 그림은 16이다. 배열 단추는 첫 단추 앞 5, 단추 사이 6이다(UE는 20×18 단추를 22 폭 상자 가운데에 두고 상자마다 4를 둔다).
6. **자식을 숨기는 행.** `PropertyGridItem::hidesChildren`이면 펼침 화살표와 자식 행이 없다. 값 칸이 자식을 모두 보이는 Transform의 세 행이 쓴다.
7. **편집 조건.** 섞인 편집 조건을 누르면 전처럼 모두 켠다(35.12절). `CheckBox`는 이제 섞임을 끄므로(42.9절) 행이 섞임을 따로 기억한다.
