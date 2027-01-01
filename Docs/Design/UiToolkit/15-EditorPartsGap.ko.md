## 15. 에디터 부품 빈칸 목록

UW4(9.1절)의 산출물 바탕이다. UE 5.8 에디터가 실제로 쓰는 부품(Slate·ToolWidgets·EditorWidgets·PropertyEditor·AppFramework)과 Rocks Element 층(UiFramework·UiCore·ToolElements 공개 헤더를 직접 읽어 판정)을 대조한다. 목적은 에디터를 지을 때 빠질 부품과 틀을 미리 찾는 것이다(사용자 목적).

- 개정 2(UW4e — 2026-12-04): 처음 대조(2026-11-25, 4d6d45ac) 뒤 UW4a–UW4d3·PGM·UW8·UW9·UW4g·UW4r·UW4w로 채운 부품을 반영해 표 전체를 다시 판정했다. 16장 갤러리와 UE `SStarshipGallery` 대조는 3절, 남은 빈칸과 그 담당 단계는 4절이다. 지난 판의 "없음" 판정은 지웠다(변경 이력은 git).
- 기준: UE 5.8.4 클론 `C:\github\UnrealEngine`(경로는 `Engine/Source/` 기준), Rocks worktree `C:\work\rocks\.claude\worktrees\ui-framework`(feature/ui-framework)
- Rocks 상태는 공개 헤더(필요 시 Private)를 읽어 판정했다. 이름이 비슷하다고 "있음"으로 치지 않았다
- 표기: **있음**(Rocks 이름) / **부분**(빠진 것) / **없음**(담당 단계가 있으면 적는다)
- Rocks 경로 약어: `UF/` = `Engine/Source/Runtime/UiFramework/Public/UiFramework/`, `UC/` = `Engine/Source/Runtime/UiCore/Public/UiCore/`, `TE/` = `Engine/Source/Developer/ToolElements/Public/ToolElements/`
- UE 경로 약어: `S/` = `Runtime/Slate/Public/`, `SC/` = `Runtime/SlateCore/Public/`, `TW/` = `Developer/ToolWidgets/Public/`, `EW/` = `Editor/EditorWidgets/Public/`, `PE/` = `Editor/PropertyEditor/`

## 1. 부품 목록

### 1.1 기본 입력

| UE 클래스 (파일) | 에디터 용도 | Rocks |
|---|---|---|
| `SButton` (`S/Widgets/Input/SButton.h`) | 모든 버튼, 툴바 버튼 | **있음** `Button` (`UF/Controls/Button.h`) + `ButtonStyle`(31·20장 스타일 키) |
| `SPrimaryButton`·`SPositiveActionButton`·`SNegativeActionButton`·`SSimpleButton`·`SSimpleComboButton`·`SActionButton` (`TW/`) | 강조 버튼, 아이콘만 있는 버튼 | **있음** `ActionButton` (`TE/Controls/ActionButton.h`, `ActionButtonKind`·`ActionButtonStyle`) |
| `SCheckBox` (`S/Widgets/Input/SCheckBox.h`) | 체크 상자, 토글 버튼, 라디오 | **있음** `CheckBox` — 3상태, 토글 버튼 모양("ToggleButtonCheckbox"), 라디오 스타일("RadioButton"). 묶음은 호출자가 상태 delegate로 만든다(UE와 같다) |
| `SSegmentedControl<T>` | 보기 방식 전환 | **있음** `SegmentedControl` (`UF/Controls/SegmentedControl.h`) |
| `SComboButton` | 화살표 붙은 버튼 + 드롭다운 | **있음** `ComboButton`(UiFramework `Controls/` — 콤보 모양·화살표·메뉴 채우기, `ComboBox`가 상속, Strata ST8d5c 2026-12-12), 스타일만 다른 `MenuAnchor` + `ComboButtonStyle`, 툴바 `ToolBarComboButton` |
| `SComboBox<T>`·`STextComboBox` | enum·옵션 선택 | **있음** `ComboBox`·`TextComboBox` |
| `SSearchableComboBox` | 항목이 많은 enum·클래스 선택 | **있음**(`TE/Controls/SearchableComboBox` — 41.1절) |
| `SEditableComboBox` | 직접 입력도 받는 콤보 | **있음** `EditableComboBox` |
| `SSpinBox<T>` | 숫자 드래그 입력 | **있음** `SpinBox` — `NumericKind`(Double·Float·Int8–Int64·UInt8–UInt64), 단위(`NumericUnit*`), 수식 입력(`NumericExpression`) |
| `SNumericEntryBox<T>` | 디테일 숫자 행(축 색 띠·Undetermined·스핀 없는 모드) | **있음** `NumericEntryBox` (`UF/Controls/NumericEntryBox.h`, `AxisColors`) |
| `SNumericVectorInputBox`·`SVectorInputBox`·`SRotatorInputBox` | Transform·벡터·회전 편집, 비율 잠금 | **있음** `VectorInputBox`·`RotatorInputBox`, `TransformInputBox`·`TransformRow`(`TE/Inputs/` — 34장). 빈칸: 위치 단위 표시를 끈 상태의 단위 입력(4절 G1) |
| `SSlider` | 볼륨, 색 채널 | **있음** `Slider`·`RadialSlider` |
| `SNumericDropDown` | viewport 카메라 속도 | **없음**(낮음 — 에디터 viewport 도구 모음 때) |
| `SHyperlink`·`SRichTextHyperlink` | 문서 링크, 로그·알림 안의 링크 | **있음** `Hyperlink`(31장), `RichText` 링크(27.7절 — 초점·접근성 Link 노드) |
| `SSearchBox` | 모든 패널의 검색 | **있음** `SearchBox`(+ `SearchResultInfo`) |
| `SFilterSearchBox`·`SBasicFilterBar`·`SFilterBar` | 필터 칩, 저장된 검색 | **부분**(`TE/Filtering/FilterBar`·`TextFilterExpression` — 41.1절. 저장된 검색·사용자 정의 텍스트 필터·필터 배지는 없음, 4절 G4) |
| `SInputKeySelector`, `SInputChord` | 키 선택, 단축키 편집 | **있음** `InputKeySelector`, `ChordEditBox`·`CommandBindingTable`(`TE/Controls/` — 34장 단축키 표·충돌 표시) |

### 1.2 텍스트

| UE 클래스 (파일) | 에디터 용도 | Rocks |
|---|---|---|
| `STextBlock` | 모든 레이블 | **있음** `TextLabel`(셰이퍼로 스스로 셰이핑, 말줄임·검색어 강조 `SetHighlightRanges`), `PlainLabel` |
| `SEditableText`·`SEditableTextBox` | 이름 입력, 검색, 문자열 값 | **있음** `EditableText`·`EditableTextBox`(UW9 — IME, undo, 단어 선택, 오류 표시) |
| `SMultiLineEditableText(Box)` | 여러 줄 문자열 | **있음** 같은 Element의 multiline 모드 |
| `SInlineEditableTextBlock` | 이름 바꾸기(F2) | **있음** `InlineEditableText` (`TE/Controls/`) |
| `SRichTextBlock` + marshaller | 도움말, 경고 상자, 알림 본문 | **있음** `RichText`(27장 — 데코레이터·아이콘·링크·선택), `MarkdownView` |
| `SyntaxHighlighterTextLayoutMarshaller`·`SyntaxTokenizer` | 코드·셰이더 보기, 콘솔 | **없음**(UT6 코드 편집 Element) |
| `SSuggestionTextBox` | 콘솔 명령 자동 완성 | **있음** `SuggestionTextBox` |
| `SErrorText`·`SErrorHint`·`SPopUpErrorText` | 이름 검증 오류 표시 | **있음** `InlineErrorText`·`ErrorHint`·편집 텍스트 오류 팝업(`ErrorReporter`) |
| `SWarningOrErrorBox`·`SRichTextWarningOrErrorBox` | 디테일·설정 창의 경고 띠 | **있음** `NoticeBox` (`TE/Controls/NoticeBox.h` — 경고·오류·정보, 스타일 "NoticeBox") |

### 1.3 목록·트리·표

| UE 클래스 (파일) | 에디터 용도 | Rocks |
|---|---|---|
| `SListView<T>` | 로그, 검색 결과 | **있음** `ListView` + `TableRowSource` — 가상화, 선택 방식 넷, 행 높이 Fixed·Measured(35.2절), 항목 클릭 통지. 행 오른쪽 클릭·drag는 행 Element가 받는다(Strata Outliner·Asset Browser). 스크롤 막대 내장·`SetExternalScrollBar`(LS1 — 38장) |
| `STreeView<T>` | Outliner, 클래스·경로 트리 | **있음** `TreeView` — key별 펼침, 펼침 통지(26장), 연결선(`ExpanderArrow` wires) |
| `STileView<T>` | Content Browser 타일 | **있음** `TileView` |
| `SHeaderRow`·`SMultiColumnTableRow` | 열 정렬·크기·숨기기 | **있음** `HeaderRow`(`HeaderColumnArgs`·`ColumnSortMode`·열 메뉴) |
| `SExpanderArrow` | 트리 펼침 화살표 + 들여쓰기 | **있음** `ExpanderArrow` |
| `SBreadcrumbTrail` | 경로 표시 | **있음** `Breadcrumb` (`TE/Controls/`) |
| `SCheckBoxList` | 체크 목록 대화상자 | **없음**(낮음 — 대화상자 부품과 함께, 4절 G6) |
| `IPropertyTable` | 속성 행렬(Property Matrix) | **없음**. 참고로만 적는다 |

### 1.4 배치·분할·스크롤

| UE 클래스 (파일) | 에디터 용도 | Rocks |
|---|---|---|
| `SBox`·`SBorder`·`SHorizontalBox`·`SVerticalBox`·`SOverlay` | 기본 배치 | **있음** `SizeBox`·`Frame`·`HorizontalStack`·`VerticalStack`·`Overlay` |
| `SGridPanel`·`SUniformGridPanel`·`SWrapBox` | 표, 버튼 줄, 줄바꿈 | **있음** `Grid`·`UniformGrid`·`WrapStack` |
| `SUniformWrapPanel` | 아이콘 격자 | **부분**. 갤러리 견본 줄은 `WrapStack`으로 같은 동작을 낸다. 칸 크기 통일 부품은 없다(낮음) |
| `SScrollBox`·`SScrollBar` | 스크롤 패널 | **있음** `ScrollView`·`ScrollBar` |
| `SScrollBorder` | 스크롤 시 위·아래 그림자 | **없음**(낮음) |
| `SSplitter`·`SSplitter2x2` | 패널 분할, viewport 4분할 | **있음** `Splitter`(UW4w — 규칙·크기 조정 방식). 2x2는 Splitter 중첩 |
| `SExpandableArea` | 범주, 설정 묶음 | **있음** `ExpandableArea`(+ `RolloutBox`, 스타일 "ExpandableArea") |
| `SSeparator`·`SSpacer`·`SHeader` | 구분선, 범주 제목 | **있음** `Separator`·`SectionHeader`. Spacer는 `SizeBox` |
| `SScaleBox`·`SDPIScaler`·`SConstraintCanvas`·`SWidgetSwitcher` | 배율, 앵커, 전환 | **있음** `FitBox`·`ScaleLayer`·`AnchorCanvas`·`Switcher` |
| `SEnableBox`·`SInvalidationPanel` | 비활성화, 캐시 | **있음** `Element::SetEnabled`·`CachePanel` |
| `SResizeBox` (`TW/`) | 손잡이로 크기 조정 | **없음**(낮음) |

### 1.5 독·탭·창

| UE 클래스 (파일) | 에디터 용도 | Rocks |
|---|---|---|
| `FTabManager`·`SDockTab` | 에디터 전체 배치 | **부분** `DockManager` (`TE/Docking/`) — 탭 생성기·역할 넷·분할 도킹·창 사이 이동·떠 있는 탭(`DockWindowController`)·닫기 버튼 툴팁 "Close Tab"(06장). 빈칸: 탭 오른쪽 클릭 메뉴의 나머지 항목, `FLayoutExtender`, Window 메뉴 자동 생성(4절 G7) |
| `FLayoutSaveRestore` | 배치 저장, 버전 무효화 | **있음** `SaveLayout`·`RestoreLayout`(JSON5·버전). 파일 위치는 앱 몫 |
| `SWindow` + `AddModalWindow` | 떠 있는 창, 모달 | **부분**. OS 창은 `UiWindowHost`·`PlatformWindow`. modal stack은 없다(4절 G6) |
| `SWindowTitleBar`·`SWindowTitleBarArea` | 직접 그리는 제목 표시줄 | **있음** `WindowTitleBar`·`WindowChrome`·`WindowControlButton`·`WindowTitleBarArea` |
| `SCustomDialog`·`SMessageDialog` | 확인·저장 대화상자 | **없음**(4절 G6) |
| `SSidebar`·`SWidgetDrawer` | Content Drawer, 상태 표시줄 drawer | **부분** `SWidgetDrawer`·`SDrawerOverlay` 대응 `DrawerBar`·`DrawerOverlay`(ToolElements `Drawers/` — RocksStrata 20.10절 L2). 독 탭을 좌우로 접는 사이드바(`STabSidebar`)는 `DockManager`가 한다(RocksStrata 44.4.4절). 독 탭이 아닌 내용을 담는 범용 `SSidebar`는 없음(4절 G7) |
| `SStatusBar` | 아래 상태 표시줄 | **부분** Strata 셸 상태 표시줄(서랍 단추 줄·상태 글·진행 영역 — RocksStrata 16·28장·20.10절). 범용 부품은 없음 |
| `SViewport`·`SEditorViewport` | 레벨·자산 viewport | **부분** `Viewport`(`WidgetSurface`). `SEditorViewport` 대응은 Strata 범위 |

### 1.6 메뉴·도구 모음·명령

| UE 클래스 (파일) | 에디터 용도 | Rocks |
|---|---|---|
| `FMenuBuilder`·`FMenuBarBuilder`·`FToolBarBuilder` | 메뉴 바, 오른쪽 클릭 메뉴, 도구 모음 | **있음** `MenuBuilder`·`MenuPanel`(하위 메뉴), `MenuBar`, `ToolBarBuilder`·`ToolBar`(넘침 chevron) — 32장 |
| `UToolMenus`·`FToolMenuEntry` | 이름 붙은 메뉴 등록·확장 | **없음**(Strata `MenuRegistry`) |
| `FExtender` | 확장 지점 | **없음**(Strata `MenuRegistry`와 함께) |
| `SMenuAnchor` + `FMenuStack` | 드롭다운, 하위 메뉴, 커서 위치 메뉴 | **있음** `MenuAnchor`(`OpenAt` 커서 위치 — 26.9절), 메뉴 층 하위 메뉴. 새 OS 창 방식은 UD4 |
| `FUICommandInfo`·`TCommands`·`FUICommandList`·`FInputBindingManager`·`FUIAction` | 단축키, 항목 동작 | **있음** `CommandSet`(부모 문맥·충돌 범위)·`CommandInfo`(범주·묶음)·`CommandList`·`BindingManager`(재지정 JSON5)·`MakeCommandAction`. 빈칸: 명령 아이콘·동작 형식(Toggle·Radio) 필드(4절 G8) |
| `FGenericCommands` | Cut·Copy·Paste 등 공용 명령 | **없음**(4절 G8) |

### 1.7 알림·tooltip

| UE 클래스 (파일) | 에디터 용도 | Rocks |
|---|---|---|
| `SToolTip` | 모든 tooltip | **있음** `ToolTip`·`ToolTipStyle`, 공용 `SetTextToolTip`(`UF/Popups/TextToolTip.h`), 대화형 tooltip |
| `IDocumentation`·`SDocumentationToolTip` | Ctrl+Alt 긴 tooltip, 문서 링크 | **없음**(Strata 문서 연결 때) |
| `SNotificationList`·`FSlateNotificationManager` | toast(진행·성공·실패, 버튼, 링크) | **있음**(`UF/Notifications/NotificationList`·`NotificationItem` — 41.2절. 창 안 층이고 창 호스트 자동 배치는 Strata 셸 때, 4절 G5) |
| `SProgressBar`·`SThrobber`·`SCircularThrobber` | 진행·로딩 | **있음** `ProgressBar`(marquee)·`ActivityIndicator` |
| `SSpinningImage` | 회전 아이콘 | **없음**. render transform으로 만든다(낮음) |

### 1.8 색

| UE 클래스 (파일) | 에디터 용도 | Rocks |
|---|---|---|
| `SColorBlock` | 색 견본(알파 체크무늬) | **있음** `ColorBlock`(`ColorBlockAlphaMode`) |
| `SColorWheel`·`SColorSpectrum`·`SSimpleGradient`·`SComplexGradient` | 색 선택 면, 채널 그라디언트 | **있음** `ColorWheel`·`ColorSpectrum`·`ColorSquare`·`ColorSlider`·`ColorArea`, `PaintBox` 그라디언트(25.2절) |
| `SColorPicker`·`SColorThemes` | 색 선택 창, 테마 견본 | **있음** `ColorPicker`·`ColorPickerButton`·`ColorThemeBar`·`ColorThemeStore`·`EyeDropperButton`·팔레트 |
| `SColorGradingWheel` | 색 보정 휠 | **없음**(낮음) |
| `SColorGradientEditor` | 색 커브 편집 | **없음**. Plume PUR6이 요청했다(4절 G16) |

### 1.9 디테일 패널(속성 편집)

UI 몫은 `PropertyGrid`(35장 — UW4d3·PGM)가 채웠다. 남은 것은 리플렉션 연결(속성 handle·사용자 정의 등록·Transaction)이고, 이것은 UI 밖 계약(CU1 편집 메타데이터 — 진행 중, CU4·CU6, UT0)이 먼저다.

| UE 클래스 (파일) | 에디터 용도 | Rocks |
|---|---|---|
| `IDetailsView`·`SDetailsView` | Details 본체: 검색, 고급 펼침 | **있음**(UI) `PropertyGrid` — 검색·거르기 영역·보기 설정·고급 토글·펼침 기억·스크롤. 여러 객체 동시 편집은 원본(`PropertyGridSource`) 몫 |
| `SDetailCategoryTableRow`·`SDetailSingleItemRow`·`SDetailExpanderArrow`·`SDetailRowIndent` | 범주 행, 속성 행, 들여쓰기 | **있음** PropertyGrid 행(범주·묶음·속성·배열 원소·고급) |
| `FDetailColumnSizeData` + 행마다 `SSplitter` | 이름·값 열 경계 공유 | **있음** `PropertyGridColumns`(35.2절) |
| `SPropertyEditorNumeric`·`Bool`·`Combo`·`Text`·`Color` | 형식별 값 칸 | **있음**(부품) `NumericEntryBox`·`CheckBox`·`ComboBox`·`EditableTextBox`·`ColorPickerButton` — 원본의 `MakeValueElement`가 고른다(견본 셋: Details·Project Settings·Content Browser). 리플렉션 형식 → 값 칸 자동 선택은 FieldHandle 뒤 |
| `SPropertyEditorAsset`·`SObjectPropertyEntryBox`·`SPropertyEditorClass` | 객체·자산·클래스 참조 | **부분**. 견본 참조 칸(형식 아이콘 + 콤보)만. 자산 선택기(썸네일·Browse·Use Selected)는 Strata 자산 단계 |
| `SPropertyEditorArray`·`Set`·`Map` | 원소 수, 추가·비우기, 원소 메뉴 | **있음** PropertyGrid 배열 머리·원소 메뉴(삽입·삭제·복제). Set·Map 형식 칸은 원본 몫 |
| `SPropertyEditorStruct`, 벡터 한 줄 표시 | 구조체 펼침 | **있음** 묶음 행 + `MakeNameExtension`·`TransformRowValue` |
| `SPropertyEditorEditInline`·`SPropertyEditorOptional` | instanced 하위 객체, Optional | **없음**(FieldHandle 뒤) |
| `SResetToDefaultPropertyEditor`·`SResetToDefaultMenu` | 기본값 되돌리기 | **있음** `ResetToDefaultButton`·행 메뉴 |
| `PropertyCustomizationHelpers::Make*Button` | 작은 아이콘 버튼 | **있음** 배열 추가(PlusCircle)·비우기·원소 메뉴 버튼 |
| `PropertyEditorCopyPaste`·`PropertyEditorClipboard` | 행 복사·붙여넣기 | **있음** 행 메뉴 Copy·Paste(`CanCopy`·`CanPaste`, 35.11절) |
| `IPropertyHandle`·`IDetailCustomization`·`IPropertyTypeCustomization`·`IPropertyRowGenerator` | 리플렉션 연결, 사용자 정의 | **없음**(4절 G2 — CU1·FieldHandle) |

### 1.10 드래그·드롭

| UE 클래스 (파일) | 에디터 용도 | Rocks |
|---|---|---|
| `FDragDropOperation`·`DetectDrag`·drag 이벤트 | drag·drop 기반 | **있음** UW4g(29장): `DragOperation`·`detectDrag`·`beginDrag`, Element drag 가상 함수, Application 라우팅 |
| `FDecoratedDragDropOp` | 커서 옆 장식 | **있음** `DragDecorator` |
| `FAssetDragDropOp`·Actor·Class drag op | 자산·액터 끌기 | **부분** Actor `OutlinerDragOperation`(ST9a4b — Outliner가 시작하고 부착과 Assistant 입력 칸이 받는다. EditorFramework 공개 `DragDrop/`), 에셋·폴더 `AssetDragOperation`(EditorFramework `DragDrop/` — Asset Browser가 시작하고, 폴더 옮기기, SoundGraph 편집기, Inspector 에셋 칸(Strata 33.13절 11)이 받는다). 레벨 viewport와 머티리얼 캔버스에 놓기는 아직 없다 |
| `SDropTarget`·`SAssetDropTarget` | drop 받는 칸 | **부분**. drop 칸 상태가 bool 하나다 — Candidate·Active·Rejected·세션별 상태는 DT1–DT3(36장) |
| `FDelayedDrag` | 문턱 넘어야 drag | **있음** `detectDrag` 문턱(`PointerDragThreshold`) |
| OS 파일 drop | 탐색기에서 끌어 임포트 | **있음** `OsFileDragOperation`(갤러리 끌기 견본 파일 칸 — Asset Browser 임포트는 Strata ST8c) |

### 1.11 기타

| UE 클래스 (파일) | 에디터 용도 | Rocks |
|---|---|---|
| `SImage`·`SLayeredImage` | 아이콘, 겹친 배지 | **부분** `Image`·SVG 아이콘(`VectorImageKey`). 겹친 이미지는 `Overlay` 조합(낮음) |
| `SCurveEditorPanel`·`FCurveEditor` | 곡선 편집 | **없음**(UT6). 선 그리기(`TryAddLines`)는 있다 |
| `SGraphEditor`·`SGraphPanel` | 그래프 편집 | **없음**. NodeGraph `GraphView`(NG5–NG7)가 다룬다 |
| `SSimpleTimeSlider`·`SScrubControlPanel` | 재생 막대 | **부분** `Timeline`(`TE/Controls/`). 재생 버튼 묶음은 없다 |
| `SOutputLog` | 로그 패널 | **있음** `OutputLog`(`TE/Logs/` — 37장 OL1) + Core `RingLogSink` |
| Widget Reflector | UI 트리 검사 | **없음**(스펙 6절 "UI 트리 검사기") |
| `SWizard` | 마법사 | **없음**(낮음) |
| (Rocks 추가) | 차트 | `XYChart`·`Histogram`·`Sparkline`·`FlameChart`(`TE/Charts/`) |

## 2. 틀(framework) 수준 상태

| 영역 | UE 5.8 | Rocks 지금 | 빈칸 |
|---|---|---|---|
| 스타일 집합 | `FSlateStyleSet`·`FAppStyle`·`FSlateWidgetStyle` 파생 | `StyleSet`·`StyleRegistry`·`CoreStyle`·`EditorStyle`·`GameWidgetStyle`, 형식별 스타일(31.10절 Hyperlink·ExpandableArea·NoticeBox 포함) | UMG PNG 자원 키(재배포 불가 — 코어 값으로 대신, 20.11절) |
| Brush | rounded box·외곽선, Box·Border·Image | `StyleBrush::RoundedBox`(반경·외곽선 색·두께), Box·Border·Image | 없음 |
| SVG·아이콘 | `FSlateVectorImageBrush` | SVG 래스터화·`VectorImageKey`·`CoreIcons`·Icons 탭 | 없음 |
| 그리기 primitive | Lines·Spline·Gradient·RotatedBox | `TryAddLines`(꺾은선·대시), `PaintBox` 그라디언트·외곽선 | 스플라인(곡선 편집·그래프 선 — UT6·NG5) |
| 텍스트 Element | 자동 셰이핑, 편집, rich text | `TextLabel` 셰이퍼·`EditableText`·`RichText`·`MarkdownView` | 구문 강조(UT6), BiDi 중첩 수준(27장) |
| MultiBox | 메뉴·툴바 빌더 | 32장 빌더·메뉴 바·툴바 | 없음 |
| 메뉴 등록 | `UToolMenus` | 없다 | Strata `MenuRegistry` |
| 명령·단축키 | `TCommands`·`FUICommandInfo`·`FInputBindingManager` | 부모 문맥·충돌 검사·재지정·단축키 표 | 아이콘·동작 형식 필드, 공용 명령 세트(G8) |
| 탭 배치 | `FLayout` 빌더, 저장, drawer, 확장 | JSON5 저장·복원, 생성기·그룹 | 배치 선언 빌더, 탭 메뉴 나머지 항목(G7) |
| 창·modal | `SWindow`·`AddModalWindow`·대화상자 | 호스트 + `PlatformWindow`, 떠 있는 탭 창 | UI 쪽 modal stack, 대화상자 부품(G6) |
| 드래그·드롭 | `FDragDropOperation` | 29장 틀·장식·OS 파일 | drop 칸 상태(DT1–DT3) |
| 알림 관리자 | `FSlateNotificationManager` | `NotificationList`(창마다 — Application에 단다)·`NotificationItem` — 41.2절 | 창 호스트 자동 배치·진행 알림(`StartProgressNotification`)·`QueueNotification`(G5) |
| 속성 handle·사용자 정의 | `IPropertyHandle`·`IDetailCustomization` | `PropertyGridSource`(앱이 짓는 원본) | FieldHandle·등록(G2 — CU1 뒤) |
| Transaction·Undo | `FScopedTransaction` | NodeGraph `GraphChange`만 | Object Transaction(G3) |
| 숫자 형식 | `TNumericUnitTypeInterface`·수식 | `NumericFormat`·`NumericUnit*`·`NumericExpression` | 단위 숨김 표지(G1) |
| 검색·필터 | `TTextFilter`·`SFilterBar` | 필터 식(`TextFilterExpression`)·필터 칩(`FilterBar`)·검색 콤보 — 41.1절 | 저장된 검색(G4) |
| UI 애니메이션 곡선 | `FCurveSequence` | `RolloutBox`·`RolloutEasing`·`UiTimer` | 없음 |
| 레이아웃 보조 | 가변 높이 행, 다중 열 | `ListRowHeightMode::Measured`, `HeaderRow` | 없음 |
| 접근성 | `FSlateAccessibleWidget` | `Application::AccessibleTree`, 역할(Link·Tree·ListItem 등), RichText 링크 노드(27.7절) | 플랫폼 접근성 API 연결(UW4u 뒤) |

## 3. 갤러리 대조(UE `SStarshipGallery`)

UE 갤러리(`Runtime/AppFramework/Private/Framework/Testing/SStarshipGallery.cpp`)의 탭은 Colors·Text·Icons·Starship Widgets·List Widgets 다섯이다(옛 "SLATE WIDGETS"는 기본 배치에서 꺼져 있다). Rocks 갤러리(16장)의 탭과 맞대면 다음과 같다.

| UE 탭 | Rocks 탭 | 판정 |
|---|---|---|
| Colors | Colors | **있음**. 테마 색 견본 + 색 선택 부품(Rocks 추가) |
| Text | Text | **있음**. 글꼴 크기·굵기, rich text·링크 견본 |
| Icons | Icons | **있음** |
| Starship Widgets | Widgets·Editor Parts | **부분**. UE `ConstructWidgetGallery`에서 살아 있는 칸(Primary·Default/Secondary·Simple·Toggle 버튼, SegmentedControl(+Alt), Check Box, Radio, SimpleComboBox·ComboBox, SSlider, SSpinBox, SNumericEntryBox(+No Spin), SEditableText·Box, 여러 줄 둘, SInlineEditableText, SSearchBox, SProgressBar(+marquee), Window Flash Button, Menu Bar, Toolbar) 의 대응 견본이 모두 있다(Window Flash Button은 39.1절 GL1a — Widgets 탭 "Window Flash" 행). UE가 주석으로 막은 칸(SHeader·SHyperlink·SBreadcrumbTrail·SCircularThrobber·SColorBlock·SRotatorInputBox·SSeparator·SSpacer·SSpinningImage — 1120–1310행)도 Rocks는 견본을 둔다 |
| List Widgets | Lists | **있음**(39.2절 GL1b — 목록·타일·트리, Add·Remove, 설정 칸, 열 머리 목록) |
| (없음) | Web Images·Layout·Behavior·Effects·Drag & Drop·Charts·Editor Parts·Output Log(Content Browser·Outliner 견본은 Strata ST8a6·ST9a5에서 지움), 따로 띄우는 Project Settings 창 | Rocks 추가. 에디터 패널 견본(Details·Project Settings)은 UE 에디터 패널 모양 대조(16.11–16.14절)를 따른다 |

Game UI 탭(UiWidget·UiScreens 게임 위젯 진열)은 39.3·39.7절 GL1c·GL1d다.

## 4. 남은 빈칸과 담당 단계

| 번호 | 빈칸 | 담당 |
|---|---|---|
| G1 | 위치 단위 표시를 끈 상태의 단위 입력 — `NumericUnitOptions`에 "단위 숨김" 표지(표시하지 않되 "1m" 입력은 받음, 34.3절) | 해소(2026-12-14 — 24.4절 `hideUnits`, 34장 위치 칸) |
| G2 | 리플렉션 → PropertyGrid 원본(FieldHandle, 형식별 값 칸 자동 선택, 사용자 정의 등록, 여러 객체) | CU1(진행 중) → FieldHandle(스펙 6절) |
| G3 | Object Transaction·Undo(drag 한 번에 Undo 하나) | Strata 편집 단계 |
| G4 | 필터 식·필터 칩·검색 콤보는 해소(UW4u-a1 — 41장). 남은 것: 저장된 검색·사용자 정의 텍스트 필터(UE `SFilterSearchBox` 저장·`FCustomTextFilter`), 추가 단추의 켜짐 배지(UE `Icons.BadgeModified`), Content Browser 견본의 칩 막대 | Strata 콘텐츠 브라우저 단계 |
| G5 | 알림 목록·알림 상자는 해소(UW4u-a2 — 41장). 남은 것: 창 호스트(UiWindowSet)가 창마다 목록을 자동으로 두기, 진행 알림(UE `StartProgressNotification`), 다른 스레드의 `QueueNotification` | Strata 셸 단계 |
| G6 | modal stack·대화상자 부품(`SCustomDialog`·`SMessageDialog`·`SCheckBoxList`) | UW4u |
| G7 | 탭 오른쪽 클릭 메뉴의 나머지 항목(닫기 등)·범용 사이드바(`SSidebar`)·배치 선언 빌더·Window 메뉴 자동 생성. 탭 아이콘과 독 탭 사이드바는 해소(RocksStrata 44.4.4절), 상태 표시줄 서랍은 해소(RocksStrata 20.10절 L2 — `DrawerBar`·`DrawerOverlay`) | Strata 셸 단계 |
| G8 | 명령 아이콘·동작 형식 필드, 공용 명령 세트(`FGenericCommands`) | Strata 셸 단계(`MenuRegistry`와 함께) |
| G9 | drop 칸 상태(Candidate·Active·Rejected·세션별) | DT1–DT3(36장) |
| G10 | 갤러리 Lists·Game UI 탭 | 해소(GL1b–GL1d — 39장) |
| G11 | 낮음: `SNumericDropDown`·`SScrollBorder`·`SResizeBox`·`SSpinningImage`·`SColorGradingWheel`·`SUniformWrapPanel`·겹친 이미지·`SWizard` | 쓰는 곳이 생길 때 |
| G12 | 구문 강조·곡선 편집기·스플라인 | UT6·NG5 |
| G13 | 목록 자체 스크롤 막대(UE `SListView` 내장·`ExternalScrollbar`) — UiDemo `BrowserScrollPanel`·`WebImageGrid`의 각자 배선을 지움 | 해소(LS1 — 38장) |
| G14 | (해소 — OL1, 37장) Output Log 부품·Core 고리 sink | 완료(2026-12-04) |
| G15 | 창 깜박임(UE `SWindow::FlashWindow` — 작업 표시줄 주의 끌기) API와 갤러리 "Window Flash" 견본 | 해소(GL1a — 39.1절, Mac·Android는 각 backend) |
| G16 | [Plume](../Plume/README.ko.md) PUR6(23.1절, 2026-12-14 접수)의 UiToolkit 몫: 그라데이션(색 커브) 편집기(UE `SColorGradientEditor` — 색·알파 정지점 막대, 정지점 추가·끌기·삭제, 색은 `ColorPicker`), 분포 값 위젯(상수·범위·커브를 고르는 값 칸 — UE Niagara 분포 입력). 커브 원천 어댑터와 공용 `EditorCurve`는 Strata 9.3절 묶음 F 몫 | UT6 곡선 편집기와 함께, Plume PU20 전 |
