## 46. Widget 편집 메타 이관(CU1f-UI)

- 상태: 개정 10(2026-12-12 — WM6 구현·리뷰 반영: 다시 무장은 Element 만들기 때만, 필드 이름 규칙, corrected 표기, 시험 대상 OffscreenLayer). 개정 9(2026-12-11 — WM6 설계 46.7절: 직접 쓴 값의 적용 실패 보고). 개정 8(2026-12-11 — WM5 구현 기록 46.6절, BackgroundBlur 반경 토글 분리). 개정 7(2026-12-11 — WM4 구현 기록 46.6절, TextLayout `clipText`를 기반 `clipping`으로 합침). 개정 6(2026-12-11 — WM3 범위에 SizeBox 재정의 토글 분리, WM3 구현 기록 46.6절). 개정 5(2026-12-11 — WM2 구현 기록 46.6절: Widget·UserWidget·slot 기반·Controls 지정자, Text 필드 `MultiLine` 허용, 리뷰 반영: ComboBox 기반 두 필드, CheckBox Help, ExpandableArea 머리 표지 노출 안 함). 개정 4(2026-12-11 — WM1 리뷰 반영: 글 상자·제목 줄 영역 자르기 Inherit, UserWidget·HardwareVisibility SelfHitTestInvisible, ApplyVisibility hook, Visible로 바뀌는 글·스로버·PostBufferUpdate 기록). 개정 3(2026-12-11 — WM1 구현 기록 46.6절, 이름 바뀐 필드 목록 정정, ScrollBox 배치 토글, DynamicEntryBox 자르기). 개정 2(2026-12-11 — 교차검증 반영: 적용 순서 기반 먼저, 기본값은 UE 생성자 값과 예외 표, 터치 방식 enum 따로, 방향·공간 bool도 enum, 가로·세로 정렬 enum 둘, 바이너리·쿠킹 재생성). 개정 1(2026-12-11 — 설계)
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
   | `Widget.clipToBounds` | `WidgetClipping`(UE 5종 — 48장 UC1b) | `Element::SetClipping(ElementClipping)` | `EWidgetClipping` |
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
     - `HardwareVisibilityWidget`(장치 마스크에 따라 보임·`hiddenMode`): `Widget`의 virtual `ApplyVisibility`(Element를 만들 때와 `SetVisibility`가 부른다)를 재정의한다. 보일 때는 이 위젯의 `visibility` 저장 값을 쓰고, 생성자 기본은 `SelfHitTestInvisible`이다(UE `CommonHardwareVisibilityBorder` `VisibleType` 기본 — 14행). UE CommonUI는 위젯 속성 자체를 바꾼다(`CommonHardwareVisibilityBorder.cpp:50`). Rocks는 저장 값을 바꾸지 않고 만든 Element에만 넣는다(장치는 실행 환경이라 에셋 값이 아니다). `hiddenMode`가 `Hidden`·`Collapsed`가 아니면 `Collapsed`로 두고 Warning을 한 번 남긴다.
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
     | UserWidget:100 | `UserWidget`(`Screen` 포함) |

     - 그 밖은 `Visible`이다. `ImageWidget`도 UE `UImage`처럼 `Visible`이다(Rocks `Image` Element는 스스로 `SelfHitTestInvisible` — `UiFramework/Private/Controls/Image.cpp:18`. Widget 값이 이긴다). 그림 위 클릭은 부모로 올라가므로(UE와 같은 이벤트 경로) 버튼 안 그림은 그대로 눌린다. 구현 때 hit 시험으로 확인한다.
     - 같은 이유로 Element가 스스로 hit에서 빠지던 `TextLabelWidget`(`TextLabel.cpp:65` SelfHitTestInvisible)·`ThrobberWidget`·`CircularThrobberWidget`(`ActivityIndicator.cpp:20` HitTestInvisible)·`PostBufferUpdateWidget`(`PostBufferUpdate.cpp:68` HitTestInvisible)도 `Visible`이 된다. UE `UTextBlock`·`UThrobber`·`UCircularThrobber`·`UPostBufferUpdate` 생성자도 가시성을 정하지 않으므로 UE와 같다. 형제 위에 겹친 글은 아래 클릭을 받는다(UE와 같은 동작 — 통과시키려면 `SelfHitTestInvisible`로 둔다). 시험 `UiWidget_TextLabelOverSiblingTakesClicksLikeUe`.
     - 대응 UE 클래스가 없는 Rocks 패널(`GlassGroupWidget`·`ShadowBoxWidget`·`OffscreenLayerWidget`·`Screen*` 컨테이너)은 같은 성격의 UE 패널(내용만 담는 틀)처럼 `SelfHitTestInvisible`이다. `OffscreenLayerWidget`은 UE `URetainerBox`(21행 `Visible`)에 대응하므로 `Visible`이다.

     | 기본 자르기 `ClipToBounds` | 근거 |
     |---|---|
     | `ScrollBoxWidget` | UE ScrollBox:36 |
     | `ListViewBaseWidget`(List·Tile·Tree) | UE ListViewBase:20 |
     | `EditableTextWidget`·`MultiLineEditableTextWidget` | UE EditableText:59·MultiLineEditableText:38 |
     | (`EditableTextBoxWidget`·`MultiLineEditableTextBoxWidget`은 `Inherit`) | 글 칸 클래스를 물려받지만 생성자가 UE처럼 `Inherit`으로 되돌린다. 안쪽 글 영역은 상자 Element가 스스로 자른다(`EditableTextPresentation.cpp:40` — Element 내부 요소라 Widget 값과 무관) |
     | `ExpandableAreaWidget`·`CarouselWidget`·`MarkdownWidget` | Rocks 예외 — 이 Element들은 기능(펼침 애니메이션·밀기·스크롤)에 자기 자르기를 쓴다(`SetClipToBounds(true)` — ExpandableArea·Carousel·MarkdownView). UE는 같은 자르기를 안쪽 Slate 위젯이 한다. Widget 값 `Inherit`이 그것을 끄지 않게 생성자 기본값을 `ClipToBounds`로 둔다. `WindowTitleBarAreaWidget`은 루트 Element(`WindowTitleBarArea`)가 자르지 않으므로(제목 글 자르기는 다른 Element `WindowTitleBar`의 안쪽 요소) UE처럼 `Inherit`이다 |

   - `cursorOverride_`(255 = 덮지 않음)는 UE처럼 토글(`overrideCursor`, `InlineToggle`)과 값(`cursor`, `EnableIf = "overrideCursor"`)으로 나눈다. 토글이 꺼져 있으면 Element 커서를 건드리지 않는다(UE `bOverride_Cursor`와 같다).
   - `WidgetClipping`은 UE `EWidgetClipping` 5종(`Inherit`·`ClipToBounds`·`ClipToBoundsWithoutIntersecting`·`ClipToBoundsAlways`·`OnDemand`)이고 값 번호가 Element `ElementClipping`과 같다(48장 UC1b에서 넓힘 — 값의 뜻은 48.2.1절). `Widget::SetClipping`·`GetClipping`이 있고 `SetClipToBounds(bool)`은 줄임 setter다. UE `Inherit`도 자기 경계로 자르지 않고 부모 clip만 따른다.
   - 확인: WM1 완료 조건에 스냅샷 외에 hit 시험(패널이 형제 클릭을 가리지 않음, 버튼 안 그림 클릭, Spacer 통과, 장치에 따른 HardwareVisibility)을 둔다. 스냅샷은 hit 변화를 잡지 못한다.

3. **직렬화**
   - 텍스트 JSON은 반영 enum을 enumerator 이름으로 쓴다(`ReflectionText/Private/TextJsonExport.cpp:521-525`, Flags는 이름 배열). 숫자로 저장된 갤러리·시험 WidgetAsset은 함께 고친다. 하위 호환 읽기는 두지 않는다.
   - 바이너리 그래프 저장은 필드 종류가 `uint8`·bool → Enum으로 바뀌어 옛 기록을 읽지 못한다. 쿠킹된 WidgetAsset(갤러리 콘텐츠·TestContent)은 다시 쿠킹한다.
   - 이름이 바뀌는 필드: `clipToBounds` → `clipping`, `cursorOverride` → `overrideCursor`·`cursor`, `vertical`·`horizontal`(Slider·StackBox·ScrollBar·ScrollBox) → `orientation`, `screenSpace` → `space`. `ScrollBoxWidget.scrollbarPlacement`(값 + 1, 0 = 정하지 않음)도 cursor처럼 토글 `overrideScrollbarPlacement`과 값으로 나눈다. `ids add --field`로 새 필드를 등록하고 옛 필드는 `ids retire`한다.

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
| WM3 | Layout 패널·slot(5.35절). SizeBox `widthOverride`·`heightOverride`의 -1 표지(재정의 없음)를 UE처럼 토글(`overrideWidth`·`overrideHeight`, `InlineToggle`)과 값으로 나눈다(공개 setter·Clear API는 그대로) | 같음, SizeBox 토글 시험 |
| WM4 | Lists·Scrolling·Numeric·Text(5.36절) | 같음 |
| WM5 | Effects·Viewport·Window·Animation·WidgetAsset, UiScreens, UiWorld(5.37절) | 같음, Strata self-test |
| WM6 | 46.7절 적용 실패 보고(46.5절 3항 앞부분) | UiWidget·UiScreens·UiWorld 시험, 보고 시험(46.7절 7항), UiDemo self-test |

단계마다 리뷰어 하나를 이어 쓴다. 한 단계가 끝날 때마다 engine-runtime에 병합·push한다.

### 46.5 후속(이 장 밖)

- Widget setter를 `ROCKS_SETTER` + `Apply`로 바꾼다. 그러면 Inspector 편집이 열린다. WidgetAsset Designer(Strata) 때 한다.
- Widget 스타일(`ButtonStyle` 등) 노출은 UWS 테마 작업 몫이다.
- setter를 거치지 않는 값(직접 편집 필드·에셋 값)은 `ApplyProperties`가 Element setter 실패를 `(void)`로 넘긴다(예: SizeBox 최소가 최대보다 큼). setter 생성 때 같은 검사를 거치게 하고, 그 전까지 남은 실패는 원인을 로그로 남긴다(WM3 리뷰 L4 — 로그는 WM6, 46.7절).
- (WM4에서 정함) `TextLayoutWidget.clipText`는 지우고 기반 `clipping` 하나로 합쳤다(UE `UTextBlock`과 같다 — 46.6절 WM4).

### 46.6 기록

| 단계 | 상태 |
|---|---|
| WM1 | 끝(2026-12-11, 리뷰 반영) |
| WM2 | 끝(2026-12-11, 리뷰 반영) |
| WM3 | 끝(2026-12-11, 리뷰 반영) |
| WM4 | 끝(2026-12-11, 리뷰 반영) |
| WM5 | 끝(2026-12-11, 리뷰 반영) — CU1f-UI 끝 |
| WM6 | 끝(2026-12-12, 리뷰 반영) |

**WM1(2026-12-11)**

1. enum
   - 46.2절 표의 enum을 UiWidget `Public/UiWidget/<범주>/Widget*.h`에 하나씩 두었다(값마다 `static_assert`, `ToWidget*`·`ToElement`). `WidgetButtonTouchMethod`는 `Up`이 없는 부분 집합이라 `ToElement`만 있다(거꾸로 바꾸면 조용한 대체가 된다). `WidgetClipping`·`WidgetOrientation`은 bool과 바꾼다(`ToWidgetClipping`·`ToWidgetOrientation`·`IsVertical`).
   - UiScreens `WidgetInputDeviceMask`(Flags)는 메타 컴파일러가 enumerator 초기값의 다른 enum 이름을 풀지 못해(RMC2001) 값을 숫자로 적고 `ScreenInputDevice` 비트와 `static_assert`로 묶었다. UiWorld는 `WidgetSpace`.
   - `DynamicBoxType`·`WidgetAnimationChannel`에는 `ROCKS_ENUM(ScriptType)`만 붙였다.
2. 적용 순서·기본값
   - `Widget::TakeElement`가 기반 값(활성·가시성·자르기·불투명도·변환·커서·volatile)을 넣은 뒤 `ApplyProperties`를 부른다.
   - 생성자 기본값은 protected `InitDefaultVisibility`·`InitDefaultClipping`으로 준다. 표의 클래스 외에 `ScreenContainerWidget`(Stack·Queue·Switcher의 기반)에 기본 생성자를 더했다. `HorizontalBox`·`VerticalBox`·`StackBox`는 `StackPanelWidget` 생성자에서 받는다. `MultiLineEditableTextWidget`은 `EditableTextWidget` 생성자에서 받는다.
   - `SpacerWidget`은 생성자가 `SelfHitTestInvisible`을 주고 `ApplyProperties`의 `HitTestInvisible`을 뺐다.
   - `DynamicEntryBoxBaseWidget`의 Overlay·Radial 패널 Element(`EntryPatternPanel`)가 스스로 자르기를 켜고 있었다. 기능 자르기가 아니고 UE `UDynamicEntryBoxBase`도 자르지 않으므로 Element의 자기 자르기를 지우고 Widget 기본 `Inherit`을 따른다(표에 없던 곳).
3. 필드
   - ScrollBox `scrollbarPlacement`는 `overrideScrollbarPlacement`(bool) + `WidgetScrollBarPlacement`로 나눴다. 토글이 꺼지면 `ResetScrollBarPlacement`(정책 기본)다.
   - `HardwareVisibilityWidget.SetDeviceMask(uint8, Visibility)` 공개 API는 그대로 두고 필드만 enum이다.
   - 리플렉션이 선언된 enumerator만 쓰기(`FieldValueWire.h` — `IsDeclaredEnumValue`)와 읽기(decode가 보고하고 `EnumReplacementValue`로 바꾼다)에서 받으므로, enum 전체 범위 검사는 닿지 않는 코드라 지웠다: `ShadowBoxWidget`의 "모르는 모양 값은 Box"(45.6절 12항을 함께 고쳤다), ScrollBox 막대 가시성·배치, ListView 막대 배치. Element가 받는 부분 집합 검사(ListView 막대 가시성 Auto·Always)는 남겼다.
   - `WidgetMouseCursor`는 `input::LastMouseCursor`와 `static_assert`로 묶어 Element 쪽 값이 늘면 컴파일에서 드러난다.
4. ids: 새 enum 30(`--type`), 새 필드 9, 옛 필드 7 retire(UiWidget·UiScreens·UiWorld 명세).
5. 직렬화: 저장소에 숫자로 쓴 WidgetAsset 텍스트 파일은 없었다(갤러리는 코드로 만든다). 엔진·갤러리 콘텐츠를 다시 쿠킹했다.
6. 리뷰 반영(Medium 5·Low 5)
   - 글 상자 두 클래스가 글 칸의 `ClipToBounds`를 물려받던 것을 `Inherit`으로 되돌렸다. `WindowTitleBarAreaWidget`의 자르기를 뺐다(근거가 다른 Element였다).
   - `UserWidget`은 UE처럼 `SelfHitTestInvisible`이다(표에 더했다). UiDemo·Strata에 UserWidget으로 아래 클릭을 막는 화면이 없음을 self-test·검색으로 확인했다.
   - `Widget::ApplyVisibility`(virtual)와 `AssignedVisibility`를 더했다. `HardwareVisibilityWidget`은 이것을 재정의해 `SetVisibility`도 장치 판정을 거친다(전에는 `SetVisibility`가 장치와 상관없이 Element에 넣었다). 구독이 붙잡은 값이 바뀌면 다시 구독한다.
   - `InitDefaultVisibility`는 `WidgetVisibility`를 받는다(`InitDefaultClipping`과 같은 층).
7. 확인
   - 리뷰 뒤 시험: `UiWidget_ConstructorDefaultsFollowUeForBoxesAndUserWidgets`(글 칸·상자·제목 줄·UserWidget 기본값), `UiWidget_TextLabelOverSiblingTakesClicksLikeUe`, `UiWidget_OverrideTogglesSurviveRebuild`(cursor·막대 배치 토글, 다시 만든 Element), `UiScreens_HardwareVisibilityShowsWithItsOwnVisibility`(보일 때 SelfHitTestInvisible이라 아래 버튼이 눌림, `SetVisibility(Visible)`이면 막음, 장치가 바뀌면 숨음, 장치가 맞지 않을 때 `SetVisibility`는 숨은 채). 기존 UiScreens 시험의 보임 기대값을 `SelfHitTestInvisible`로 고쳤다.
   - 새 시험 `UiWidget_ConstructorDefaultsKeepClicksReachingButtons`: 패널·Spacer 기본 `SelfHitTestInvisible`, 그림 `Visible`, ScrollBox `ClipToBounds`, 버튼 위에 겹친 빈 패널·Spacer가 클릭을 막지 않음, 맨 위 hit이 버튼 안 그림이어도 버튼이 눌림, 겹친 패널을 `Visible`로 바꾸면 막힘. HardwareVisibility 장치별 가시성은 기존 `UiScreens_ReflectedStackRoutesOnlyActiveActionsAndUpdatesDeviceVisibility`가 확인한다(기반 값 뒤에 자기 값이 들어감).
   - 시험: UiWidget 86·UiScreens 11·UiWorld 10·ToolElements 227 통과. 애니메이션 채널·ShadowBox 시험은 enum 값으로 고쳤다.
   - UiDemo self-test exit 0. 스냅샷 16탭을 WM1 전 것과 화소 비교: Output Log의 시간 글자 외에 모두 같다(리뷰 반영 뒤 다시 확인).

**WM2(2026-12-11)**

1. 지정자: EditorMetadata [5.34절](../EditorMetadata/05-Migration/5.34-UiWidgetCore.ko.md) 표대로 붙였다 — `Widget`(Behavior·Render Transform·Rendering·Performance·Accessibility·Navigation), `WidgetTransform`·`WidgetNavigationRule` 멤버, `UserWidget`, `AlignedWidgetSlot`, Controls(Button·Slider·RadialSlider·InputKeySelector·Throbber·CircularThrobber·ProgressBar·CheckBox·MenuAnchor·Image·ExpandableArea·ComboBox 셋). 이벤트·장부 필드·스타일 세트는 노출하지 않는다.
2. 탐색 필드 선언 순서를 UE `UWidgetNavigation`과 같게(Up·Down·Left·Right·Next·Previous) 바꿨다. 표시 순서가 선언 순서이고(EditorMetadata 2.2절), 리플렉션 ID는 이름으로 잇기 때문에 저장 형식은 그대로다.
3. MetaCompiler: `MultiLine`이 표시 문구 `Text` 필드와 그 배열도 받는다(RMC3408 검증 — EditorMetadata 2.2절 조건 "값 종류가 생기면"이 리플렉션 B9l로 충족). `toolTipText`·`accessibleText`·`accessibleSummaryText`가 UE처럼 여러 줄이다. 시험 `Meta.EditorMultiLineAcceptsStringAndText`(String·Text·`Array<Text>`).
4. 확인: EngineTests 빌드(메타 컴파일·생성 코드 컴파일), `Meta.Editor` 시험 27, UiWidget 시험 86 통과. Widget 필드는 `ReadOnly`라 지금 Inspector에는 표시 전용이다(46.3절 1항).
5. Inspector·PropertyGrid는 아직 `MultiLine` 플래그를 읽지 않는다(String 필드도 같다). 여러 줄 입력 행은 Strata Inspector 몫이다(ST6).
6. 리뷰 반영(Medium 1·Low 6)
   - `ComboBoxWidgetBase`의 `selectedIndex`(Content, `Min = -1`, Help — UE는 값 `SelectedOption`, Rocks는 index)와 `maxListHeight`(Content, `Advanced`, `Min = 0, ExclusiveMin`)를 노출했다. 5.34절 "Rocks에 없는 UE 필드"에서 뺐다.
   - `ExpandableAreaSlot::header`는 역할 표지라 노출하지 않는다(UE `HeaderContent`·`BodyContent`도 `UPROPERTY()`) — 5.34절에 적었다.
   - CheckBox `indeterminate`에 둘 다 켜면 이긴다는 Help, 스로버 `animating` Help를 동사 문장으로 고쳤다.
   - 지정자가 길어져 다음 줄로 넘어간 색·벡터 초기화를 clang-format이 원소마다 나누던 것을 `{1, 1, 1, 1}` 철자로 한 줄에 두었다.
   - `Meta.EditorSpecifierFieldKinds`에 `Name` 필드의 `MultiLine` 거부를 더했다. WidgetTransform 행 번호를 `UPROPERTY` 줄로 고쳤다.

**WM3(2026-12-11)**

1. 지정자: EditorMetadata [5.35절](../EditorMetadata/05-Migration/5.35-UiWidgetLayout.ko.md) 표대로 Layout 패널(Border·GridPanel·SafeZone·ScaleLayer·SizeBox·Spacer·StackBox·UniformGridPanel·WidgetSwitcher·WrapStack)과 slot(AnchorCanvas·Grid·SafeZone·Stack·UniformGrid·WrapStack)에 붙였다. slot 범주는 `Layout` 하나다(SafeZone만 UE처럼 `Safe Zone`). 정렬만 있는 slot 다섯은 기반 `AlignedWidgetSlot`(WM2)을 쓴다.
2. 조건: Stack slot `weight`는 `rule != Auto`, `shrinkWeight`는 `rule == FillContent`, ScaleLayer `userScale`은 `fitMode == User`일 때만 켠다(UE는 배율에 조건이 없다 — Rocks는 User 모드에서만 쓴다).
3. SizeBox: `widthOverride`·`heightOverride`의 -1 표지를 토글 `overrideWidth`·`overrideHeight`(`InlineToggle`, 새 필드 ids 2)와 값(기본 0, `EnableIf`)으로 나눴다. `SetWidthOverride`는 토글을 켜고, `ClearWidthOverride`는 토글만 끄고 값을 남긴다(UE와 같다). 0도 재정의 값이다. 공개 API는 그대로라 ToolElements 사용처는 바뀌지 않는다. SizeBox를 담은 저장 에셋은 없었다.
4. 0 표지 둘(WrapStack slot `fillLineWhenSizeLessThan` 0 = 채우지 않음 — UE와 같다, SizeBox `aspectRange` 0 = 그쪽 제한 없음)은 Help로 알린다.
5. 시험 `UiWidget_SizeBoxOverrideTogglesSurviveRebuild`: 0 재정의, 음수 거부, 다시 만든 Element가 토글을 따름, Clear 뒤 최소 크기로 돌아감. EngineTests 빌드(메타 컴파일), UiWidget 시험 87 통과.
6. 리뷰 반영(Medium 1·Low 5): Stack slot `padding`은 쌓는 축 기준(앞·뒤, 가로지르는 앞·뒤)이라 다른 여백의 왼·위·오·아래와 칸 뜻이 달라 Help와 5.35절 비고로 밝혔다. `shrinkWeight`를 `weight` 바로 뒤로 옮기고 Help에 내용 크기 비례를 적었다. SafeZone 칸 선언을 UE 순서(왼·오·위·아래)로 바꿨다(WM2 탐색 필드와 같은 기준). setter를 거치지 않는 값의 조용한 실패는 46.5절 후속에 적었다. slot 범주 `Layout` 하나는 그대로다.

**WM4(2026-12-11)**

1. 지정자: EditorMetadata [5.36절](../EditorMetadata/05-Migration/5.36-UiWidgetListsText.ko.md) 표대로 Lists(Carousel·CarouselNavBar·DynamicEntryBox와 `RadialBoxSettings` 멤버·ListView·TileView), Scrolling(ScrollBox·slot·ScrollBar), Numeric(SpinBox·NumericEntryBox·VectorInputBox), Text(TextLayout 기반·TextLabel·RichText와 `RichTextStyle` 멤버·Markdown·EditableText)에 붙였다.
2. 조건: 숫자 최소·최대·슬라이더 끝은 UE `bOverride_*`처럼 `InlineToggle` 토글. 막대 설정(가시성·두께·여백·트랙·리스트 배치)은 `showScrollbar`일 때만. 방사 설정은 Radial, 간격 패턴은 Overlay일 때만(UE 주석). VectorInputBox z·w는 성분 수 조건. 윤곽 세부는 `outlineSize > 0`, `entrySpacing`은 Radial이 아닐 때만. ScrollBox 배치는 인라인 토글 조건 위에 `ShowIf = "showScrollbar"`. 줄바꿈 너비는 자동 줄바꿈과 함께 상한으로 쓰여 조건을 두지 않는다.
3. `clipText` 제거: `TextLayoutWidget::SetClipText`와 필드를 지우고(ids retire) 기반 `clipping`만 쓴다. RichText 시험은 기반 자르기가 RichText Element에 걸리고 글자 레이블은 따로 자르지 않음을 본다.
4. 노출 안 함: ScrollBar `offset`·`thumbSize`, ListView `items`, CarouselNavBar `linkedCarousel`(실행 상태 — UE도 같다).
5. 필드별 enum 거름 요구를 EditorMetadata 2장 마지막 표에 기록했다(ListView 막대 가시성 Auto·Always). 지정자가 생기기 전까지 Help와 setter 거부다.
6. 확인: EngineTests 빌드(메타 컴파일), UiWidget 시험 87 통과.
7. 리뷰 반영(Medium 1·Low 6): `wrapWidth`의 `EnableIf = "!autoWrapText"`를 뺐다 — 자동 줄바꿈이 켜져도 0이 아닌 너비는 상한이다(UE도 같다). 토글이 뒤에 보이던 선언 순서를 UE 순서로 옮겼다(방사 설정·줄바꿈 묶음·EditableText `text` 첫 칸). ScrollBox 배치에 `ShowIf = "showScrollbar"`, `entrySpacing`에 Radial 제외 조건, NavBar `ButtonWidgetType` 기록, `errorText` Help 보강. 하위 클래스별 메타 재정의 요구를 EditorMetadata 2.10절에 적었다.

**WM5(2026-12-11)**

1. 지정자: EditorMetadata [5.37절](../EditorMetadata/05-Migration/5.37-UiWidgetEffectsScreensWorld.ko.md) 표대로 Effects(BackgroundBlur·GlassSurface·OffscreenLayer·PostBufferUpdate와 `PostBufferEntry` 멤버·ShadowBox), Viewport 배경, WindowTitleBarArea, UiScreens(HardwareVisibility·Screen·`ScreenInputConfig` 멤버), UiWorld(WorldWidgetComponent)에 붙였다.
2. BackgroundBlur: `blurRadius` -1(자동)을 토글 `overrideBlurRadius`(`InlineToggle`, 새 필드 ids 1)와 값(0–255, 기본 0)으로 나눴다. `SetBlurRadius`는 0–255만 받고 토글을 켜며, 새 `UseAutoBlurRadius`가 토글만 끈다. Element에는 토글이 꺼지면 `AutoBlurKernelSize`를 넘긴다. Widget `SetBlurRadius`를 부르는 곳과 BackgroundBlur를 담은 저장 에셋은 없었다.
3. 조건: ShadowBox `cornerRadius`는 Box 모양일 때만.
4. 노출 안 함: WidgetAsset 필드(Designer·바인딩 패널), WidgetAnimation·트랙(Sequencer 몫), Viewport 뷰 상태, ScreenTabList 장부 — 5.37절.
5. 시험 `UiWidget_BackgroundBlurRadiusToggleSurvivesRebuild`: 자동 기본, 경계 0·255와 고정 값이 칠하기에 들어감, 범위 밖·-1은 값·토글을 그대로 두고 거부, 다시 만든 Element가 토글을 따름, 자동으로 되돌려도 값이 남고(`BlurRadius()`) 꺼진 토글에 값이 남은 채 다시 만들어도 자동, `SetBlurRadius(BlurRadius())`로 다시 켬.
6. 리뷰 반영: ShadowBox `shadowSpread`에 Box 조건(Content는 spread를 거부한다)과 `shape` 맨 앞 선언, BackgroundBlur 읽기 함수 `BlurRadius`·`IsBlurRadiusOverridden`과 잘못된 에셋 값 Warning 한 번(조용한 대체 없앰), WorldWidgetComponent `playerId` 화면 공간 조건, GlassSurface 모양 우선순위 Help, WindowTitleBarArea UE DisplayName, 5.37절 "Rocks에 없는 UE 필드" 목록, EditorMetadata 2.10절 요구 둘(HardwareVisibility `hiddenMode` enum 거름, Screen `actionDomain` 선택 목록).
7. 검증: EngineTests 빌드(메타 컴파일), UiWidget·UiScreens·UiWorld 통과, Strata 빌드와 `RocksStrata --self-test` 통과.

**WM6(2026-12-12)**

1. 구현: 46.7절대로 했다.
   - `PropertyApplyReport`를 추가했다.
   - `ApplyProperties(Element&, PropertyApplyReport&)` 서명으로 바꿨다(위젯 29종).
   - `ReapplyProperties`·`FinishApply`를 두었다(범주 `UiWidget.Apply`, 객체 slot 표시).
   - ShadowBox·BackgroundBlur·GlassSurface·ListViewBase·TileView의 따로 있던 경고를 보고 항목으로 합쳤다.
2. 리뷰 반영:
   - M1: 다시 무장은 Element 만들기 때만 한다.
   - M2: TileView `tileWidth`를 보고에 넣었다.
   - 필드 이름 규칙(`/` 묶음, native 멤버 이름), corrected 표기, 항목 단위 생략, 남은 `(void)` 근거 주석.
   - 범위 밖 기록: Build·CreatePanel 단계에서 값을 넣는 위젯.
3. 시험 `PropertyApplyReportTests.cpp`: 보고 자료구조, OffscreenLayer 경로 쓰기(한 번 알림·무장·다시 무장 순서), BackgroundBlur 토글·값 경로 쓰기(WM5 리뷰 L1).
4. 검증: UiWidget 91·UiScreens 11·UiWorld 10 시험 통과, UiDemo self-test 통과(엔진·갤러리 재쿠킹 뒤, `UiWidget.Apply` 경고 0).

### 46.7 WM6 — 직접 쓴 값의 적용 실패 보고

setter를 거치지 않은 값(Details 직접 편집, 손으로 고친 에셋, 경로 쓰기)은 `ApplyProperties`가 Element setter에 넣는다. 지금은 실패를 `(void)`로 버려 값이 조용히 무시된다(예: SizeBox 최소가 최대보다 큼, 음수 반경). 위젯 29종의 `ApplyProperties`와 `Widget::TakeElement`의 기반 값(불투명도·변환)이 해당된다. 일부 위젯(ShadowBox·BackgroundBlur·GlassSurface)은 따로 "한 번 Warning"을 두었다. 이것을 공용 보고 하나로 합친다. UE는 UMG `SynchronizeProperties`가 Slate setter에 그대로 넘기고 검사하지 않는다. Rocks는 Element setter가 값을 거부하므로 거부를 알린다(조용한 대체 금지).

1. **`PropertyApplyReport`**(`UiWidget/Core/PropertyApplyReport.h`, 새 헤더):
   - `Check(StringView field, const Result<void>& result)`: 실패면 (필드 이름, 오류)를 적는다. 필드 이름은 도구 이름이다. 여러 필드로 만든 값은 `"pieceSize/pieceTint"`처럼 `/`로 잇고, 도구 필드가 없는 native 값은 `_` 없는 멤버 이름을 쓴다.
   - `Corrected(StringView field)`: 값을 규칙대로 다르게 읽은 경우다. 예: ShadowBox Content의 spread를 0으로, GlassSurface가 둘 다 찬 모양에서 에셋을 쓰는 경우. 오류는 `InvalidArgument`로 적는다.
   - 적는 칸은 `MaxApplyReportEntries`(8)개다. 넘친 수는 따로 센다. 필드 이름은 문자열 리터럴이라 수명 문제가 없다.
   - `IsClean()`·`Entries()`·`OverflowCount()`가 있다.
2. **가상 함수 서명:** `virtual void ApplyProperties(Element& element, PropertyApplyReport& report) noexcept`. 파생은 기반 함수를 부를 때 같은 보고를 넘긴다(ListView → ListViewBase, TileView → ListView).
3. **부르는 곳:** Widget의 protected 비가상 `ReapplyProperties(Element&)`가 보고를 만들고 `ApplyProperties`를 부른 뒤 `FinishApply`로 끝낸다. 실행 중 setter가 `ApplyProperties(*live)`를 부르던 곳은 모두 이것을 부른다. `TakeElement`는 기반 값(`renderOpacity`·`renderTransform`)도 같은 보고에 적는다.
4. **경고:**
   - 위젯마다 한 번 남긴다(`ROCKS_NATIVE() bool applyWarned_`). 다시 무장은 기반 값까지 본 Element 만들기(`TakeElement`)가 깨끗할 때만 한다. 하위 클래스 값만 보는 `ReapplyProperties`가 무장하면, 남은 기반 값 실패(예: 범위 밖 `renderOpacity`)를 다음 만들기에서 또 알리기 때문이다(리뷰 M1). 그래서 바로잡은 값이 다시 잘못되면 다음 만들기 때 알린다.
   - 범주는 `UiWidget.Apply`다.
   - 메시지(영어) 예: `"ShadowBoxWidget (object slot 12) could not apply its stored values: shadowSpread (corrected), cornerRadius (InvalidArgument); rejected values keep the element's previous or default value, corrected values are read by the widget's rule"`.
   - 거부 항목은 오류 이름을, `Corrected` 항목은 "corrected"를 붙인다. 넘침은 "and more fields"로, 512 byte 버퍼에 들어가지 않는 항목부터는 "..."로 생략한다.
   - 타입 이름은 스키마 도구 이름이고, 못 얻으면 "Unknown"으로 쓰고 경고는 그대로 남긴다. 같은 타입이 많은 화면에서 찾을 수 있게 객체 slot을 붙인다. 값 자체는 싣지 않는다(필드마다 형식이 달라 고정 형식 로그 한 줄에 담기 어렵다).
5. **합치기:** ShadowBox `invalidWarned_`, BackgroundBlur `invalidWarned_`(WM5), GlassSurface 모양 충돌 경고를 지우고 보고 항목으로 바꾼다. 위젯별 로그 범주는 남은 다른 용도가 없으면 지운다.
6. **범위 밖:**
   - setter 경로: 이미 `Result`를 돌려준다.
   - slot `AttachChild`·`UpdateAlignedSlot`: 이미 `Result`를 전파한다.
   - 실패할 수 없는 호출(예: 자동 반경 상수, Clear 함수)의 `(void)`는 그대로 두고 근거 주석을 단다.
   - 객체 참조 정리(`SetReference`·`RemoveReference`)의 `(void)`도 이 장 밖이다.
   - `ApplyProperties`가 아니라 `BuildElement`·`CreatePanel`에서 값을 넣는 위젯(ScrollBox `initialOffset`, ScrollBar, RadialSlider, Text·Numeric 계열)은 직접 쓴 값이 잘못되면 Element 만들기 자체가 실패한다(`Result` 전파 — 조용하지는 않지만 "이전 값 유지"와 다른 동작이다). 이런 위젯은 setter를 `ROCKS_SETTER`로 바꿀 때(46.5절 1항) 같은 규칙으로 맞춘다.
7. **시험:**
   - `PropertyApplyReport` 단위: 상한 넘침, `Corrected`.
   - OffscreenLayer: 경로 쓰기로 `phase` ≥ `phaseCount`를 넣는다(경로 쓰기는 Vec2 멤버를 쓰지 못해 SizeBox 최소·최대 대신 이것을 쓴다). 처음 만들 때 Warning 1, 다시 만들어도 1, 바로잡으면 무장, 다시 잘못되면 2.
   - 다시 무장 순서(리뷰 M1): 바로잡은 뒤 깨끗한 setter 다시 적용(`SetEffectTint`)은 무장하지 않는다. 그래서 다시 잘못된 값을 setter로 다시 넣어도 더 알리지 않고, 깨끗한 Element 만들기 뒤에만 다시 알린다. 기반 값(`renderOpacity`·`renderTransform`)은 ReadOnly라 경로 쓰기로 넣을 수 없어 시험하지 않는다. 로그 문구는 범주 수로만 센다.
   - BackgroundBlur: 경로 쓰기로 `overrideBlurRadius` true + `blurRadius` 300을 넣는다. Element는 이전 커널을 쓰고 Warning이 1이다. 이 시험은 WM5 리뷰 L1의 리플렉션 경로도 덮는다(토글 true·값 9 → 9, 토글 false·값 9 → 자동).
   - ShadowBox·GlassSurface 기존 경고 시험은 그대로 통과한다(UI 하위 범주로 센다).
