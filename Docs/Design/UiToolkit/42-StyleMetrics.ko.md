## 42. 여백·크기 테마화(UWS — 9장 UWS)

- 상태: 개정 25(2026-12-12 — UWS3a2 단축키 표 키 셋의 뜻을 34장 개정 6 행 모양에 맞춰 바꿈: RowPadding·HeaderPadding은 행 안 여백, BundleIndent는 깊이 띠 한 단계 폭 xLarge, 가로 구조는 PropertyGrid 키를 읽음). 개정 24(2026-12-08 — UWS5 리뷰 반영 42.7: 갤러리 체크 상자·메뉴·Outliner 단추·Simple 콤보도 이름 스타일(`ComboBox::SetThemeComboStyle`·`ComboBoxStyleSource`, 스타일 이름 상수 5개), `RebuildStandardStyles`는 표준 등록부만(없으면 NotFound), self-test는 세 행을 재고 앞 등록부를 되돌림, `--density=`는 창에도 적용·self-test는 경고, 불꽃 자른 글자 수 단언). 개정 23(2026-12-08 — UWS4c 리뷰 반영(XYChart는 바깥 칸이 바뀔 때만 다시 계산, 다시 계산 산물·축 글자 간격·불꽃 상자 글자 자리 단언, 주석 자리)과 UWS5 설계·구현 기록 42.7: `StyleDensity`·`DensityStyleMetrics`·`RebuildStandardStyles`·`Application::GetStyleRegistry`, 갤러리 View > Density, `--density=`). 개정 22(2026-12-08 — UWS4b2 리뷰 반영(ColorPickerButton 모양은 부품이 정함을 헤더에 기록, 갤러리 테마 막대 상자 한계 기록, 툴팁 여백·막대에서 시작한 끌기 장식 단언)과 UWS4c 설계·구현 기록 42.7: 새 `ChartStyle`("Chart" — 그림 영역 바깥 칸·축 글자 간격·범례·판독 판·불꽃 글자 들여쓰기 7칸)). 개정 21(2026-12-08 — UWS4b1 리뷰 반영(ClippingRow는 같은 앱에 다시 붙어도 버린 정리 예약을 다음 배치에 다시 겸, 콤보 줄 간격 실패 경고, 2행 16진 줄 하한 기록, 묶음 사이 단언)과 UWS4b2 설계·구현 기록 42.7: `ColorPickerStyle` 테마 막대·색 단추·스포이드 칸 9개, `ColorThemeBar::Pitch`, `ColorDragOperation::Args::style`). 개정 20(2026-12-08 — UWS4b를 UWS4b1(정해진 색 격자·콤보)·UWS4b2(테마 막대·색 단추·스포이드·끌기 장식)로 나누고 UWS4b1 설계·구현 기록 42.7: `ColorPickerStyle` 팔레트 칸 6개). 개정 19(2026-12-08 — UWS4를 UWS4a(선택기·막대·사각형 배치 여백)·UWS4b(팔레트·테마 막대·작은 단추·끌기 장식)·UWS4c(차트 여백)로 나누고 UWS4a 설계·구현 기록 42.7: `ColorPickerStyle` 배치 칸 12개, `ColorPickerStyleName`). 개정 18(2026-12-08 — UWS3c3a 리뷰 반영(ActionButton은 원본 Text로 다시 묶음, 쓰지 않는 내용 여백 상수 지움, 아이콘 칸 고정 기록, Simple·콤보·글자 크기 시험)과 UWS3c3b 설계·구현 기록 42.7: ToolBar가 활성 "ToolBar"·"SlimToolBar"를 따름, `ClippingRow::ReplaceItem`). 개정 17(2026-12-08 — UWS3c3을 UWS3c3a(ActionButtonStyle·ToolBarStyle 등록, ActionButton 추종)·UWS3c3b(ToolBar 추종)로 나누고 UWS3c3a 설계·구현 기록 42.7). 개정 16(2026-12-08 — UWS3c2 리뷰 반영: 탭 머리는 탭 스타일을 값으로 들고 스스로 활성 "Docking.Tab"을 따름(옮겨진 머리가 해제된 관리자를 가리키던 결함 고침), 같은 테마 이름이면 복사하지 않음, 시험 보강). 개정 15(2026-12-08 — UWS3c1 리뷰 반영(`SetThemeStyle` 대체 스타일은 함수 `ButtonStyleSource`·이름은 복사, 실패하면 아무것도 바꾸지 않음, 파생 `ApplyStyles` 규칙 주석, 등록 이름 리터럴을 상수로 모음, 실패·대체·호출처 표본 시험)과 UWS3c2 구현 기록 42.7: `ButtonThemePadding`, `CheckBox::SetThemeCheckBoxStyle`, 바꾼 스타일·Dock 탭·창·체크 상자·색 부품 단추·툴팁 글자 크기·UiWidget 툴팁 정리, UWS3c3 단계 추가). 개정 14(2026-12-08 — UWS3b2 리뷰 반영(여백 묶음은 기억하기 전에 전체 검사 `IsValidPropertyGridSpacing`, 이름 뒤 확장 단언, 검색 줄·`barGap` 출처 표기, 다시 묶기 한계 기록)과 UWS3c를 UWS3c1·UWS3c2로 나눔, UWS3c1 구현 기록 42.7: `Button::SetThemeStyle`, 단추·메뉴 판·툴팁 글자 크기·차트 판 바탕의 명시 기본 스타일 전달 정리). 개정 13(2026-12-08 — UWS3b1 리뷰 반영(FilterBar 칩 사이·OutputLog 여백 UE 출처 정정과 Rocks 값 표기, OutputLog 스타일은 여백을 먼저 넣고 실패하면 통째로 되돌림·바깥 여백 검사, 시험 보강)과 UWS3b2 구현 기록 42.7: PropertyGrid 키 12개·`PropertyGridSpacing`). 개정 12(2026-12-08 — UWS3a3 리뷰 반영(단축키 팝업 두 곳의 간격을 자식 사이에만 — 반으로 나뉘던 것 고침, `StackPanel::GetSpacing`·`SetSlotBefore`, 소유 참조로 같은 칸 확인, TransformInputBox 칸 못 찾음 Warning, `BreadcrumbButtonPaddingY`, 구분 화살표 안 여백 기록)과 UWS3b를 UWS3b1·UWS3b2로 나눔, UWS3b1 구현 기록 42.7: FilterBar 키 3개·`OutputLogStyle` 여백 칸 4개). 개정 11(2026-12-08 — UWS3a2 리뷰 반영(혼자 쓰는 ChordEditBox 재적용 시험·팝업·위 줄·머리·묶음 단언, 위 줄 간격만 바뀌면 행을 다시 짓지 않음, 적용 뒤에 기억, `ChordPopupPanelPaddingY`)과 UWS3a3 구현 기록 42.7: Breadcrumb·TransformInputBox·Timeline 키 5개, TransformInputBox 행 간격 고르지 않던 것 고침). 개정 10(2026-12-08 — UWS3a1 리뷰 반영(시험은 EditorStyle 활성 집합, 아이콘 간격·단추 줄·내용 여백·격자 단추 간격·준 여백 고정 단언, 실패 경로 핸들 정리, SegmentedControl 가운데 칸 가려냄)과 UWS3a2 구현 기록 42.7: ChordEditBox·CommandBindingTable 키 12개, 공개 상수 `ChordClearPadding`·`BindingChordGap` 지움). 개정 9(2026-12-08 — UWS2c2 리뷰 반영(SegmentedControl 글자 스타일은 만들 때 값, Initialize가 `ApplyStyleValue` 한 곳 사용, 세 칸 시험)과 UWS3을 UWS3a1·a2·a3·b·c로 나눔, UWS3a1 구현 기록 42.7: CustomDialog·MessageDialog 키 10개, `CustomDialog::Args` 여백 `Optional`·`CustomDialogPaddingKeys`). 개정 8(2026-12-08 — UWS2c1 리뷰 반영(막대 여백 UE 출처 정정, `ScrollBoxWidget` 기본 2, `ToolTip::SetStyle(Optional)`, RichText 전체 글자 툴팁 테마 추종, ListView·짠 툴팁 시험)과 UWS2c2 구현 기록 42.7: `SegmentedControlStyle` 등록("SegmentedControl"·빌더)·"SegmentedControl.IconTextSpacing" 키·SegmentedControl 테마 추종). 개정 7(2026-12-08 — UWS2b 리뷰 반영(툴팁 상자는 `args.style`이 없으면 활성 "ToolTip"을 따름, 끌기 장식 아이콘 간격은 UE처럼 오른쪽만, 알림 칸 실패 기록, 빠진 단언)과 UWS2c를 UWS2c1·UWS2c2로 나눔, UWS2c1 구현 기록 42.7: 막대 여백·펼침 들여쓰기·툴팁 자리 키 5개, `ScrollView`·`ListView::SetScrollbarPadding`·`ExpanderArrow::SetIndentAmount`는 `Optional`). 개정 6(2026-12-08 — UWS2a 리뷰 반영(검색 상자 아이콘 칸 여백은 새 `SearchBoxStyle.imagePadding` — UE FSearchBoxStyle, `Element::InvalidateStyles`, SpinBox 스타일 이름 복사, Initialize는 `FindMetric`)과 UWS2b 구현 기록 42.7: 알림·목록·머리글·글자 입력 팝업·끌기 장식 키 13개, `ToolTipTextSize`, 스타일 이름 상수, `StackPanel::FindSlotLayout`, `Frame::GetPadding`). 개정 5(2026-12-08 — UWS2를 UWS2a 입력 부품·UWS2b 팝업·알림·UWS2c 공개 API 기본값으로 나눔, UWS2a 구현 기록 42.7: 입력 부품 키 14개·`Element::FindMetric`·`DefaultMetricValue`·`SpinBoxStyle.contentPadding`·`SpinBox::SetSpinBoxStyleName`·`StackPanel::SetSlotPadding`). 개정 4(2026-12-08 — UWS1 리뷰 반영: 체크 상자 글자 간격·열 머리 여백 단계화, 명시 `Default*Style()` 전달을 UWS2–4 범위에 더함, 단계 키 해석 규칙 명시, 시험 단계 겹침 없앰). 개정 3은 UWS1 구현 기록 42.7·기존 struct 기본값 표기 정정. 개정 2는 설계 교차 검증 반영(부품 struct 우선·타입 있는 키·host 해석 배열·재적용 패턴·빠진 범주·프리셋 표), 개정 1은 설계. 이 장이 UWS의 기준이다.
- 요청: 사용자 2026-12-08 — "전체적인 통일성이 중요함. 마진이나 이런것도 가급적 하드코딩하지말고, theme으로 빼주는게 좋음". 같은 날 "미룬 작업들도 진행해"로 착수.
- 순서: UWS1 기반 → UWS2 UiFramework 부품 → UWS3 ToolElements 부품 → UWS4 색·차트 부품 → UWS5 갤러리 밀도 전환과 확인. 단계마다 리뷰어 하나.

### 42.1 지금(2026-12-08 조사)

- 이름 있는 상수 자체는 지켜졌다 — 부품 `.cpp`에 숫자를 그대로 쓴 여백은 2곳뿐이다(둘 다 스타일 값의 일부를 0으로 둔 칸).
- `CoreStyles.h`의 여백·반경 상수 56개는 스타일 struct(ButtonStyle·MenuStyle 등)의 기본값이다. 이 struct들은 StyleSet에 이름으로 등록되어(`AddCoreStyles` — UE 키) 부품이 `ApplyStyles(host)`에서 찾는다. 앱이 같은 이름을 다시 등록하면 바뀐다(UE `FSlateStyleSet`과 같다).
- 문제는 부품 안 상수 129개다(UiFramework 37·ToolElements 92 — `.cpp` 익명 namespace와 공개 헤더). 부품이 직접 읽어 테마·앱이 바꿀 길이 없다. 같은 뜻의 값이 부품마다 따로 있다(예: 작은 단추 내용 여백 2, 오류 글자 여백 (3, 0, 3, 0)이 세 곳, 대화상자 칸 사이 8·16).
- 값 하나를 모든 부품에서 함께 바꾸는 길도 없다(간격 단계가 없다) — `CoreStyles.h`의 struct 기본값도 숫자 상수로 정해져 있어 "작은 간격 4를 5로" 같은 바꿈이 한곳에서 되지 않는다.

### 42.2 모델

- **간격·반경 단계 `StyleMetrics`**(UiCore `Styles/StyleMetrics.h`, 새 파일):
  - 간격 `spacing`: `hairline` 1, `xxSmall` 2, `xSmall` 3, `small` 4, `medium` 8, `large` 12, `xLarge` 16.
  - 반경 `radius`: `small` 2, `medium` 3, `control` 4(UE Starship 컨트롤 반경 — 버튼·입력 상자·콤보·툴팁 `CoreStyleConstants::InputFocusRadius` 4), `large` 8.
  - `DefaultStyleMetrics()`가 위 값이다(UE Starship 값에서 가장 흔한 것 — 42.1 조사).
  - 불변식: 각 묶음 안에서 단계 값은 이름 순서대로 줄지 않는다(같은 값은 허용 — 프리셋에서 겹칠 수 있다). 모두 유한하고 0 이상이다. `StyleMetrics::IsValid()`가 보고, 어긋난 metrics로 집합을 만들면 `InvalidArgument`다.
  - 단계는 값의 "이름"이다. UE에서 온 단계 밖 값(메뉴 단축키 간격 25, 하위 메뉴 7, 알림 반경 5, 버튼 세로 1.5 등)은 단계로 억지로 맞추지 않고 자기 값으로 둔다(42.3). 밀도를 바꿀 때(42.6) 단계 밖 값은 그대로다.
- **어디에 두나 — 부품 struct 우선**(UE도 부품 struct가 있으면 여백을 그 struct에 둔다 — `FSearchBoxStyle::ImagePadding` SlateTypes.h 1311행, `FButtonStyle::NormalPadding`. 이름 margin 키 `"Menu.Label.Padding"`(StarshipStyle.cpp 3394행)은 struct 없는 조합 부품 쪽이다):
  - 부품 struct가 이미 있으면(ButtonStyle·EditableTextBoxStyle·SpinBoxStyle·SegmentedControlStyle·OutputLogStyle·NoticeBoxStyle·ColorPickerStyle·ToolTipStyle·MenuStyle 등) 그 struct에 필드를 더한다. `Make*Style(metrics)`가 채우고, 부품은 지금처럼 `ApplyStyles`에서 struct를 받는다. 한 부품의 값이 struct와 이름 표 두 곳에 갈라지지 않는다.
  - struct가 없는 조합 부품(대화상자·FilterBar·ChordEditBox·CommandBindingTable·TransformInputBox·알림 등)만 이름 있는 metric 항목을 쓴다. 새 struct는 만들지 않는다(StyleSet 형식이 늘어나는 비용 — 버린 대안).
- **타입 있는 metric 키**(UiCore `Styles/MetricStyles.h`):
  - `MetricKey<T>`(T는 float 또는 Vec4)는 이름(`"MessageDialog.TextGap"` — `부품.부분.뜻`), 표 안 순번, 기본값 식(`StyleMetrics`를 받는 함수)을 든 상수다. 키는 이 헤더의 `inline constexpr` 상수로만 정의하고 부품은 상수를 쓴다 — 오타는 컴파일 오류다. 기본값이 키에 붙어 "표에 없는 키" 상태가 생기지 않는다.
  - 표는 형식별(`FloatMetricKeyTable`·`MarginMetricKeyTable`, 순회는 `MetricKeys<T>`)로 모든 키의 목록이다. 정합(index = 위치)은 헤더 `static_assert`가, 이름 중복 없음은 시험이 본다.
  - 항목이 들어갈 집합: UiFramework 부품 키는 CoreStyle, ToolElements 부품 키는 EditorStyle(부품이 쓰는 앱 집합 — UE StarshipStyle이 에디터 부품 키를 에디터 집합에 두는 것과 같다). `AddCoreStyles(styles, metrics)`·`AddEditorStyles(styles, metrics)`가 자기 몫 키를 등록한다.
- **host 해석 배열**: `UiHostServices`가 스타일 revision마다(그리고 활성 집합이 바뀌면) 표의 모든 키를 한 번 풀어 순번 배열에 둔다. 부품은 `host.Metric(키)`로 배열을 읽는다(문자열 비교·부모 사슬 탐색이 부품마다 일어나지 않는다 — PropertyGrid 행 수천 개가 revision마다 키를 찾는 비용을 없앤다). 해석 규칙:
  - 활성 집합(부모 사슬 포함)에 그 키가 있으면 그 값.
  - 없으면 기본값 식을 활성 집합의 단계 항목(`"Spacing.*"`·`"Radius.*"` — CoreStyle이 등록, 부모 사슬로 찾음)으로 만든 `StyleMetrics`로 푼다. 단계 항목으로 만든 단계가 불변식을 어기면 오류 로그를 남기고 기본값 식을 기본 단계로 푼다. 단계 키 자신은 위 첫 규칙대로 등록 값 그대로다(앱이 정한 명시 값이다). 그래서 활성 집합이 CoreStyle이고 ToolElements 부품을 쓰는 앱도 밀도를 따른다(EditorStyle 키가 없다고 기본 밀도로 떨어지지 않는다). 단계 항목도 없으면(등록부 없음) `DefaultStyleMetrics()`다 — 계약된 기본값이다(지금 `Default*Style()`과 같은 규칙).
- **기존 스타일 struct**: `Default*Style()`은 `Make*Style(const StyleMetrics&)`의 기본 metrics 결과(한 번 만들어 둔 값)다. 단계와 같은 값의 필드는 단계로 적는다(예: 버튼 반경 4 → `radius.control`). `AddCoreStyles(styles, metrics)`는 struct도 그 metrics로 만들어 등록한다. 단계 표기는 `Make*Style`(CoreStyles.cpp `detail` — 비공개, 바꾸는 공개 길은 `AddCoreStyles(styles, metrics)`)에만 있다. `CoreStyles.h` 상수는 기본 단계에서의 값(UE 값)으로 남는다 — 부품 시험·게임 위젯 스타일이 읽고, 기본 단계는 묶음 안에서는 값이 모두 다르지만 간격과 반경 사이에는 겹친다(2·3·4·8). 그래서 "기본 단계 결과 = 상수" 시험은 단계를 상수로 적은 실수를 못 잡고, 간격·반경 혼동도 못 잡는다. 이 둘은 기본의 어느 단계와도 겹치지 않는 시험 단계(`WideMetrics`)로 만든 집합 단언이 잡는다.
- **명시 전달된 기본 스타일**: 부품 안에서 `Default*Style()`·`SimpleButtonStyle()` 등을 자식에 명시 스타일로 넘기는 곳(약 80곳 — 예: ColorPicker.cpp 128·157행 `.style = DefaultButtonStyle()`, ColorPaletteCombo·ColorPaletteGrid·FilterBar 칩)은 "명시 값이 이긴다" 규칙 때문에 밀도를 따르지 않는다. UWS2–4가 부품마다 이를 "정하지 않음(앱 스타일 이름으로 찾기)" 또는 부모가 `ApplyStyles`에서 `FindStyle`로 찾아 넘기는 경로로 바꾼다. 단계 완료 판정에 "그 부품 안 명시 `Default*Style()` 전달 0"을 넣는다.
- **단계 자체도 항목이다**: `"Spacing.Small"`·`"Radius.Control"` 등을 CoreStyle에 float으로 등록한다(위 해석과 앱 코드 — 갤러리 견본 — 가 읽는다). 부품은 단계를 직접 읽지 않고 자기 struct 필드·키를 읽는다(앱이 부품 하나만 바꿀 수 있게).
- **부품 재적용 패턴**(조합 부품 대부분은 지금 `ApplyStyles`가 없다 — 생성 때 자식 Frame·slot 여백을 넣고 끝난다):
  - 생성 때는 기본 metrics 값으로 만들고, 여백을 넣은 자식 핸들(Frame·StackPanel slot 순번)을 멤버로 든다.
  - `ApplyStyles(host)`를 재정의해 `host.Metric(키)`로 읽은 값을 `Frame::SetPadding`·`StackPanel::SetSlotLayout`으로 다시 넣는다. 값이 같으면 건드리지 않는다(배치 무효화 없음).
  - 행처럼 `Bind` 때 만드는 자식도 같은 규칙이다 — host에 붙기 전에 읽은 값은 기본값일 뿐이고, 붙은 뒤 첫 측정의 `ApplyStyles`에서 맞춘다(Element::Prepass가 revision 비교로 부른다 — Element.cpp 725–735행, 등록부가 바뀌면 `Application::SyncStyleRevision`이 루트 배치를 무효화한다).
  - 명시 값이 이긴다: 부품 API로 호출자가 직접 정한 값(`SetStyle`·`SetPadding` 같은 공개 setter)은 metric이 덮지 않는다(지금 `styleExplicit_` 규칙과 같다). metric은 호출자가 정하지 않은 값만 채운다.
- **공개 API 기본값**(예: `ScrollBarPaddingDefault`, `ListScrollBarDefaultPadding`, `ExpanderDefaultIndent`): C++ 기본 인자는 호출 때 평가되어 host를 읽을 수 없다. 인자를 `Optional<float>`로 바꾸고, 비면 테마 값을 `ApplyStyles`에서 푼다. 값을 주면 명시 값이다(하위호환 없음 — 시그니처를 바로 바꾼다).
- **바꾸는 길**:
  - 부품 하나: 앱이 그 struct나 키를 다시 등록한다(`styles.Set<Vec4>(MessageDialogTextGap.name, …)`).
  - 전체 밀도: 다른 `StyleMetrics`로 집합을 다시 만들어 같은 이름으로 등록한다(`CreateStandardStyleRegistry(allocator, metrics)` 또는 `Register`). 등록부 revision이 올라 모든 Application이 `ApplyStyles`·배치를 다시 한다(20.11절).
- **범위 밖**:
  - GameWidgetStyle(UE UMGCoreStyle 대응 — 게임 위젯 기본 모양)은 밀도를 따르지 않는다. 게임 UI 모양은 게임이 정하는 데이터이고, UE UMGCoreStyle도 에디터 밀도와 무관하다. `AddGameWidgetStyles`는 그대로다.
  - UiWidget 층 asset 값(`ButtonWidget` 여백 등 `ROCKS_PROPERTY`)은 사람이 정한 데이터라 테마 metric이 덮지 않는다(UMG도 위젯별 style 값은 asset 소유다). Widget이 감싼 Element의 "정하지 않은 값"만 테마를 따른다.
  - DPI: metric은 배율 전 레이아웃 단위이고 `Prepass(scale)`가 곱한다 — 상호작용은 없다. 프리셋의 홀수·소수 값은 배율에서 반 픽셀이 될 수 있지만 지금 UE 값(버튼 세로 1.5·2.5)도 같은 처지이고, 배치는 실수로 하고 그리기가 안티에일리어싱한다(새 반올림 규칙을 두지 않는다).
- **버린 대안**:
  - 부품마다 새 스타일 struct(30여 개): StyleSet에 형식별 `SetValue`·`FindValue`와 저장 배열이 형식마다 늘고(지금 29개 형식), 여백 몇 개를 위해 struct를 만드는 비용이 크다.
  - 문자열 키 + 개발 빌드 단언: `FindStyle<T>`는 앱 사용자 키도 받아 단언할 자리가 없고, 오타는 실행해야 드러난다.
  - 부품이 단계를 직접 읽음: 앱이 부품 하나의 여백만 바꿀 수 없다.
  - 런타임 배율 하나(모든 여백 × k): 1 px 선·반경이 함께 커지고, 단계 밖 UE 값도 바뀐다.

### 42.3 옮길 것과 남길 것

- **옮긴다(테마 항목)**: 부품 사이·부품 안 여백, 칸 사이 간격, 모서리 반경, 들여쓰기 — 사람이 "답답하다·넓다"로 느끼는 값. 42.1의 129개 중 약 95개.
- **남긴다(상수)**: 모양·알고리즘 값 — 점선 마디 길이(`DottedGapLength`), 링크 조각 허용 오차(`LinkPieceGapTolerance`), 차트 눈금 간격 알고리즘(`ChartNiceMinSpacing`·`ChartTime*Spacing`·`XYChartYTickSpacingScale`), 화면 밖 여유(`ChartOffscreenMargin`), 줄바꿈 여유(`NotificationWrapMargin`) 등. 남기는 것은 단계별 문서(42.7)에 이유와 함께 적는다.
- **공개 API 기본값**은 42.2 규칙대로 `Optional` 인자 + 테마 기본값이다.

### 42.4 단계

| 단계 | 범위 | 완료 판정 |
|---|---|---|
| UWS1 | `StyleMetrics`(불변식)·`MetricKey<T>`·형식별 키 표, `UiHostServices` 해석 배열·`Metric(키)`, `Make*Style(metrics)`·`AddCoreStyles`/`AddEditorStyles(metrics)`·`CreateStandardStyleRegistry(allocator, metrics)`, 단계 항목 등록, 등록 struct 기본값의 단계 표기 | UiCore 시험: 기본 metrics 등록 값이 지금 값과 같음, 다른 metrics로 만든 집합의 struct·단계 항목이 따름, 표 키 중복 없음·순번 = 위치, 활성 집합에 키가 없을 때 그 집합 단계로 풂, revision마다 다시 풂. 갤러리 스냅샷 byte 동일 |
| UWS2a | UiFramework 입력 부품(SearchBox·EditableTextBox 오류 팝업·NumericEntryBox·NumericEntryLabel·SpinBox·VectorInputBox·SuggestionTextBox·EditableComboBox·ErrorHint·InlineErrorText) | 부품마다: 키를 바꾼 집합에서 배치가 바뀜, 기본 집합에서 지금과 같음(스냅샷 byte 동일) |
| UWS2b | UiFramework 팝업·알림·표시 부품(SectionHeader·TextEntryPopup·DragDecorator·Notification·ToolTip·NumericColorBar)과 명시 `Default*Style()` 전달(NotificationItem `SimpleButtonStyle`·DragDecorator `DefaultComboButtonStyle`·RichText 링크 `DefaultToolTipStyle` 등) | 같음. UiFramework Private에 명시 기본 스타일 전달 0(남기면 이유 기록) |
| UWS2c1 | UiFramework 공개 API 기본값(`ScrollBarPaddingDefault`·`ListScrollBarDefaultPadding`·`ExpanderDefaultIndent` → `Optional` + 테마), ToolTip 커서·owner 간격(`ToolTipCursorOffset`·`ToolTipOwnerGap`) | 같음 |
| UWS2c2 | SegmentedControl 스타일 등록(UE "SegmentedControl" — `args.style`이 없으면 테마를 따름)과 아이콘·글자 간격 키 | 같음 |
| UWS3a1 | ToolElements 대화상자(CustomDialog·MessageDialog) | 같음 |
| UWS3a2 | ChordEditBox·CommandBindingTable | 같음 |
| UWS3a3 | Breadcrumb·TransformInputBox·Timeline | 같음 |
| UWS3b1 | FilterBar·OutputLog(`OutputLogStyle` 칸 — struct 우선) | 같음 |
| UWS3b2 | PropertyGrid(행·검색 줄·표·빈 결과 여백)·PropertyGrid 요소 메뉴(아래 UWS3b1 기록의 "Menu.Label.*" 판단) | 같음 |
| UWS3c1 | `Button::SetThemeStyle`(이름 항목을 따르는 단추)과 ToolElements 단추·메뉴 판·툴팁 글자 크기·차트 판 바탕 전달 | 같음 |
| UWS3c2 | 바꾼 스타일(ActionButton·ResetToDefaultButton·FilterBar 칩), Dock 탭·창·체크 상자 기본 스타일, 색 부품 단추·툴팁 글자 크기, UiWidget 툴팁 | 같음. ToolElements·UiWidget Private에 명시 기본 스타일 전달 0(남기면 이유 기록) |
| UWS3c3a | `ActionButtonStyle`(UE 일곱 항목 — EditorStyle)·`ToolBarStyle`("ToolBar"·"SlimToolBar" — CoreStyle)을 metrics 빌더로 등록, ActionButton이 종류 항목 하나를 따름 | 같음. ToolBar 항목은 등록 값 단언만(추종은 UWS3c3b) |
| UWS3c3b | ToolBar가 활성 "ToolBar"·"SlimToolBar"를 따름(명시 스타일이 없을 때 — 바뀌면 블록 요소를 다시 짓고 위젯 칸 위젯은 재사용) | 같음 |
| UWS4a | 선택기 배치(ColorPicker 바탕 여백·행·열·항목·막대 간격·테마 막대 여백, ColorSlider 레이블 간격·막대 반경, ColorSquare 막대 간격, 견본 반경) → `ColorPickerStyle` 칸 | 같음 |
| UWS4b1 | ColorPaletteGrid(여백·견본 사이·머리글 아래·묶음 사이·견본 반경)·ColorPaletteCombo(칸 사이·견본 반경) → `ColorPickerStyle` 칸 | 같음 |
| UWS4b2 | ColorThemeBar(여백·견본 반경·툴팁 칸)·ColorPickerButton·EyeDropperButton 여백과 ColorDragOperation 끌기 장식 여러 값 바탕(단추·툴팁 글자 크기 전달은 UWS3c2에서 정리) | 같음 |
| UWS4c | 차트 여백(XYChart 그림 영역 바깥 칸·축 글자 간격·범례·판독 판, FlameChart 글자 들여쓰기 — 새 `ChartStyle` "Chart", 눈금 알고리즘·행 높이는 남김) | 같음 |
| UWS5 | 갤러리 밀도 전환(Compact·Default·Comfortable — `StyleMetrics` 프리셋, 주 메뉴 View > Density 라디오 — Colors 탭에는 테마 막대가 없어 메뉴로 정함), 전환 뒤 모든 탭이 다시 배치됨 확인(self-test — 표본), 스냅샷(기본 밀도 byte 동일, `--density=`로 다른 밀도 캡처) | self-test·스냅샷, 사람 확인 |

### 42.5 시험 원칙

- 기본 metrics에서는 화면이 바뀌지 않는다 — 단계마다 UWS 전 갤러리 스냅샷과 byte 비교한다(바뀐 탭이 있으면 그 까닭이 이 장에 있어야 한다). 판정 수단을 먼저 확인한다: UWS1 전에 같은 빌드로 스냅샷을 두 번 찍어 byte가 같은지 본다(기준은 2026-12-08 사람 확인 수정 뒤 — 30b659515).
- 옮긴 항목마다 "키를 바꾸면 그 부품 배치가 바뀐다" 단언 하나(부품 시험 파일).
- 표의 모든 키가 등록된다(CoreStyle·EditorStyle 합집합 = 표, 겹침 없음). 부품이 쓰는 키가 표에 있는지는 타입 있는 키가 컴파일 때 보장한다.

### 42.6 밀도 프리셋(UWS5)

| 단계 | Compact | Default | Comfortable |
|---|---|---|---|
| spacing.hairline | 1 | 1 | 1 |
| spacing.xxSmall | 2 | 2 | 2 |
| spacing.xSmall | 2 | 3 | 4 |
| spacing.small | 3 | 4 | 6 |
| spacing.medium | 6 | 8 | 10 |
| spacing.large | 8 | 12 | 16 |
| spacing.xLarge | 12 | 16 | 20 |
| radius.* | 2·3·4·8 | 2·3·4·8 | 2·3·4·8 |

- `hairline`·`xxSmall`은 선·작은 칸이라 세 프리셋이 같다. 반경은 밀도와 무관하다.
- 세 프리셋 모두 42.2 불변식(줄지 않음)을 지킨다(Compact는 `xxSmall` = `xSmall` = 2로 겹친다).
- 글꼴 크기·아이콘 크기는 밀도에 넣지 않는다(DPI 배율과 접근성 글자 크기는 따로다 — 20장).

### 42.7 단계별 기록

#### UWS1(2026-12-08)

- **새 파일**: UiCore `Styles/StyleMetrics.h`(`StyleSpacing`·`StyleRadius`·`StyleMetrics::IsValid`·`DefaultStyleMetrics()` constexpr·단계 순번 `StyleMetricStep`/`SetStyleMetricStep` — 간격 7개 다음 반경 4개), `Styles/MetricStyles.h`(`MetricKey<T>`·`MetricOwner`·키 상수·형식별 표 `FloatMetricKeyTable`/`MarginMetricKeyTable`·`MetricKeys<T>`), `Private/Styles/CoreStyleBuilders.h`(`detail::Make*Style` 31개).
- **키 표**: 정합(빈 키 없음·index = 위치·이름·기본값 식 있음)은 헤더 `static_assert(MetricKeyTableConsistent<…>())`로 컴파일 때 본다. 이름 중복은 시험이 본다(대소문자 무시 — `SameStyleName`).
  - float 표: 단계 항목 11개("Spacing.Hairline"…"Radius.Large", CoreStyle)가 앞자리에 단계 순번대로 있다. host가 순번으로 단계를 맞춘다.
  - Vec4 표: "Menu.Label.Padding"(0)·"Menu.Label.ContentPadding"(10, xxSmall)(EditorStyle). 지금까지 `AddEditorStyles`가 상수로 넣던 두 항목을 키로 옮겼다(읽는 부품은 아직 없다 — UWS3 ToolElements 메뉴가 쓴다).
- **host**: `Metric(키)`는 `StyleRevision`이 바뀐 뒤 첫 호출에 표 전체를 풀어 `floatMetrics_`·`marginMetrics_` 배열에 둔다(`const` 함수 — 캐시는 `mutable`, 게임 lane 전용이라 경합 없음). 단계 항목으로 만든 단계가 불변식을 어기면 오류 로그(`UiCore.StyleMetrics`)를 남기고 다른 키의 기본값 식을 기본 단계로 푼다(조용한 대체 아님). 단계 키 자신은 등록 값 그대로 읽힌다(명시 값). 표 밖 index는 단언 + 오류 로그.
  - 키 비교는 index로 한다. `inline constexpr` 키 상수는 DLL마다 주소가 달라 주소 비교를 쓰지 않는다.
- **단계로 적은 칸**(기본 단계 값 → 단계):
  - 반경 4 → `control`: 버튼 4종·브레드크럼·토글·콤보·숫자 칸·색 선택·편집·검색 상자·콤보 행·스크롤 막대 손잡이·툴팁·단축키 표지·메뉴 판·메뉴 막대 버튼·도킹 탭 위 모서리·펼침 영역 테두리·알림 상자·드롭 대상·Output Log 바탕. 반경 3 → `medium`: 체크 상자·메뉴 항목. 반경 8 → `large`: 색 선택 Recessed 바탕. 반경 2 → `small`: 창 틀·외곽선.
  - 여백: 체크 상자·투명 토글 글자 간격 2(xxSmall — UE FCheckBoxStyle 기본 (2, 0, 0, 0)), 열 머리 칸 가로 4·정렬 화살표 앞 4(small), 버튼 가로 12(large), 단순 버튼 (2, 1)(xxSmall·hairline), 글자+아이콘 단순 버튼·아이콘 주 버튼 가로 4(small), 토글 (16, 2)(xLarge·xxSmall), 라디오 4(small), 도킹 탭 (4, 3, ·, 4)·간격 2, 콤보 버튼 (8, 1), 콤보 행 (8, 3)·(8, 2), 편집 상자 (8, 3, 8, 4), 펼침 머리 (4, 2)·화살표 뒤 3, 알림 상자 여백·아이콘 뒤 16(xLarge), 마크다운 블록 8·제목 위 12·항목 4·제목 선 4·코드 8·인용 12·셀 세로 4, 툴팁 8·단축키 (4, 2), 메뉴 판 4·항목 버튼 세로 2·항목 칸 (12, 1, ·, 1)·아이콘·라벨 왼쪽 2·단축키 (16, ·, 4)·구분선·묶음 제목 가로 12, 메뉴 막대 버튼 (12, 4), 창 틀 3·내용 (4, 2, 4, 4)·아이콘 (8, 4)·제목 세로 2.
  - 눌림 여백은 보통 여백에서 `ButtonPressOffset` 1만큼 내린 값으로 만든다(UE PressedButtonMargins 등의 규칙 — 새 상수). 상수 `Pressed*Padding`은 기본 단계 값으로 남고 시험이 대조한다.
- **남긴 값과 이유**:
  - 단계 밖 UE 값: 버튼·아이콘 주 버튼 세로 1.5, 숫자 칸 글자 (7, 2.5), 도킹 탭 오른쪽 10, 메뉴 항목 칸 오른쪽 5·아이콘·라벨 오른쪽 6·구분선·묶음 제목 세로 6·단축키 앞 25·하위 메뉴 앞 7, 툴팁 단축키 간격 9·설명 줄 5, 창 제목 가로 5, 메뉴 레이블 내용 가로 10, 마크다운 표지 간격 6·셀 가로 6.
  - 모양 값(밀도와 무관): 외곽선·틀 두께, 아이콘·체크·라디오·창 버튼 크기, 열 머리 행 높이 24·구분선 두께 2·정렬 화살표 12, 숫자 칸 안쪽 1(투명 외곽선 띠와 맞춤), 펼침 본문 1(테두리와 맞춤), 창 외곽선 안쪽 2(틀 두께와 맞춤), 슬라이더 막대 반경 2·메뉴 스크롤 막대 반경 2(막대 폭의 반), 색 선택자 반경(지름의 반), 콤보 목록 테두리 반경 0.
  - 등록하지 않는 brush·struct: `FocusOutlineStyle`(부품이 직접 읽는 brush — 반경은 세 프리셋이 같다), Splitter·ProgressBar·EditableText·Hyperlink(여백·반경 칸이 없다), Slider(막대 반경 2는 위 모양 값뿐이다). UiCore의 ActionButton·ToolBar·SegmentedControl 스타일은 집합에 등록되지 않은 부품 쪽 값이라 UWS2·UWS3에서 부품과 함께 옮긴다.
- **API**: `AddCoreStyles`·`AddEditorStyles`·`CreateStandardStyleRegistry`의 metrics 인자는 기본값 `DefaultStyleMetrics()`를 둔다(대부분의 호출자는 기본 밀도다 — 하위호환 장치가 아니라 기본 인자). 어긋난 metrics는 `InvalidArgument`이고 집합에 아무것도 넣지 않는다.
- **리뷰 반영(개정 4)**: 체크 상자 글자 간격·열 머리 여백을 단계로 옮겼다(`MakeTransparentCheckBoxStyle`·`MakeHeaderRowStyle` 추가 — 빌더 33개). 시험 단계는 기본의 어느 단계 값과도 겹치지 않게 바꾸고 hairline·radius.small·medium 칸 단언을 더했다(단순 버튼·콤보 버튼·메뉴 항목 세로, 창 틀·외곽선 반경, 체크 상자 반경).
- **확인**: UiCore 시험 6개(`StyleMetricsTests.cpp` — 불변식·프리셋, 표, 기본 단계 등록 = 기본 스타일·상수, 다른 단계에서 따르는 칸과 남는 칸, 어긋난 metrics 거부, host 해석·revision·명시 값·어긋난 단계 항목). 갤러리 스냅샷 21장이 30b659515 기준과 byte 같다(Output Log는 시각 표시라 뺀다). UiFramework·ToolElements 시험 그대로 통과.

#### UWS2a(2026-12-08)

- **키**(모두 CoreStyle 소유, 기본값 식 → 기본 단계 값):
  - float: "ErrorText.CornerRadius"(radius.medium 3 — InlineErrorText 바탕만, 오류 팝업 바탕은 `EditableTextBoxStyle.errorMarker`), "SearchBox.ResultButtonPadding"(`SearchResultButtonPadding` 5), "NumericEntry.LabelCornerRadius"(radius.medium 3), "SuggestionTextBox.PopupPadding"(xxSmall 2), "EditableComboBox.ButtonPadding"(xxSmall 2), "EditableComboBox.SlotPadding"(hairline 1).
  - Vec4: "ErrorText.Padding"(xSmall, 0, xSmall, 0), "SearchBox.ResultTextPadding"(`SearchResultLeadingPadding` 5, 0, xxSmall, 0), "NumericEntry.LabelPadding"(xSmall, 0, xSmall, 0), "NumericEntry.TogglePadding"(hairline, 0, hairline, 0), "NumericEntry.LabelTextPadding"(hairline, 0, `NumericLabelTextTrailingPadding` 6, 0), "VectorInputBox.LabelPadding"(xSmall 네 변), "SuggestionTextBox.RowPadding"(small, hairline, small, hairline).
  - 단계 밖 UE 값(5·5·6)은 `MetricStyles.h`의 이름 있는 상수로 기본값 식에 들어간다(UE SSearchBox 62·85·109행, SNumericEntryBox BuildLabel). 앱은 키로 바꾼다.
  - 오류 글자 여백 (3, 0, 3, 0)은 ErrorHint·InlineErrorText·EditableTextBox 오류 팝업 세 곳이 같은 키 "ErrorText.Padding"을 읽는다(42.1의 "같은 뜻의 값이 세 곳"을 하나로).
- **검색 상자 아이콘 칸 여백**(리뷰 반영): UE는 이 값을 `FSearchBoxStyle::ImagePadding`(StarshipCoreStyle 1397행 (4, 0, 0, 0))에 둔다 — 42.2 "부품 struct 우선"대로 새 `SearchBoxStyle`(`textBox`·`imagePadding`, 키 "SearchBox")을 만들고 "SearchBox.IconPadding" 키는 두지 않는다. `imagePadding`은 돋보기·X·결과 단추 칸 둘레다(왼쪽·오른쪽 모두 쓴다). 결과 글자 (5, 0, 2, 0)·단추 내용 (5, 0)은 UE가 위젯 코드(SSearchBox 62·85·109행)에 둔 값이라 키로 남긴다. `DefaultSearchBoxStyle()`은 `SearchBoxStyle`을 돌려준다.
- **부품이 읽는 법**(42.2 재적용 패턴):
  - 늘 붙어 있는 자식(ErrorHint·InlineErrorText·NumericEntryLabel·SearchBox 왼쪽 칸·NumericEntryBox 레이블·토글 칸·EditableComboBox 칸·단추)은 `ApplyStyles(host)`에서 `host.Metric(키)`로 받아 값이 바뀔 때만 배치·그리기를 무효화한다(InlineErrorText는 여백 setter가 같은 값이면 무효화하지 않고 반경은 바뀔 때만 바탕을 다시 넣는다). 멤버 초기값은 `DefaultMetricValue(키)`(새 — 기본 단계로 푼 키 기본값)다.
  - `Initialize`가 자식을 만들 때는 `FindMetric(키)`로 읽는다(리뷰 반영 — 붙은 뒤 Initialize를 불러도 기본값에 머물지 않는다).
  - 열 때마다 만드는 자식(SuggestionTextBox 목록·EditableTextBox 오류 팝업)은 만들 때 `Element::FindMetric(키)`(새 — 붙어 있으면 host 값, 아니면 기본값)로 읽는다.
  - SpinBox 내용 여백은 키가 아니라 `SpinBoxStyle.contentPadding`(새 칸 — `MakeSpinBoxStyle`이 (xxSmall, hairline, xxSmall, hairline))이다. SpinBox는 스타일 이름을 `SetSpinBoxStyleName`(새 — 이름을 String으로 복사, 빈 이름·기본 "SpinBox", 할당 실패 OutOfMemory)으로 받아 `ApplyStyles`가 그 이름으로 찾는다. 이름을 바꾸면 `Element::InvalidateStyles()`(새 — 다음 측정에서 같은 host·revision이어도 ApplyStyles를 다시 부른다)로 표지만 세운다 — 떼어 놓은 동안 바꾸고 다시 붙여도 맞는다. 명시 스타일(`SetSpinBoxStyle`)이 있으면 이름은 덮지 않는다. NumericEntryBox는 "NumericEntrySpinBox"를 준다(UE StarshipCoreStyle 630행 — 지금까지 `DefaultSpinBoxStyle()`을 명시 전달하던 곳).
  - EditableComboBox 칸 여백은 `StackPanel::SetSlotPadding(child, padding)`(새 — 네 변을 한 값으로, 자식 아니면 NotFound·음수·비유한이면 InvalidArgument)으로 다시 넣는다.
- **명시 값**: `NumericEntryBox::SetLabel(label, location, Optional<Vec4> padding)`·`SetLabelPadding(Optional<Vec4>)` — 값을 주면 테마가 덮지 않고, 비우면 다시 테마 값이다. VectorInputBox는 색 막대 칸마다 `SetLabelPadding(테마 값)`을 다시 넣는다(자기 키 "VectorInputBox.LabelPadding").
- **지운 상수**: `ErrorHintPadding`, `InlineErrorText`의 `ErrorTextPadding`·`ErrorTextCornerRadius`, EditableTextBox `ErrorPopupPadding`, `SpinBoxContentPadding`, `NumericLabelPadding`·`NumericTogglePadding`, NumericEntryLabel 글자 여백·반경, `VectorLabelPadding`, `SuggestionPopupPadding`·`SuggestionRowPadding`, `EditableComboButtonPadding`·`EditableComboSlotPadding`, `SearchBoxIconPadding`·결과 칸 여백 둘. 키는 리뷰 반영 뒤 13개다(float 6·Vec4 7).
- **남긴 값**: `SearchBoxIconSize` 14(아이콘 크기 — 모양 값). 손댄 파일에 다른 여백 상수는 없다.
- **확인**: UiFramework 시험(`InputMetricThemeTests.cpp` — ErrorHint 폭, InlineErrorText 여백·바탕 반경, EditableTextBox 오류 팝업 여백(다시 열 때), SearchBox `imagePadding`·결과 단추 간격·결과 글자 여백, NumericEntryBox 레이블 칸·레이블 글자 여백·토글 칸·"NumericEntrySpinBox" 스타일·명시 여백 우선과 해제·음수 거부, 독립 SpinBox "SpinBox" 스타일·명시 스타일 우선·떼어 둔 동안 이름 바꿈, VectorInputBox 색 막대 여백, SuggestionTextBox 판 여백·행 여백, EditableComboBox 단추·칸 여백). NumericEntryLabel 바탕 반경은 그리기 값이라 단언하지 않는다(키·기본값은 UiCore 표 시험이 본다). 기존 시험은 지운 상수 대신 `DefaultMetricValue(키)`를 대조한다. 갤러리 스냅샷 21장 byte 동일, self-test 통과(엔진 셰이더 형식이 바뀐 병합 뒤라 GalleryContent를 다시 쿠킹했다).

#### UWS2b(2026-12-08)

- **키**(모두 CoreStyle 소유):
  - float: "Notification.CornerRadius"(5), "Notification.ColumnGap"(10), "Notification.RowGap"(10), "Notification.RowBottomPadding"(xxSmall 2), "Notification.ButtonRowGap"(5), "Notification.ButtonGap"(small 4), "NotificationList.RightOffset"(15), "NotificationList.BottomOffset"(20 — 알림 사이도 같다), "SectionHeader.ContentPadding"(5), "TextEntryPopup.Padding"(10), "TextEntryPopup.LabelGap"(small 4 — Rocks 값, UE STextEntryPopup은 레이블과 상자 사이 0), "DragDecorator.IconGap"(xSmall 3 — 아이콘 칸 오른쪽만, UE FDecoratedDragDropOp `Padding(0, 0, 3, 0)` DecoratedDragDropOp.h 61행).
  - Vec4: "Notification.Padding"(xLarge, medium, xLarge, medium = (16, 8, 16, 8)).
  - 단계 밖 UE 값(5·10·10·5·15·20·5·10)은 `MetricStyles.h`의 이름 있는 상수(`NotificationCornerRadius` 등 — 부품 쪽에서 옮김)로 기본값 식에 들어간다(UE SNotificationItemImpl::ConstructInternals·SNotificationBackground·NotificationManagerConstants, SHeader, STextEntryPopup).
- **부품이 읽는 법**:
  - NotificationItem: `Construct`가 칸을 만들고, `ApplyStyles`가 키 7개를 `Spacing` 묶음으로 읽어 바뀌면 칸을 다시 넣는다 — `StackPanel::FindSlotLayout(child)`(새 — 지금 칸 값, 자식 아니면 nullptr)로 한 변만 바꿔 `SetSlotLayout`. 바탕 여백·반경은 측정·그리기가 묶음에서 읽는다. 복사 단추는 활성 "SimpleButton"을 다시 넣는다(지금까지 `SimpleButtonStyle()` 명시 전달).
  - NotificationList는 쌓기 여백 둘을 받아 배치만 무효화한다. SectionHeader·TextEntryPopup은 받은 값이 바뀌면 배치를 무효화한다.
  - DragDecorator: 바탕은 활성 "ComboButton"의 `menuBorder`·`menuBorderPadding`(지금까지 `DefaultComboButtonStyle()` 명시), 아이콘 칸은 `SetSlotPadding`으로 다시 넣는다. `Frame::GetPadding()`(새)을 더했다.
  - 툴팁 글자 크기: `ToolTipTextSize(context)`(새 — context가 붙은 활성 "ToolTip"의 글자 크기, 없으면 `DefaultToolTipStyle`)를 SetTextToolTip·ErrorHint·EditableComboBox·NumericEntryBox·SegmentedControl·RichText 링크 툴팁이 쓴다. RichText 전체 글자 툴팁은 활성 "ToolTip" 스타일 전체를 쓴다. SuggestionTextBox 목록 테두리는 활성 "ComboButton" `menuBorder`다.
  - 스타일 이름 상수 `ToolTipStyleName`·`ComboButtonStyleName`·`SimpleButtonStyleName`·`SearchBoxStyleName`(UiCore `CoreStyles.h`)을 등록과 부품이 함께 쓴다(MenuRow·WindowTitleBar의 "ToolTip" 글자도 바꿈).
- **명시 기본 스타일 전달 정리**: UiFramework Private에 남은 것은 (1) 생성자 멤버 초기값(`style_(Default*Style())` — 붙으면 ApplyStyles가 바꾼다), (2) "찾고 없으면 기본" fallback, (3) `NoBorderButtonStyle()` 셋(EditableComboBox·SuggestionTextBox·ExpandableArea — 여백·반경 칸이 없는 투명 단추, 42.7 UWS1과 같다), (4) ComboBox `RowButtonStyle()`(부품 자기 함수 — 활성 콤보 스타일에서 만든다)뿐이다.
- **남긴 값과 이유**: 알림 줄바꿈 여유 50(`NotificationWrapMargin` — 폭에서 빼는 알고리즘 값), 워터마크 자리 (4, 4)·안쪽 2(크기 비례 장식 — 크기 식과 한 묶음), 아이콘·throbber·복사 아이콘 크기, NumericColorBar 반경 1(막대 폭의 반 — 모양 값), 글자 입력 팝업 상자 최소 폭 200(Rocks 크기 값).
- **UWS2c로**: ToolTip 커서·owner 간격(`ToolTipCursorOffset`·`ToolTipOwnerGap`), SegmentedControl 아이콘·글자 간격과 스타일 등록, ExpanderArrow 들여쓰기·선 자리, ScrollView·ListView 막대 여백 공개 기본값.
- **리뷰 반영(개정 7)**:
  - 툴팁 상자: `ToolTip::Construct`는 `args.style`이 없으면 활성 "ToolTip"을 찾고(붙기 전이면 기본), `ApplyStyles`가 다시 넣는다 — 여백·바탕·글자색·줄바꿈 폭과 짠 툴팁의 설명 앞 줄 간격·단축키 앞 간격(`StackPanel::FindSlotLayout`으로 한 변만). `args.style`이나 `SetStyle`로 정한 값은 테마가 덮지 않는다(단축키 표지는 부모가 정한다). 그래서 SetTextToolTip·ErrorHint·EditableComboBox·NumericEntryBox·SegmentedControl·RichText 링크 툴팁도 Wide 단계 "ToolTip" 여백을 따른다. 위 "명시 기본 스타일 전달 정리"의 (1)–(4) 밖에 있던 "찾지 않는 기본값" 경로였다.
  - 끌기 장식 아이콘 칸은 네 변이 아니라 오른쪽만(`StackSlot.after`) 띄운다 — UE와 같아져 왼쪽 3·높이 6이 줄었다(갤러리 스냅샷에는 끌기 장식이 없어 그대로다).
  - NotificationItem 칸 다시 넣기는 실패를 기록한다(칸이 없으면 Error, `SetSlotLayout` 실패는 Warning — DragDecorator·InlineErrorText와 같다). InlineErrorText는 바탕을 조건 없이 다시 넣는다(`Frame::SetStyleBrush`가 같은 값을 비교 — 여백 실패 뒤 반경이 옛 값에 머물던 경로를 없앰). NumericEntryBox는 스타일 이름을 붙이기 전에 정한다(실패 때 반쯤 만든 상태가 남지 않는다). `Element::InvalidateStyles` 주석은 ApplyStyles만 다시 부른다고 고쳤다(글자 문맥은 다시 부르지 않는다). `TextToolTip.h` 설명 블록 자리와 새 include 순서를 바로잡았다.
  - 시험 보강: 알림 바탕 위 여백·"Notification.RowBottomPadding"·"Notification.ButtonRowGap"·"NotificationList.BottomOffset"·"Notification.CornerRadius"(그린 상자 반경), SpinBox 붙은 채로 이름만 바꿈(`InvalidateStyles`가 있어야 맞는 경우), 툴팁 상자 테마·명시 우선(`PopupMetricThemeTests.cpp`). 하이퍼링크·체크 상자 칸은 보조 글자와 같은 `respace` 줄이라 따로 단언하지 않는다. SuggestionTextBox 목록 테두리("ComboButton")와 RichText 전체 글자 툴팁("ToolTip")은 찾는 줄 하나라 단언하지 않는다(같은 이름 찾기는 DragDecorator·`ToolTipTextSize` 시험이 본다).
- **확인**: UiFramework 시험 — `PopupMetricThemeTests.cpp`(머리글 폭, 글자 입력 팝업 폭·높이, 끌기 장식 아이콘 칸·"ComboButton" 바탕 여백, `ToolTipTextSize` 붙음·안 붙음), `NotificationTests.cpp` `UiFramework_NotificationSpacingFollowsTheme`(글자 칸 자리 = 바탕 여백 + 칸 간격, 보조 줄 간격, 단추 간격, 오른쪽 쌓기 여백, 복사 단추 "SimpleButton"). 기존 시험은 옮긴 상수 이름을 그대로 쓴다(값 같음). 갤러리 스냅샷 byte 동일.

#### UWS2c1(2026-12-08)

- **키**(모두 CoreStyle 소유):
  - float: "ScrollBar.Padding"(xxSmall 2 — 막대 둘레 네 변. ScrollView는 UE SScrollBox ScrollBarPadding 2, ListView는 UE SListView ScrollBarPadding 0 + 막대 자신의 `SScrollBar::DefaultUniformPadding` 2(SScrollBar.h 39행, STableViewBase.cpp 189행) — 결과가 같아 한 키로 둔다), "ExpanderArrow.Indent"(10 — `ExpanderDefaultIndent`, UE SExpanderArrow IndentAmount), "ToolTip.CursorOffsetX"(12)·"ToolTip.CursorOffsetY"(16 — `ToolTipCursorOffsetX/Y`, 커서 그림을 피하는 이전 Rocks 값 — UE `ToolTipOffsetFromMouse`(12, 8)은 5.8에서 쓰이지 않는다), "ToolTip.OwnerGap"(xxSmall 2 — 키보드·대화형 툴팁과 소유자 사이).
  - 단계 밖 값은 `MetricStyles.h`의 이름 있는 상수(`ExpanderDefaultIndent`·`ToolTipCursorOffsetX`·`ToolTipCursorOffsetY` — 부품 쪽에서 옮김)다. 모양 도우미 `UniformMetricPadding(float)`(네 변 같은 Vec4)·`IsValidMetricPadding(Vec4)`(네 변 유한한 0 이상)을 더했다.
- **부품이 읽는 법**:
  - ScrollView·ListView: `SetScrollbarPadding(Optional<Vec4>)` — 값을 주면 테마가 덮지 않고, 비우면 다시 테마 값이다(음수·비유한은 InvalidArgument, 앞 값을 둔다). 정하지 않았으면 `ApplyStyles`가 `UniformMetricPadding(host.Metric("ScrollBar.Padding"))`을 받아 바뀔 때만 배치를 무효화한다. ListView는 `ApplyStyles` 재정의를 새로 두었다(파생 뷰는 먼저 부른다). 멤버 초기값은 `DefaultMetricValue`다.
  - ExpanderArrow: `SetIndentAmount(Optional<float>)` — 같은 규칙. PropertyGrid 행은 0을 명시한다(들여쓰기를 행이 그린다).
  - 툴팁 층: 자리를 잡을 때 `FindMetric`으로 커서 기준 위치·소유자 간격을 읽는다(층은 붙어 있는 요소다).
- **위젯 층 값**: `ListViewBaseWidget`·`ScrollBoxWidget`의 막대 여백은 저작 데이터(UE UListView·UScrollBox `ScrollBarPadding` 속성 — 에셋에 저장)라 위젯이 늘 명시 값으로 넣는다. `ListViewBaseWidget`·`ScrollBoxWidget` 기본값은 `DefaultMetricValue`로 키와 같게 둔다(UE UScrollBox `ScrollbarPadding` 기본 2 — ScrollBox.cpp 23행. UE `UListViewBase`는 0이지만 Rocks ListView 막대 칸은 위 SScrollBar 2를 여백으로 합쳐 두었다).
- **지운 상수**: `ScrollBarPaddingDefault`, `ListScrollBarDefaultPadding`, ApplicationToolTip의 `ToolTipCursorOffset`·`ToolTipOwnerGap`(`ExpanderDefaultIndent`는 `MetricStyles.h`로 옮김 — 값 같음).
- **남긴 값과 이유**: `ExpanderWireOffset` 3·`ExpanderWireThickness` 2·`ExpanderArrowSize` 16(화살표 칸에 맞춘 선 자리·두께 — 모양 값), 대화형 툴팁 나감 유예 0.15초(시간 값).
- **확인**: UiFramework 시험 — `PopupMetricThemeTests.cpp`(ScrollView 내용 폭이 "ScrollBar.Padding"을 따르고 명시 여백이 이기며 비우면 돌아감·음수 거부, ExpanderArrow 들여쓰기 같은 규칙), `ToolTipTests.cpp` `UiFramework_ToolTipPlacementFollowsTheme`(키보드 툴팁 소유자 간격, hover 툴팁 커서 기준 위치). 기존 시험은 지운 상수 대신 `DefaultMetricValue(ScrollBarPaddingMetric)`를 대조한다(ListView·ScrollBar 정책·ListViewWidget). UiCore 76·UiFramework 500·ToolElements 194·UiWidget 71 통과, 갤러리 스냅샷 21장 byte 동일, self-test 통과.
- **리뷰 반영(개정 8)**:
  - 막대 여백 출처를 위처럼 고쳤다(`MetricStyles.h`·ListView 주석). `ScrollBoxWidget` 기본 막대 여백을 0에서 키 기본 2로 바꿨다(UE UScrollBox와 같아짐 — 갤러리 스냅샷은 그대로다).
  - `ToolTip::SetStyle(Optional<ToolTipStyle>)` — 비우면 활성 "ToolTip"으로 돌아간다(같은 단계의 `SetScrollbarPadding`·`SetIndentAmount`와 같은 규칙). RichText 전체 글자 툴팁은 찾은 스타일을 `args.style`로 넘기지 않는다(넘기면 명시로 굳어 열려 있는 동안 테마를 따르지 않았다). ToolTip 여백 검사는 공용 `IsValidMetricPadding`이다. `ApplyStyleValue`는 실패할 수 있는 칸 간격을 먼저 넣고 여백을 나중에 넣는다(실패 때 여백만 바뀌는 반쯤 적용을 없앰).
  - `MetricStyles.h`에서 `DefaultMetricValue` 설명 주석이 새 도우미 위로 떨어진 것을 바로잡았다.
  - 시험 보강: `ListViewTests.cpp` `UiFramework_ListScrollBarPaddingFollowsTheme`(새 `ListView::ApplyStyles` — 테마 추종·명시 우선·비우면 돌아감), `PopupMetricThemeTests.cpp` `UiFramework_ToolTipPartsGapsFollowTheme`(짠 툴팁 단축키 앞 간격·설명 앞 줄 간격)과 `SetStyle({})` 되돌림.

#### UWS2c2(2026-12-08)

- **스타일 등록**: `SegmentedControlStyle`을 키 "SegmentedControl"(`SegmentedControlStyleName`)로 CoreStyle에 등록한다(UE FSegmentedControlStyle "SegmentedControl" — StarshipCoreStyle 1751–1776행). 빌더 `detail::MakeSegmentedControlStyle(metrics)`: 칸 체크 여백 (medium, xSmall, medium, xSmall) = UE SegmentedControlMargins (8, 3), 칸 둘레 hairline 네 변 = UE UniformPadding 1, 바탕·칸 반경 radius.control = UE InputFocusRadius 4. `DefaultSegmentedControlStyle()`은 기본 단계로 만든 값이다(값 같음). `StyleSet`에 이 형식 칸을 더했다.
- **키**: "SegmentedControl.IconTextSpacing"(medium 8 — UE SSegmentedControl RebuildChildren의 SSpacer(8, 1), 위젯 코드 값이라 키로 둔다). float 키 index 34. `SegmentIconTextSpacing` 상수는 지웠다.
- **부품이 읽는 법**: `SegmentedControl::Initialize`는 `args.style`이 없으면 활성 "SegmentedControl"을 찾고(붙기 전이면 기본), `ApplyStyles`가 바뀌면 다시 넣는다 — 바탕 brush, 바탕 오른쪽 여백·칸 여백(UE처럼 칸은 오른쪽 0), 칸마다 첫·가운데·끝 체크 스타일(`SetCheckBoxStyle`). `args.style`을 주면 그 값에 고정한다. 아이콘·글자 간격은 스타일과 따로 늘 키를 따른다(아이콘과 글자가 다 있는 칸만 — `StackPanel::FindSlotLayout`으로 글자 칸 앞 간격만 바꾼다). 실패는 Warning으로 남긴다.
- **남긴 값과 이유**: 글자 스타일은 만들 때 값을 둔다(`args.fontSize`가 0보다 크면 그 크기 — 글꼴은 밀도 값이 아니고, 다시 재려면 글자를 다시 shaping해야 한다). 아이콘 크기 `icons::Icon16`(모양 값).
- **리뷰 반영(개정 9)**: 테마 스타일을 받을 때 글자 스타일(`text` 전체 — 크기·색·글꼴)은 만들 때 값을 둔다(레이블은 만들 때 그 값으로 잰다 — `style_`과 화면이 어긋나지 않게). `Initialize`는 칸을 만든 뒤 `ApplyStyleValue(style_)` 한 번으로 바탕·칸 여백·칸 체크 스타일을 넣는다(두 곳에 같은 코드를 두지 않는다). 시험은 칸 셋으로 가운데 칸 `control` 스타일과 바탕 반경까지 본다. RichText 전체 글자 툴팁 주석은 "상자만 테마를 따른다"로 좁혔다.
- **확인**: UiCore `StyleMetricsTests.cpp`(기본 단계 등록 = `DefaultSegmentedControlStyle()`, 칸 여백 (8, 3)·둘레 1, Wide 단계 칸 여백 (10, 4.5)·둘레 1.5·반경 6). UiFramework `PopupMetricThemeTests.cpp` `UiFramework_SegmentedControlFollowsThemeUnlessExplicit`(활성 스타일 칸 여백·둘레·끝 칸 체크 스타일과 간격 키가 원하는 크기에 들어감, 정한 스타일은 그대로이고 간격 키만 따름). UiCore 76·UiFramework 503·ToolElements 194·UiWidget 71 통과, 갤러리 스냅샷 21장 byte 동일, self-test 통과.

#### UWS3a1(2026-12-08)

- **키**(모두 EditorStyle 소유 — ToolElements 부품):
  - float: "CustomDialog.IconGap"(medium 8 — UE CreateContentBox SBox Padding(0, 0, 8, 0)), "CustomDialog.ButtonGap"(medium 8 — UE StandardDialog.SlotPadding (8, 0, 0, 0)), "MessageDialog.CopyButtonPadding"(xxSmall 2 — UE ContentPadding(2)), "MessageDialog.ApplyToAllGap"(xLarge 16 — UE Padding(16, 0, 0, 0)).
  - Vec4: "CustomDialog.RootPadding"(medium 네 변 8 — UE SCustomDialog 기본은 4인데 글과 단추가 창 테두리에 붙어 보여 넓혔다, RocksStrata 44.4.5절), "CustomDialog.ButtonAreaPadding"(`CustomDialogButtonAreaLeft` 20, xLarge 16, 0, 0), "CustomDialog.ContentAreaPadding"(0), "MessageDialog.Padding"(xLarge 네 변 16), "MessageDialog.ButtonAreaPadding"(0, `MessageDialogButtonAreaTop` 32, 0, 0), "MessageDialog.ContentAreaPadding"(xLarge 16, 0, 0, 0)(UE SChoiceDialog::Construct).
- **공개 API**: `CustomDialog::Args`의 `rootPadding`·`buttonAreaPadding`·`contentAreaPadding`은 `Optional<Vec4>`다 — 주면 그 값에 고정하고, 비우면 `paddingKeys`(`CustomDialogPaddingKeys` — 세 키 포인터, 기본은 "CustomDialog.*")의 테마 키를 따른다. 파생 대화상자는 자기 키 묶음을 준다(MessageDialog는 "MessageDialog.*" — 지금까지 UE SChoiceDialog 값을 명시로 넘기던 곳). 키 포인터가 비면 InvalidArgument다.
- **부품이 읽는 법**: CustomDialog는 `Initialize`에서 `FindMetric`으로 푼 값(`Spacing` 묶음)으로 만들고, 간격을 다시 넣을 칸(세로 줄·내용 줄·단추 줄·아이콘·내용·단추 격자/가로 줄)을 든다. `ApplyStyles`가 묶음을 다시 풀어 바뀌면 바탕 여백(`SetPadding`), 단추 줄·내용·아이콘 칸(`FindSlotLayout`으로 고친 칸만 `SetSlotLayout`), 단추 격자 칸 여백·가로 줄 단추 앞 간격을 다시 넣는다. MessageDialog는 `ApplyStyles`를 재정의해(먼저 CustomDialog 것을 부른다) 복사 단추 내용 여백(`SetContentPadding`)과 Apply to All 앞 간격을 다시 넣는다. 실패는 Warning이다.
- **지운 상수**: CustomDialog `DialogIconGap`·`DialogButtonGap`, MessageDialog `MessageRootPadding`·`MessageTextGap`·`MessageButtonAreaTop`·`ApplyToAllGap`·`CopyButtonPadding`.
- **남긴 값과 이유**: 아이콘 크기 24·복사 아이콘 16(모양 값), 메시지 스크롤 최대 높이 550·단추 최소 폭 80(UE SChoiceDialog 크기 값 — 여백이 아니다), `Args::scrollBoxMaxHeight`·`minButtonWidth`(호출자 값).
- **UWS3c로**: MessageDialog 복사 단추의 `SimpleButtonStyle()` 명시 전달.
- **리뷰 반영(개정 10)**: 시험은 ToolElements 앱처럼 `SetAppStyle(EditorStyleName)`로 EditorStyle을 활성 집합으로 두고 그 집합에 값을 넣는다(키 소유와 같은 집합 — CoreStyle에 넣어 통과하던 것은 우연이었다). 단언을 더했다: 아이콘 뒤 간격("CustomDialog.IconGap" — 아이콘을 준 대화상자의 내용 왼쪽), MessageDialog 단추 줄 위·내용 위 여백(높이), 같은 폭 단추 격자 칸 사이("CustomDialog.ButtonGap" — MessageDialog로, 기본 시험 화면 100×100은 격자를 폭 0으로 눌러 800×600 화면으로 돈다), 준 단추 줄·내용 여백 고정(내용 왼쪽·높이 그대로). CustomDialog `Initialize`가 내용 줄 실패로 돌아갈 때 `ResetLayoutHandles()`를 부르고, MessageDialog 실패 경로는 `beforeRow_`도 비운다. SegmentedControl 시험은 가운데 칸 체크 모양만 다르게 해 `Segment(1) == control`·`Segment(0) == first`가 가려내게 했다.
- **확인**: ToolElements 시험 — `CustomDialogTests.cpp` `ToolElements_CustomDialogSpacingFollowsTheme`(바탕 여백·단추 줄 위 여백·내용 앞 여백·단추 사이 간격이 키를 따르고 준 여백은 고정), `MessageDialogTests.cpp` `ToolElements_MessageDialogSpacingFollowsTheme`(자기 바탕 여백 키·복사 단추 내용 여백·Apply to All 앞 간격). UiCore 76·UiFramework 503·ToolElements 196·UiWidget 71 통과, 갤러리 스냅샷 21장 byte 동일, self-test 통과. 이번 빌드는 engine-runtime의 AnimationRuntime 유니티 상수 충돌(다른 세션 몫 — 알림)을 로컬에서만 임시로 피해 확인했고 그 파일은 커밋하지 않았다.

#### UWS3a2(2026-12-08)

- **키**(모두 EditorStyle 소유 — ToolElements 부품):
  - float: "ChordEditBox.CornerRadius"(radius.control 4 — 입력 상자 모양), "ChordEditBox.ConflictGap"(small 4 — 충돌 팝업 줄 간격, Rocks 견본 값), "CommandBindingTable.BundleIndent"(large 12 — 묶음 행 들여쓰기), "CommandBindingTable.TopGap"(small 4 — 검색 줄과 표 사이), "CommandBindingTable.ConfirmGap"(`BindingConfirmGap` 6 — 확인 팝업 줄 간격).
  - Vec4: "ChordEditBox.Padding"(medium, xxSmall, xxSmall, xxSmall = (8, 2, 2, 2) — 왼쪽은 처음 small 4였으나 글이 테두리에 붙어 2026-12-24에 늘림 — UE는 SEditableTextBox 안에 그린다), "ChordEditBox.ClearPadding"(xxSmall, 0, xxSmall, 0 — UE SChordEditBox.cpp 84–97행), "ChordEditBox.ConflictPadding"(medium, `PopupPanelPaddingY` 6, medium, 6), "CommandBindingTable.RowPadding"(small, hairline, small, hairline), "CommandBindingTable.HeaderPadding"(small, small, small, xxSmall), "CommandBindingTable.ChordGap"(hairline, 0, `BindingChordGapRight` 9, 0 — UE InputBindingEditorModule 402–449행), "CommandBindingTable.ConfirmPadding"(medium, 6, medium, 6). 행·머리·들여쓰기는 디테일 행 높이에 맞춘 Rocks 견본 값이다.
- **부품이 읽는 법**: ChordEditBox는 `Initialize`에서 `FindMetric`으로 칸 바탕 여백·반경·지우기 단추 칸 여백을 넣고 바탕 `Frame`을 든다. `ApplyStyles`가 키를 다시 읽어 바뀌면 바탕 여백(`SetPadding`), 반경(바탕 brush 다시 만듦), 지우기 단추 칸(`SetSlotPlacement`)을 고친다. 충돌 팝업은 열 때마다 짓는 판이라 지을 때 `FindMetric`으로 읽는다. CommandBindingTable은 `Spacing` 묶음(행·머리·chord 칸 사이·묶음 들여쓰기·위 줄 간격)을 `Initialize`에서 풀어 행을 짓고, `ApplyStyles`가 묶음을 다시 풀어 바뀌면 위 줄 간격(`SetSlotPadding`)을 고친 뒤 다음 프레임에 행을 다시 짓는다(`ScheduleRebuild` — 행마다 칸 여백을 고치는 대신 기존 재구성 경로를 쓴다). 확인 팝업은 지을 때 읽는다. 실패는 Warning이다.
- **지운 상수**: 공개 `ChordClearPadding`(ChordEditBox.h)·`BindingChordGap`(CommandBindingTable.h), ChordEditBox.cpp `ChordBoxCornerRadius`·`ChordBoxPadding`·`ChordConflictPadding`·`ChordConflictGap`.
- **남긴 값과 이유**: 칸 테두리 두께 `ChordBoxOutline` 1·아이콘 크기 16(`ChordIconSize`·`BindingArrowSize` — 모양 값), 칸 폭 `ChordEditWidth` 200(UE SChordEditBox.cpp 69행 크기 값)·이름 열 최소 폭 `BindingNameMinWidth` 500·충돌 문구 줄바꿈 폭(크기 값 — 여백이 아니다), 표시 색·글자 크기(색·글꼴은 UWS4·글꼴 범주).
- **UWS3c로**: 충돌 팝업·확인 팝업 판의 `DefaultMenuStyle().background`, Reset All·Cancel 단추의 `DefaultButtonStyle()`, 행 툴팁 글자 크기 `DefaultToolTipStyle().text.font.size` 명시 전달.
- **리뷰 반영(개정 11)**:
  - 표 안 칸은 키가 바뀌면 다시 지어져 `Initialize`의 `FindMetric`으로 새 값을 받는다 — 살아 있는 칸에 다시 넣는 `ChordEditBox::ApplyStyles`는 혼자 쓰는 칸 시험 `ToolElements_ChordEditBoxSpacingFollowsTheme`로 본다(같은 칸 바탕 `Frame`의 여백·반경 brush, 지우기 칸, 높이, 그리고 충돌 팝업을 열어 판 여백·줄 간격). 칸 바탕 시험 접근자 `ChordEditBox::BoxFrame()`을 더했다.
  - 표 시험은 키 12개를 모두 본다: 위 줄 간격(Reset All 칸 `before`), 범주 머리(첫 목록 행), 묶음 들여쓰기(묶음 행 하나), 확인 팝업 판 여백·줄 간격(열어서).
  - `CommandBindingTable::ApplyStyles`: 위 줄 간격만 바뀌면 그 두 칸에 바로 넣고 행은 다시 짓지 않는다(편집 중인 칸의 초점·열린 충돌 팝업을 지킨다 — 시험은 같은 칸 객체로 확인). 행 값(행·머리·chord 칸 사이·묶음 들여쓰기)이 바뀔 때만 다음 프레임에 다시 짓는다. `spacing_`은 다 넣은 뒤에 기억한다(실패하면 다음 revision에 다시 시도). Application 트리 밖 host라 미룰 수 없으면 `ScheduleRebuild`가 바로 짓는다는 예외를 주석에 적었다.
  - 공개 상수 `PopupPanelPaddingY` → `ChordPopupPanelPaddingY`(단축키 칸·표 팝업만 쓴다).
- **확인**: ToolElements 시험 `CommandBindingTableTests.cpp` `ToolElements_ChordAndBindingSpacingFollowTheme`(EditorStyle 활성 집합 — 행 여백·chord 칸 사이·지우기 단추 칸이 키를 따르고, 칸 바탕 위·아래 여백이 칸 높이로 이어지며, 바뀐 뒤 다음 프레임에 행이 다시 지어진다). UiCore 76·UiFramework 506·ToolElements 197·UiWidget 71 통과, 갤러리 스냅샷 21장 byte 동일, self-test 통과.

- **개정 25(2026-12-12 — UiToolkit 34장 개정 6)**: 단축키 표를 UE Details 범주·그룹 모양으로 바꾸며 키 셋의 뜻을 바꿨다(순번·이름은 그대로). "CommandBindingTable.RowPadding"(0, hairline, small, hairline)·"CommandBindingTable.HeaderPadding"(0, hairline, small, hairline)은 행 바깥 칸 여백이 아니라 행 안 여백이고, "CommandBindingTable.BundleIndent"(xLarge 16)는 깊이 띠(`PropertyGridRowIndent::SetLevelWidth`) 한 단계 폭이다. 펼침 칸 앞·이름 앞 간격은 "PropertyGrid.ExpanderPadding"·"PropertyGrid.NamePadding"·"PropertyGrid.CategoryNamePadding"을 읽어 Inspector와 같은 x에 둔다. `ApplyStyles`는 이 여섯 값과 chord 칸 사이가 바뀌면 다음 프레임에 다시 짓는다.

#### UWS3a3(2026-12-08)

- **키**(모두 EditorStyle 소유 — ToolElements 부품):
  - float: "TransformInputBox.RowGap"(xxSmall 2 — 디테일 행 1px 선 대신, 혼자 쓰는 변환 입력), "Timeline.CornerRadius"(radius.small 2 — 바탕 Recessed 둥근 상자), "Timeline.MarkGap"(xSmall 3 — 눈금 기준선과 표지 막대 사이, Rocks 견본 값).
  - Vec4: "Breadcrumb.ButtonPadding"(small, 0, small, 0 — UE SBreadcrumbTrail `ButtonContentPadding` 기본 (4, 2)의 가로 값. 세로는 구분 화살표 16 높이에 맞춘 기존 값 0을 지킨다), "TransformInputBox.NamePadding"(0, 0, xxSmall, 0 — UE ComponentTransformDetails 240행).
- **부품이 읽는 법**:
  - Breadcrumb: `Initialize`에서 `FindMetric`으로 조각 버튼 안 여백을 풀어 들고, 조각을 더할 때 그 값을 쓴다. `ApplyStyles`(먼저 `Element::ApplyStyles`)가 버튼 스타일과 함께 여백을 다시 읽어 바뀌면 있는 조각 버튼마다 `SetContentPadding`한다(다 넣었을 때만 기억).
  - TransformInputBox: 행은 둘째 행부터 위쪽(`before`)에만 간격을 두고 `TryAddSlot`으로 넣는다. `ApplyStyles`가 행 칸 `before`(`FindSlotLayout`·`SetSlotLayout`)와 이름 칸 여백(`SetSlotPlacement`)을 다시 넣는다.
  - Timeline: 반경·표지 간격을 들고(만들 때 기본 단계 값) `ApplyStyles`(먼저 `Slider::ApplyStyles` — 파생이 부를 수 있게 Slider에서 protected로 옮김)가 바뀌면 다시 그린다(표지 간격은 눈금 자식에 넘긴다).
  - 실패는 Warning이다.
- **고친 것**: TransformInputBox는 둘째 행부터 칸 네 변에 간격의 반을 주었다 — 행 사이가 1·2로 고르지 않았고 둘째·셋째 행만 가로로 1 들어갔다. 이제 행 사이가 모두 "TransformInputBox.RowGap"이고 행 폭이 같다(갤러리 Editor Parts·Notifications 스냅샷의 변환 입력 영역만 바뀜 — 눈으로 확인).
- **지운 상수**: 공개 `BreadcrumbButtonPadding`(Breadcrumb.h)·`TransformNamePaddingRight`·`TransformRowGap`(TransformInputBox.h), Timeline.cpp `MarkOffsetY`·`BackgroundRadius`.
- **리뷰 반영(개정 12)**:
  - 단축키 칸 충돌 팝업·단축키 표 확인 팝업은 줄 간격을 둘째 칸 네 변 여백(`SlotArgs.padding`)에 키 값의 반으로 주었다 — 문구와 단추 줄 사이가 반이고, 마지막 줄 아래·단추 줄 좌우에도 반이 붙었다(TransformInputBox에서 고친 것과 같은 꼴). 이제 세로 열과 가로 단추 줄 모두 `StackPanel::SetSpacing`(자식 사이에만)으로 키 값 그대로 둔다. 시험은 `StackPanel::GetSpacing()`(새 읽기)이 키 값이고 둘째 칸 여백이 0임을 본다. 팝업은 열 때만 지어져 갤러리 스냅샷은 같다.
  - 표 시험의 "같은 칸" 확인은 첫 칸의 소유 참조를 쥔다(다시 지어지면 옛 칸이 먼저 풀려 같은 주소를 새 칸이 받을 수 있었다).
  - TransformInputBox `ApplyStyles`: 행 칸·이름 칸을 못 찾으면 NotFound로 Warning 경로에 태운다(조용히 건너뛰지 않음). 행 앞 간격은 새 `StackPanel::SetSlotBefore`(주축 앞 간격만 — 없으면 NotFound)로 넣는다.
  - Breadcrumb 세로 여백 0은 UE 기본 (4, 2)와 다른 값이라 이름 있는 상수 `BreadcrumbButtonPaddingY`로 둔다. `SetContentPadding`이 중간에 실패하면 앞 조각만 새 값인 채 다음 revision에 다시 시도한다(공통 재적용 패턴의 한계).
  - Breadcrumb `Initialize`의 `FindMetric`은 붙기 전이면 기본값이고 붙은 뒤 `ApplyStyles`가 고친다 — 시험은 붙은 뒤 경로(있던 조각·뒤에 더한 조각)로 본다.
- **남긴 값과 이유**: 구분 화살표 16(`BreadcrumbDelimiterSize` — 아이콘 크기. UE 구분 화살표 버튼 안 여백 (3, 0)(SBreadcrumbTrail.h 199·211행)은 두지 않는다 — Rocks는 화살표를 16 칸에 바로 놓고 양옆 간격은 조각 버튼 가로 여백 "Breadcrumb.ButtonPadding"이 맡는다), 이름 칸 최소 폭 `TransformNameMinWidth` 50(UE 240행 크기 값), Timeline 기본 크기 (160, 38)·표지 막대 폭 4·높이 6·재생 헤드 폭 8·높이 5·눈금 높이 비율(모양 값), 눈금·재생 헤드 색(UWS4 색 범주).
- **확인**: ToolElements 시험 `EditorPartMetricThemeTests.cpp` — `ToolElements_BreadcrumbButtonPaddingFollowsTheme`(있던 조각·뒤에 더한 조각), `ToolElements_TransformInputSpacingFollowsTheme`(행 사이가 모두 같고 키를 따르며 행 왼쪽이 같음, 이름 칸 여백은 값 칸 위치로), `ToolElements_TimelineRadiusAndMarkGapFollowTheme`(바탕 상자 반경·표지 막대 위치). UiCore 76·UiFramework 506·ToolElements 201·UiWidget 71 통과, 갤러리 스냅샷 21장 중 위 두 장만 다름(의도), self-test 통과.

#### UWS3b1(2026-12-08)

- **키**(EditorStyle 소유 — ToolElements 부품):
  - float: "FilterBar.Spacing"(small 4 — 칩·줄 사이, 가로·세로 같음. Rocks 값 — 아래 리뷰 반영), "FilterBar.ChipLabelGap"(small 4 — 색 띠와 이름 사이, UE SFilter `GetFilterNamePadding` (4, 1, 4, 1)의 왼쪽).
  - Vec4: "FilterBar.ChipPadding"(hairline, hairline, small, hairline = (1, 1, 4, 1) — UE 칩 바탕 SBorder Padding 1에 이름 오른쪽 4).
- **`OutputLogStyle` 칸**(struct 우선 — 앱 스타일 키 "OutputLog", `MakeOutputLogStyle(metrics)`가 단계로 채움): `outerPadding`(xSmall 3 — UE SOutputLog ChildSlot Padding(3) 1329행), `barGap`(small 4 — 위 줄·입력 줄과 목록 사이, 검색 상자와 Filters 단추 사이), `textInset`(small 4 — 목록 글자 왼쪽), `filterLabelGap`(xxSmall 2 — Filters 아이콘과 글자 사이). 출처는 아래 리뷰 반영.
- **부품이 읽는 법**:
  - FilterBar: 만들 때 기본 단계 값, `Construct`에서 `FindMetric`으로 풀어 칩 줄 간격·칩을 짓는다. `ApplyStyles`(먼저 `Element::ApplyStyles`)가 바뀌면 칩 줄 `SetSpacing`, 칩마다 이름 칸 앞 간격(`SetSlotBefore`)·칩 안 여백(`SetContentPadding`)을 넣고 다 넣었을 때만 기억한다. 뒤에 더한 칩은 기억한 값으로 짓는다.
  - OutputLog: 지을 때 지금 스타일 칸으로 칸 앞 간격을 넣는다. 스타일이 바뀌면(앱 스타일·`SetStyle`) `ApplySpacing`이 목록·본문·Filters 단추·단추 안 글자·입력 줄의 칸 앞 간격을 다시 넣고, 바깥 여백은 측정·배치가 스타일에서 읽는다. 실패하면 Warning과 함께 옛 스타일로 돌린다(다음 revision에 다시 시도).
- **리뷰 반영(개정 13)**:
  - "FilterBar.Spacing" 4는 Rocks 값으로 고쳐 적는다 — Rocks 칩은 UE 기본 모양 Default(색 띠·SBorder 1·이름 (4, 1, 4, 1))이고, Default 칩 칸은 네 변 3이라 UE는 칩 사이 6·바깥 3이다(SBasicFilterBar.h 961–963행. 처음 인용한 960행 2는 띠 없는 Basic 모양 값). Rocks는 칩 사이에만 단계 값 small을 둔다.
  - `OutputLogStyle` 출처: `textInset` 4는 Rocks 값(UE "Log.TextBox"는 NormalEditableTextBox 안 여백 (8, 3, 8, 4) — 4는 9분할 이미지 여백), `barGap`은 검색 상자와 Filters 사이(1341행 (0, 0, 4, 0))·위 줄 아래(1336행 (0, 4, 0, 4)의 아래 — 위쪽 4는 두지 않는다(Rocks). UE는 바깥 3에 더해 위 줄 위가 7)·입력 줄 앞(Rocks 값 — UE 입력 줄 칸은 여백 없음), `filterLabelGap`은 1369행 (2, 0, 0, 0)(왼쪽만).
  - `OutputLog::ApplyOutputStyle`: 스타일은 통째로 바뀐다. 여백을 먼저 넣고(`ApplySpacing`), 그 뒤 글꼴 행 높이를 잰다. 여백이 실패하면 옛 여백을 다시 넣고, 행 높이가 실패하면 옛 스타일·옛 여백으로 돌린다(전에는 여백 실패 때 새 글꼴 행 높이가 남았다). 바깥 여백도 칸 간격처럼 음수·비유한이면 InvalidArgument다 — 여백 칸 하나가 잘못되면 색·글꼴을 포함한 스타일 전체가 옛 것으로 남는다(Warning).
  - `FilterBar::ApplyStyles`가 중간에 실패하면 줄 간격과 앞 칩만 새 값이고, 기억한 값은 옛 값이라 그 사이에 더한 칩은 옛 값으로 지어진다(공통 재적용 패턴의 한계 — 다음 revision에 다시 시도).
  - 시험 보강: Output Log 잘못된 바깥 여백이면 스타일·칸 간격이 그대로, FilterBar 있던 칩 셋 모두의 이름 칸 앞 간격, 단축키 칸 충돌 팝업 Override 단추 안 가로 줄 간격, 확인 팝업 Cancel 칸 네 변 0. 엉뚱한 시험에 붙었던 Output Log 시험 주석을 제자리로.
- **지운 상수**: FilterBar.cpp `FilterChipLabelGap`·`FilterBarSpacing`·`FilterChipPadding`, OutputLog.cpp `OutputLogOuterPadding`·`OutputLogBarGap`·`OutputLogTextInset`·`OutputLogFilterLabelGap`.
- **남긴 값과 이유**: 칩 색 띠 폭 4·꺼진 칩 불투명도 0.45(모양 값), Filters 아이콘 16(아이콘 크기), Output Log 글자 크기 9(글꼴 — `OutputLogStyle.text`), 끝 따라가기 여유 2(판정 값).
- **"Menu.Label.*" 판단**(UWS3b2 요소 메뉴): UE에서 "Menu.Label.Padding"·"Menu.Label.ContentPadding"은 StarshipStyle.cpp 3394–3395행에 등록만 있고 읽는 곳이 없다(UE 5.8 소스 전체 검색). PropertyGrid 요소 메뉴의 항목은 `MenuBuilder` 판이 그려 "Menu" 부품 struct(`MenuStyle`)를 따른다. 그래서 요소 메뉴는 이 두 키를 읽지 않고, 단추 앞 간격만 UWS3b2 키로 뺀다. 두 키는 UE 이름 짝으로 등록을 남긴다.
- **확인**: UiCore 시험 `UiCore_OtherMetricsFollowInRegisteredStyles`(Wide 단계 `OutputLogStyle` 여백 칸), ToolElements 시험 `FilterBarTests.cpp` `ToolElements_FilterBarSpacingFollowsTheme`(칩 사이 간격·칩 안 여백·칩 폭 +6·있던 칩과 뒤에 더한 칩의 이름 칸 앞 간격), `OutputLogTests.cpp` `ConsoleUi_OutputLogSpacingFollowsStyle`(앱 스타일을 바꾸면 본문·목록·Filters·입력 줄·단추 안 글자 칸 앞 간격과 바깥 여백 원점이 새 값). UiCore 76·UiFramework 506·ToolElements 203·UiWidget 71 통과, 갤러리 스냅샷 21장 byte 동일, self-test 통과.

#### UWS3b2(2026-12-08)

- **키**(EditorStyle 소유 — 35.3절 표 값):
  - float: "PropertyGrid.ExpanderPadding"(xxSmall 2 — 펼침 화살표·편집 조건 왼쪽), "PropertyGrid.NamePadding"(xxSmall 2 — 이름·한 행 요소 왼쪽), "PropertyGrid.NameExtensionPadding"(small 4 — 이름 뒤 확장 왼쪽, UE ComponentTransformDetails 253행), "PropertyGrid.CategoryNamePadding"(small 4 — 범주·고급 행 이름 왼쪽), "PropertyGrid.CategoryBottomPadding"(hairline 1 — 범주 행 아래), "PropertyGrid.SearchPadding"(`PropertyGridSearchPaddingValue` 6 — 검색 줄 네 변과 검색 상자·보기 설정 단추 사이, 단계 밖 값. UE SDetailsView.cpp 314행 Padding(6)은 검색 상자 칸 네 변이고 뒤 칸은 0(327·351·379행) — 보기 설정 단추 오른쪽 끝 6은 Rocks 값), "PropertyGrid.IndexGap"(xSmall 3 — 원소 이름 "Index"와 "[n]" 사이), "PropertyGrid.ElementMenuGap"(xxSmall 2 — 원소 메뉴 단추 앞, UE SimpleComboButton 여백 2), "PropertyGrid.WarningIconGap"(small 4 — 경고 아이콘과 글 사이, 35.21절). 추가(35.24절): "PropertyGrid.SectionGap"(small 4 — 구획 단추 사이).
  - Vec4: "PropertyGrid.ValuePadding"(large, 0, xxSmall, 0 = (12, 0, 2, 0) — 값 칸), "PropertyGrid.RightPadding"(xxSmall, 0, xxSmall, 0 — 오른쪽 열 되돌리기 단추 칸, UE DetailsView.ExtensionToolBar.Button NormalPadding 2), "PropertyGrid.TablePadding"(0, 0, 0, hairline — 트리 칸, UE DetailsViewStyle.h 311행 TablePaddingWithNoScrollbar), "PropertyGrid.EmptyMessagePadding"(xxSmall, `PropertyGridEmptyMessageTop` 24, xxSmall, xxSmall — 빈 결과 문구, UE SDetailsView.cpp 490행, 위 24는 단계 밖 값), "PropertyGrid.WarningPadding"(0, 0, small, small — 행 전체 폭 경고 줄의 오른쪽·아래, 35.21절). 추가(35.24절): "PropertyGrid.SectionPadding"(8, 2, 8, 7 — 구획 단추 줄).
- **`PropertyGridSpacing`**(새 공개 struct `ToolElements/PropertyGrid/PropertyGridSpacing.h`): 열네 키를 푼 묶음이다. `ResolvePropertyGridSpacing(metric)`이 키마다 metric(키)로 푼다(`DefaultMetricValue`·`FindMetric`·`UiHostServices::Metric` 어느 것이든). 격자가 `Spacing()`으로 내주고 행은 묶을 때(Bind) 읽는다.
- **부품이 읽는 법**:
  - 격자: 만들 때 기본 단계 값, `Initialize`에서 `FindMetric`으로 풀어 검색 줄·트리 칸·빈 결과 칸을 짓는다. `ApplyStyles`가 묶음을 다시 풀어 바뀌면 `ApplySpacing`(트리 칸·빈 결과 칸 `SetPadding`, 검색 상자 칸 `SetSlotPadding`)을 넣고 다 넣었을 때만 기억한 뒤 `TreeView::Refresh`로 보이는 행을 다시 묶는다. 실패는 Warning이다.
  - 행: 속성 행·범주 행은 묶을 때마다 칸을 다시 지으므로 그때 묶음 값을 쓴다(범주 행 아래 여백은 행에 들고 측정·배치가 읽는다). 고급 행은 칸을 한 번 짓고 다시 쓰므로 묶을 때마다 화살표·글자 앞 간격을 `SetSlotBefore`로 넣는다.
- **리뷰 반영(개정 14)**:
  - 행 값(화살표·이름·확장·범주·원소 간격과 값·오른쪽 칸 여백)은 다시 묶을 때만 쓰이므로 `ApplySpacing`이 넣어 보지 못한다 — 잘못된 테마 값이면 기억된 채 행이 못 지어지고 Warning이 배치마다 났다. 이제 `IsValidPropertyGridSpacing`(모든 칸 유한·0 이상)으로 묶음 전체를 본 뒤에만 넣고 기억한다(실패는 Warning, 옛 묶음 유지). 시험은 음수 키 하나를 넣어 묶음과 행이 옛 값 그대로임을 본다.
  - 시험이 "PropertyGrid.NameExtensionPadding"(회전 행의 이름 뒤 확장 앞 간격)도 단언한다.
  - 한계: 여백 키가 바뀌면 보이는 행을 모두 다시 묶으므로 편집 중인 값 칸의 초점·글자와 Shift 범위 기준점이 사라진다(밀도 전환은 드문 일이라 받아들인다 — CommandBindingTable처럼 칸마다 다시 넣는 길은 행 종류마다 값 위젯이 달라 택하지 않았다).
  - 편집 조건 체크 상자 앞 간격(`expanderPadding` 둘째 사용처)은 화살표 앞과 같은 값을 같은 묶음에서 읽어 따로 단언하지 않는다.
- **요소 메뉴**: 항목은 `MenuBuilder` 판이 "Menu" 부품 struct로 그린다 — "Menu.Label.*"는 읽지 않는다(UWS3b1 기록의 판단). 단추 앞 간격만 "PropertyGrid.ElementMenuGap"이다.
- **지운 상수**: 공개 `PropertyGridExpanderPadding`·`PropertyGridNamePadding`·`PropertyGridValuePadding`·`PropertyGridNameExtensionPadding`·`PropertyGridRightPadding`·`PropertyGridCategoryNamePadding`·`PropertyGridCategoryBottomPadding`·`PropertyGridSearchPadding`·`PropertyGridTablePadding`·`PropertyGridEmptyMessagePadding`·`PropertyGridIndexGap`(PropertyGridConstants.h), PropertyGridPropertyRow.cpp `ElementMenuPadding`.
- **남긴 값과 이유**: 값 열 비율·오른쪽 열 최소 폭 22·행 최소 높이 26·구분선 1·들여쓰기 폭 16과 띠 그림자 2·깊이 색 단계·화살표 폭 12·분할선 두께·판정 폭·범주 띠 2·강조 테두리 1·검색 테두리 1·배열 값 칸 폭 170·스크롤 막대 칸 16·글자 크기 8·행 아이콘 12(모양·크기 값 — 들여쓰기 폭은 깊이 띠 그림과 맞물린 모양 값이다).
- **확인**: ToolElements 시험 `PropertyGridTests.cpp` `ToolElements_PropertyGridSpacingFollowsTheme`(키 열두 개를 바꾸면 검색 상자 네 변·트리 칸·빈 결과 칸, 속성 행 값 칸·오른쪽 열 칸·이름 앞·화살표 앞, 원소 행 "[" 앞·원소 메뉴 앞, 범주 행 화살표·이름 앞과 아래 여백, 고급 행 화살표·글자 앞이 새 값). UiCore 76·UiFramework 506·ToolElements 204·UiWidget 71 통과, 갤러리 스냅샷 21장 byte 동일, self-test 통과.

#### UWS3c1(2026-12-08)

- **`Button::SetThemeStyle(name, fallback)`**(UiFramework): 단추가 활성 앱 스타일의 name 항목을 따른다 — 지금 찾아 넣고(붙지 않았거나 없으면 fallback), 붙은 뒤 테마가 바뀌면 `ApplyStyles`가 다시 찾는다. 명시 `SetStyle`은 이름을 지운다. name·fallback은 가리키기만 하므로 등록 이름 상수·내장 기본 스타일이어야 한다. 부품마다 "찾고 다시 넣는" `ApplyStyles`를 두는 대신 단추 한 곳이 맡는다(기반 보강). 다시 넣기 실패는 Warning이다(`UiFramework.Button`).
- **등록 이름 상수**(CoreStyles.h): `ButtonStyleName` "Button", `PrimaryButtonStyleName` "PrimaryButton", `MenuStyleName` "Menu"(기존 `SimpleButtonStyleName`·`ToolTipStyleName`과 함께).
- **정리한 전달**(ToolElements):
  - 단추: MessageDialog 복사 단추·DockTabHeader 닫기·PropertyGrid 배열 머리 단추·원소 메뉴·보기 설정·OutputLog Filters → "SimpleButton", CustomDialog 주 단추·단축키 표 확인 팝업 OK → "PrimaryButton", 단축키 표 Reset All·확인 팝업 Cancel → "Button"(모두 `SetThemeStyle`).
  - 메뉴 판 바탕: 단축키 칸 충돌 팝업·단축키 표 확인 팝업 → 활성 "Menu"(지을 때 `FindStyle` — 열 때마다 짓는 판).
  - 툴팁 글자 크기: ResetToDefaultButton·ToolBarButton·ToolBarComboButton은 `ToolTipTextSize(*this)`(열 때), 단축키 표 이름 툴팁·변환 입력 잠금 툴팁은 공용 `SetTextToolTip`으로 바꿨다(활성 "ToolTip" 글자 크기·창 언어).
  - 차트 판 바탕: ChartOverlay는 그릴 때 활성 "ToolTip" 바탕을 찾는다.
- **남긴 것과 이유**: (1) 생성자 멤버 초기값·"찾고 없으면 기본" fallback(Breadcrumb·NoticeBox·DockArea·OutputLog·PropertyGrid 막대 두께), (2) `NoBorderButtonStyle()`(단축키 칸 지우기·단축키 표 행 단추 — 여백·반경 칸이 없는 투명 단추, UWS2b와 같다), (3) UWS3c2 몫(아래 단계 표), (4) 색 부품(UWS4).
- **확인**: UiFramework 시험 `ButtonStyleTests.cpp` `UiFramework_ButtonThemeStyleFollowsNamedStyle`(빈 이름 InvalidArgument, 붙기 전 대체, 붙은 뒤 등록 항목, 테마 항목 바뀜을 따름, 명시 `SetStyle`이 이름을 지움). UiCore 76·UiFramework 508·ToolElements 204·UiWidget 71 통과, 갤러리 스냅샷 21장 byte 동일, self-test 통과.
- **리뷰 반영(개정 15)**:
  - 수명 계약을 타입으로 막는다: 대체 스타일은 `ButtonStyleSource`(`const ButtonStyle& (*)() noexcept` — `SimpleButtonStyle`처럼 프로그램 끝까지 사는 값을 내주는 함수)로 받아 임시값·고친 지역 복사본을 넘길 수 없다. 이름은 단추 allocator로 복사한다(설정에서 읽은 이름도 된다). null 대체·그릴 수 없는 찾은 값은 InvalidArgument, 복사 실패는 그 오류이고 실패하면 스타일·이름 모두 그대로다.
  - `Button::ApplyStyles` 주석: 파생이 재정의하면 먼저 불러야 `SetThemeStyle`이 테마 변경을 따른다(CheckBox는 체크 상자 스타일을 따로 고르므로 부르지 않는다 — 체크 상자는 `SetThemeCheckBoxStyle`).
  - 등록 이름 리터럴을 상수로 모았다: StyleSet 등록("Button"·"PrimaryButton"·"Checkbox"·"TransparentCheckBox"·"Docking.Tab"·"SimpleComboButton"·"Window"·"Menu"), `Button`·`CheckBox` 기본 찾기, MenuContext·TextEntryPopup 지역 키, EditableTextContextMenu 남은 주석, ColorPicker 창·DockManager 탭 찾기. 새 상수 `CheckBoxStyleName`·`TransparentCheckBoxStyleName`·`SimpleComboButtonStyleName`·`DockTabStyleName`·`WindowStyleName`.
  - 시험: `UiFramework_ButtonThemeStyleFallbackPaddingAndFailures`(null·그릴 수 없는 대체는 InvalidArgument이고 그대로, 활성 집합에 없으면 대체, 나중 등록을 따름, Zero 여백, 붙은 뒤 항목이 그릴 수 없게 되면 옛 스타일 유지·`SetThemeStyle`도 InvalidArgument, 고쳐지면 다시 따름). 호출처 표본은 FilterBar 칩(아래 UWS3c2 확인).

#### UWS3c2(2026-12-08)

- **`ButtonThemePadding`**(UiFramework): `SetThemeStyle(name, fallback, ButtonThemePadding::Zero)`는 찾은 항목의 보통·눌림 여백을 0으로 둔다 — "테마 바탕·전경색, 여백은 내용 여백만"인 바꾼 스타일(ResetToDefaultButton·FilterBar 칩)을 지역 복사본 없이 테마에 붙인다.
- **`CheckBox::SetThemeCheckBoxStyle(name, fallback)`**: Button과 같은 규칙(대체는 `CheckBoxStyleSource`, 이름 복사, `SetCheckBoxStyle`이 이름을 지움, 다시 넣기 실패는 Warning `UiFramework.CheckBox`).
- **정리한 전달**:
  - ResetToDefaultButton → "SimpleButton" + Zero, FilterBar 칩 → "Button" + Zero.
  - ActionButton: 글자 없는 Simple → "SimpleButton"(`SetThemeStyle`), Simple 콤보 → 활성 "SimpleComboButton"의 단추, 내림 화살표 → 활성 "ComboButton" 화살표. 세로 여백은 고른 스타일의 보통 여백에서 읽는다. `ApplyStyles` 재정의가 테마 변경 때 다시 고른다(실패는 Warning `UiFramework.ActionButton`).
  - Dock: 탭 머리는 탭 스타일을 값으로 들고 자기 `ApplyStyles`에서 활성 "Docking.Tab"을 따른다 — 전에는 내장 기본값을 가리켜 테마가 바뀌어도 머리 모양이 그대로였다(개정 15는 관리자 값을 가리키게 했으나 리뷰 반영으로 바꿈, 아래). 관리자 `ApplyStyles`는 탭 줄 값이 바뀌면 배치·그리기를 무효화한다. 떠 있는 탭 창 틀은 활성 "Window"다.
  - TransformRowValue 잠금 → `SetThemeCheckBoxStyle("TransparentCheckBox")`.
  - 색 부품: ColorPicker 대화 상자 주 단추 → "PrimaryButton", 나머지 단추(대화 상자 비주·색 상자·Hex 모드)는 명시 전달을 지워 기본 "Button" 규칙. 툴팁 글자 크기(ColorPicker 미리보기 추가·ColorPaletteGrid·ColorThemeBar·EyeDropperButton) → `ToolTipTextSize(*this)`.
  - UiWidget `Widget` 글자 툴팁 → `ToolTipTextSize(owner)`(공장은 owner가 소유하므로 참조가 산다).
- **남긴 것과 이유**: (1) 생성자 멤버 초기값·"찾고 없으면 기본" fallback(색 부품 스타일, Breadcrumb, NoticeBox, DockManager, OutputLog, PropertyGrid 막대 두께, `FindStyle(name, Default*)` 꼴), (2) `NoBorderButtonStyle()`(UWS3c1과 같다), (3) ActionButton 다른 종류의 `DefaultActionButtonStyle(kind)`·ToolBarBuilder `DefaultToolBarStyle()`·`DefaultSlimToolBarStyle()` — 등록된 항목이 없어 따를 대상이 없다(UWS3c3), (4) ColorDragOperation 여러 값 바탕 — 끌기 장식은 지을 때 붙은 트리가 없다(UWS4).
- **확인**: `UiFramework_CheckBoxThemeStyleFollowsNamedStyle`(빈 이름·null 대체 InvalidArgument, 붙기 전 대체, 테마 항목을 따르고 "Checkbox" 키가 아님, 명시 스타일이 이름을 지움), `ToolElements_FilterBarSpacingFollowsTheme`에 칩 바탕이 활성 "Button"(여백 0)을 따르고 새 칩도 같음을 더했다. UiCore 76·UiFramework 510·ToolElements 204·UiWidget 71 통과, 갤러리 스냅샷 21장 byte 동일, self-test 통과.
- **리뷰 반영(개정 16)**:
  - 탭 머리가 만든 관리자의 `tabStyle_`를 참조하던 것은 수명 결함이었다 — `TransferTabTo`는 머리 요소를 다른 관리자로 옮기므로, 떠 있는 창 관리자가 만든 머리가 창을 닫을 때 주 창으로 돌아온 뒤 해제된 관리자 값을 읽었다. 이제 머리는 값을 복사해 들고 스스로 따른다(관리자와 무관). 시험 `ToolElements_DockTabHeaderFollowsThemeAfterTransfer`(떠 있는 관리자가 만든 머리를 옮기고 그 관리자를 놓은 뒤, "Docking.Tab" 위·아래 여백을 늘리면 머리 높이가 세로 배율만큼 커짐).
  - `SetThemeStyle`·`SetThemeCheckBoxStyle`은 같은 이름으로 다시 부르면 이름을 복사하지 않는다(ActionButton이 모양을 다시 고를 때마다 부른다).
  - `DockManager::ApplyStyles`가 `Element::ApplyStyles`를 먼저 부른다. UiWidget 툴팁 공장 주석에 owner 참조 수명 전제를 적었다.
  - 시험: 체크 상자 테마 항목이 그릴 수 없게 되면 옛 스타일 유지·같은 값으로 다시 붙이기 InvalidArgument.
  - 남긴 것: ActionButton·떠 있는 창 틀·TransformRowValue 잠금·색 부품·UiWidget 툴팁 글자 크기는 호출처별 시험 없이 기반 시험(`SetThemeStyle`·`SetThemeCheckBoxStyle`·`ToolTipTextSize`)과 호출처 표본(FilterBar 칩·탭 머리)으로 덮는다. Button·CheckBox의 이름 칸(allocator 참조·String)은 단추마다 붙지만 지금 규모에서 받아들인다.

#### UWS3c3a(2026-12-08)

- **등록 자리와 이름**(UE 출처):
  - ActionButtonStyle 일곱 항목은 EditorStyle 집합에 둔다 — UE는 앱 스타일이 아닌 별도 집합 "ToolWidgets"(부모 AppStyle — ToolWidgetsStyle.cpp 38–40행)에 두므로, Rocks에서 ToolElements 몫인 EditorStyle이 맞는 자리다. 이름: "ActionButton"(68행)·"PositiveActionButton"(78행)·"NegativeActionButton.Warning"(89행)·"NegativeActionButton.Error"(97행)·"SimpleComboButton"(113행)·"SimpleButton"(128행)·"PrimaryButton"(145행). `ActionButtonStyleKey(kind, combo)`가 고른다(Simple 콤보만 "SimpleComboButton").
  - ToolBarStyle "ToolBar"·"SlimToolBar"는 CoreStyle이다(StarshipCoreStyle.cpp 2362·2460행). 이름 상수 `ToolBarStyleName`·`SlimToolBarStyleName`.
  - StyleSet은 형식별로 찾으므로 "SimpleButton"·"PrimaryButton"·"SimpleComboButton"이 ButtonStyle·ComboButtonStyle 항목과 이름이 같아도 서로 다른 항목이다(시험으로 고정).
- **안에 든 단추 스타일은 복사본이다**(UE식 — ToolWidgetsStyle.cpp 56–66·100–110행이 집합을 지을 때 다른 항목을 값으로 복사): 실행 중에 "SimpleButton"(ButtonStyle) 항목만 바꿔도 "SimpleButton"(ActionButtonStyle) 안의 단추는 바뀌지 않는다. 밀도 전환은 metrics로 집합 전체를 다시 지으므로 일관된다.
- **`ActionButtonStyle` 칸 추가**: `comboButton`(UE ComboButtonStyle — 내림 화살표, Simple 콤보의 단추), `comboContentPadding`(UE ComboButtonContentPadding — ModifyContentPadding(콤보 단추)), `textlessButton`(Rocks — 글자가 없을 때의 단추, 비우면 글자 있을 때와 같다. "SimpleButton" 항목만 아이콘 전용 SimpleButton — UE SSimpleButton 34행). 글자가 없고 `textlessButton`이 있으면 내용 여백 세로는 그 단추의 보통 위 여백이다(ModifyContentPadding과 같은 규칙).
- **빌더**: `detail::MakeActionButtonStyle(metrics, kind, combo)`·`MakeToolBarStyle(metrics)`·`MakeSlimToolBarStyle(metrics)`, `Default*`는 기본 단계로 지은 값이다. 단계로 적는 값: ActionButton 가로 내용 여백 2(xxSmall), 툴바 여백 1·2·4·8(hairline·xxSmall·small·medium)과 선택 강조 반경 4(radius.control), 눌림 여백은 보통 여백 위 +1·아래 −1(`ButtonPressOffset`). 단계 밖 UE 값은 이름 있는 상수다(들여 쓴 칸 왼쪽 18, Slim 바탕 세로 6, Slim 구분선 세로 −5, Slim 넘침 칸 (0, −6, −4, −6), Slim 넘침 단추 가로 6). 아이콘 크기·아이콘 높이·아이콘 글자 간격은 모양 값이라 그대로다.
- **ActionButton**: 종류 항목 하나(`FindStyle<ActionButtonStyle>(ActionButtonStyleKey(kind, combo), DefaultActionButtonStyle(kind, combo))`)만 읽는다 — 단추(글자 없음 → `textlessButton`, 아이콘 → `iconButton`, 아니면 `button`)는 `SetStyle`로 넣고, 내용 여백(콤보면 `comboContentPadding`)·가로 맞춤·내림 화살표(`comboButton.downArrow`)·아이콘 tint(아이콘을 인자로 주지 않았으면 항목 아이콘)·글자 크기(인자로 주지 않았을 때)를 `ApplyStyles`에서 다시 고른다. UWS3c2의 "SimpleButton" 테마 이름 경로·"SimpleComboButton" 콤보 경로는 이 항목 하나로 합친다(중복 찾기·이름 복사가 없어진다).
- **ToolBar**: 이번 단계는 등록만 한다 — ToolBar가 활성 항목을 따르는 것은 UWS3c3b다(아래).
- **지운 상수**: `ToolBarSelectionCornerRadius`(선택 강조 반경은 radius.control 단계다).
- **남긴 것**: 아이콘 높이·아이콘 글자 간격(`ActionButtonIconHeight`·`ActionButtonIconLabelSpacing`)은 내용 모양 값이라 단계로 두지 않는다.
- **확인**: UiCore `UiCore_DefaultMetricsRegisterTheDefaultStyles`(툴바 둘·동작 버튼 일곱 항목이 기본값과 같고 동작 버튼은 EditorStyle에만, 같은 이름의 형식 분리, UE 여백 값), `UiCore_OtherMetricsFollowInRegisteredStyles`(넓은 단계에서 툴바 여백·눌림 여백·선택 반경·Slim 단계 밖 값·동작 버튼 내용 여백·글자 없는 단추가 따름), ToolElements `ToolElements_ActionButtonFollowsRegisteredKindStyle`(Positive 항목을 바꾸면 단추·내용 여백이 따름). UiCore 76·UiFramework 510·ToolElements 206·UiWidget 71 통과, 갤러리 스냅샷 21장 byte 동일, self-test 통과(병합으로 엔진 셰이더 형식 집합이 바뀌어 GalleryContent를 다시 쿠킹한 뒤 확인).
- **리뷰 반영(UWS3c3b 커밋에 합침)**:
  - 글자 크기를 다시 맞출 때 라벨의 표시 결과(`GetText()`)를 값 Text로 다시 묶으면 원본 묶음(Loc·대소문자 변환 원문)을 잃는다 — ActionButton이 묶은 원본 Text(`text_`)를 들고 그것으로 다시 묶는다.
  - 쓰지 않게 된 `ActionButtonHorizontalPadding`·`ActionButtonVerticalPadding`을 지웠다(가로는 xxSmall 단계, 세로는 단추 보통 위 여백 — 넓은 단계에서 공개 상수와 실제 값이 달라 오용될 수 있었다).
  - 아이콘 칸 유무는 `Initialize` 때 정해진다(항목에 아이콘이 나중에 생기거나 사라져도 칸은 그대로 — 아이콘 tint·모양은 처음에 아이콘이 있던 단추에서만 따른다. 내장 일곱 항목은 아이콘 유무가 고정이다).
  - 시험 `ToolElements_ActionButtonSimpleKindsAndTextSizeFollowTheme`: 글자 없는 Simple(`textlessButton`·세로 여백), Simple 콤보(`comboContentPadding`·내림 화살표 brush), 글자 크기 재셰이핑(원본 묶음 유지). 가로 맞춤은 Frame에 읽기 접근자가 없어 단언하지 않는다(값은 같은 항목에서 함께 고른다).

#### UWS3c3b(2026-12-08)

- **따르는 대상**(UE FToolBarBuilder·FSlimHorizontalToolBarBuilder — 기본 스타일 집합 FCoreStyle, 이름 "ToolBar"·"SlimToolBar"): `ToolBar::InitArgs::style`·`ToolBarBuilder`의 style은 `Optional`이다. 주면 그 값으로 고정하고(지금 동작), 비우면 종류 항목 `FindStyle<ToolBarStyle>(ToolBarStyleName 또는 SlimToolBarStyleName, Default*)`을 `ApplyStyles`에서 읽는다. 처음 짓는 값은 종류 기본(`DefaultToolBarStyle`·`DefaultSlimToolBarStyle`)이고 첫 측정에서 활성 항목과 다를 때만 다시 짓는다 — 기본 단계에서는 같아 다시 짓지 않는다.
- **다시 짓기**: 블록 요소는 지을 때 스타일 값을 복사해 쓰므로(단추 스타일·내용·칸 여백) 항목이 바뀌면 다시 지어야 한다.
  - 버튼·토글·콤보·구분선 블록: 새 요소를 짓고 `ClippingRow::ReplaceItem(index, item)`으로 같은 자리에서 바꾼다(항목 수·잘림 경계·넘침 버튼은 그대로, 다음 배치가 다시 판정). 바꾸기 전에 그 콤보의 열린 메뉴를 닫는다.
  - 위젯 칸: factory를 다시 부르지 않는다(검색 글자·선택 같은 위젯 상태를 지킨다 — UE도 툴바를 다시 짓지 않는 한 위젯은 그대로다). 칸 여백(`blockPadding`·`indentedBlockPadding` — 지을 때의 noIndent 표지를 툴바가 블록마다 기억), 라벨 여백(`widgetLabelPadding`)·라벨 색·글자 크기를 그 자리에서 고친다.
  - 넘침 버튼(과 앞 구분선 묶음)은 새로 지어 `SetOverflowButton`으로 바꾼다. 열린 넘침 메뉴는 먼저 닫는다. 새 버튼을 짓지 못하면 옛 버튼을 둔다(멤버는 성공한 뒤에만 바꾼다).
  - 블록 하나를 다시 짓지 못하면(메모리 부족) 그 블록은 옛 요소로 남고 나머지는 계속한다 — 첫 오류를 `ApplyStyles`가 경고 로그로 남긴다(조용히 넘기지 않는다).
- **한계**: 다시 지은 블록이 들고 있던 키보드 초점은 떼기 규칙대로 사라진다(테마·밀도 전환은 드물고 사용자가 고르는 동작이다). 같은 값이면 다시 짓지 않는다(`ToolBarStyle` 비교).
- **`ClippingRow::ReplaceItem`**(UiFramework 32.3절 기반에 더함): 범위 밖·null·이미 붙은 항목이면 InvalidArgument이고 아무것도 바꾸지 않는다. 새 항목을 먼저 넣고 옛 항목을 떼므로 넣기가 실패하면 옛 항목이 남는다.
- **확인**: UiFramework `UiFramework_ClippingRowReplacesItemInPlace`(자리·잘림 경계·넘침 버튼 유지, 옛 항목 뗌, 실패 셋은 아무것도 안 바꿈), ToolElements `ToolElements_ToolBarFollowsRegisteredStyle`("ToolBar" 항목을 바꾸면 버튼 칸 좌우·콤보 칸 여백이 새 값, 위젯 칸은 같은 요소·factory 한 번·칸 여백·라벨 여백·글자 크기가 따름, 명시 스타일 툴바와 Slim 툴바는 그대로).
- **리뷰 반영(UWS4a 커밋에 합침)**:
  - 다시 짓기를 `ApplyStyles`(배치 중)에서 하면 메뉴 닫기·블록 떼기가 지금 자식을 순회 중인 조상 Overlay(팝업 층)의 자식 배열을 바꿔 해제된 층을 순회하는 결함이 있었다(ClippingRow의 "배치 중에는 초점·메뉴를 바꾸지 않는다" 규칙 위반). 이제 `ApplyStyles`는 새 값을 `pendingStyle_`에 적고 `StartFrameTimer`로 예약만 한다 — 다음 프레임 시작(타이머는 Prepass 전에 돈다)에 열린 콤보·넘침 메뉴를 닫고 블록을 다시 짓는다. 그 사이 한 프레임은 옛 모양 그대로다(섞이지 않는다). 예약하지 못하면(트리 밖·메모리 부족) 경고 로그.
  - 초점: 메뉴를 닫은 뒤 초점을 읽어, 다시 지은 블록(또는 넘침 칸) 안에 있었으면 같은 자리의 새 요소로 같은 원인과 함께 옮긴다.
  - 넘침 버튼 바꾸기(`ClippingRow::SetOverflowButton`)는 새 버튼을 먼저 넣고 성공한 뒤 옛 버튼을 떼며 초점 대상·여백을 바꾼다 — 넣기가 실패하면 아무것도 바뀌지 않는다(전에는 옛 버튼을 먼저 떼어 넘침 버튼 없이 남을 수 있었다).
  - 부분 실패: 실패한 블록마다 번호와 원인을 경고 로그로 남기고 옛 요소를 둔다. 다시 시도는 하지 않는다(실패 원인은 메모리 부족뿐이고, 다음 스타일 바뀜에 다시 짓는다).
  - 시험 보강: 기본 단계에서 다시 짓지 않음(같은 요소), 열린 콤보 메뉴가 배치 프레임에는 그대로이고 다음 프레임에 닫히며 초점이 새 콤보로 감, 구분선 두께·넘침 펼침 아이콘 크기 반영, `ToolElements_ToolBarRestyleClosesOverflowMenuNextFrame`(넘침 메뉴를 연 채 "SlimToolBar"를 바꿈), `UiFramework_ClippingRowReplacesClippedItemAndOverflowButton`(잘린 칸 바꾸기는 활성 밖·재어짐, 넘침 버튼 바꾸기 순서).
  - ActionButton 원본 Text 유지 시험은 지금 값 Text만 받아 옛 코드와 가려내지 못한다 — Loc 원본을 받는 시점(현지화 LZ2c)에 원본 유지 단언을 더한다.

#### UWS4a(2026-12-08)

- **자리 — 부품 struct 우선**: 색 부품(ColorPicker·ColorArea 파생(휠·스펙트럼·사각형)·ColorSlider·팔레트·테마 막대)은 이미 활성 "ColorPicker"(`ColorPickerStyle` — CoreStyle)를 `ApplyStyles`에서 받는다. 배치 여백도 같은 struct 칸으로 둔다(새 키 없음). 이름 상수 `ColorPickerStyleName`을 두고 부품마다 있던 "ColorPicker" 리터럴·키 상수를 지웠다.
- **칸**(UE SColorPicker.cpp — 괄호는 기본 단계 값): `padding`(1489행 16 — xLarge), `rowGap`(321·428·449행 행 사이, 360행 2행 두 열 사이 16 — xLarge), `columnGap`(177·185·214행 20 — 단계 밖), `previewGap`(862행 2 — xxSmall), `itemGap`(오른쪽 열 세로 간격 227·244·295행 8 — medium. 확인과 취소 사이(UE `StandardDialog.SlotPadding` (8, 0, 0, 0) — StarshipCoreStyle.cpp 842행)와 sRGB 체크와 글자 사이(UE는 체크 상자 내용 여백 2 — Rocks는 8로 둔다)도 이 칸이다), `toolButtonGap`(280행 10 — 단계 밖), `sliderGap`(338–388행 8 — medium), `inlineGap`(539–555행 8 — medium), `themePadding`(432행 8 — medium), `sliderLabelGap`(SColorSlider 레이블·막대·숫자 칸 사이 8 — medium), `previewRadius`·`sliderBarRadius`(4 — radius.control). 단계 밖 값은 UiCore 상수 `ColorPickerColumnGap`·`ColorPickerToolButtonGap`이다(ToolElements에서 옮김).
- **사각형 모드 막대 간격**은 `columnGap`이다(Rocks 추가 부품 — 휠 모드 세로 막대 간격과 같은 뜻). `ColorSquareBarGap`을 지웠다.
- **다시 적용**: ColorPicker·ColorArea·ColorSlider는 항목이 바뀌면 배치까지 무효화한다(전에는 그리기만). ColorPicker는 새·이전 견본 반경을 다시 넣는다(실패하면 경고 로그).
- **지운 공개 상수**: `ColorPickerPadding`·`RowGap`·`PreviewGap`·`ItemGap`·`SliderGap`·`InlineGap`·`ThemePadding`, `ColorSliderGap`·`ColorSliderBarRadius`, `ColorSquareBarGap`(하위호환 없음 — 시험은 `DefaultColorPickerStyle()` 값을 읽는다).
- **한계**: 색 영역 304×200은 고정이고 간격만 테마 값이다 — 휠·사각형 모드 내용 폭은 256 + 열 간격 둘이라 열 간격이 24를 넘으면 영역 밖으로 나간다(UE는 영역 칸이 AutoWidth). 지금 열 간격은 단계 밖 고정 20이라 문제가 없다.
- **남긴 것과 이유**: 크기 값(색 영역 304×200·견본 106×32·도구 버튼 48×28·체크 상자 16·HDR 글자 높이 14·16진 모드 폭 82·상자 폭 109·확인 버튼 80×24·막대 207×20·28×200·레이블 폭 8·숫자 칸 60·선택자 두께 3·사각형 200·막대 폭 28 — 모양 값), 색 영역 키 조작 배율(알고리즘 값).
- **확인**: UiCore 기본·넓은 단계 단언(`UiCore_DefaultMetricsRegisterTheDefaultStyles`·`UiCore_OtherMetricsFollowInRegisteredStyles`), ToolElements `ToolElements_ColorPickerLayoutFollowsTheme`(바탕 여백·행·열 간격을 늘리면 원하는 크기·색 영역 자리가 따르고, 막대 레이블 간격·사각형 막대 간격도 따름).
- **UWS4a 리뷰 반영(UWS4b1 커밋에 합침)**:
  - 2행 두 열은 막대 폭 207 고정 + `rowGap`으로 세어 내용 폭(304 + `columnGap` + 106)과 단계에 따라 어긋났다(기본 단계에서만 둘 다 430). 이제 열 폭 = (내용 폭 − `rowGap`) / 2이고(UE SColorPicker.cpp 326·359–360행 Fill 칸) 오른쪽 열 끝이 견본 열·취소 버튼 끝과 같다. 막대는 폭에 따라 줄고 는다.
  - 16진 상자는 열 오른쪽 끝에 붙는다(UE 392–420행 — 모드 콤보는 왼쪽, 상자는 `HAlign_Right`, 둘 사이 고정 간격 없음). 전에는 모드 82 + 8 + 상자 109 = 199로 열 끝보다 8 짧았다 — 기본 단계 화면에서 16진 상자가 오른쪽으로 8 옮겨 간다(갤러리 스냅샷 21장에는 고급 선택기 2행이 없어 byte 동일하다 — 선택기 팝업을 열 때만 보인다).
  - 툴바·ClippingRow는 다른 앱으로 옮겨지면(`OnUiHostServicesChanged`) 옛 앱에 건 예약을 버린다 — 옛 앱 타이머는 다시 돌지 않아 예약이 고착되던 결함. 툴바는 예약하지 못한 바뀜을 배치 뒤에 다시 예약한다.
  - 시험: 2행 막대 사이·오른쪽 열 끝·열 폭·16진 상자 끝 단언, `UiFramework_ClippingRowKeepsOverflowButtonWhenInsertFails`.

#### UWS4b1(2026-12-08)

- **자리**: 격자·콤보도 색 부품 struct `ColorPickerStyle`의 칸이다(격자는 이미 이 항목을 받는다. 콤보는 `ApplyStyles`에서 콤보 스타일과 함께 읽는다 — 새 키 없음).
- **칸**(Rocks 추가 부품 — 25.9·25.11절, 괄호는 기본 단계 값): `palettePadding`(격자 바깥 8 — medium), `paletteSwatchGap`(견본 사이 4 — small, 칸 간격 = 견본 20 + 사이, 올림·강조 테두리는 사이의 반만큼 견본 밖으로), `paletteHeaderGap`(머리글 아래·"More..." 줄 왼쪽 4 — small), `paletteSectionGap`(묶음 사이 6 — 단계 밖), `paletteComboGap`(콤보 버튼 안 견본·이름·화살표 사이 6 — 단계 밖), `paletteSwatchRadius`(격자·콤보 견본 반경 2 — radius.small). 단계 밖 값은 UiCore 상수 `ColorPaletteSectionGap`·`ColorPaletteComboGap`이다.
- **다시 적용**: 격자는 항목이 바뀌면 견본 반경을 다시 넣고(실패하면 경고) 칸 배치(`LayoutCells`)를 다시 한다. 콤보는 줄 간격이 다를 때만 다시 넣고 견본 반경을 넣는다(실패하면 경고).
- **지운 공개 상수**: `PalettePitch`·`PalettePadding`·`PaletteHeaderGap`·`PaletteSectionGap`·`PaletteSwatchRadius`, `ColorPaletteComboSwatchRadius`·`ColorPaletteComboGap`(ToolElements — 같은 이름의 단계 밖 값은 UiCore로).
- **남긴 것과 이유**: 열 수 8·견본 20·콤보 견본 16×16·화살표 16(모양 값), 글자 찾기 1초(시간 값).
- **확인**: UiCore 기본·넓은 단계 단언, ToolElements `ToolElements_ColorPaletteLayoutFollowsTheme`(격자 여백·견본 사이·머리글 아래를 늘리면 칸 자리·폭이 따르고, 콤보 칸 사이를 늘리면 버튼 폭이 사이 둘만큼 넓어짐), 기존 격자 배치 시험은 `DefaultColorPickerStyle()` 값을 읽는다.
- **확인(UWS4b1과 UWS4a 리뷰 반영 함께)**: UiCore 76·UiFramework 515·ToolElements 211·UiWidget 71 통과, 갤러리 스냅샷 21장 byte 동일, self-test 통과.
- **리뷰 반영(UWS4b2 커밋에 합침)**:
  - ClippingRow는 같은 앱 안에서 다시 붙거나 루트가 팝업 층으로 감싸여도 호스트 알림을 받는다. 그때 버린 정리 예약은 표지(`cleanupLost_`)로 남기고 배치를 무효화해, 다음 배치가 바뀜 판정과 상관없이 다시 예약한다(새로 잘린 항목의 정리 콜백이 사라지던 결함).
  - 콤보 줄 간격은 비교 없이 `SetSpacing`에 맡기고(같으면 아무것도 하지 않는다) 실패하면 경고한다.
  - 한계: 2행 16진 줄은 열 폭이 모드 버튼 82 + 16진 상자 109 = 191보다 좁으면 겹친다(기본·넓은 단계에서는 생기지 않는다 — columnGap을 크게 줄이거나 rowGap을 크게 늘린 테마만).
  - 시험: 둘째 묶음 첫 칸이 여백·머리글 아래·첫 묶음 줄 사이·묶음 사이가 늘어난 만큼 내려가는지 단언(`ColorPaletteGrid::SectionFirst`), 같은 앱에 다시 붙은 줄이 다음 프레임에 정리 콜백을 받는지(`UiFramework_ClippingRowKeepsCleanupAcrossReattach`).

#### UWS4b2(2026-12-08)

- **자리**: 테마 막대·색 선택기 버튼·스포이드·색 끌기 장식도 색 부품 struct `ColorPickerStyle`의 칸이다(새 키 없음 — 막대는 이미 이 항목을 받는다).
- **칸**(괄호는 기본 단계 값과 출처):
  - 테마 막대(UE SThemeColorBlocksBar·SThemeColorBlock — 25.7절): `themeSwatchGap`(칸 사이 2 — xxSmall, 칸 간격 = 칸 24 + 사이), `themeSwatchRadius`(견본 반경 4 — radius.control, 끌기 장식 견본도), `themeAddButtonPadding`("+" 안 여백 4 — small), `themeComboPadding`(콤보 안 여백 (6, 4, 4, 4) — 왼쪽 6은 단계 밖 `ColorThemeComboLeadingPadding`, 나머지 small), `themeToolTipPadding`(툴팁 칸 2 — xxSmall), `themeToolTipLinePadding`(툴팁 수치 줄 3 — xSmall).
  - 색 선택기 버튼(UE ColorStructCustomization — 25.6절): `pickerButtonPadding`(테두리 안 여백 2 — xxSmall), `pickerButtonRadius`(바깥 반경 4 — radius.control). 견본 반경은 동심으로 `max(0, 반경 − 여백)`이다(기본 2).
  - 스포이드(UE SEyeDropperButton — 25.8절): `eyeDropperPadding`(가로 2 — xxSmall, 세로 2.5 — 단계 밖 `EyeDropperVerticalPadding`).
- **다시 적용**:
  - 테마 막대는 항목이 바뀌면 견본 반경(실패하면 경고)·콤보와 "+" 여백을 다시 넣고 배치를 무효화한다. 칸 간격은 `Pitch()`(공개 — 시험·갤러리)로 읽는다. 툴팁은 열 때 지금 값을 쓴다.
  - 색 선택기 버튼은 `ApplyStyles`에서 테두리 단추 스타일과 견본 반경을 다시 짓는다(실패하면 경고). 스포이드는 내용 여백을 다시 넣는다(실패하면 경고).
  - 색 끌기 연산은 앱 밖 장식 창에 그려 활성 집합을 찾을 수 없으므로 원천이 `Args::style`로 넘긴다(null이면 `DefaultColorPickerStyle()` — 문서화한 기본값). 막대는 자기 `style_`을 넘긴다. 연산은 바탕 brush와 반경만 복사한다.
- **지운 공개 상수**: `ThemeBarPitch`, `ColorPickerButtonPadding`·`ColorPickerButtonBorderRadius`, `EyeDropperPadding`(ToolElements). 갤러리 끌기 쪽은 막대 칸·사이로 폭을 계산하고, self-test는 버튼의 지금 스타일 여백을 읽는다.
- **남긴 것과 이유**: 테마 칸 24·견본 테두리 1·열 16·콤보 두 칸·아이콘 16·툴팁 견본 110(모양 값), 선택기 버튼 견본 70×20·테두리 1, 스포이드 아이콘 20·켜짐 색, 끌기 견본 22·테두리 1·흐림 0.4(모양 값).
- **확인**: UiCore 기본·넓은 단계 단언, ToolElements `ToolElements_ColorThemeBarAndButtonsFollowTheme`(칸 사이·견본 반경·"+"·콤보 여백을 늘리면 견본 자리·원하는 폭·여백이 따르고, 선택기 버튼 여백·반경과 동심 견본 반경, 스포이드 여백, 넘긴 스타일의 끌기 장식 반경이 따름), 기존 막대 배치 시험은 `Pitch()`를 읽는다.
- **리뷰 반영(UWS4c 커밋에 합침)**:
  - ColorPickerButton의 버튼 모양(테두리·여백)은 이 부품이 정한다. 물려받은 `SetStyle`·`SetThemeStyle`로 준 값은 다음 스타일 변경 때 덮인다(헤더에 기록 — 밖에서 부르는 곳 없음).
  - 한계: 갤러리 끌기 쪽 테마 막대 상자는 기본 테마 칸 사이로 잰 고정 크기(16칸 한 줄 폭 × 칸 두 개 높이)다. 넓은 단계에서는 막대 원하는 폭(429)이 상자(414)보다 넓어 눌린다(견본 페이지 값 — 부품은 맞다).
  - 시험: 테마 견본 툴팁 칸·수치 줄 여백이 테마 값인지, 막대에서 시작한 끌기의 장식 견본 반경이 테마 값인지(`OnDragDetected`가 `&style_`을 넘기는 경로) 단언.
  - 정리: `Uniform` 도우미를 글자 상수 묶음 뒤로 옮김.

#### UWS4c(2026-12-08)

- **자리**: 새 부품 struct `ChartStyle`(UiCore `Styles/ChartStyle.h`, 등록 이름 `ChartStyleName` "Chart" — Rocks 이름, UE Insights 차트는 각 위젯 안 상수)이다. 차트 셋(XYChart·판독 오버레이·범례 항목)과 FlameChart가 `ApplyStyles`에서 읽는다.
- **칸**(괄호는 기본 단계 값과 출처 — 30.4·30.5절):
  - `plotMargin`(그림 영역 바깥 칸 왼쪽 52·위 20·오른쪽 0·아래 22 — 왼쪽 y 축 글자 칸·위 범례 줄·아래 x 축 글자 칸, 글자 칸 크기라 단계 밖 `ChartPlotMargin`).
  - `axisLabelGap`(축 글자와 그림 영역 사이 4 — small, x 축은 그 반).
  - `legendSpacing`(범례 항목 사이 10 — 단계 밖 `ChartLegendSpacing`), `legendSwatchGap`(범례 선 견본과 글자 사이 4 — small).
  - `readoutPadding`(판독 판 안 여백 가로 6·세로 4 — 가로는 단계 밖 `ChartReadoutPaddingX`, 세로 small), `readoutGap`(판독 판과 커서·그림 영역 위 사이 8 — medium).
  - `flameTextIndent`(불꽃 상자·제목·트랙 이름 글자 왼쪽 들여쓰기 2 — xxSmall).
- **다시 적용**: XYChart·FlameChart는 항목이 바뀌면 보기를 다시 계산(`viewDirty_` — 축 크기·눈금·자른 글자)하고 배치·그리기를 무효화한다. 판독 오버레이·범례 항목은 값을 들고 배치를 무효화한다.
- **지운 공개 상수**: `XYChartLeftMargin`·`XYChartBottomMargin`·`XYChartTopMargin`(ToolElements). 비공개 `AxisLabelGap`·`LegendSpacing`·`LegendGap`·`ReadoutPadding`·`ReadoutGap`·`TextIndent`도 지운다.
- **남긴 것과 이유**: 눈금 간격·자릿수(눈금 알고리즘), 차트 기본 크기, 범례 견본 12×3·점선 조각, 커서 두께 1, 불꽃 행 높이·사이·눈금자 높이·트랙 머리 높이(모양 값), 자동 범위 여유·확대 배율·당김(비율 값).
- **확인**: UiCore 기본·넓은 단계 단언과 등록 확인, ToolElements `ToolElements_ChartLayoutFollowsTheme`·`ToolElements_FlameChartTextIndentFollowsTheme`(바깥 칸을 늘리면 그림 영역이 따르고, 범례 항목 사이·견본 사이, 판독 판 여백·거리, 불꽃 제목 들여쓰기가 테마 값을 따름 — `ToolElements_FlameChartTextIndentFollowsTheme`).
- **확인(UWS4c와 UWS4b2 리뷰 반영 함께)**: UiCore 76·UiFramework 517·ToolElements 214·UiWidget 71 통과, 갤러리 스냅샷 20장(Strata ST8a6가 Content Browser 견본을 지운 뒤 다시 잡은 기준) byte 동일, self-test 통과.
- **리뷰 반영(UWS5 커밋에 합침)**:
  - XYChart는 바깥 칸(`plotMargin`)이 바뀔 때만 보기를 다시 계산하고(축 크기·눈금·글자), 다른 칸만 바뀌면 배치·그리기만 무효화한다(축 글자 간격·범례는 Arrange에서 읽는다).
  - 시험이 다시 계산을 가려낸다: XYChart x 축 크기가 새 그림 영역 폭과 같은지, y 축 글자 오른쪽 끝이 그림 영역 왼쪽 − `axisLabelGap`인지(`XYChart::YTickLabel` — 시험·진단), 불꽃 첫 상자 글자 x가 상자 왼쪽 + 새 들여쓰기인지(`FlameChart::DrawnTextX` — 진단).
  - UE 근거 주석(EventX1 + 2·EventW − 2)을 `ChartStyle::flameTextIndent`로 옮김.

#### UWS5(2026-12-08)

- **프리셋**: UiCore `StyleDensity`(Compact·Default·Comfortable)와 `DensityStyleMetrics(density)`(constexpr — 42.6 표 값). 세 프리셋 모두 `IsValid`다.
- **전환**: UiCore `RebuildStandardStyles(allocator, registry, metrics)`가 표준 등록부의 CoreStyle·EditorStyle을 metrics 단계로 새로 만들어 같은 이름으로 바꾼다(GameWidgetStyle은 그대로 — 게임 데이터). 두 집합을 다 만든 뒤에 바꾸므로 만들기 실패는 아무것도 바꾸지 않는다. 등록부 revision이 올라 붙은 모든 Application이 다음 Prepass에 다시 적용한다(부품 `ApplyStyles` — UWS1–UWS4). 앱이 집합에 직접 더한 항목은 새 집합에 없다(다시 더해야 한다 — 문서화).
  - 오류: metrics가 `IsValid`가 아니면 InvalidArgument, 할당 실패는 그 오류.
- **등록부 얻기**: `Application::GetStyleRegistry()`(UiFramework — 없으면 null).
- **갤러리**:
  - 주 메뉴 View > Density 절에 Compact·Default·Comfortable 라디오. 고르면 `ApplyGalleryDensity(context, app, density)`가 창 앱의 등록부를 다시 만들고 `GalleryContext::density`에 남긴다(라디오 표시). 등록부가 없으면 NotReady를 경고로 남긴다.
  - 갤러리 글자 단추(`MakeTextButton(context, label, styleName, fallback)` — 기본 "Button"·`DefaultButtonStyle`)는 값 스타일 대신 `Button::SetThemeStyle`로 이름을 따른다. 값으로 넘기면 명시 스타일이라 밀도·테마를 바꿔도 다시 찾지 않았다(구현 중 self-test가 찾음). 호출처 59곳을 이름(Primary·Simple은 `PrimaryButtonStyleName`·`SimpleButtonStyleName`)으로 바꿈.
  - View 메뉴 채우기 lambda는 붙잡는 값이 Delegate 내부 한도를 넘어 `MenuFill::TryCreateLambda`(갤러리 allocator)로 만든다.
  - `--density=compact|default|comfortable`(UiDemo): `--snapshot` 탭 캡처를 그 밀도 등록부로 찍는다(같은 파일 이름 — 기본 밀도와 번갈아 찍지 않는다). 알림·대화상자 캡처는 기본이다. 알 수 없는 값은 시작 인자 오류.
- **self-test**(296 `DensityFailed`): 표준 등록부를 붙이고(기본) Widgets 표 첫 행 내용의 원하는 크기를 잰 뒤, Comfortable → 모든 최상위 탭을 열어 그리기 성공·첫 행이 넓어짐, Compact → 좁아짐, Default → 처음과 같음을 본다. 끝에 등록부를 떼어 뒤 단계가 이전과 같은 조건에서 돈다.
- **확인**: UiCore 프리셋·다시 만들기 시험(값·revision·GameWidgetStyle 유지·잘못된 단계는 아무것도 바꾸지 않음), 갤러리 self-test, 스냅샷(기본 밀도 byte 동일), `--density=comfortable`·`compact` 캡처를 직접 봄. 사람 확인(세 밀도의 느낌)은 마지막에 모아 묻는다.
  - 결과(2026-12-08): UiCore 77·UiFramework 518·ToolElements 214·UiWidget 71 통과, self-test 0, 스냅샷 20장 byte 동일, Compact·Comfortable Widgets·Editor Parts 캡처에서 탭·단추 여백이 단계대로 좁아지고 넓어짐(깨짐 없음), 알 수 없는 `--density=` 값은 종료 코드 2.
- **리뷰 반영(UWS5 리뷰, 다음 커밋에 합침)**:
  - 값 스타일로 남은 갤러리 부품도 이름을 따른다: 메뉴 단추(`GalleryMenu`)·Outliner 설정 단추는 `SetThemeStyle(SimpleButtonStyleName, SimpleButtonStyle)`, 체크 상자 형식 행(토글·Alt·투명·라디오)은 `MakeStyledCheckBox(context, styleName, fallback, ...)` → `SetThemeCheckBoxStyle`, Simple 콤보는 새 `ComboBox::SetThemeComboStyle(SimpleComboBoxStyleName, DefaultSimpleComboBoxStyle)`.
  - `ComboBox::SetThemeComboStyle(name, ComboBoxStyleSource)`(UiFramework): Button·CheckBox와 같은 규칙(이름 복사·실패하면 아무것도 바꾸지 않음·테마가 바뀌면 다시 찾음·그릴 수 없는 항목이면 Warning과 옛 스타일·`SetComboStyle`이 이름을 지움).
  - 스타일 이름 상수(UiCore `CoreStyles.h`): `ToggleButtonCheckBoxStyleName`·`ToggleButtonCheckBoxAltStyleName`·`RadioButtonStyleName`·`ComboBoxStyleName`·`SimpleComboBoxStyleName` — 등록·ComboBox 키 리터럴을 바꿈.
  - `RebuildStandardStyles`는 등록부에 CoreStyle·EditorStyle 이름이 다 있어야 한다(없으면 NotFound, 아무것도 바꾸지 않음) — 새 이름을 더하는 `Register`가 둘째에서 실패해 반만 바뀌는 일을 막는다.
  - self-test 296은 Widgets 표 세 행(Primary Button·Toggle Button·Combo Box — Simple 콤보는 단추 여백이 xxSmall이라 세 프리셋에서 폭이 같아 재지 않는다)을 재고, 끝에 앞 등록부·밀도를 되돌린다(null로 고정하지 않음).
  - `--density=`는 대화형 창에도 적용(`ApplyGalleryDensity` — 실패는 종료 코드 9), 스냅샷은 `GalleryContext::density`도 그 값, self-test는 무시하고 Warning.
  - 불꽃 시험은 자른 글자 수도 단언한다(`FlameChart::DrawnTextClusterCount` — 진단): 기본 들여쓰기 2면 "Si", 4면 "S".
  - 남긴 것: 앱이 표준 집합에 직접 더한 항목은 다시 만들 때 사라진다(지금 저장소에 그런 비시험 코드 없음 — 생기면 "다시 만든 뒤 알림"을 더한다).

#### PS2(2026-12-17 — 52.4절)

- **키**: float "VectorInputBox.AxisBarTextGap"(CoreStyle, float 표 57번, `VectorInputAxisBarTextGapValue` 5 — 단계 밖 값). UE는 3이고(`SVectorInputBox` LabelPadding 3 + NarrowDecorator 2, `SSpinBox` Inset 1 + TextPadding 7) 사용자 확인으로 넓혔다(47.6절 목록).
- **공식**: `colorAxisLabels` 성분 칸 글자 왼쪽 시작 = "VectorInputBox.LabelPadding".x + 막대 폭(`NumericNarrowColorLabelWidth` 2) + 간격. 음수·비유한 간격은 테마 값 오류라 0으로 쓰고(글자가 막대 위로 겹치지 않게), 잘못된 값마다 Warning을 한 번 남긴다(테마 적용마다 상자 수만큼 쌓이지 않게).
- **부품이 읽는 법**: VectorInputBox가 레이블을 붙일 때 `FindMetric`, `ApplyStyles`에서 `host.Metric`으로 읽어 성분 칸마다 `NumericEntryBox::SetFieldLeadingInset`(새)을 넣는다. 칸은 스핀 `SpinBox::SetLeadingInset`(새 — 글자 칸 왼쪽 = max(contentPadding.x + textPadding.x, inset))과 글자 상자 `EditableTextBox::SetLeadingInset`(새 — 편집기 왼쪽 여백 = max(style.padding.x, inset))에 넘긴다. 셋 다 음수·비유한이면 InvalidArgument, 칸은 Initialize 전이면 NotReady다.
- **함께 맞춰지는 곳**: Inspector Vector·Rotator·Scale·Quat 값 편집기, `TransformInputBox`(모두 VectorInputBox를 쓴다). GraphView 핀 값 칸의 직접 값(`pinValueAxisTextPadding`)은 Strata가 이 공식으로 바꾼다(52.6절).

### 42.8 기본 버튼 모양(2027-01-03 사용자 결정)

UE 기본 버튼은 낮아서 답답하다. Assistant 카드의 버튼(Allow in this project)을 에디터의 기본 버튼 모양으로 쓴다. 바꾸는 것은 크기와 모양뿐이고 색은 UE 값 그대로다.

| 값 | UE | Rocks |
|---|---|---|
| 높이 | 17(글 14 + 1.5×2)이고 `SButton`의 기본 내용 여백(4, 2)을 더하면 21 | **24**(글 14 + 5×2, 아이콘이 있으면 16 + 4×2) |
| 가로 여백 | 12 | 12(large 단계) |
| 모서리 반경 | 4 | **6**(`radius.control` × `ButtonCornerScale` 1.5) |
| 외곽선 | 1(Input, 비활성은 Recessed) | **없음** |
| 눌림 | 내용이 1 내려감 | 같음 |

1. **바뀌는 것**: "Button"·"PrimaryButton"과 동작 버튼의 Default·Primary·Positive·Negative. 글만 있는 단추, 아이콘이 있는 단추(+ Add), 메뉴를 여는 단추의 높이가 모두 24다. 동작 버튼은 내용이 늘 16이라 단추 여백이 `IconButtonPadding`(12, 4)이고 내용 여백은 0이다.
2. **바뀌지 않는 것**: 단순 버튼(아이콘 단추), 툴바 단추, 콤보 상자, 탭, 체크 상자, 게임 위젯의 기본 버튼(`GameButtonPadding` 12, 1.5 — UE UMG 값).
3. **색의 쓰임**: 파랑(Primary)은 대화 상자의 확인처럼 그 화면의 주 동작에만 쓴다. 나머지는 회색(Secondary)이다.
4. Assistant의 카드 버튼은 `ButtonCornerRadius`·`ButtonPadding`을 읽는다. 기본 버튼을 바꾸면 함께 바뀐다.
5. 시험: `UiCore_DefaultButtonStyleIsBorderlessWithUeColors`, `UiFramework_ActionButtonStylesShareTheBasicButtonShape`, `UiFramework_ButtonPaddingFollowsPressedState`.

### 42.9 기본 부품을 UE 값과 동작에 맞춤(2027-01-03)

UE 5.8.4 소스와 대조해 다른 것만 고쳤다.

1. **검색 상자**: 네 상태 모두 알약이다. 외곽선은 보통 Secondary, 올림 Hover, 편집 중 Primary, 읽기 전용 InputOutline(바탕 Header)이다.
2. **휠**: 스크롤 영역·목록·타일·메뉴의 한 칸이 모두 `WheelScrollStep` 32다(UE `GlobalScrollAmount`). 행 높이의 세 배를 쓰지 않는다.
3. **조상 강조**: `TreeView::SetHighlightsSelectionAncestors(true)`면 고른 항목의 조상 행을 `TableRowStyle::highlighted`(SelectParent)로 칠한다. 접혀 숨은 선택의 조상은 `TableRowSource::AppendSelectionAncestors`가 준다. 아웃라이너, 폴더 트리, 즐겨찾기, 경로 고르기, 컴포넌트 트리, 스켈레톤 트리, 그래프 동작 메뉴에서 켠다.
4. **목록 조작**: 빈자리를 왼쪽 단추로 누르면 선택을 푼다(Ctrl·Shift 제외, `SetClearsSelectionOnEmptyPress`로 끔 — 폴더 트리, 즐겨찾기, 경로 고르기, 설정 절). PageUp·PageDown은 보이는 줄 수만큼 옮긴다. 누르기 콜백이 없는 트리는 행을 두 번 누르면 펼침을 뒤집는다.
5. **콤보 펼침**: 강조 행은 채우지 않고 `selectorFocused` 외곽선만 두른다. 채움은 올린 행뿐이다. UE와 달리 마우스로 열어도 지금 고른 행의 외곽선을 보인다(어느 것이 골라져 있는지 알 수 있게).
6. **열 머리**: 정렬 화살표는 그 머리를 눌러 정렬한 뒤에만 보이고, 정렬하지 않는 열은 올려도 바탕이 그대로다.
7. **스크롤 막대**: 독립 `ScrollBar`도 올리거나 끌지 않으면 손잡이 불투명도가 0.75다. 손잡이 길이는 `최소 + 비율 × (트랙 − 최소)`다.
8. **체크 상자**: 값이 섞인 상태를 누르면 꺼진다. 글자와 상자 사이는 스타일 여백뿐이다.
9. UE 목록의 기본 바탕은 없음(NoResource)이라 목록 공통 바탕은 두지 않는다. 아웃라이너만 UE처럼 Recessed 바탕으로 감싼다.
10. 시험: `UiFramework_TreeViewHighlightsTheAncestorsOfTheSelection`, `UiFramework_TreeViewDoubleClickTogglesAndEmptyPressClears`, `UiFramework_ListPageKeysMoveByTheShownRows`.

### 42.10 메뉴 모양을 UE 값에 맞춤(2027-01-03)

UE 5.8.4 `SMenuEntryBlock`·`SWidgetBlock`·`SHeadingBlock`·`StarshipCoreStyle`의 메뉴 값과 같다.

1. **모서리**: 메뉴 바탕, 올린 행, 메뉴 막대 단추의 강조가 모두 각지다(반경 0). 안쪽 여백은 위아래 8, 좌우 0이고 최대 높이는 1000이다. 외곽선은 내용 위에 겹쳐 그려 자리를 차지하지 않는다.
2. **체크 표시**: `MenuCheckKind::Check`(UE ToggleButton)는 18×18 상자를 늘 보이고 켜지면 흰 체크를 넣는다. `Mark`(UE Check)는 상자 없이 켜졌을 때만 체크를 보인다. `Radio`는 그대로다. 보기 옵션, 패널 목록, 플레이 방식이 `Mark`를 쓴다.
3. **글자 시작**: 체크 칸이 있는 항목이 하나라도 있으면 그 폭을 메뉴의 모든 항목이 함께 쓴다. 이름은 아이콘이 없으면 26, 있으면 50에 체크 칸 폭을 더한 곳에서 시작한다.
4. **묶음**: `BeginSection`은 구분선을 넣지 않는다. 제목이 있으면 글 뒤 14 간격으로 1px 선을 긋는다. 선이 필요한 곳은 `AddSeparator`를 부르고, 제목 바로 뒤에 부르면 제목 아래에 긋는다.
5. **단축키**: 흐린 전경색이고 키 조합은 대문자로 보인다. 값(`KeybindingText`)은 바뀌지 않는다.
6. **하위 메뉴**는 여는 행의 위쪽에 맞춘다. 이름 있는 위젯 칸은 왼쪽 32, 오른쪽 8을 들여쓴다.
7. Assistant 창의 메뉴는 그 창의 모양(`AssistantStyle`)을 지킨다.
8. 주 메뉴: File 끝은 "Exit" 제목과 선 아래의 Exit이고 단축키를 보이지 않는다. 최근 프로젝트가 없으면 Recent Projects를 넣지 않는다. Edit의 Edit 묶음은 Cut, Copy, Paste, Duplicate, Delete 차례다. Help의 About은 Application 묶음에 둔다. 플레이 옵션의 안내 글은 방식 바로 아래다.
9. 42.9절 8의 예외: 속성 표의 편집 조건은 섞였을 때 누르면 모두 켠다(35.12절).
10. 시험: `ToolElements_MenuBuilderLaysOutEntriesSeparatorsAndSections`, `LevelEditMenu_RunsLevelCommands`.

### 42.11 창 둘레 부품을 UE 값에 맞춤(2027-01-03)

1. **서랍**: 크기 조절 띠(5)는 몸체 바로 바깥에 있고 올리거나 끄는 동안 강조한다. 몸체 안 여백은 없다. 외곽선은 Hover 색 1px이고 내용 위에 그린다(옆 서랍은 둥근 쪽만 둥글다).
2. **알림**: 아이콘 칸은 32다. 대기 고리가 있을 때만 40이고 왼쪽으로 6 나가며, 글은 그만큼 당겨진다.
3. **사용자 대화상자**: 바탕 여백은 4다(`CustomDialog.RootPadding`). 메시지 대화상자의 16은 그대로다.
4. **메이저 탭**: 레벨 탭의 아이콘은 레벨 에셋의 색(255, 156, 0)이고, 뒤에 있으면 70%로 흐려진다(`DockManager::SetTabIconColor`).
5. **정보 창**: 버전과 플랫폼 글도 이름과 같은 ForegroundHover다.
6. 시험: `ToolElements_DrawerResizeClampsToMinimumAndMaximum`, `ToolElements_DockTabIconShowsInHeaderAndSidebar`.
