## 24. 숫자 입력(UW4n — 9.1절)

9.1절 UW4n(사용자 요청 2026-11-26 — "숫자로도 입력되고 컨트롤 안에서 마우스 드래그로 min/max 범위 내에서 조절되는 것")의 세부 설계다. UE `SSpinBox`·`SNumericEntryBox`·`SNumericVectorInputBox`(`SVectorInputBox`)·`INumericTypeInterface`·`FBasicMathExpressionEvaluator`·`FUnitConversion` 수준으로 만든다. 근거는 UE 5.8 로컬 클론이다(Slate/Public/Widgets/Input/SSpinBox.h·Private/.../SSpinBox.cpp·SNumericEntryBox.h·SVectorInputBox.h·NumericTypeInterface.h, Core/Private/Math/BasicMathExpressionEvaluator.cpp·UnitConversion.cpp, SlateCore/Private/Styling/StarshipCoreStyle.cpp 611–645행). 순서는 24.9절이다.

### 24.1 지금 상태

- `SpinBox`(Frame 파생, float)는 끌기·위아래 키·글자 입력(버퍼 직접 편집)이 있다. 모양은 어두운 단색 바탕이고 고정 크기 72×24다. 스타일·채움 막대·슬라이더 범위·지수·배수 키·휠·커서 숨김이 없다.
- 표시 글자는 호출자 caption delegate가 shaping한다(편집기가 아니다). 수식·단위·여러 값 미정 표시가 없다.
- 커서 잠금 계약(23.5절 — `PointerReply::lockCursor`·`PointerEvent::delta`·`releaseCursorAt`)과 편집 텍스트(22장)가 이제 있다. 이 장은 그 둘 위에 선다.

### 24.2 숫자 형식·해석(`NumericFormat` — UE `TDefaultNumericTypeInterface`)

- 위치: `UiFramework/Numeric/`(UI 밖에서 쓸 일이 생기면 그때 옮긴다 — Core에는 수학·컨테이너만, 4장).
- **값 표현**: 값은 `double`이고, 형식 `NumericKind`(`Float`·`Double`·`Int32`·`Int64`·`UInt32`·`UInt64` 등 UE 인스턴스 목록과 같다)가 반올림·범위를 정한다. 정수 형식은 `RoundIfIntegerValue`처럼 `Floor(v + 0.5)` 뒤 형식 범위로 자른다. 64비트 정수는 2^53을 넘으면 double 정밀도를 넘는다 — UE도 같은 double 경로라 같은 한계다(`SSpinBox::InternalValue`가 double).
- **문자열로**(`ToString`): 묶음 기호 없음, 소수 자리 최소·최대(`MinFractionalDigits` 기본 1·`MaxFractionalDigits` 기본 6 — UE `DefaultMinFractionalDigits`·`DefaultMaxFractionalDigits`), 정수 형식은 소수 없음, 거의 정수 표시(`IndicateNearlyInteger`, 기본 끔 — 자른 값이 정수와 거의 같지만 같지 않으면 소수 뒤에 "..."를 붙인다, UE FastDecimalFormat 517–597행: 1e-16이 "0.0"으로만 보여 0으로 오해하지 않게)를 따른다. 지역화 숫자 규칙은 지금 고정 "." 소수점이다(UE는 `ShouldUseLocalizedNumericInput` 설정 — 지역화 단계에서 더한다).
- **문자열에서**(`FromString(text, existing)`): (1) 전체가 숫자면 그 값, (2) 아니면 수식으로 계산(24.3절), (3) 실패면 없음(값을 바꾸지 않는다). 결과는 형식 범위로 자른다.
- **입력 가능 글자**(`IsCharacterValid`): `0-9 ( ) - + = \ / . , * ^ %`와 공백, 단위 입력이면 단위 글자(24.4절). 편집 중 잘못된 글자가 들어오면 그 앞까지만 남긴다(UE `TextField_OnTextChanged`).

### 24.3 수식(`NumericExpression` — UE `FBasicMathExpressionEvaluator`)

- 문법은 UE 그대로다: 숫자, `( )`, 앞 단항 `+ - sqrt`, 이항 `^`(우선순위 3), `* / %`(4, 왼쪽 결합), `+ -`(5, 왼쪽 결합). 공백은 무시한다.
- **상대 입력**: 처음이 `+= -= *= /=`이면 지금 값을 앞에 넣는다("*=2" → 지금 값 × 2).
- 오류: 0으로 나눔·0으로 나머지·문법 오류는 실패(값 유지). UE는 `sqrt`·`^`·`%`를 float로 계산한다(`@TODO FLOATPRECISION`) — Rocks는 double로 계산한다(UE보다 정확 — 결과 차이는 float 반올림만큼).
- 재귀 깊이·토큰 수 상한(`MaxNumericExpressionTokens` 256)을 둔다 — 붙여 넣은 긴 글자가 스택을 넘지 않게.

### 24.4 단위(`NumericUnit` — UE `EUnit`·`FUnitConversion`·`TNumericUnitTypeInterface`)

- 단위 목록·순서는 UE `EUnit` 전체(길이·각·속도·각속도·가속도·온도·질량·밀도·힘·토크·충격량·위치 충격량·소리·주파수·데이터 크기·광속·광도·조도·휘도·노출·시간·픽셀 밀도·배수·응력)와 `Unspecified`이고, 종류는 `NumericUnitType`이다. 표시 글자(UE `DisplayStrings` — µm·°·cm/s²·°C·KiB 등, UTF-8)와 입력 별칭(UE `ParseCandidates` — 이름·기호·µ/² 대체 글자)은 UE 표 그대로다.
- **계수**(UE `*UnificationFactor`): 종류마다 기준 단위로 곱했다가 대상 기준의 역수를 곱한다. 온도는 켈빈을 거치는 오프셋 변환이다. 소리·충격량·광도·조도·휘도·픽셀 밀도·노출은 같은 종류 안에서도 바꾸지 않는다(UE와 같다). UE가 float 리터럴이나 근사로 둔 값은 정확한 값으로 둔다: 인치 0.0254 m(UE `1/39.3700787`), cm/s² 0.01(UE `0.01f`). cm↔m 계수는 Core `UnitConversion.h`의 `CentimetersPerMeter`를 쓴다(중복 금지).
- **가장 알맞은 단위**(UE `QuantizeUnitsToBestFit`·`GetQuantizationBounds`): 미터 길이·영국식 길이·미터 질량·영국식 질량·밀도·주파수·데이터 크기·시간(µs부터)·응력 묶음 안에서, 절댓값이 1보다 크면 위 단위로, 1 이하면 아래 단위로 옮긴다. UE는 rpm이 주파수 묶음 계산에서 잘못된 자리를 읽는다 — Rocks는 rpm을 옮기지 않는다.
- **단위 수식**(UE `FUnitExpressionParser` — 24.3절 수식과 다른 문법): 숫자(+ 공백 + 단위), `( )`, 단항 `+ -`, `* /`, `+ -`, 처음 `+= -= *= /=`(지금 값은 기본 단위 값). 단위 글자는 숫자 뒤에서 대소문자 무시로 가장 긴 별칭과 맞춘다("5min"은 분, "5m"은 미터).
  - 더하기·빼기: 한쪽만 단위가 없으면 그쪽을 기본 단위로 보고, 호환되면 왼쪽 단위로 바꿔 더한다. 호환되지 않으면 오류다.
  - 곱하기: 둘 다 단위면 오류, 결과는 단위 있는 쪽. 나누기: 오른쪽이 단위면 오류, 0이면 오류.
  - UE 단위 수식은 이항 연산이 오른쪽 결합이라("10 - 4 - 3" → 9) 결함이다 — Rocks는 왼쪽 결합이다. `^ % sqrt`는 단위 수식에 없다(UE와 같다).
  - 결과에 단위가 없으면 기본 단위다(UE `TryParseExpression`).
- **칸의 단위**(UE `TNumericUnitTypeInterface`): `NumericUnitOptions` — 값이 저장된 단위(`underlying`, 기본 `Unspecified`), 고정 표시 단위(`display`, Optional), 가장 알맞은 단위로 표시(`bestFit`). 고정 표시 단위는 저장 단위와 호환되어야 한다 — `SetUnits`는 호환되지 않으면 `InvalidArgument`다(UE `FixedDisplayUnits`는 조용히 무시한다). Widget 층 setter도 같은 검사로 거부하고, setter를 거치지 않은 직렬화 값은 경고 로그를 남기고 저장 단위로 보인다.
  - 글자로: 단위가 `Unspecified`면 24.2절 그대로. 아니면 표시 단위(고정 → 가장 알맞은 → 저장 단위 순)로 바꿔 "값 + 공백 + 기호"다("100 cm"). 정수 형식이라도 다른 단위로 바꿔 보이면 소수를 남긴다(500 m를 km로 → "0.5 km". UE는 정수로 잘라 "0 km" — `ToString`이 형식 값으로 바꾼다).
  - 글자에서: 단위가 `Unspecified`면 24.2절. 아니면 단위 수식을 표시 단위(고정 또는 저장 단위)를 기본으로 계산하고, 결과를 저장 단위로 바꾼다. 호환되지 않으면 실패다. 정수 형식에도 double로 계산한 뒤 반올림한다("0.5km"를 m 정수 칸에 → 500).
  - 칠 수 있는 글자는 탭 말고 모두다(UE `IsCharacterValid` — 단위 글자).
  - **단위 숨김**(`hideUnits`, 2026-12-14 — 15장 G1, UE에 없는 보강): 저장 단위는 두되 기호를 보이지 않는다. UE는 단위 표시를 끄면 칸의 단위를 `EUnit::Unspecified`로 두어 "1m" 같은 단위 입력을 받지 않는다(ComponentTransformDetails.cpp 147행, NumericUnitTypeInterface.inl 59–63·102행).
    - 글자로: 저장 단위 값을 24.2절 형식 그대로 쓴다(변환·기호 없음).
    - 글자에서: 24.2절 해석을 먼저 한다. 그래서 단위 없는 칸이 받던 수식(`^ % sqrt` 포함 — 단위 수식에는 없다)을 그대로 받는다. 그것이 실패하면 저장 단위를 기본으로 단위 수식을 계산한다(cm 칸에 "1m" → 100, "2^3" → 8). 둘 다 실패하면 단위 수식의 오류다. 칠 수 있는 글자는 단위 글자(탭 말고 모두)다.
    - 규칙: 저장 단위가 있어야 하고, 고정 표시 단위(`Unspecified` 밖)나 가장 알맞은 단위와 함께 쓰지 않는다. 함께 쓰면 보이는 숫자의 단위가 숨어 버린다. 어기면 `SetUnits`가 `InvalidArgument`다. 검사는 `IsNumericUnitOptionsValid` 하나가 맡는다(고정 표시 단위 호환 검사 포함).
- 전역 단위 설정(UE `FUnitSettings` — 표시 여부·종류별 표시 단위)은 에디터 설정과 함께 둔다(UW4h 이후). 지금은 칸마다 정한다.

### 24.5 스핀 상자(`SpinBox` 다시 만들기 — UE `SSpinBox`)

- **구조**: Element 파생이다. 바탕(스타일 brush)과 채움 막대를 직접 그리고, 자식은 `EditableText` 하나다(UE는 `STextBlock`과 `SEditableText`를 바꿔 보인다 — Rocks는 편집기 하나로 표시·편집을 함께 한다: 표시 모드는 읽기 전용·`HitTestInvisible`(누름은 스핀 상자가 받고 Tab 탐색에서도 빠진다)·표시 글자, 글자 모드는 `Visible`·편집 가능·초점·전체 선택). 생성자는 편집 텍스트처럼 `TextShaper`와 `Platform`을 받고 `Initialize(글자 크기)`로 편집기를 만든다. 값은 double이고 `NumericKind`가 형식이다. caption delegate는 없앤다(하위 호환 없음).
- **스타일 `SpinBoxStyle`**(UiCore, 핵심 키 "SpinBox"·"NumericEntrySpinBox"·"NumericEntrySpinBox_Dark" — StarshipCoreStyle 614–640행):
  - 바탕 RB(Input, 4, InputOutline, 1)·올림 RB(Input, 4, Hover, 1)·활성 RB(Input, 4, Primary, 1).
  - 채움: 활성 RB(Primary, 4, 투명, 1)·올림 RB(Hover, 4)·비활성 RB(Dropdown, 4).
  - 화살표 이미지 없음, 전경 ForegroundHover, 글자 여백 (7, 2.5, 7, 2.5), 안쪽 여백 1.
  - `_Dark`: 활성 채움 Hover·비활성 채움 Secondary·글자 여백 0, 활성 바탕 없음(올림 바탕을 쓴다).
  - 앱 스타일 "SpinBox"를 따르고 `SetSpinBoxStyle`이 명시하면 고정한다(23장 규칙).
- **인자 기본값**(UE `SSpinBox::FArguments`): 값 0, 값 범위 없음(형식 최소·최대), 슬라이더 범위 없음, Delta 0, Shift ×10·Ctrl ×0.1·Shift+Alt ×100·Ctrl+Alt ×0.01, 선형 감도 없음, 슬라이더 지수 1(중립값 없음), 휠 켬, 키마다 값 알림 끔, 내용 여백 (2, 1), 확정 때 초점 지우기 끔, 확정 때 전체 선택 켬, 최소 원하는 폭 0, 왼쪽 정렬, Esc 되돌림 켬.
- **그리기**(UE `OnPaint`): 활성(끌기 또는 글자 모드)·올림·보통 바탕. 양쪽 끝이 슬라이더나 값 범위로 정해지면 채움 막대(UE `bUnlimitedSpinRange`는 값 범위 둘 다 또는 슬라이더 범위 둘 다일 때만 막대를 그린다 — 최소 값 + 최대 슬라이더 같은 섞인 조합도 막대를 그리는 Rocks 보강): 값을 Delta에 맞춘 뒤 비율 `Fraction(값, 최소, 최대)`, 지수 ≠ 1이면 `1 - (1 - f)^지수`(중립값이 범위 안이면 양쪽 로그 곡선 — `SpinBoxComputeExponentSliderFraction`), 폭 × 비율에서 안쪽 여백을 뺀 크기, 글자 모드에서는 그리지 않는다. 채움 brush는 UE처럼 투명 1 px 외곽선의 둥근 상자다(`FSlateRoundedBoxBrush(색, 4, Transparent, 1)` — 둥근 상자 셰이더가 외곽선 띠만큼 채움을 안으로 줄여, InsetPadding 1과 함께 바탕 테두리에서 2 px 띄운다. 외곽선 없이 그리면 테두리에 붙는다 — 사용자 확인 2026-11-30).
- **끌기**(UE `OnMouseButtonDown·Move·Up`):
  - 왼쪽 누름: capture, 초점(Mouse), 끈 거리 0, 끌기 전 값 저장. 커서는 끌기가 시작될 때 잠근다(`lockCursor` — 23.5절, UE는 누름에서 `UseHighPrecisionMouseMovement`). 끌기 문턱(`PointerDragThreshold`)을 넘으면 끌기 시작(`OnBeginSliderMovement`).
  - 이동: 단계 = (범위 ≤ 10이면 0.1, 아니면 1) × 배수 키. 슬라이더 범위가 있으면 채움 비율에 `delta.x × 단계`를 더해(최소 폭 100) 값으로 되돌린다(지수 역함수 포함). 범위가 없으면 선형 감도·Delta가 있으면 `|dx| / 감도 × Delta^지수 × 단계`, 없으면 `|dx| / 폭 × clamp(|끌기 시작 값|, 1, 형식 최대)^지수 × 단계`(상한은 UE `numeric_limits::max` — 값 최대는 음수일 수 있어 쓰지 않는다). 크기는 끌기를 시작할 때의 값으로 고정한다 — UE는 끄는 동안의 값(`InternalValue`)을 써서 끌수록 빨라진다(기하급수, 사용자 확인 2026-11-29 "점점 빨라져 제어가 안 됨"). 시작 값 기준이면 한 번 끄는 동안 속도가 일정하고 값 크기에 맞춘 속도는 그대로다(Rocks 보강). 슬라이더 범위·값 범위로 자른다. Alt는 동적 슬라이더 범위(UE `SupportDynamicSliderMaxValue`)를 늘린다.
  - 놓음: 끌었으면 Delta에 맞추고(배수 키를 누른 채면 맞추지 않음) 값 범위로 다시 잘라 확정(`OnValueCommitted(Enter)`, 맞춘 값이 바뀌었으면 `OnValueChanged`, `OnEndSliderMovement`). 커서는 누른 자리로 되돌린다(`releaseCursorAt` — UE `SetMousePos(CachedMousePosition)`). 끌지 않았으면 글자 모드로 들어가 편집기에 초점을 준다.
  - 끌기 중 Esc는 끌기 전 값으로 되돌리고 capture·커서 잠금을 푼다(UE `OnKeyDown` Escape — `Application::ReleasePointerCaptures`). 포인터 취소와 capture 잃음(창 초점 잃음)도 같은 되돌림으로 committed(Spin)·`OnEndSliderMovement` 짝을 맞춘다(UE는 capture 잃음 때 알리지 않는다 — 끌기 시작만 받은 구독자가 끝을 받게 한 Rocks 보강).
  - 끄는 중 바깥에서 같은 값을 다시 주면(`SetValue` — 바인딩 되돌림) 누적값을 지우지 않는다(UE `CachedExternalValue` 비교).
  - 실효 범위(비운 값 끝은 형식 범위, 비운 슬라이더 끝은 값 범위)가 뒤집히는 설정(값 범위·슬라이더 범위·형식)은 `InvalidArgument`다(자르기 최소 > 최대 방지).
  - 커서 모양: 끌기 꺼짐 기본, 끄는 중 없음, 평소 좌우 크기 조절(UE `OnCursorQuery`). 글자를 고치는 동안에도 글자 둘레는 좌우 크기 조절이다.
  - 펜·터치는 같은 끌기다(커서 잠금 없이 위치 차이 — Rocks 보강, UE는 마우스만 이동량을 쓴다).
- **키**(UE `OnKeyDown`): 위·오른쪽 = +Delta(없으면 기본 단계 × 배수), 아래·왼쪽 = −, 확정(`ArrowKey` — 슬라이더 범위로 자르고 Delta에 맞춤) 뒤 표시 모드. 글자 모드에서는 위·아래를 키 미리보기(`OnPreviewKeyChord`)로 편집기보다 먼저 받는다(Rocks 한 줄 편집기는 위·아래를 navigation 응답으로 바꿔 라우팅을 멈춘다 — UE는 처리되지 않은 키가 `SSpinBox`로 올라온다. 좌우는 caret 이동이라 편집기에 둔다). 글자 모드였으면 편집기가 쥔 초점을 스핀 상자로 되돌리고(다시 글자 모드로 들어가지 않는다), 그 뒤 편집기가 늦게 내는 확정은 버린다(반올림된 표시 글자를 다시 확정하지 않는다). Enter는 글자 모드. 초점이 Navigation·직접 지정으로 오면 글자 모드(UE `OnFocusReceived`).
- **휠**(UE `OnMouseWheel`): 켜져 있고 끄는 중이 아니며 글자 모드 초점일 때만. 단계는 `WheelStep` 또는 기본 단계(실수이고 범위 ≤ 10이면 0.1) × 배수.
- **글자 모드**: 편집기 글자는 값 문자열(표시 delegate와 따로 — UE `OnEditEditableText`). 잘못된 글자는 앞까지만. Enter 확정은 글자 모드를 유지하고(전체 선택), 초점 잃음 확정은 표시 모드로 돌아간다. 확정 값은 `FromString`(수식·단위)이고 값 범위로 자른다. 고치지 않은 글자를 확정하면 글자를 읽지 않고 지금 값을 그대로 확정한다(2026-12-23). 표시 글자는 반올림한 것이라, 칸을 눌렀다 떼기만 해도 값이 바뀌고 undo가 생겼다(UE는 바뀐다). Esc는 되돌림(편집 텍스트 22장). 고치던 값이 밖에서 바뀌면 `RevertText`로 치던 글을 버린다: 새 값의 글을 전체 선택으로 보이고, Esc가 되돌릴 글도 이것이 된다. 부르지 않으면 초점을 잃을 때 옛 글이 새 값을 덮는다. `NumericEntryBox::RevertText`는 스핀과 글자 칸을 모두 되돌린다.
- **확정 규칙**(UE `CommitValue`): Spin·ArrowKey는 슬라이더 범위로, 모두 값 범위로 자른다. Spin·ArrowKey(또는 `AlwaysUsesDeltaSnap`)는 그 뒤 Delta에 맞춘다(그래서 슬라이더 범위는 넘을 수 있다 — UE와 같다). 맞춘 값은 값 범위로 다시 자른다(UE는 맞춘 값이 값 최대를 넘는다 — 결함). TypeIn·ArrowKey는 `OnValueCommitted`, 모두 `OnValueChanged`. 바인딩된 값이 끄는 사이 바깥에서 바뀌면 그 값을 따른다.
- **표시**: `OnGetDisplayValue`가 있으면 그 글자(단위 표시 포함), 없으면 `ToString`. 최소 원하는 폭(`MinDesiredWidth`)·정렬.
- **값 계약 이름**: `SpinCommitReason`은 `Enter`·`FocusLost`(글자 입력 확정 — UE `ETextCommit::OnEnter`·`OnUserMovedFocus`)·`Spin`(끌기 놓음)·`ArrowKey`(위아래 키)로 넓힌다. Widget 층 `WidgetSpinCommitReason` 미러도 같이 바꾼다.
- **뒤로 미룬 것**: 정렬(UE `Justification`)은 편집 텍스트(22장)가 정렬을 얻을 때 함께 한다(지금 편집 텍스트는 왼쪽 정렬뿐). 동적 슬라이더 범위(UE `SupportDynamicSliderMaxValue`·`MinValue` — Alt 끌기·확정으로 범위를 늘림)는 UW4n7이다.

### 24.6 숫자 입력 칸(`NumericEntryBox` — UE `SNumericEntryBox`)

- **구조**(UE `Construct` 255–440행): Element 파생, 자식은 [바깥 레이블] [토글 체크 상자] [칸] 차례이고 칸은 스핀 상자(`AllowSpin`)와 편집 텍스트 상자(늘 만든다)가 겹치며, 안쪽 레이블이 그 위에 놓인다. `Initialize(글자 크기, allowSpin)`로 만든다(`AllowSpin` 기본 끔 — UE).
- **값**은 Optional이다. 있고 스핀이면 스핀이 보이고 상자는 접힌다. 없거나 스핀이 아니면 상자가 보인다. 미정이면 상자 글자는 미정 문자열(기본 "---", UE `DefaultUndeterminedString`)이다(UE `Tick`·`OnGetValueForTextBox`). 상자가 초점을 가진 동안에는 글자를 바꾸지 않는다(치는 중).
- **상자 경로**(UE `OnTextChanged`·`OnTextCommitted`·`SendChangesFromText`): 글자가 바뀌면 읽히는 값으로 `OnValueChanged`, 확정이면 `OnValueCommitted`(Enter·FocusLost). 미정이고 `OnUndeterminedValueCommitted`가 있으면 그것을 부른다(글자 그대로). 그 delegate는 처리했는지를 돌려주고, 거짓이면 읽어 값으로 확정한다(Widget 층은 구독이 없을 때 거짓 — 24.8절). 치는 동안은 따로인 `OnUndeterminedValueChanged`(글자 그대로, 처리했는지를 돌려줌)로 판단한다 — 묶이지 않았거나 거짓이면 미정이어도 `OnValueChanged`를 낸다(UE `OnTextChanged`는 확정용이 아니라 변경용 delegate로 판단한다). 읽기는 24.4절 `ParseNumberWithUnit`이고 값 범위로 자른다. 상자는 "NormalEditableTextBox" 스타일 편집 텍스트 상자다(UE는 `SEditableText` + 상자 스타일 `SBorder` — Rocks `EditableTextBox`가 같다).
- **확정 때 비운 값.** 스핀 칸은 확정을 알린 뒤 바뀐 값을 한 번 더 알린다(UE `CommitValue`와 같은 순서). 확정을 받은 쪽이 `SetValue({})`로 값을 비웠으면 뒤의 알림이 그 값을 되살리지 않는다. UE는 값을 묻는 속성이라 이 상태가 없다.
- **스핀 경로**: 범위·슬라이더 범위·Delta·자릿수·형식·단위·배수·감도·지수·휠·키마다 알림·최소 폭은 스핀으로 넘기고, 스핀 사건(`OnValueChanged`·`OnValueCommitted`·끌기 시작·끝)을 그대로 내보낸다. 스타일은 "NumericEntrySpinBox"다.
- **레이블**: 호출자가 만든 요소를 바깥(기본 — 칸 왼쪽 별도 칸, 세로 가운데 — UE 기본은 Fill이라 글자가 위로 붙는다) 또는 안쪽(칸 위 왼쪽에 겹침, 세로 채움 — UE `LabelVAlign` 기본 Fill)에 둔다. 여백 기본 (3, 0)(UE `LabelPadding`). 만들기 도우미:
  - `MakeLabel(글자, 전경, 바탕)`: 둥근 바탕(RB(바탕, 3) — UE 꾸밈 `Common/TextBoxLabelBorder` png 대신 Rocks가 그린다) 위 글자, 여백 (1, 0, 6, 0), hit 투명(UE `BuildLabel`).
  - `MakeNarrowColorLabel(색)`: 폭 2 세로 막대(RB(색, 1), 칸 높이 — UE `NarrowDecorator` 2×16 SVG를 칸 높이로 늘린 것과 같다), hit 투명(UE `BuildNarrowColorLabel`).
- **토글**(`DisplayToggle` — 체크 상자, 여백 (1, 0, 1, 0)): 끄면 스핀·상자를 비활성으로 만들고 `OnToggleChanged`를 부른다(UE `HandleToggleCheckBoxChanged`).
- **툴팁**: 앞말(`SetToolTipPrefix` — UE `ToolTipTextFormat` "X: {0}")과 값 글자, 범위가 둘 다 있으면 " (최소 – 최대)"를 붙인다(Rocks 보강). 거의 정수 표시("...")면 "Exact value: " + 지수 표기를 보인다(UE `NearZeroWarning_ToolTip`).
- 기본은 UE `SNumericEntryBox` 값이다: 값 범위 형식 최소·최대, 슬라이더 범위 0–100(스핀일 때), 휠 켬, 최소 폭 0, 배수 Shift ×10·Ctrl ×0.1.

### 24.7 벡터 입력(`VectorInputBox` — UE `SNumericVectorInputBox`, SVectorInputBox.h)

- **구조**(UE `Construct`·`ConstructComponent`): Element 파생, 성분 2–4개(X·Y·Z·W)마다 `NumericEntryBox`를 가로로 같은 폭씩 나눠 둔다(UE `SHorizontalBox` 기본 슬롯 — 채움 1, 사이 여백 없음). 성분 칸은 레이블 안쪽·여백 (3, 3, 3, 3)(UE `LabelPadding(FMargin(3))`)·미정 글자 "Multiple Values"·툴팁 앞말 "{이름}: "이다. `Initialize(글자 크기, VectorInputOptions)`로 만든다.
- **`VectorInputOptions`**(UE 인자 기본값): `componentCount` 3(2–4, 밖이면 InvalidArgument), `allowSpin` 끔, `colorAxisLabels` 끔(UE `bColorAxisLabels`), `swizzle` {0, 1, 2, 3}(UE `Swizzle` — 표시 순서 i번째 칸이 성분 swizzle[i]다. 성분 수 안의 순열이 아니면 InvalidArgument — UE는 `ensure`만 하고 칸을 빠뜨린다), `displayToggle` 끔.
- **축 색**(`colorAxisLabels`면 성분마다 `MakeNarrowColorLabel`): UE `AxisDisplayInfo::GetAxisColor` 기본값 X (0.594, 0.0197, 0)·Y (0.1349, 0.3959, 0)·Z (0.0251, 0.207, 0.85), W는 UE `LilacLabelBackgroundColor` (0.8, 0.121, 0.8)(선형). 상수 `AxisColorX`·`AxisColorY`·`AxisColorZ`·`AxisColorW`(`UiFramework/Controls/AxisColors.h`). 성분 이름 기본은 "X"·"Y"·"Z"·"W"다. `SetComponentName`·`SetComponentColor`로 바꾼다(색은 colorAxisLabels일 때 막대를 다시 만든다).
- **값**: 성분마다 Optional(`SetComponent(i, Optional<double>)` — 여러 대상을 골라 값이 다르면 비움, UE 성분별 `X`·`Y`… 속성) 또는 한꺼번에(`SetVector(Span<const double>)` — 수가 맞지 않으면 InvalidArgument). `Component(i)`, `IsDetermined()`(모든 성분이 값 있음).
- **설정**(모든 성분 또는 성분별): 값 범위·슬라이더 범위(성분별 — UE `MinVector`·`MaxVector`·`MinSliderVector`·`MaxSliderVector`), `SetSpinDelta`(기본 1 — UE `SpinDelta`), `SetLinearDeltaSensitivity`(기본 1, 스핀일 때), 형식(`SetNumericKind`·`SetFractionalDigits`·`SetUnits`). 성분 칸은 숫자 입력 칸 기본 슬라이더 범위(0–100)를 비우고 시작한다 — 범위 없는 끌기다(UE `ConstructComponent`가 빈 `TOptional`을 넘긴다).
- **사건**(성분 번호를 싣는다 — UE 성분별 delegate 넷을 하나로):
  - `SetOnComponentChanged(i, 값)`·`SetOnComponentCommitted(i, 값, 이유)`·`SetOnDragBegin(i)`·`SetOnDragEnd(i, 값)`·`SetOnToggleChanged(i, 켬)`.
  - `SetOnVectorChanged(Span 값)`·`SetOnVectorCommitted(Span 값, 이유)`: 모든 성분이 값이 있을 때 성분 사건 뒤에 부른다(UE `OnVectorChanged`·`OnVectorCommitted`).
- **비율 고정**(UE `ConstrainVector`, `FOnConstrainVector(성분, 옛 벡터, 새 벡터&)`): `SetConstrain(Delegate<void(uint32 성분, Span<const double> 옛, Span<double> 새)>)`. 모든 성분이 값이 있을 때 성분이 바뀌면 새 벡터(그 성분만 바꾼 것)를 delegate가 고치고, 상자가 다른 성분 칸의 값을 스스로 맞춘 뒤 성분 사건(고친 값)·벡터 사건을 낸다. 바뀐 성분 자신은 확정 때만 고친 값으로 맞춘다(끄는 동안 스핀 누적값을 지킨다 — UE `SSpinBox`도 끄는 동안 바깥 값을 읽지 않는다). 칸이 형식·범위로 자른 값을 알린다. UE는 속성 바인딩이라 호출자가 다음 Tick에 값을 다시 준다. Rocks는 값을 들고 있으므로 상자가 바로 맞춘다(다른 칸이 한 프레임 늦지 않다). 미정 성분이 있으면 delegate를 부르지 않는다(UE와 같다).
- **토글**: `displayToggle`이면 성분마다 토글이다(UE `ToggleXChecked`…). `SetComponentToggle(i, 켬)`·`IsComponentToggleChecked(i)`.
- 성분 칸은 `Entry(i)`(성분 번호, swizzle과 무관)로 꺼낸다(시험·세부 설정).

### 24.8 갤러리와 Widget 층

- **갤러리** Widgets 탭 "Numeric Input" 묶음(UE 갤러리 Spin Box 행과 같은 자리). 값은 옆 레이블에 보인다(16장 원칙). 이름 열은 Rocks 이름이다.
  - 행: 정수, 실수(소수 2자리), 슬라이더 범위 채움(0–100), 지수 슬라이더(지수 3), 단위(cm·°·%), 바깥 글자 레이블, 축 색 벡터(X·Y·Z, 스핀), 여러 값 미정(Y 미정), 토글, 비율 고정(벡터 — 한 성분을 바꾸면 비율대로).
  - self-test(16.8절): 정수 스핀 칸을 오른쪽으로 끌면 값이 커진다. 실수 칸에 글자 "10+5*2"를 치고 Enter면 값이 20이다.
- **`SpinBoxWidget`**(UMG `USpinBox` 대응, 새 계약 — 하위 호환 없음)
  - 값은 float다(UMG `USpinBox`와 같고, Widget 사건 서명 `Number`를 Slider·ScrollBar와 함께 쓴다. 정밀 값이 필요한 에디터 부품은 double인 Element 층을 바로 쓴다). 옛 `minimum`·`maximum`·`step`·`snapToStep`·`SetLimits`는 지운다.
  - 속성과 기본값(UMG 생성자 값):
    - `value` 0, `minFractionalDigits` 1, `maxFractionalDigits` 6, `delta` 0, `alwaysUsesDeltaSnap` 끔, `sliderEnabled` 켬, `sliderExponent` 1, `minDesiredWidth` 0, `clearKeyboardFocusOnCommit` 끔, `selectAllTextOnCommit` 켬.
    - 범위는 UMG `bOverride_*`처럼 켬 표지와 값 쌍이다: `hasMinValue`·`minValue`, `hasMaxValue`·`maxValue`, `hasMinSliderValue`·`minSliderValue`, `hasMaxSliderValue`·`maxSliderValue`(모두 끔·0).
    - Rocks 추가(UE `SSpinBox` 인자): `wheelEnabled` 켬, 단위 `unit`·`displayUnit`(기호 글자 "cm"·"deg" — `NumericUnitFromString`, 빈 글자면 없음)·`bestFitUnit` 끔. 모르는 기호는 Element를 만들 때 경고 로그를 남기고 단위 없이 둔다(조용히 넘기지 않는다).
  - 사건(서명은 지금 그대로): `valueChanged(value)`·`valueCommitted(value, reason)`·`dragBegin`·`dragEnd(value)`.
  - 모양은 "SpinBox" 스타일이다(UMG `WidgetStyle` 기본 — 런타임 스타일).
- **`NumericEntryBoxWidget`**(에디터 `SNumericEntryBox` 대응 — UMG에 없음)
  - 속성: `hasValue`·`value`(값이 없으면 미정), `allowSpin` 끔, 범위 넷(위와 같은 쌍 — 슬라이더 범위를 정하지 않으면 24.6절 기본 0–100), `delta` 0, 자릿수 1–6, `undeterminedText` "---", `label`(빈 글자가 아니면 바깥 글자 레이블 — `MakeLabel`, 전경 Foreground·바탕 Input), 단위 셋.
  - 사건: `valueChanged`·`valueCommitted`·`dragBegin`·`dragEnd`·`undeterminedCommitted(text, reason)`(묶인 구독이 있을 때만 미정 확정 글자를 넘긴다 — 24.6절).
- **`VectorInputBoxWidget`**(에디터 `SNumericVectorInputBox` 대응)
  - 속성: `componentCount` 3, `x`·`y`·`z`·`w`와 `hasX`…`hasW`(켬 — 끄면 그 성분 미정), `allowSpin` 끔, `colorAxisLabels` 끔, `spinDelta` 1, 자릿수 1–6, 단위 셋.
  - 사건: `componentChanged(component, value)`·`componentCommitted(component, value, reason)`·`dragBegin(component)`·`dragEnd(component, value)`.
  - swizzle·비율 고정·토글은 C++ Element 설정이다(리플렉션 함수 delegate가 필요해 Widget 속성으로 두지 않는다).
- 새 리플렉션 필드는 MetaCompiler `ids add --field`, 새 클래스는 `ids add --type`로 등록한다. 지운 필드의 id는 은퇴한다. 뜻이 같은 개명만 id를 잇는다(`minFractionDigits_`→`minFractionalDigits_`·`maxFractionDigits_`→`maxFractionalDigits_`). 뜻이 바뀐 옛 SpinBoxWidget 필드(`minimum_`·`maximum_` — 새 `has*` 표지가 따로 있다, `step_` — Delta는 끌기 맞춤까지 한다, `snapToStep_` — 새 `alwaysUsesDeltaSnap_`은 글자 입력 맞춤이다)는 은퇴하고 새 필드는 새 id다(옛 에셋 값이 다른 뜻으로 읽히지 않게).

### 24.8a 동적 슬라이더 범위(UW4n7 — UE `SupportDynamicSliderMaxValue`·`SupportDynamicSliderMinValue`, SSpinBox.cpp 135–142·393–446·488–497·1044–1051행)

- **켜기**: `SpinBox::SetDynamicSliderRange(max, min)`(기본 둘 다 끔 — UE). 슬라이더 범위 그쪽이 정해져 있을 때만 움직인다(UE `MaxSliderValue.IsSet()`).
- **값이 범위를 넘으면 넓힌다**: 값을 정하거나(`SetValue`) 확정할 때 값이 슬라이더 최대보다 크면 최대를 값으로, 최소보다 작으면 최소를 값으로 옮긴다(UE `ApplySliderMaxValueChanged(값 - 최대, UpdateOnlyIfHigher)`). UE는 확정 때 **옛 값**(`ValueAttribute`)과 비교해 한 번 늦게 넓힌다 — Rocks는 새 값으로 바로 넓힌다.
- **Alt+끌기로 끝을 옮긴다**(UE 488–497행): 값이 슬라이더 최대(또는 최소)와 같을 때 Alt를 누르고 끌면 그 끝을 옮긴다. UE는 커서 이동 ÷ max(폭, 100)을 값 단위로 그대로 더해 범위가 크면 거의 움직이지 않는다 — Rocks는 그 비율에 지금 슬라이더 범위 폭을 곱한다(폭만큼 끌면 범위가 한 배 넓어진다). 줄어드는 쪽(UE `UpdateOnlyIfHigher = false`)도 되지만 최대는 최소 아래로, 최소는 최대 위로 가지 않는다.
- **알림**: `SetOnDynamicSliderRangeChanged(Delegate<void(double 새 끝, bool 최대)>)` — 끝이 바뀐 뒤 부른다(UE `OnDynamicSliderMaxValueChanged`·`Min…`의 값과 방향만 — 위젯 포인터·갱신 조건 인자는 Rocks에 필요 없다).
- `NumericEntryBox`는 둘을 스핀으로 넘긴다(UE `SNumericEntryBox` 277–280행). Widget 층 속성은 두지 않는다(UMG `USpinBox`에 없음).
- **시험**: 꺼져 있으면 범위 그대로, 값·확정이 넘으면 넓힘(새 값 기준), 끝이 아닌 값에서 Alt+끌기는 넓히지 않음, 끝에서 Alt+끌기 넓힘·줄임(범위 폭 비례, 최소·최대 역전 없음), 알림 값·방향, 슬라이더 범위가 없으면 움직이지 않음.

### 24.9 시험과 단계

- 시험(규칙마다):
  - 형식·해석: 자릿수·정수 반올림·거의 정수, 숫자·수식(우선순위·결합·상대 입력·0 나눔·깊이 상한)·잘못된 글자.
  - 단위: 종류 안 변환(길이·각·온도 오프셋), 다른 종류 실패, 수식 안 단위, 가장 알맞은 단위, 표시 글자.
  - 스핀 상자: 스타일 키·값, 채움 비율(지수·중립), 끌기(문턱·단계·배수·범위 유무·선형 감도·Delta 맞춤·확정 사건·커서 잠금·되돌림 자리), Esc, 키, 휠(초점일 때만), 글자 모드(진입·확정·Esc·잘못된 글자·초점 잃음), 바깥 값 변경, 터치 끌기.
  - 입력 칸·벡터: 미정 표시·확정, 레이블 위치, 토글, 축 색, 성분 사건.
  - 갤러리 self-test: 끌기로 값이 바뀌고 글자 입력 "10+5*2"가 20이 된다.
- **UW4n1**: 숫자 형식·해석·수식(24.2–24.3절).
- **UW4n2**: 단위(24.4절).
- **UW4n3**: 스핀 상자 다시 만들기(24.5절) — 스타일, 편집기 자식, 끌기·키·휠·글자 모드, 커서 잠금.
- **UW4n4**: 숫자 입력 칸(24.6절).
- **UW4n5**: 벡터 입력(24.7절).
- **UW4n6**: 갤러리·Widget 층(24.8절).
- **UW4n7**: 동적 슬라이더 범위(24.8a절).
- 리뷰어는 UW4b 2차 끝(UW4n7 뒤)에 한 번 둔다(9.1절).
