## 46. Widget 편집 메타 이관(CU1f-UI)

- 상태: 개정 2(2026-12-11 — 교차검증 반영: 적용 순서 기반 먼저, 기본값은 UE 생성자 값과 예외 표, 터치 방식 enum 따로, 방향·공간 bool도 enum, 가로·세로 정렬 enum 둘, 바이너리·쿠킹 재생성). 개정 1(2026-12-11 — 설계)
- 관련: [편집 메타](../EditorMetadata/README.ko.md) 4.5절 이관(CU1f), [5장 이관 기록](../EditorMetadata/05-Migration/README.ko.md), 7.3절 (a) 노출·편집 위치, 21.5a절 Widget 층 형식.

UiWidget·UiScreens·UiWorld의 `ROCKS_PROPERTY`에 편집 지정자를 붙인다. 이 세 모듈은 UI 세션 몫이다(2026-12-07 CU1f 분담). 근거 표(필드마다 UE 5.8 `UPROPERTY` 파일·행)는 EditorMetadata 5.34절부터 적는다. 필드 주석에는 근거를 적지 않는다(4.5절 원칙).

### 46.1 범위

| 모듈 | 필드 수 | UE 대응 |
|---|---|---|
| UiWidget | 412 | UMG `Runtime/UMG/Public/Components`·`Blueprint/UserWidget.h`, `Runtime/AdvancedWidgets`(RadialSlider), CommonUI 플러그인(Carousel·HardwareVisibility) |
| UiScreens | 16 | CommonUI `UCommonActivatableWidget`·`UCommonTabListWidgetBase` |
| UiWorld | 5 | UMG `UWidgetComponent` |

에디터 전용 Slate 부품(`SNumericEntryBox`·`SVectorInputBox`)에 대응하는 Widget은 UE에 `UPROPERTY`가 없다. 이런 필드는 "Rocks 고유"로 두고, 가장 가까운 UMG 필드 규칙(SpinBox)을 따른다(5.1절).

### 46.2 Widget 층 enum

지금 UiWidget은 Element 층 enum 값을 `uint8` 필드에 담는다(`visibility_`, slot 정렬, 스크롤 막대 정책 등 38개). 방향·공간은 bool이다(5개 — UE는 `EOrientation`·`EWidgetSpace`). 이대로 노출하면 Inspector가 숫자 칸을 보인다. UE는 같은 자리에 UMG enum(`ESlateVisibility`·`EHorizontalAlignment` 등)을 둔다. 그래서 21.5a절 형식 규칙(Element 층 형식에 대응하는 Widget 층 리플렉션 형식 — `WidgetCheckState`가 예)대로 반영 enum을 만들어 필드 형식을 바꾼다.

1. **새 enum**
   - 이름은 `Widget` + Element 층 이름이다. 값 번호는 Element 층과 같다.
   - 짝마다 `static_assert`로 값과 개수(`Count`가 있으면)를 묶는다. 변환 함수는 `ToWidget…`·`ToElement` 두 방향이다(`WidgetCheckState.h` 형식).
   - 파일은 쓰는 범주 폴더에 둔다(UiWidget 한 클래스 한 파일 규칙). 각각 `ids add --type`으로 등록한다.

   | Rocks 필드 | 새 enum | Element 층 | UE |
   |---|---|---|---|
   | `Widget.visibility`, `HardwareVisibilityWidget.hiddenMode` | `WidgetVisibility` | `Visibility` | `ESlateVisibility` |
   | `Widget.clipToBounds` | `WidgetClipping`(`Inherit`·`ClipToBounds`) | `Element::SetClipToBounds(bool)` | `EWidgetClipping` |
   | `Widget.cursorOverride` | 토글 `overrideCursor`와 `WidgetMouseCursor` 필드 `cursor`로 나눈다 | `input::MouseCursor` | `bOverride_Cursor`·`EMouseCursor` |
   | `Widget.accessibleBehavior`, `accessibleSummaryBehavior` | `WidgetAccessibleBehavior` | `AccessibleBehavior` | `ESlateAccessibleBehavior` |
   | `WidgetNavigationRule.rule` | `WidgetNavigationRuleKind` | `NavigationRule` | `EUINavigationRule` |
   | `ButtonWidget.clickMethod` | `WidgetButtonClickMethod` | `ButtonClickMethod` | `EButtonClickMethod` |
   | `ButtonWidget.touchMethod` | `WidgetButtonTouchMethod`(`DownAndUp`·`Down`·`PreciseTap` — 번호는 `ButtonClickMethod`의 0·1·3) | `ButtonClickMethod`(터치에 `Up`은 쓰지 않는다) | `EButtonTouchMethod`(Up 없음 — `SlateCore/Public/Types/SlateEnums.h:52-63`) |
   | `ButtonWidget.pressMethod` | `WidgetButtonPressMethod` | `ButtonPressMethod` | `EButtonPressMethod` |
   | `MenuAnchorWidget.placement` | `WidgetMenuPlacement` | `MenuPlacement` | `EMenuPlacement` |
   | `ProgressBarWidget.direction`, `fillStyle` | `WidgetProgressDirection`, `WidgetProgressFillStyle` | `ProgressDirection`, `ProgressFillStyle` | `EProgressBarFillType`, `EProgressBarFillStyle` |
   | slot `horizontal`(Aligned·Grid·UniformGrid) | `WidgetHorizontalAlignment`(`Fill`·`Left`·`Center`·`Right`) | `StackAlignment`(Fill·Start·Center·End와 번호 같음) | `EHorizontalAlignment` |
   | slot `vertical`(Aligned·Grid·UniformGrid) | `WidgetVerticalAlignment`(`Fill`·`Top`·`Center`·`Bottom`) | `StackAlignment` | `EVerticalAlignment` |
   | `StackWidgetSlot.alignment`·`mainAlignment` | `WidgetAlignment`(`Fill`·`Start`·`Center`·`End`) | `StackAlignment` | UE `UStackBoxSlot`은 가로·세로 정렬 둘이다. Rocks는 쌓는 방향에 따라 축이 바뀌는 주축·교차축 정렬이라 Start·End를 둔다(5장 비고) |
   | `vertical`·`horizontal` bool(Slider·StackBox·ScrollBar·ScrollBox) | `WidgetOrientation`(`Horizontal`·`Vertical`) 필드 `orientation` | Element의 방향 bool·`Orientation` | `EOrientation`(`TEnumAsByte<EOrientation> Orientation`) |
   | `WorldWidgetComponent.screenSpace` bool | `WidgetSpace`(`World`·`Screen`) 필드 `space` | (UiWorld 자기 값) | `EWidgetSpace` |
   | `ShadowBoxWidget.shape` | `WidgetShadowShape` | `ShadowShape` | Rocks 고유(45.6절) |
   | `ScaleLayerWidget.fitMode`, `fitDirection` | `WidgetFitMode`, `WidgetFitDirection` | `FitMode`, `FitDirection` | `EStretch`, `EStretchDirection` |
   | `StackWidgetSlot.rule`, `ScrollBoxWidgetSlot.sizeRule` | `WidgetSizeRule` | `StackSizeRule` | `ESlateSizeRule` |
   | `DynamicEntryBoxBaseWidget.boxType` | `DynamicBoxType`에 `ROCKS_ENUM`을 붙인다 | (UiWidget 자기 enum) | `EDynamicBoxType` |
   | `ListViewBaseWidget.selectionMode` | `WidgetSelectionMode` | `ListSelectionMode` | `ESelectionMode` |
   | `ListViewBaseWidget.scrollAlignment` | `WidgetScrollIntoViewAlignment` | `ScrollIntoViewAlignment` | `EScrollIntoViewAlignment` |
   | `ListViewBaseWidget.scrollbarVisibility`, `ScrollBoxWidget.visibility_`(이름 `scrollbarVisibility`) | `WidgetScrollBarVisibility` | `ScrollBarVisibility`(Auto·Always·HideWhenNotInUse·OnHover) | Rocks 고유(UE는 막대에 일반 `ESlateVisibility` — 뜻이 다르다) |
   | `ListViewBaseWidget.scrollbarPlacement`, `ScrollBoxWidget.placement_`(이름 `scrollbarPlacement`) | `WidgetScrollBarPlacement` | `ScrollBarPlacement` | Rocks 고유 |
   | `ScrollBoxWidget.wheelPolicy` | `WidgetConsumeMouseWheel` | `ConsumeMouseWheel` | `EConsumeMouseWheel` |
   | `TextLayoutWidget.justification`, `wrapPolicy` | `WidgetTextJustify`, `WidgetTextWrapPolicy` | `text::TextAlignment`, `text::TextWrapPolicy` | `ETextJustify`, `ETextWrappingPolicy` |
   | `HardwareVisibilityWidget.deviceMask` | `WidgetInputDeviceMask`(`ROCKS_ENUM(Flags)`) | 입력 장치 비트 | CommonUI 플랫폼 특성 조회(필드 다름 — 5장 비고) |
   | `WidgetAnimationTrack.channel` | `WidgetAnimationChannel`에 `ROCKS_ENUM`을 붙인다 | (UiWidget 자기 enum) | Rocks 고유(UE는 트랙 클래스별) |

   - 위 표의 이름은 설계 이름이다. 구현에서 Element 층 이름과 어긋나면(예: Element 형식이 다른 이름) 기록에 남기고 `Widget` + Element 이름 규칙을 따른다.
   - 기본값은 지금 `uint8`·bool 기본값과 같은 enumerator다. UE와 기본값이 다른 것은 5장 비고에 남긴다(예: `accessibleBehavior`는 Rocks `Auto` — `UiCore/Public/UiCore/Element.h:88-93`, UE `NotAccessible` — UMG `Widget.cpp:208`).
   - 미러 enum을 두는 까닭: Element 층 enum에 `Binds` 미러를 걸 수 없다. `Binds`는 CoreTypeBindings 전용이다(RMC2004 — 21.5a절과 같은 근거).
   - 방향·공간 bool 다섯(`vertical`·`horizontal`·`screenSpace`)은 이름이 바뀐다(`orientation`·`space`). `ids add --field` 뒤 옛 필드를 `ids retire`한다.

2. **"설정 안 함" 표지(255)를 없앤다**
   - `visibility_`·`clipToBounds_`는 255일 때 Element 기본값을 둔다. UE는 이 표지 없이 Widget 클래스 생성자가 기본값을 정한다(`Runtime/UMG/Private/Components/*.cpp`의 `SetVisibilityInternal`·`SetClipping`). Rocks도 같게 한다.
   - **적용 순서를 UE와 같게 바꾼다.** 지금 `Widget`은 하위 클래스 `ApplyProperties`를 먼저 부르고 기반 값(가시성·자르기·커서)을 뒤에 넣는다(`UiWidget/Private/Core/Widget.cpp:36-52`). UE `UWidget::SynchronizeProperties`는 기반 값을 먼저 넣고(UMG `Widget.cpp:1483`), 하위 클래스는 `Super::` 뒤에 자기 값을 넣는다. 표지를 없애면 기반 값이 늘 들어가므로 순서를 바꾸지 않으면 하위 클래스가 정한 값을 덮는다. 그래서 기반 값을 `ApplyProperties`보다 먼저 넣는다.
   - 하위 클래스가 실행 중에 가시성을 정하는 곳은 기반 값 뒤에 다시 넣는다.
     - `HardwareVisibilityWidget`(`UiScreens/Private/HardwareVisibilityWidget.cpp:16-21` — 장치 마스크에 따라 `Visible` 또는 `hiddenMode`): 순서가 바뀌면 자기 `ApplyProperties`가 기반 값 뒤에 들어가므로 그대로 맞다. UE CommonUI는 위젯 속성 자체를 바꾼다(`CommonHardwareVisibilityBorder.cpp:50`). Rocks는 저장 값(`visibility`)을 바꾸지 않고 만든 Element에만 넣는다(장치는 실행 환경이라 에셋 값이 아니다).
     - `SpacerWidget`(`SpacerWidget.cpp:33`이 `HitTestInvisible`을 넣는다): UE처럼 생성자 기본값으로 옮기고 `ApplyProperties`에서 뺀다(UE `Spacer.cpp:20` `SelfHitTestInvisible`).
   - **기본값은 UE 생성자 값을 따른다.** `Widget` 필드 기본값은 `Visible`·`Inherit`이고, UE 생성자가 다른 값을 주는 클래스는 Rocks 대응 클래스 생성자에서 같은 값을 준다. Rocks Element가 스스로 정한 값과 다르면 Widget 값이 이긴다(Widget이 늘 넣는다). 그래서 Element가 기능에 자르기를 쓰는 곳만 예외로 둔다(아래 표).

     | 기본 가시성 `SelfHitTestInvisible`(UE 생성자) | Rocks 클래스 |
     |---|---|
     | CanvasPanel:18 | `AnchorCanvasWidget` |
     | HorizontalBox:17·VerticalBox:17·StackBox:19 | `HorizontalBoxWidget`·`VerticalBoxWidget`·`StackBoxWidget`·`StackPanelWidget` |
     | Overlay:17 | `OverlayWidget` |
     | GridPanel:20·UniformGridPanel:19 | `GridPanelWidget`·`UniformGridPanelWidget` |
     | SizeBox:20·ScaleBox:18·SafeZone:19 | `SizeBoxWidget`·`ScaleLayerWidget`·`SafeZoneWidget` |
     | WrapBox:18·WidgetSwitcher:18 | `WrapStackWidget`·`WidgetSwitcherWidget` |
     | NamedSlot:21·InvalidationBox:21 | `NamedSlotWidget`·`CachePanelWidget` |
     | DynamicEntryBoxBase:22 | `DynamicEntryBoxBaseWidget` |
     | RichTextBlock:53·BackgroundBlur:30·Spacer:20 | `RichTextBlockWidget`·`BackgroundBlurWidget`·`SpacerWidget` |

     - 그 밖은 `Visible`이다. `ImageWidget`도 UE `UImage`처럼 `Visible`이다(Rocks `Image` Element는 스스로 `SelfHitTestInvisible` — `UiFramework/Private/Controls/Image.cpp:18`. Widget 값이 이긴다). 그림 위 클릭은 부모로 올라가므로(UE와 같은 이벤트 경로) 버튼 안 그림은 그대로 눌린다. 구현 때 hit 시험으로 확인한다.
     - 대응 UE 클래스가 없는 Rocks 패널(`GlassGroupWidget`·`ShadowBoxWidget`·`OffscreenLayerWidget`·`Screen*` 컨테이너)은 같은 성격의 UE 패널(내용만 담는 틀)처럼 `SelfHitTestInvisible`이다. `OffscreenLayerWidget`은 UE `URetainerBox`(21행 `Visible`)에 대응하므로 `Visible`이다.

     | 기본 자르기 `ClipToBounds` | 근거 |
     |---|---|
     | `ScrollBoxWidget` | UE ScrollBox:36 |
     | `ListViewBaseWidget`(List·Tile·Tree) | UE ListViewBase:20 |
     | `EditableTextWidget`·`MultiLineEditableTextWidget` | UE EditableText:59·MultiLineEditableText:38 |
     | `EditableTextBoxWidget`·`MultiLineEditableTextBoxWidget` | Rocks 예외 — 상자 Element가 안쪽 글 영역을 자른다(`EditableTextPresentation.cpp:40`). 상자 자체는 UE처럼 `Inherit`이고 안쪽 자르기는 Element 내부 요소라 Widget 값과 무관하다(구현 때 확인) |
     | `ExpandableAreaWidget`·`CarouselWidget`·`MarkdownWidget`·`WindowTitleBarAreaWidget` | Rocks 예외 — 이 Element들은 기능(펼침 애니메이션·밀기·스크롤·제목 줄)에 자기 자르기를 쓴다(`SetClipToBounds(true)` — ExpandableArea·Carousel·MarkdownView·WindowTitleBar). UE는 같은 자르기를 안쪽 Slate 위젯이 한다. Widget 값 `Inherit`이 그것을 끄지 않게 생성자 기본값을 `ClipToBounds`로 둔다 |

   - `cursorOverride_`(255 = 덮지 않음)는 UE처럼 토글(`overrideCursor`, `InlineToggle`)과 값(`cursor`, `EnableIf = "overrideCursor"`)으로 나눈다. 토글이 꺼져 있으면 Element 커서를 건드리지 않는다(UE `bOverride_Cursor`와 같다).
   - `WidgetClipping`은 Element가 다룰 수 있는 두 값만 둔다. UE의 `ClipToBoundsWithoutIntersecting`·`ClipToBoundsAlways`·`OnDemand`는 Rocks에 없는 기능이라 5장 비고에 적는다. `Inherit`이 `false`(자르지 않음)이다. UE `Inherit`도 자기 경계로 자르지 않고 부모 clip만 따른다.
   - 확인: WM1 완료 조건에 스냅샷 외에 hit 시험(패널이 형제 클릭을 가리지 않음, 버튼 안 그림 클릭, Spacer 통과, 장치에 따른 HardwareVisibility)을 둔다. 스냅샷은 hit 변화를 잡지 못한다.

3. **직렬화**
   - 텍스트 JSON은 반영 enum을 enumerator 이름으로 쓴다(`ReflectionText/Private/TextJsonExport.cpp:521-525`, Flags는 이름 배열). 숫자로 저장된 갤러리·시험 WidgetAsset은 함께 고친다. 하위 호환 읽기는 두지 않는다.
   - 바이너리 그래프 저장은 필드 종류가 `uint8`·bool → Enum으로 바뀌어 옛 기록을 읽지 못한다. 쿠킹된 WidgetAsset(갤러리 콘텐츠·TestContent)은 다시 쿠킹한다.
   - 필드 이름이 바뀌는 것은 `cursorOverride` → `overrideCursor`·`cursor`뿐이다. `ids add --field`로 새 필드를 등록하고 옛 필드는 `ids retire`한다.

### 46.3 지정자 규칙

EditorMetadata 5.1절 규칙을 그대로 쓴다. Widget에 따로 정할 것만 적는다.

1. **노출·편집 위치**
   - UE `EditAnywhere`는 `Edit`, `VisibleAnywhere`는 `DisplayOnly`다. Widget 필드는 7.3절 (a)대로 `EditScope`를 붙일 수 있다. UE `EditDefaultsOnly`(UserWidget 원형 전용)는 `EditScope = "Archetype"`이다.
   - Widget 필드는 `ReadOnly`다. 지금은 손으로 쓴 setter(`SetVisibility` 등)만 있고 `ROCKS_SETTER`가 없다. 그래서 Inspector는 표시 전용으로 보인다(5.1절 편집 경로). setter를 생성 setter(`ROCKS_SETTER` + `Apply`)로 바꾸는 일은 46.5절 후속이다. 바꾸면 지정자를 다시 고치지 않고 편집이 열린다.
   - 이벤트 필드(`Event<…>`, `Transient`)와 장부 필드(`stableId`·`slot`·`widgetTree`·`templateTree` 등 트리 구조)는 노출하지 않는다. UE도 `UPROPERTY()`이거나 Designer가 따로 다룬다.
2. **범주**
   - UE UMG 범주 문자열을 쓴다: Appearance, Behavior, Interaction, Accessibility, Navigation, Rendering, Render Transform, Style, Content, Progress, Expansion, Menu Anchor, Key Selection, Layout, Scrolling 등. 마디 표시는 `NameToDisplayString` 규칙(5.1절)이다.
   - Slot 필드는 UE처럼 `Layout`이다(UE `UWidget::Slot`이 `Category=Layout, ShowOnlyInnerProperties` — `Widget.h:263`). Rocks `Widget.slot`은 장부 참조라 노출하지 않는다. slot 클래스 필드에 `Layout` 범주를 둔다.
3. **스타일 필드**
   - UE `WidgetStyle`(`FButtonStyle` 등)은 Rocks Widget에서 `ROCKS_NATIVE()`(스타일 세트 참조, 리플렉션 아님)다. 리플렉션 필드가 아니므로 이 단계에 없다. Widget 스타일 노출은 UWS 테마 작업 몫이다(42장).
4. **범위**
   - Element setter가 거부하거나 고쳐 넣는 값을 `Min`·`Max`로 막는다. 예: `renderOpacity` 0–1(UE `UIMin`·`UIMax` 0–1, Rocks는 Clamp — 강제 범위로 옮긴다), 스로버 조각 수 1–25.
   - UE `UIMin`·`UIMax`만 있고 Rocks가 막지 않는 값은 `SliderMin`·`SliderMax`다.
5. **도움말**
   - 이름으로 뜻이 분명하면 `Help`를 붙이지 않는다(5.1절). Rocks 고유 필드와 UE와 뜻이 다른 필드에만 붙인다.

### 46.4 단계

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| WM1 | 46.2절 Widget 층 enum: 새 enum, 필드 형식, 적용 순서(기반 먼저), 255 표지 제거(생성자 기본값 표), cursor 토글 분리, 갤러리·시험 WidgetAsset 값·재쿠킹 | UiWidget·UiScreens·UiWorld 시험, hit 시험(46.2절 2항 끝), UiDemo self-test·Game UI 탭 스냅샷이 바뀌지 않는다 |
| WM2 | Widget·UserWidget·WidgetSlot 기반·Controls 지정자(5.34절) | 메타 컴파일 통과, `Meta.*` 편집 메타 시험, UiWidget 시험 |
| WM3 | Layout 패널·slot(5.35절) | 같음 |
| WM4 | Lists·Scrolling·Numeric·Text(5.36절) | 같음 |
| WM5 | Effects·Viewport·Window·Animation·WidgetAsset, UiScreens, UiWorld(5.37절) | 같음, Strata self-test |

단계마다 리뷰어 하나를 이어 쓴다. 한 단계가 끝날 때마다 engine-runtime에 병합·push한다.

### 46.5 후속(이 장 밖)

- Widget setter를 `ROCKS_SETTER` + `Apply`로 바꾼다. 그러면 Inspector 편집이 열린다. WidgetAsset Designer(Strata) 때 한다.
- Widget 스타일(`ButtonStyle` 등) 노출은 UWS 테마 작업 몫이다.
- `WidgetClipping`의 UE 나머지 값(교차 없는 자르기·항상·필요 시)은 Element 기능이 생기면 더한다.
