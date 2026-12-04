## 40. 위젯 바인딩을 변경 통지 위로(CN5 UI 몫 — ChangeNotification CN-D23)

- 상태: 개정 3(2026-12-04 — 리뷰 반영, 40.7). 개정 2는 구현 완료(구현 중 정한 것 40.6), 개정 1은 설계. 이 장이 CN5 UI 몫의 기준이다.
- 문제: `WidgetFieldBindings`가 UI 전용 multicast(`changed_`)로 통지를 나른다.
  - 위젯은 이름 문자열로 알린다(`Widget::NotifyPropertyChanged("value")` → `NotifyNamed`가 스키마를 이름으로 훑는다).
  - 위젯마다 바인딩 묶음을 지연 생성한다(`Widget::FieldNotifications`).
  - Widget이 아닌 모델은 호출자가 `notifications->Notify`나 `Write`를 따로 불러야 한다.
  - 엔진에는 이미 CN1 구독·통지(`ObjectRegistry::TrySubscribe`·`Notify`)와 CN1b 쓰기 경로 통지, CN2a 코드 통지(`NotifyChanged`·`SetAndNotify`)가 있다. UI만 따로 놓친다.
- 목표: UE UMG MVVM처럼 모델·위젯 필드는 `Notify`(UE `FieldNotify`) 필드이고, 바인딩은 객체 통지를 구독한다(UE `INotifyFieldValueChanged::AddFieldValueChangedDelegate`).

### 40.1 위젯 필드

지금 `NotifyPropertyChanged`를 부르는 필드를 `ROCKS_PROPERTY(..., Notify)`로 바꾸고, 부르던 자리는 `NotifyChanged<&Class::field_>()`로 바꾼다. 실패하면 Warning 로그다(조용히 버리지 않는다). 대상은 다음이다.

| 위젯 | 필드 |
|---|---|
| `Widget` | `enabled`, `visibility`, `toolTipText`, `forceVolatile`, `renderOpacity` |
| `CheckBoxWidget` | `checked` |
| `ComboBoxWidgetBase` | `selectedIndex` |
| `ExpandableAreaWidget` | `expanded` |
| `ProgressBarWidget` | `value`, `marquee`, `fillColor` |
| `SliderWidget`·`RadialSliderWidget`·`SpinBoxWidget`·`NumericEntryBoxWidget` | `value` |
| `VectorInputBoxWidget` | `x`·`y`·`z`·`w` |
| `EditableTextWidget` | `text`, `readOnly` |

- `Widget::NotifyPropertyChanged`·`FieldNotifications`·`fieldNotifications_`는 지운다.
- UE `FieldNotify`인 위젯 필드(`UWidget`의 `ToolTipText`·`Visibility`·`bIsEnabled` — Widget.h 224–229행, `USlider::Value`, `UCheckBox::CheckedState`, `UProgressBar::Percent`·`FillColorAndOpacity`)를 모두 포함한다. `renderOpacity`·`forceVolatile`과 글자·편집 상자 옵션은 Rocks가 더했다(UE는 FieldNotify가 아니다 — 바인딩 대상이 되게 넓혔다).

### 40.2 `WidgetFieldBindings`

- `Bind(source, path, target, setter) → Result<FieldNotifyHandle>`: 경로의 첫 필드를 `TrySubscribe`한다. 첫 값을 바로 적용한다(지금과 같다). 첫 필드가 `Notify`가 아니면 `TrySubscribe`의 InvalidArgument가 그대로 돌아간다(UE MVVM도 FieldNotify가 아닌 원천은 묶지 못한다).
- `SubscribeField(source, field, target, setter)`: 첫 값 없이 구독만 한다(템플릿 생성이 쓴다).
- `ApplyOnce`: 지금과 같다(구독 없음).
- `Unbind(FieldNotifyHandle)`: `Unsubscribe`한다.
- 통지 안에서 적용이 실패하면 Warning 로그다. 대상이 사라졌으면(Destroyed·StaleHandle) 그 구독을 지운다. 순환(적용 중 재통지)은 지금처럼 `CycleDetected`로 막고 Warning이다.
- `Notify`·`NotifyNamed`·`Write`는 지운다.
  - 모델은 자기 setter에서 `NotifyChanged`·`SetAndNotify`로 알린다.
  - 경로 쓰기(`PathWrite`)는 CN1b가 알린다.
- 소멸자가 남은 구독을 모두 지운다(구독 delegate가 이 객체를 가리킨다).

### 40.3 모델 연결

- `WidgetModelSource`는 `object`만 둔다(`notifications` 제거). 통지는 객체 Registry가 나른다.
- `WidgetModelConnections(Allocator&, ObjectRegistry&)`는 바인딩 묶음 하나를 가진다(화면 수명).
  - 단방향 `Add`는 모델 필드를 구독한다.
  - 양방향 `AddTwoWay`는 모델 필드와 대상 위젯 필드를 같은 묶음으로 구독한다. 위젯 필드도 `Notify`다.
  - 역방향 기본 쓰기는 `PathWrite`다(CN1b가 알린다).
- `WidgetTemplate::ConnectViewModel`은 `SourceNotifications`·`FieldNotifications` 없이 연결한다.

### 40.4 갤러리

Game UI 탭 값 바인딩 행(39.7절 3번)은 `SliderWidget::SetValue`만 부른다(`value`가 `Notify` — 알림은 setter가 낸다).

### 40.5 시험

- `UiWidget_FieldBindingUpdatesLiveElementAfterNotificationAndDetaches`를 바꾼다. 모델 `readOnly`(`Notify`)를 `PathWrite`로 쓰면 묶인 활성이 바뀌고, Unbind 뒤에는 바뀌지 않는다. `Notify`가 아닌 필드 Bind는 InvalidArgument다.
- 위젯 setter 통지: `SliderWidget::SetValue`가 구독자를 부르고, 같은 값이면 부르지 않는다. `CheckBoxWidget` 누름도 통지한다.
- 양방향: 위젯 쪽 변경이 모델로 가고, 모델 변경이 위젯으로 간다(순환 없음).
- 기존 `WidgetPropertyBindingTests`의 모델 형식 필드에 `Notify`를 붙여 그대로 지나야 한다.
- `ObjectRegistry` 구독 수: 화면을 해제하면 0이다(구독이 남지 않는다).

### 40.6 구현 중 정한 것(개정 2)

1. **통지 대상 필드**: 40.1 표에 더해 이름 통지를 하던 나머지도 `Notify`로 바꿨다 — `TextLabelWidget`·`RichTextBlockWidget`·`MarkdownWidget`의 `text`·`ellipsis`·`selectable`·`fontSize`, `EditableTextWidget`의 `password`·`fontSize`·`hintText`·`errorText`·`selectAllOnFocus`·`selectAllOnCommit`·`revertOnEscape`. 실패 로그는 `Widget::LogNotifyFailure`(protected — Warning, 필드 값은 이미 바뀌었다)다. `NotifyChanged`를 쓰는 번역 단위는 그 클래스의 생성 헤더를 include한다.
2. **구독은 게시 뒤**: 통지 구독은 살아 있는 객체만 받으므로(CN-D5) 템플릿 생성 중 `WidgetModelConnections::Add`·`AddTwoWay`는 연결을 쌓아 두고, `WidgetTemplate::Instantiate`가 `Commit` 뒤 `Activate()`로 구독한다(실패하면 생성 실패).
3. **Bind 순서**: 구독을 먼저 걸고(Notify가 아닌 원천은 첫 값 전에 InvalidArgument) 첫 값을 적용한다. 첫 적용이 실패하면 구독을 지우고 그 오류다.
4. **묶음 소멸·Unbind**: `WidgetFieldBindings`가 연결 목록을 쥐고 소멸자가 모두 `Unsubscribe`한다. 통지 안의 Unbind(대상 사라짐)는 연결을 목록에서 빼고 바로 돌아간다(구독 delegate가 연결을 잡고 있다 — CN-D7). `BindingCount()`는 시험·진단용이다.
5. **시험**: `UiWidget_FieldBindingUpdatesLiveElementAfterNotificationAndDetaches`(경로 쓰기 통지·Unbind 뒤 무반응·Notify가 아닌 필드 InvalidArgument·구독 수), `UiWidget_WidgetSetterNotifiesBoundFieldsOnlyOnChange`(setter 통지·같은 값 무통지·묶음 소멸 뒤 무반응), 기존 `UiWidget_AssetViewModelInitializesBeforePublicationAndTracksNativeSetters`(양방향 — 게시 뒤 구독).

### 40.7 리뷰 반영(개정 3)

1. **빠진 통지**: `VectorInputBoxWidget::SetComponent`(성분 통지 helper `NotifyComponent` — 사건 경로와 공용), `RadialSliderWidget` 사건 경로·`SetLimits` 자름·`SetValue`(Element 먼저 바꾸고 성공하면 필드·통지 — 실패하면 둘 다 그대로), `SliderWidget::SetRange` 자름(Element 먼저), `MarkdownWidget`·`RichTextBlockWidget`의 `text`·`fontSize`.
2. **검증이 Notify를 본다**: once가 아닌 바인딩은 원천 필드가 Notify여야 하고, 양방향은 대상 필드도 Notify여야 한다(`ValidateWidgetPropertyBinding` — 자산 컴파일에서 InvalidArgument). 손으로 적던 `notifies` 표는 지웠다(스키마 `NotifyIndex` 하나가 기준).
3. **Activate는 원자적**: 모두 걸거나 하나도 걸지 않고, 실패하면 `Instantiate`가 게시된 화면의 파괴를 요청하고 실패를 돌려준다.
4. **죽은 원천 정리**: 원천이 파괴되면 Registry 구독은 사라지므로(CN-D11) 연결은 다음 Bind·SubscribeField에서 정리하고(`PruneDead`), `BindingCount`는 살아 있는 원천만 센다.
5. **전달 중 묶음 파괴**: 구독 delegate가 생존 표지를 약하게 잡고, setter가 묶음을 부쉈으면 묶음에 닿지 않는다.
6. **ComboBox 이중 통지 제거**: 위젯이 있고 선택이 해제되면 Element 사건 처리만 알린다.
7. **UE 기준 보강**: `visibility`·`toolTipText`·`fillColor`를 Notify로(위 표).
8. **문맥 계약**: 위젯 setter의 통지는 지금 걸린 `ObjectAccessScope`를 쓴다(CN-D8). UI 위젯은 자기 Registry의 scope(또는 scope 없음 — 소유 문맥) 안에서 바꾼다. 다른 Registry scope 안에서 바꾸면 통지가 WrongContext로 빠지고 Warning이 남는다(바인딩 전달은 소유 문맥이다).
9. **시험**: `WidgetNotifyTests.cpp` — setter·범위 자름 통지(벡터 성분·원형 슬라이더·슬라이더), Element 사건(체크 상자 누름) 통지, 양방향 기본 역방향(경로 쓰기)·Registry 구독 수 0, 대상·원천이 사라진 연결 정리, Notify가 아닌 원천 바인딩의 컴파일 거부. `UiWidget_WidgetSetterNotifiesBoundFieldsOnlyOnChange`에 Registry 구독 수 0 단언.
