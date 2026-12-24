## 25. 색 선택(UW4p — 9.1절)

9.1절 UW4p(사용자 요청 2026-11-25·26 — "정해진 색상 중에서 고르는 콤보, 포토샵 같은 고급 선택기")의 세부 설계다. UE `SColorBlock`·`SColorWheel`·`SColorSpectrum`·`SColorSlider`·`SEyeDropperButton`·`SColorPicker`·`SColorThemes`(Slate·AppFramework, StarshipCoreStyle `SetupColorPickerStyles` 2040–2159행)를 기준선으로 하고, 채도·명도 사각형 모드와 정해진 색 콤보는 Rocks 추가다. UE 줄 번호는 UE 5.8 기준이다.

- 개정 1(2026-11-29): 설계 교차 검증 16건 반영 — Core 색 함수 재사용, 채도·명도 사각형 모드 추가, 그라데이션 둥근 끝을 전체 크기 UV 구간으로, 선형 혼합에 맞춘 스톱 수, 색상환은 생성 이미지(선형 식), 스포이드는 OS 커서 위치를 프레임마다 읽기, 여닫기·콜백 규칙, UE 인용 정정(모드 전환·오차 1e-4·최근 색 중복·테마 삭제·툴팁 자릿수), 커서 그림은 창별 크기 목록.
- 개정 2(2026-11-30): 색 영역 끌기를 커서를 따라가는 절대 위치로(Ctrl 미세 조정, 커서 잠금 없음) — UE 상대 이동이 손과 따로 놀아 부자연스럽다는 사용자 확인.
- 개정 3(2026-11-30): 팝업 틀(창 테두리·제목 막대·닫기 버튼)과 대화 상자 버튼 글자 가운데 정렬 — 사용자 확인.
- 개정 4(2026-11-30): UW4p4 구현 세부 — 저장 형식, 이름 한도는 코드 포인트·긴 이름 자르기, 바뀜 구독은 여럿(앱 저장 + 열린 막대), 입력 팝업 규칙, 테마 표시 버튼·견본 "+" 자리, 최근 색은 오른쪽 클릭 메뉴 없음, 툴팁 숫자 형식.
- 개정 5(2026-11-30): UW4p5 구현 세부 — 프레임 타이머로 읽기, 키보드로는 켜지지 않음, 알파 유지, 실패는 NotReady·종류가 바뀔 때만 로그, 플랫폼 함수와 Android 제외.
- 개정 6(2026-11-30): UW4p6 구현 세부 — 격자 배치 값, 이름(slot 이름 공개 함수·16진), 키보드(Home·End·Space, 글자 찾기 ASCII), 고급 선택기 반영·취소 규칙.
- 개정 7(2026-11-30): UW4p 리뷰 반영 — 이름 바꾸기도 고유 이름(UE MakeUniqueThemeName), 같은 이름 파일은 손상, 손상 원인 로그, 읽지 못한 파일은 저장하지 않음, 견본 알파 모드 UE대로, 스포이드 중 색상환 선택자 숨김, 서비스 유무 바뀌면 스타일 revision, More... 선택기 설정 유지, UE 인용 정정.

### 25.1 지금 상태

- 색 견본·색상환·스펙트럼·색 막대·선택기가 없다. 갤러리 16장 표의 `SColorBlock` 행은 "없음"이다.
- 그리기 목록(`PaintList`)은 단색 사각형·둥근 상자·글리프·brush만 기록한다. 그라데이션(UE `MakeGradient`)과 체크무늬 타일 brush가 없다. 둥근 상자 셰이더는 이미 정점 색을 보간한다(UiRoundedBox.rsf fill = 정점 색).
- Core `LinearColor`·`Color`에 sRGB 구간식(`FromSRGB`·`ToSRGB`), HSV(`LinearRGBToHSV`·`HSVToLinearRGB`), 16진(`Color::TryParseHex` 3·4·6·8자리, `WriteHex`)이 있다 — 이 장은 그것을 쓴다(공용 기능 중복 금지).
- 숫자 입력(24장 — 동적 슬라이더 범위 포함)·편집 텍스트(22장)·커서 잠금(23.5절)·메뉴 팝업·벡터 아이콘(17장)·`RasterizeVectorImage`(19.6절)가 있다.
- 드래그·드롭 틀(UW4g)은 이 단계 뒤라, 테마 색 끌어 옮기기는 UW4g2에서 붙인다(25.7절·29.6절 — 막대 안은 옮기기, 막대 밖 놓기는 지우기).

### 25.2 기반(UW4p0)

- **색 변환**: Core 함수를 쓴다. 선택기는 HSV→RGB 전에 S를 [0, 1]로 자른다(UE `HSVToLinearRGB`는 S를 자르고 Core는 자르지 않는다 — S > 1이면 음수 채널). H는 360으로 감는다. 16진은 Core 규칙 그대로(앞 '#' 선택, 3·4·6·8자리, 실패면 값 그대로 — UE는 (0,0,0,0)이다). 쓰기는 대문자 8자리 "RRGGBBAA", '#' 없음, 0..1로 자른 뒤 sRGB 모드면 인코딩해 반올림 양자화한다.
- **그라데이션**(UE `FSlateDrawElement::MakeGradient`):
  - `PaintBox`에 끝 색(`endColor`)과 축(`GradientAxis` — None·Horizontal·Vertical)을 더한다. None이면 지금과 같은 단색이다. Horizontal은 왼쪽 색 → 오른쪽 끝 색, Vertical은 위 → 아래다. 정점 4개 그대로라 `DrawBatch` 증분 갱신이 바뀌지 않는다(CacheRoot 호환 검사는 색·축을 보지 않는다). `DrawBatch`는 모서리별 정점 색을 축에 따라 정하고, 불투명도 곱하기(`TryAddBox`·`TryAppendRecorded`)는 끝 색에도 한다. `PaintBox`는 약 20 byte 커진다(측정해 기록).
  - `PaintList::TryAddGradient(geometry, stops, axis, cornerRadius)`: 스톱 N개(위치 0..1·색)를 N−1개 칸으로 기록한다. 둥근 모서리면 모든 칸이 `roundedSize` = 그라데이션 전체 크기, `cornerRadius` = 전체 반경이고 UV는 칸의 부분 구간이다(기존 둥근 상자 자르기와 같은 방식) — 칸 경계에 이음새가 없고 명령이 하나로 묶인다.
  - 보간은 정점 색(선형)이고 셰이더가 보간한 뒤에 부호화하므로 선형 보간이다(53.8절). 그래서 RGB 축·S·V·알파 막대는 스톱 2개, 색상은 60°마다 7개로 정확하다. sRGB 미리보기를 끄면(25.3절 — 표시 색이 값의 비선형 함수) 스톱 11개로 근사한다(UE 개수).
- **체크무늬**(UE "ColorPicker.AlphaBackground"·"RoundedAlphaBackground" — UE `Checker.png`는 로컬 클론에 없다): `PaintCheckerboard(list, geometry, cornerRadius)` — 밝은 바탕 둥근 상자 하나 위에 어두운 칸(8×8 — `CheckerCellSize`)만 기록한다. 칸도 roundedSize = 전체·UV 부분 구간이라 모서리가 맞고 묶인다. 색은 Rocks 값 `CheckerLight` = sRGB #6E6E6E, `CheckerDark` = sRGB #4A4A4A(UE 그림이 없어 정한 값).
- **생성 이미지**(색상환 — UE는 `ColorWheel.png` 192×192): SVG(nanosvg는 감마 공간에서 보간·합성)로는 표시 채도가 선택 값과 맞지 않고 부채꼴 이음새가 생긴다. `VectorImageAtlas::RegisterGenerated(path, generator)` — 키 경로로 등록하고, atlas가 (키, 화소 크기)로 래스터화할 때 generator가 straight alpha sRGB RGBA를 채운다. 색상환 generator는 화소 중심마다 선형 식(H = atan2, S = r, V = 1 → `HSVToLinearRGB` → sRGB 인코딩)과 원 가장자리 1 px 해석적 AA로 그린다. 0°는 +X, 화면에서 시계 방향으로 색상이 는다. 그림은 위젯 전체 크기로 그리고, 원 반지름은 위젯 반폭이다(UE MakeBox 전체 기하·반지름 = X/2).
- **스타일**(UiCore `ColorPickerStyle` — UE 키와 값, 14장 출처 행): RoundedInputBorder(InputOutline 1, 반경 4)·Active(Primary)·Hovered(Hover), MultipleValuesBackground(Input, 4), RecessedBackground(Recessed, 8), ColorPreviewButton(올림·눌림 (0,0,0,0.4), 4), AddButton(투명 + DropdownOutline 1, 올림 Hover2), DeleteButton, ThemesComboButton(Dropdown, 4, Input 외곽선), HexMode(Panel, 4, Panel 외곽선), ColorSlider.SpinBox(Input 바탕, 외곽선 투명), 선택자(원 8×8), 막대 선택자(3×18·26×3).
- **아이콘**(자체 SVG, 17장 규칙 — UE Starship 그림은 로컬에 없다): `ColorPicker/EyeDropper`(20), `ColorPicker/ModeWheel`·`ModeSpectrum`·`ModeSquare`(20), `ColorPicker/ColorThemes`(20)·`ColorThemesSmall`(16)·`ColorThemesOff`(20), `Common/Plus`·`Common/Delete`·`Common/Recent`(없으면 새로).
- **스포이드 커서**(UE `EMouseCursor::EyeDropper`): `input::MouseCursor::EyeDropper`를 더한다. 창별 `Window::SetCursorImages(MouseCursor, Span<const WindowIconImage>, Vec2 hotspotFraction)` — 크기별 그림 목록에서 `SM_CXCURSOR`(창 DPI)에 맞는 것을 고르고(창 아이콘 `PickIcon` 재사용), `MakeIcon`을 fIcon = FALSE·hotspot으로 일반화해 커서를 만든다. DPI가 바뀌면 다시 만들고, 창이 없어질 때 `DestroyCursor`. Android·Mac은 Unsupported다. 그림이 없는 EyeDropper는 Crosshair로 보이고 창마다 한 번 정보 로그("EyeDropper cursor has no image; using Crosshair")를 남긴다. UiDemo는 `ColorPicker/EyeDropper`를 `RasterizeVectorImage`로 크기마다 래스터화해 창마다 등록한다.
- **시계 읽기**: `Application::ReadClock()`을 공개한다(지금 private — 주입 시계, 성능 측정 25.6절).

### 25.3 색 견본(`ColorBlock` — UE `SColorBlock`)

- 설정(UE 인자 기본값): 색(흰색), HSV로 받기(끔), 알파 배경 보이기(끔), sRGB 표시(켬), 알파 표시 모드(`ColorBlockAlphaMode` — Combined·Separate·SeparateReverse·Ignore, 기본 Combined), 모서리 반경(0, 네 모서리), 크기(16×16), 누름 콜백(묶였을 때만 누름을 처리).
- 그리기:
  - 알파 배경을 켰고 A < 1이고 모드가 Ignore가 아니면 체크무늬를 먼저 그린다.
  - 축은 긴 쪽이다(폭 ≥ 높이면 가로). Separate는 축의 앞 절반 알파 적용·뒤 절반 불투명, SeparateReverse는 반대, Ignore는 불투명.
  - LDR은 단색이다. HDR(max > 1)이면 스톱 셋 — 양 끝 = 정규화색(rgb / max, 알파 A), 가운데 = 원색을 1로 자른 것(알파 min(1, A·max)) — 으로 넘침을 보인다(UE 125–154행).
  - sRGB 표시를 끄면 표시 색 = `LinearColor::FromSRGB(QuantizeRound(값))` — UE `ToFColor(false)`와 같은 결과다.
  - 누적 불투명도(그리기 목록이 곱한다 — UE `GetColorAndOpacityTint`의 알파)를 따른다. 색조(전경색)는 곱하지 않는다(견본은 값 그대로 보여야 한다).

### 25.4 색 영역(`ColorWheel`·`ColorSpectrum`·`ColorSquare`)

- **ColorWheel**(UE `SColorWheel`): 원하는 크기 200×200(UE 그림 192 + 선택자 8). 선택 색(HSV)의 위치는 각 = H, 반지름 = clamp(S, 0, 1) × 반폭. 선택자를 숨길 수 있다(스포이드 중).
  - 누름: 원 밖이면 처리하지 않는다. 원 안이면 그 자리 값으로 바꾸고 capture·초점, 끌기 시작 사건.
  - 끌기(개정 2 — 사용자 확인 2026-11-30 "마우스 이동이 되는 듯하다가 끝에 달라붙고 자연스럽지 않음"): 선택 점이 커서를 그대로 따라간다(절대 위치, 원 밖이면 원으로 자른다 — 포토샵·대부분의 도구 방식). 커서는 숨기거나 잠그지 않는다. Ctrl을 누른 동안만 마우스 이동량 × 0.1(`PickerCtrlScale`)로 미세 조정한다(커서와 선택 점이 잠시 어긋나고, Ctrl을 떼면 다시 커서 자리로). 값: H = atan2(y, x)를 [0, 360)으로, S = min(|r|, 1), V·A는 그대로다. UE는 커서를 숨기고 상대 이동 × 0.35(스펙트럼 0.4)로 옮긴다 — 손과 선택 점이 따로 놀고 숨은 커서가 화면 끝에 걸리면 멈춰 Rocks는 쓰지 않는다.
  - 놓음: 끌기 끝 사건(커서는 놓은 자리 그대로 — UE는 선택자 자리로 옮긴다).
- **ColorSpectrum**(UE `SColorSpectrum`): 256×256(가로 = 색상, 위 = 흰색, 가운데 = 순색, 아래 = 검정). n.y > 0.5면 S = 1, V = 2(1 − n.y), 아니면 S = 2·n.y, V = 1(UE 215–233행). 끌기는 휠과 같다(절대 위치, Ctrl × 0.1 미세 조정 — UE 상대 이동 × 0.4는 쓰지 않는다). 누름은 늘 처리한다. 선택자: S = 1이면 y = 1 − min(V, 1)/2(V > 1은 순색 줄), 아니면 y = S/2. S < 1이면서 V < 1이면 스펙트럼에 없어 선택자를 그리지 않는다. 그리기: 화면 픽셀 열마다 불투명한 세로 그라데이션 하나(흰색 → 순색 → 검정 세 스톱)다. 창은 부호화된 값으로 섞으므로(53.8절) 반투명 그라데이션을 겹치면 선택 값과 달라진다. 세로는 선형 보간이라 정확하고 가로는 열 가운데 값이다(`PaintColorColumns` — 열은 많아야 1024개, 이웃 열 자리까지 겹쳐 그려 픽셀 맞춤에서 틈이 없다). 선택 색·배치가 바뀔 때만 다시 기록한다.
- **ColorSquare**(Rocks 추가 — 9.1절 "채도·명도 사각형 + 색상 막대(포토샵식)"): 200×200 사각형(가로 = S, 위 = V 1 → 아래 = V 0) + 세로 색상 막대(28×200, 위 = 0°). 사각형도 픽셀 열마다 불투명한 세로 그라데이션(그 채도의 색 → 검정 두 스톱)이다. 사각형·막대 모두 누르고 끄는 동안 그 자리 값이다(절대, Ctrl × 0.1 미세 조정 — 휠과 같다). V > 1(HDR)은 선택자를 위 끝에 둔다.
- **키보드(UE보다 낫게)**: 초점을 받고(초점 외곽선), 방향키를 먹는다(Tab으로 빠져나간다 — 20.7절 navigation보다 먼저). 단계는 기본 1, Shift × 10, Ctrl × 0.1:
  - 휠: 왼쪽·오른쪽 = 색상 ∓·±1°, 위·아래 = 채도 ±·∓0.01.
  - 스펙트럼: 왼쪽·오른쪽 = 색상 ±1°, 위·아래 = 세로 축 ∓·±0.01(정규 좌표).
  - 사각형: 왼쪽·오른쪽 = 채도 ∓·±0.01, 위·아래 = 명도 ±·∓0.01, PageUp·PageDown = 색상 ∓·±1°(사각형과 막대가 한 부품이라 막대는 이 키로 — 막대 위 = 0°).
  - 키마다 값 바뀜 사건(끌기 시작·끝 없이)이다.
- 사건: 값 바뀜(HSV), 끌기 시작·끝(UE OnMouseCaptureBegin·End).

### 25.5 색 막대(`ColorSlider` — UE `SColorSlider`)

- 가로: [레이블 8 px] + 8 + [그라데이션 막대 123] + 8 + [숫자 칸 60(`SpinBox`, 스타일 ColorSlider.SpinBox, 소수 최대 3, 작은 글꼴)], 207×20. 세로: 막대만, 28×200.
- 설정: 값, 막대 범위(0..1)·숫자 범위(0..최대), 단계(0.01), 동적 최대(켬 — 값이 막대 최대를 넘으면 막대 최대를 값으로, 24.8a절), 그라데이션 색들, 알파 배경, sRGB 표시.
- 그리기: (알파 배경이면 체크무늬) → 그라데이션(반경 4, 세로면 시작 색이 아래) → 선택자(두께 3 — 위치 비율 = 값 / 막대 최대를 길이 − 3에 둔다, UE 218–221행) → 테두리(끄는 중 Active, 올림 Hovered, 보통).
- 끌기: 막대 위 누름·끌기는 절대 위치로 값을 정한다(선택자 위치 식의 역 — 표시와 값이 맞는다, 단계에 맞춤). UE `SSlider` 손잡이는 투명이라 Rocks는 막대를 직접 그리고 판정한다.
- 사건: 값 바뀜, 막대 끌기 시작·끝, 숫자 칸 끌기 시작·끝(선택기가 상호작용 시작·끝으로 묶는다).

### 25.6 고급 선택기(`ColorPicker` — UE `SColorPicker`)

- **설정**(`ColorPickerArgs` — UE `FColorPickerArgs`·SLATE 인자): 처음 색(흰색), 알파 쓰기(켬 — UE 위젯 기본, `FColorPickerArgs`는 끔), 놓을 때만 갱신(끔), 확인 때만 갱신(끔), 값 0..1로 자르기(끔), sRGB 미리보기(설정이 없으면 끔 — UE 헤더 기본), 인라인 형태(끔), 테마 저장소(`ColorThemeStore*`, 없으면 테마 막대 숨김).
- **콜백과 순서**: 색 반영(`OnColorCommitted(LinearColor)`), 취소(`OnCancelled(LinearColor 처음 색)`), 상호작용 시작·끝(`OnInteractivePickBegin`·`End`), 닫힘(`OnClosed`). 끌기 한 번은 시작 → 반영 0번 이상 → 끝. 취소는 취소 콜백(없으면 처음 색으로 반영) → 닫힘.
- **팝업 틀**(개정 3 — 사용자 확인 2026-11-30 "창 형태는 아니더라도 프레임은 있어야 자연스럽다"): 팝업 형태는 직접 그린 창과 같은 틀을 그린다 — "Window" 스타일(`WindowStyle` — 바탕·2 px 틀·안쪽 1 px 외곽선·틀 여백, `WindowChrome`과 같다) 안에 제목 막대(높이 = 창 버튼 높이, 제목 "Color Picker" — UE 창 제목, 오른쪽에 창 닫기 버튼 — 누르면 닫기 규칙). 인라인은 틀이 없다. UE는 OS 창이고 Rocks는 OS 창 형태를 후속으로 둔다(창 생성 서비스 뒤). 제목 막대를 끌어 팝업 옮기기도 그때다.
- **버튼 글자**: 확인·취소·16진 모드 버튼의 글자는 가로·세로 가운데다(UE SButton HAlign·VAlign Center — 대화 상자 버튼).
- **배치**(UE 129–478행, 바탕 Panel·여백 16, 행 간격 16):
  - 1행 왼쪽(색 영역): 휠 모드 = [색상환 200] + 20 + [채도 세로 막대] + 20 + [명도 세로 막대], 스펙트럼 모드 = [스펙트럼 304×200], 사각형 모드 = [사각형 200] + 20 + [색상 막대] + 20 + [알파 세로 막대(알파 쓰기일 때)]. 색 영역을 오른쪽 버튼으로 누르면 다음 모드로 간다(저장하지 않는다 — UE 1279–1289행).
  - 1행 오른쪽(여백 20): 새 색·이전 색 견본(106×32 둘, 간격 2, 반경 4, 알파 배경, 알파 모드 = 알파 쓰기면 SeparateReverse 아니면 Ignore), HDR이면 새 색 견본 아래 "HDR x{N}"(N = max(R,G,B), 소수 2자리 — ASCII x), "sRGB Preview" 체크 상자(+8), [모드 버튼 48](다음 모드 아이콘, 누르면 다음 모드 — 저장한다) + 10 + [스포이드 48](높이 28, +8), [테마 표시 버튼 48×28](+8 — 아이콘 보일 때 ColorThemes·숨길 때 ColorThemesOff, 툴팁 "Toggle visibility of color themes", 누르면 막대를 숨기거나 보이고 설정을 저장한다. 저장소가 없으면 없다).
  - 2행: 왼쪽 R·G·B·A 가로 색 막대(간격 8 — A는 알파 쓰기일 때만) + 16 + 오른쪽 H·S·V 막대와 16진 행(모드 버튼 "Hex sRGB"/"Hex Linear" — 누를 때마다 바뀐다, UE는 두 항목 콤보 + 편집 상자 최소 폭 109).
  - 3행: 테마 막대(Recessed 바탕, 여백 8 — 25.7절, 숨길 수 있다). 바탕 폭은 내용 폭 430이고 막대는 그 안 414(16칸)다. 막대 줄 수가 늘면 선택기 높이도 는다. 저장소가 없거나 숨기면 이 행과 그 앞 간격 16이 없다.
  - 4행: 확인 | 취소(오른쪽 정렬 — 팝업 형태일 때만).
  - 인라인 형태: 지금 모드의 색 영역 + 8 + 세로 막대들 + 8 + [A 세로 막대](알파 쓰기일 때). UE 인라인은 휠 모드가 아니면 비지만, Rocks는 지금 모드를 보인다.
- **막대 값**(UE 699–814행): 숫자 범위 0..(자르기면 1, 아니면 큰 값 — A는 늘 0..1, Rocks: 알파 > 1은 뜻이 없다), 막대 범위 0..1(H는 0..359.999), 단계 0.001(H는 1), 동적 최대는 H만 끔, 알파 배경은 A만. 그라데이션은 25.2절 스톱 수(R·G·B = 검정 → 순색, A = 투명 → 불투명 지금 색, S = hsv(H,0,1) → hsv(H,1,1), V = hsv(H,S,0) → hsv(H,S,1), H = 60°마다 7개).
- **색 변환·갱신**(UE 581–648행): HSV로 바꾸면 RGB = HSV→선형(S 자름), RGB로 바꾸면 HSV를 다시 계산한다. 음수만 막고 HDR은 허용한다. 갱신 조건은 UE `ApplyNewTargetColor`와 같다 — (강제이거나 (놓을 때만이 아니고 성능 느림이 아님)) 그리고 (확인 때만이 아니거나 인라인). 반영(`UpdateColorPick`)은 시작할 때 성능 느림 표지를 끄고, 반영 콜백이 0.1초(`MaxAllowedUpdateSeconds`)를 넘으면(`Application::ReadClock` 앞뒤 차이) 표지를 켠다 — 켤 때 걸린 시간과 함께 경고 로그를 한 번 남긴다. 그 뒤 비강제 갱신은 다음 반영까지 건너뛴다.
- **입력별**:
  - 숫자 칸·막대: 1e-4(`ColorEqualTolerance`) 안의 같은 값은 무시한다. 상호작용 중이 아니면 강제 갱신(놓을 때만 모드에서도 바로 반영 — UE 1087–1121행). H는 360으로 감고 S는 자른다.
  - 휠: V ≈ 0이면 V = 1, 알파를 안 쓰거나 A ≈ 0이면 A = 1(UE 1050–1062행). 스펙트럼·사각형은 그대로(비강제).
  - 테마 색 고르기: 알파를 안 쓰면 A = 1, 강제 갱신(UE 1007–1017행).
  - 16진: Enter·초점 잃음 때만 읽는다. 글자가 지금 표시값과 같으면 아무것도 하지 않는다(초점 잃음만으로 HDR이 0..1로 잘리지 않게 — Rocks 보강). 알파를 안 쓰면 8자리의 AA는 무시한다. 잘못된 글자는 상자 오류 표시(22장 오류 팝업, 문구 "Not a hex color")를 켜고 색을 바꾸지 않는다. 모드는 설정으로 기억한다(기본 sRGB).
- **sRGB 미리보기**: 견본·막대·테마 견본의 표시만 바꾸고 값은 그대로다(UE와 같다).
- **이전·새 색 견본 버튼**: 견본 위에 같은 크기의 덮개 버튼(초점 받지 않음)을 둔다. 올리면 어둡게 하고(UE ColorPreviewButton) "+" 아이콘, 툴팁 "Add this color to the current color theme", 누르면 그 색(HSV)을 지금 테마 맨 앞에 더한다(맨 앞과 같으면 더하지 않음). 최근 색 테마면 덮개를 접는다(견본은 그대로 보인다). 저장소 바뀜을 구독해 맞춘다.
- **상호작용 시작·끝**(UE 1252–1276행): 시작 때 이미 진행 중이면 끝을 먼저 낸다. 끝 때 갱신 조건에 따라 반영한다(확인 때만이고 인라인이 아니면 반영하지 않는다).
- **확인·취소·닫기**(UE 968–983·1362–1413행):
  - 확인 = 반영 + (처음 ≠ 지금이면 최근 색에 더함) + 닫기.
  - 취소 = 취소 콜백이 있으면 처음 색으로 부르고, 없으면 처음 색으로 강제 반영(확인 때만이고 인라인이 아니면 막힌다 — UE와 같다) + 닫기.
  - 그 밖의 닫힘(팝업 바깥 누름, 다른 선택기를 열어 닫힘)은 확인 때만 갱신일 때만 처음 색으로 되돌린다(그 밖에는 실시간 반영된 색이 남는다 — UE 닫기 규칙). 팝업에서 Esc는 취소다(Rocks 결정 — UE 창은 Esc가 없다). 취소한 뒤에는 색을 더 알리지 않는다 — 닫히며 초점을 잃은 16진·숫자 칸이 확정해도 되돌린 값이 남는다.
  - 닫힐 때 진행 중이면 상호작용 끝을 먼저 내고, 커서 잠금 capture를 풀고, 스포이드를 끝낸다(취소).
  - 인라인 형태는 확인이 없으므로 상호작용 끝마다 바뀐 색을 최근 색에 더한다(Rocks 결정 — UE 인라인은 최근 색이 쌓이지 않는다).
- **시작 애니메이션**: UE의 0.25초 (0,0,0,0) → 목표 보간(표시 전용)은 두지 않는다 — 처음부터 목표 색을 보인다(결정적 시험·즉시 반응).
- **여는 곳**(UE `OpenColorPicker`): `ColorPickerButton` — 색 견본을 보이는 MenuAnchor 파생 버튼(UE 디테일 패널의 색 견본 누름 — 모양은 UE `ColorStructCustomization.cpp` 170–191·541–546행: 입력 바탕 둥근 칸(반경 4)에 테두리 1(평소 InputOutline·올림 Hover), 견본 70×20 원하는 크기로 폭을 채움, 알파를 쓰면 Separate·아니면 Ignore. Rocks는 테두리와 견본 사이에 1 px 입력 바탕 띠를 남긴다(여백 2, 견본 반경 2 — UE는 여백 1이라 견본이 테두리에 붙어 답답하다, 사용자 확인 2026-12-04))이고, 누르면 선택기 팝업을 연다(UE bOpenAsMenu, 팝업 허용 영역 UW7d 규칙). 한 번에 하나다 — 다른 선택기 버튼을 누르는 것은 메뉴 바깥 누름이라 앞 선택기가 위 닫기 규칙으로 먼저 닫힌다(UE `DestroyColorPicker` — 별도 관리자를 두지 않는다). 확인·취소가 팝업을 닫아 선택기가 풀려도 그 호출이 끝날 때까지 선택기를 살려 둔다. 별도 OS 창 형태와 모달은 UiFramework에 창 생성 서비스가 생긴 뒤다(후속).
- **설정 저장**: 모드·16진 모드·테마 막대 보이기·sRGB 미리보기는 `ColorPickerSettings`(값 구조체)로 앱이 저장·복원한다(UE ini `[ColorPickerUI]`). 선택한 테마 이름은 테마 저장소가 가진다.

### 25.7 테마·최근 색(`ColorThemeStore`·`ColorThemeBar` — UE `SColorThemes`)

- **데이터**: 테마 = 이름 + 색 목록(HSV 값 + 레이블). 지금 테마(이름 저장 — UE `CurrentTheme`, 기본 최근 색). 최근 색 = 최대 46개(`MaxRecentColors` — UE (3 − 1)·16 + 14), 맨 앞에 넣고 넘치면 마지막을 버린다. 같은 색(1e-4)이 이미 있으면 맨 앞으로 옮긴다(Rocks 결정 — UE `AddToRecents`는 중복 검사가 없다).
- **테마 색 더하기**(UE `AddNewColorBlock` 634–659행): 맨 앞 색과 같으면(1e-4) 더하지 않는다(끌어 옮겨 다시 넣을 때는 허용). 최근 색 테마에는 직접 더할 수 없다.
- **저장**: UE는 전역 static + GEditorPerProjectIni다. Rocks는 `ColorThemeStore` 객체(앱이 하나 만들어 선택기에 넘긴다 — 선택기·막대보다 오래 산다)이고 바뀔 때마다 Revision이 오르고 구독자를 등록 순서로 부른다(`AddOnChanged`·`RemoveOnChanged` — 앱 저장과 열린 테마 막대·선택기가 함께 구독한다). 저장소는 JSON5로 읽고 엄격한 JSON으로 쓴다(`Serialize`·`Deserialize` — 파일 위치는 앱이 정한다, UiDemo는 `Saved/UiDemo/ColorThemes.json`). 읽기:
  - 순서는 파일 순서 그대로다(UE는 맨 앞에 넣어 뒤집힌다 — Rocks 보강). 근사 중복(1e-4)은 버리고, 최근 색이 46개를 넘으면 자른다. 테마가 없으면 기본 테마 "New Theme"를 만든다.
  - 손상된 텍스트는 CorruptData와 경고 로그(원인 — JSON 문법 오류와 줄, 또는 버전·모양·이름·같은 이름·색·레이블 중 무엇이 틀렸는지)이고 기본 상태로 시작한다. 이때 저장소는 `HasUnsavedCorruptSource`를 켜고, 앱은 첫 저장 전에 원본을 `.corrupt.json`으로 남긴다(사용자 파일을 조용히 덮어쓰지 않는다 — 남기지 못하면 오류 로그를 남기고 저장하지 않는다).
  - UiDemo는 창을 열 때 저장을 켠다. 자체 시험·캡처는 저장하지 않는다(사용자 파일을 바꾸지 않는다). 있던 파일을 읽지 못했으면(크기 4 MiB 초과·공유 위반·권한) 오류 로그를 남기고 저장하지 않는다(읽지 못한 파일을 덮어쓰지 않는다).
- **이름 한도**: 128자는 코드 포인트다(`IsValidColorThemeName` — 비지 않은 올바른 UTF-8, UE MaximumLength는 UTF-16 코드 단위 — `SEditableTextBox.cpp` 519–523행 `VerifyTextLength`, Rocks는 코드 포인트로 센다). 이름 바꾸기도 다른 테마와 겹치면 " N"을 붙인다(UE 1203–1210행 `MakeUniqueThemeName` — 현재 테마를 이름으로 저장하므로 겹치면 다시 읽을 때 다른 테마를 고른다). 같은 이름의 테마가 둘인 파일은 손상이다. 새 테마 번호(" N")나 복제(" Copy")를 붙여 한도를 넘으면 바탕 이름 끝을 잘라 맞춘다(Rocks 보강 — 그대로 두면 저장한 파일을 다시 읽을 때 거부된다).
- **저장 형식**(엄격 JSON으로 쓰고 JSON5로 읽는다): `{"version": 1, "currentTheme": "이름" 또는 null(최근 색), "themes": [{"name": …, "colors": [{"h", "s", "v", "a", "label"}]}], "recents": [{"h", "s", "v", "a"}]}`. 값은 HSV다(UE도 HSV로 저장). 버전이 다르거나 모양이 틀리거나 테마 이름이 겹치면 CorruptData다.
- **막대**(UE `SThemeColorBlocksBar`): 16열(`ThemeBarColumns`), 견본 24×24(여백 2, 칸 26 — `ThemeBarPitch`), 앞 두 칸 = 테마 콤보(50×24), 셋째 칸 = "+" 버튼(지금 색을 맨 앞에 더함, 최근 색 테마면 없음), 그 뒤 색 견본(22×22, 반경 4, MultipleValuesBackground 테두리 1, 알파를 쓰면 SeparateReverse·안 쓰면 Ignore — UE 333행). 빈 테마면 "No Colors Added Yet"(Rocks 추가 — UE 5.8에서는 폐기된 `SColorThemeBar`만 이 글자를 넘기고 `SThemeColorBlocksBar`는 읽지 않는다, 876행).
- **견본**: 누르고 같은 견본에서 놓으면 그 색을 고른다(다른 견본에서 놓으면 아무것도 하지 않는다). 견본은 누름을 처리하지 않고 막대가 칸 위치로 판정한다(칸 사이 간격 2는 어느 견본도 아니다). 툴팁 = 110×110 견본(알파를 쓰면 Combined·안 쓰면 Ignore — UE 465–468행) + 레이블(비면 없음) + 선형 R·G·B | H(반올림)·S·V + A(알파를 쓸 때). 레이블은 UE가 굵게다 — 지금 `TextShaper`에 굵기 인자가 없어 보통 글꼴이고, 셰이퍼가 글꼴 모양을 받게 되면 굵게 한다(후속). 숫자 형식(`WriteColorToolTipNumber`)은 UE `FormatToolTipText`와 같다 — PreRadix = max(0, trunc(log10(v + 1e-4))), 최소 소수 자릿수 = max(0, 2 − PreRadix), 최대 3자리(FText 기본), 반올림은 짝수 쪽(FText 기본 HalfToEven), 음수는 빈 글자. 자릿수 묶음 쉼표는 두지 않는다(언어 중립).
- **오른쪽 클릭 메뉴**(UE는 레이블 입력 팝업뿐이고 삭제는 끌어서 휴지통): 오른쪽 버튼을 누르고 같은 견본에서 놓으면 놓은 자리에 "Set Label..."(입력 팝업 "Color Label", 빈 레이블 허용 — 지운다), "Move to Front"(맨 앞이면 비활성), "Delete". 최근 색은 레이블이 없어 메뉴가 없다(UE도 최근 색은 레이블 팝업이 없다). 끌어 옮기기·휴지통은 UW4g 뒤(UE 동작 — 끌면 그 자리에서 빠지고, 바 밖이나 휴지통에 놓으면 삭제).
- **콤보·"+" 모양**: 콤보 = 아이콘 16(최근 색이면 Recent, 테마면 ColorThemesSmall — UE GetComboButtonImage) + 펼침 화살표, ThemesComboButton 바탕, 툴팁 "Color Theme Options". "+" = Plus 16 + 여백 4, AddButton·AddButtonHovered 바탕, 툴팁 "Add the currently selected color to the current color theme".
- **입력 팝업**(`TextEntryPopup` — UE `STextEntryPopup`): 메뉴 바탕·외곽선, 여백 10, 레이블 + 4 + 한 줄 편집 상자(최소 폭 200). anchor로 열면 상자가 초점을 받고 전체 선택된다. Enter = 검사(오류 문구가 있으면 상자 오류 표시이고 닫지 않는다 — UE OnVerifyTextChanged + ErrorReporting, 글자를 고칠 때마다 다시 검사) 뒤 확정. Esc = 닫기(편집 상자의 Esc 되돌리기를 꺼 첫 Esc가 바로 취소). 초점 잃음·바깥 누름은 확정하지 않는다(UE 호출자는 OnEnter만 받는다). 이름 바꾸기는 콤보 아래, 레이블은 그 견본 아래에 연다. 이름 오류 문구: "A theme name cannot be empty", "A theme name can be at most 128 characters".
- **테마 콤보 메뉴**(UE `SColorThemesViewer`): Recents(아이콘 Recent), "Saved Color Themes" 묶음의 저장한 테마 목록(라디오, 아이콘 ColorThemesSmall). 이름 바꾸기는 레이블과 같은 입력 팝업(`TextEntryPopup` — UE `STextEntryPopup`, Enter 확정·Esc 취소)으로 받는다(UE는 메뉴 항목이 편집 상자로 바뀐다 — 메뉴 안 편집은 메뉴 키 처리와 다퉈 Rocks는 팝업으로 한다). 최대 128자 `MaxThemeNameLength`, 빈 이름은 거부, 구분선, "Create New Theme"("New Theme", 겹치면 " N" — 만든 뒤 바로 이름 바꾸기), "Edit Current Theme" — Rename·Duplicate("{0} Copy", 레이블 포함 — 만든 뒤 바로 이름 바꾸기)·Delete(최근 색이면 셋 다 비활성, 메뉴 머리글 "Edit Current Theme"). 테마를 지우면 늘 최근 색으로 가고, 테마가 하나도 없으면 기본 테마를 만든다(UE 1246–1259행).

### 25.8 스포이드(`EyeDropperButton` — UE `SEyeDropperButton`)

- 버튼은 여백 (2, 2.5) 안에 20×20 아이콘을 가운데 둔다. 켜진 동안 아이콘 색조를 (0.3, 0.3, 0.3)으로 바꾸고 Esc 취소 안내는 툴팁에 표시한다. 누르고 놓으면 켜지고, 그 놓음의 capture를 그대로 쥐고(놓음 reply가 capture를 요청하면 Application이 그 놓음에서 풀지 않는다 — UE 놓음 reply의 `CaptureMouse`, `PointerReply::capture`) 키보드 초점을 잡는다(팝업의 Esc 닫기보다 먼저 Esc를 받는다 — 선택기의 Esc 미리 받기도 스포이드가 켜져 있으면 넘긴다). 키보드(Enter·Space)로는 켜지지 않는다(UE와 같다 — capture할 포인터가 없다). 툴팁: "Activates the eye-dropper for selecting a colored pixel from any window.", 켜진 동안 "Hit Escape key to stop the eye dropper".
- 켜진 동안 프레임마다(`Application::StartFrameTimer` — UE OnPreTick, 타이머가 있는 동안 앱은 프레임을 이어 간다) 화면 색 서비스로 **지금 OS 커서 아래 색**을 읽는다(UE `GetCursorPos` — 창 밖 이동 사건은 버튼을 누르고 있지 않으면 오지 않는다). 커서가 버튼을 한 번 벗어난 뒤 OS 커서 자리가 바뀐 프레임에만 그 색을 알린다(같은 자리면 다시 알리지 않는다). 버튼 위로 돌아오면 멈추고 다시 나가면 이어 간다(벗어남·되돌아옴은 capture한 Move로 판정). 읽는 동안 커서는 `MouseCursor::EyeDropper`.
- 끝: 다음 놓음(어느 버튼이든) = 확정. Esc = 취소 — 선택기는 스포이드 시작 때 색으로 강제 되돌린다(Rocks 결정 — UE는 선택기를 연 때의 색으로 되돌려 그 사이 바꾼 것까지 잃는다). 버튼 밖(읽는 중)에서 capture를 잃으면 확정, 버튼 위에서 잃으면 취소(UE는 아무것도 하지 않아 켜진 채 남는다 — Rocks 결정). 선택기가 닫히면 취소로 끝낸다.
- 선택기 연결: 시작 = 시작 색 기억 + 색상환 선택자 숨김(UE 1126–1129행) + 상호작용 시작, 값 = RGB 비강제 갱신(화면 화소에는 알파가 없어 지금 알파를 둔다 — Rocks 결정, UE는 1로 바꾼다), 끝 = 색상환 선택자 보임 + (취소면 시작 색 강제) + 상호작용 끝(갱신 조건에 따라 반영).
- **화면 색 서비스**(`ScreenColorService` — `UiHostServices`에 커서 서비스와 같은 방식으로 두고 `Application::SetScreenColorService`로 단다, UiCore는 플랫폼을 모른다): `Result<ScreenColorSample> ReadUnderCursor()`(OS 화면 좌표 커서 자리 + 선형 색). 플랫폼 함수 `platform::ReadScreenPixelUnderCursor`(PlatformWindow) — Win64 = `GetCursorPos` + 화면 DC `GetPixel`, sRGB 바이트(창 호스트가 `LinearColor::FromSRGB`로 디코딩 — UE `GetScreenPixelColor`는 감마 인자를 무시한다, 표시 감마 보정 없음). `CLR_INVALID`(데스크톱 밖·보안 데스크톱)는 NotReady 실패이고 그 프레임은 색을 바꾸지 않는다(실패 종류가 바뀔 때만 디버그 로그 — 프레임마다 쌓이지 않게). `platform::CanReadScreenPixels`가 거짓인 플랫폼(Android — 다른 앱 화면은 MediaProjection 권한이 필요, 그 밖 Unsupported)은 창 호스트가 서비스를 달지 않는다. 서비스 있고 없음이 바뀌면 스타일 revision이 올라 다음 측정에서 버튼이 다시 맞춘다. 버튼에 부모가 없거나 프레임 타이머를 걸 수 없으면 켜지 않고 경고 로그를 남기며, 켜진 동안 서비스를 떼면 한 번 경고하고 읽기를 멈춘다(끝은 놓음·Esc). 서비스가 없으면 버튼을 비활성으로 두고 툴팁에 "Screen color sampling is not available on this platform"을 보인다(조용히 무시하지 않는다).

### 25.9 정해진 색 콤보(`ColorPaletteCombo` — Rocks 추가)

- 콤보 버튼 = 색 견본(16×16, 반경 2, 알파 배경) + 이름(남은 폭) + 펼침 화살표(WideChevronDown 16), 간격 6, ComboBox 스타일(23.2절 — 버튼 모양·내용 여백, "Button" 키는 받지 않는다). 이름은 테마 slot이면 slot 이름(`ThemeSlotName` — 테마 파일 키와 같다), 팔레트면 항목 이름, 그 밖(최근 색·고급 선택기·처음 값)은 "#" + sRGB 16진 8자리다. 테마 slot 값은 스타일을 적용할 때마다 지금 테마 색으로 다시 칠한다.
- 펼침 = `ColorPaletteGrid` — 묶음별 격자(머리글 + 4 + 견본 20×20 반경 2, 칸 24, 8열 `PaletteColumns`, 여백 8, 묶음 사이 6), 바탕은 콤보 스타일 MenuBorder:

  | 묶음 | slot |
  |---|---|
  | Accent | AccentBlue·AccentPurple·AccentPink·AccentRed·AccentOrange·AccentYellow·AccentGreen·AccentBrown·AccentBlack·AccentGray·AccentWhite·AccentFolder |
  | Status | Primary·Secondary·Warning·Error·Success·Notifications·Highlight |
  | Base | Black·White·Background·Panel·Recessed·Header·Input·Foreground |
  | User | User1–User16 |

  내부용 slot(Hover·Hover2·Select*·Foreground*·PrimaryHover·PrimaryPress·Dropdown*·InputOutline·White25·Title·WindowBorder·Foldout)은 보이지 않는다. 그다음 앱이 준 팔레트(`ColorPaletteEntry` — 이름·묶음 이름·선형 색, 묶음 이름이 처음 나온 순서대로 묶고 묶음 안은 팔레트 순서), 그다음 "Recent" 묶음(테마 저장소 최근 색 — 저장소가 있고 비어 있지 않을 때, 이름은 sRGB 16진), 마지막 줄 "More..."(전체 폭, 높이 24). 툴팁은 이름과 "#" + sRGB 16진(알파 포함)이다. 처음 강조는 지금 값과 같은 칸(같은 출처·slot 또는 번호)이다.
- 강조: 올린 칸은 InputBorderHovered, 키보드 강조 칸은 InputBorderActive 테두리(견본 둘레 2 — 칸 24, "More..."는 줄 전체)다. 견본은 칸 간격의 절반까지 누름을 받는다(칸 사이 빈틈이 없게).
- 키보드(격자가 초점을 받는다 — 콤보를 키보드로 열면 첫 초점): 왼쪽·오른쪽 = 칸 순서(묶음을 넘는다), 위·아래 = 가장 가까운 앞·뒤 줄에서 가장 가까운 열(묶음을 넘는다), Home·End = 첫·마지막 칸, Enter·Space = 고르기, 글자 = 이름 찾기(UE 메뉴 글자 점프와 같다 — 대소문자 무시 앞부분 일치, 새 찾기는 지금 칸 다음부터·이어 붙인 찾기는 지금 칸부터, 1초 쉬면 새로 찾는다 `PaletteSearchResetSeconds`, 이름이 영어라 ASCII 글자만 — 그 밖의 글자는 넘긴다), Esc는 메뉴 층이 닫는다. 포인터: 누르고 같은 칸에서 놓으면 고르기.
- 고르면 펼침을 닫은 뒤 알린다(메뉴 항목과 같은 순서 — 콜백이 다른 팝업을 열 수 있다). "More...": 펼침을 닫은 뒤 같은 콤보 버튼을 앵커로 고급 선택기 팝업을 연다(콤보가 다음 펼침 내용을 `ColorPicker`로 바꾼다 — 닫히면 다시 격자). 선택기 처음 색은 지금 값(테마 slot이면 지금 테마 색), 테마 저장소와 선택기 화면 설정(`SetPickerSettings` — 선택기가 바꾸면 이어 가고 `SetOnPickerSettingsChanged`로 알린다)을 넘긴다. 선택기의 반영마다 출처 Picker로 알린다(실시간). 취소는 선택기를 열기 전 값(테마 slot이면 slot 그대로)으로 되돌려 알린다. 닫기 규칙은 25.6절과 같다(`NotifyClosed`).
- 사건: 고른 색(`ColorPaletteChoice` — 값 `LinearColor` + 출처 `ColorPaletteSource`: 테마 slot·팔레트·최근·고급 선택기, slot, 팔레트·최근 번호, `ColorRef`). 테마 slot이면 `ColorRef::FromTheme(slot)`이다(테마가 바뀌면 따라간다 — UE에 없는 이점). 그 밖은 `ColorRef::Specified(color)`다. `SetChoice`는 보이는 값만 바꾸고 알리지 않는다.

### 25.10 UE보다 낫게(요약)

- 채도·명도 사각형 모드, 키보드만으로 색 영역·막대·콤보 조작(25.4·25.9절).
- HDR 강도 표시, 잘못된 16진은 오류 표시(값 유지), 초점 잃음으로 HDR이 잘리지 않음, 테마 파일 순서 보존, 손상 파일 보존, 스포이드 취소는 스포이드 시작 색으로, 시작 애니메이션 없음, 인라인도 최근 색, 커서를 따라가는 끌기(Ctrl 미세 조정).
- 정해진 색 콤보와 테마 slot 참조 반환.
- 색약 대비 미리보기(적색맹·녹색맹·청색맹 행렬로 견본만 바꿔 보이기)는 후속 선택 항목으로 남긴다.

### 25.11 이름 있는 상수

`PickerCtrlScale` 0.1, `ColorEqualTolerance` 1e-4, `MaxAllowedUpdateSeconds` 0.1, `MaxRecentColors` 46, `ThemeBarColumns` 16, `ThemeBarPitch` 26, `MaxThemeNameLength` 128(코드 포인트), `ThemeBarCellSize` 24, `ColorPickerThemePadding` 8, `TextEntryPopupPadding` 10, `ColorToolTipNumberCapacity` 48, `CheckerCellSize` 8, `CheckerLight`·`CheckerDark`, `HueGradientStops` 7, `NonSrgbGradientStops` 11, `PaletteColumns` 8, `PaletteSwatchSize` 20, `PalettePitch` 24, `PalettePadding` 8, `PaletteSearchResetSeconds` 1, 크기(200·256·304·207×20·28×200·106×32).

### 25.12 갤러리·시험

- 갤러리 Widgets 탭 "Color" 묶음: 견본(알파 모드 넷·HDR·sRGB 끔), 색상환, 스펙트럼, 사각형, 색 막대(R·H·A), 인라인 선택기, 선택기 버튼(고른 색 레이블), 정해진 색 콤보. 16장 표 `SColorBlock` 행을 채운다.
- self-test(16.8절): 색상환 가운데 누름 → S = 0, 스펙트럼 위 끝 누름 → 흰색, 16진 "FF0000" 확정 → R = 1(sRGB), 선택기 버튼 → 팝업 → Esc → 처음 색.
- 시험(결정적, 수동 시계):
  - 변환: S 자름·H 감기, 16진 쓰기(sRGB·선형)·읽기(Core 규칙)·HDR 잘림 방지.
  - 그라데이션: 스톱 N → 칸 N−1, 축·끝 색·불투명도, 둥근 칸의 roundedSize·UV 구간·한 명령.
  - 체크무늬: 바탕 1 + 어두운 칸 수, 둥근 모서리 UV.
  - 색상환 generator: 화소 색 대 선택 값(허용 오차 sRGB 1단계), 가장자리 AA.
  - 견본: 알파 모드별(긴 축 분할)·HDR 스톱 셋(가운데 알파)·sRGB 끔.
  - 색 영역: 누름 매핑(각·반지름, 스펙트럼 위·가운데·아래, 사각형 S·V), 원 밖 누름 무시, 절대 끌기·Ctrl 미세 조정·자르기·로컬 배율, 커서를 잠그지 않음, 키보드 단계·Tab 빠져나감, 스펙트럼 V > 1 선택자.
  - 막대: 절대 끌기와 선택자 위치 일치, 동적 최대, 숫자 칸 확정.
  - 선택기: 갱신 조건 조합(놓을 때만·확인 때만·인라인), 같은 값 무시, 비상호작용 강제 갱신, 휠 V·A 보정, 테마 고르기 알파, 콜백 순서, 확인·취소·바깥 닫힘·Esc·다른 선택기 열기, 닫힐 때 상호작용 정리, 최근 색(확인·인라인), 성능 느림(콜백 안에서 수동 시계 전진)·로그 한 번·다음 반영에서 풀림, 모드 전환(오른쪽 누름 저장 안 함·버튼 저장).
  - 테마: 더하기 중복·최근 색 맨 앞 옮김·46개 한도·JSON 왕복·파일 순서·근사 중복 버림·손상 텍스트와 원본 보존 표지, 메뉴(만들기·복제 뒤 이름 바꾸기·빈 이름 거부·삭제 뒤 최근 색), 툴팁 자릿수.
  - 스포이드: 가짜 화면 색 서비스 + 프레임 진행으로 벗어남·되돌아옴·Esc(스포이드 시작 색)·놓음·버튼 위 capture 잃음, 읽기 실패 프레임 유지, 서비스 없음 비활성.
  - 커서 그림: 크기 고르기·잘못된 그림 거부(Win64 창 생성 없이 판정 함수), 그림 없음 Crosshair 로그.
  - 콤보: 묶음 표·내부 slot 제외, 격자 키 이동·글자 찾기·More…·테마 slot 반환.

### 25.13 단계

- **UW4p0**: 25.2절 기반(그라데이션·체크무늬·생성 이미지·스타일·아이콘·커서 그림·시계 공개).
- **UW4p1**: `ColorBlock`·`ColorSlider` + 갤러리 행.
- **UW4p2**: `ColorWheel`·`ColorSpectrum`·`ColorSquare`(상대 끌기·키보드).
- **UW4p3**: `ColorPicker`·`ColorPickerButton`(배치·막대·16진·sRGB·견본 버튼·갱신·콜백·여닫기·인라인·설정).
- **UW4p4**: `ColorThemeStore`·`ColorThemeBar`·`TextEntryPopup`(메뉴·최근 색·JSON), 선택기 연결(테마 표시 버튼·견본 "+"·확인·인라인 최근 색), UiDemo 저장.
- **UW4p5**: 스포이드(`EyeDropperButton`·화면 색 서비스·`platform::ReadScreenPixelUnderCursor` Win64·커서·선택기 연결·UiDemo 서비스).
- **UW4p6**: `ColorPaletteCombo`·`ColorPaletteGrid`·`ThemeSlotName`, 갤러리 행(앱 팔레트 견본 두 묶음).
- 리뷰어 한 명이 UW4p 끝에 교차 검증한다. Widget 층(UMG 대응) 색 위젯은 UMG 코어에 없어 이 단계에서 두지 않는다 — 디테일 패널(UW4d3)이 Element를 쓴다.
