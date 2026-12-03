## 34. 회전·변환 입력과 명령 단축키 표(UW4d2 — 9.1절)

- 상태: 설계 개정 3(2026-12-02 — 개정 2: 교차 검증 지적 20건 반영, 34.9. 개정 3: 35장 검증에 따라 TransformInputBox 행별 값 API·ResetToDefaultButton 자리 맞춤 모드·Relative/World·Mirror를 Strata ST6c로). 이 장이 UW4d2의 기준이다(33장은 창 호스트 UiWindowHost — rocks-e8).
- 목표: 디테일 패널(UW4d3)이 그대로 쓸 값 입력 조합 부품(회전 입력, 변환 입력, 기본값 되돌리기 버튼)과, 16.7이 "지금 가능"으로 적은 명령·단축키 표를 Element로 만든다. 갤러리 Editor Parts 탭에 행을 둔다. 숫자·벡터 입력과 컬러 피커는 이미 있다(UW4n·UW4p) — 이 단계는 그 위 조합이다.
- 바탕(이미 있음): `SpinBox`·`NumericEntryBox`·`VectorInputBox`(성분 2–4, 툴팁 성분 이름·축 색 막대·성분 토글·단위·값 범위·슬라이더 범위·`ConstrainVector` — UW4n), `ColorPickerButton`·`ColorPicker`(UW4p), `InputKeySelector`(UW4b2), `CommandSet`·`BindingManager`·`CommandList`(UW7c), `HeaderRow`·`ListView`·`SearchBox`(UW4w), `ErrorHint`(UW4c), 아이콘 `Lock`·`Unlock`·`Close`. 없는 것: 회전 입력, 변환 입력, 기본값 되돌리기 버튼과 아이콘, chord 편집 칸, 명령 표와 그 기반(명령 나열·범주·역조회·바뀜 알림).

### 34.1 대응표

| UE | Rocks | 출처(UE 5.8) |
|---|---|---|
| `SNumericRotatorInputBox<T>` | `RotatorInputBox`(VectorInputBox 위) | `Runtime/Slate/Public/Widgets/Input/SRotatorInputBox.h` 22–355행 |
| 디테일 패널 Transform 행(`FComponentTransformDetails`) | `TransformInputBox` — 값·동작 기준 | `Editor/DetailCustomizations/Private/ComponentTransformDetails.cpp` 455–660행 |
| `SAdvancedTransformInputBox`(애니메이션 도구 — SkeletonEditor BoneProxy만 씀) | (참고 — 회전 표현 고르기는 34.3 미룸) | `Developer/AnimationWidgets/Public/SAdvancedTransformInputBox.h` |
| `SResetToDefaultPropertyEditor`, 아이콘 `PropertyWindow.DiffersFromDefault` | `ResetToDefaultButton`, 아이콘 `ResetToDefault` | `Editor/PropertyEditor/Private/.../SResetToDefaultPropertyEditor.cpp` 41–55행, `StarshipStyle.cpp` 3655행 |
| `SChordEditBox`·`SChordEditor` | `ChordEditBox` | `Editor/InputBindingEditor/Private/Widgets/SChordEditBox.cpp` 69–283행, `SChordEditor.cpp` 41–278행 |
| 단축키 편집기 패널(`InputBindingEditorModule`) | `CommandBindingTable` | `Editor/InputBindingEditor/Private/InputBindingEditorModule.cpp` 77–659행 |
| `FInputBindingManager`(충돌 검사·저장) | `BindingManager`(34.5 기반 보강) | `Runtime/Slate/Private/Framework/Commands/InputBindingManager.cpp` 214–276·741–768행 |

### 34.2 RotatorInputBox(UiFramework)

- 위치: VectorInputBox와 같은 UiFramework(Runtime). RocksStrata 05장 5.3 감사에서 숫자·벡터 입력은 Runtime에 남는다 — 회전 입력은 그 조합이고 게임 설정 화면(감도·각도)도 쓴다.
- 성분 번호와 값 대응(값 형식 `Rotator<double>` — Core `Math/Rotator.h`, 필드 순서 pitch·yaw·roll):

  | 성분 | UE 이름(툴팁) | Rotator 필드 | 축 색 |
  |---|---|---|---|
  | 0 | Roll | `roll` | X 빨강 |
  | 1 | Pitch | `pitch` | Y 초록 |
  | 2 | Yaw | `yaw` | Z 파랑 |

- 이름은 툴팁 접두로만 쓴다("Roll: 값" — UE 171–178·204행). 칸 안 레이블은 `colorAxisLabels`일 때 좁은 축 색 막대, 아닐 때 없음(UE 193–196행). `colorAxisLabels` 기본 false(UE 38행). 레이블은 칸 안, 여백 `VectorLabelPadding`(3 — UE 191–192행), 섞인 값 글자 `VectorMultipleValuesText`("Multiple Values" — UE 203행) — VectorInputBox 상수를 다시 쓴다.
- 스핀: 기본 허용(`RotatorAllowSpinDefault` true — VectorInputOptions 기본 false라 명시해 넘긴다), 스핀 델타 `RotatorSpinDelta` 1, 선형 감도 1. 성분 토글(UE DisplayToggle·Toggle*Checked, 여백 `RotatorTogglePadding` (1, 0, 1, 0)).
- Swizzle: 표시 순서 (0, 1, 2)만 받고 범위 밖은 InvalidArgument(UE는 ensure — 넷째 값 무시, 72–75·312행). UE 축 표시 모드 LeftUpForward(`AxisDisplayInfo::GetTransformAxisSwizzle`)는 지원하지 않는다 — Rocks 좌표 표시는 UE 기본(Forward=X) 하나다([[ue-coordinates-units]]).
- 단위: 기본 Degrees(°) 표시, `SetDisplayUnits(false)`로 끈다(UE 디테일 패널 539–547행 — SRotatorInputBox 자체는 TypeInterface를 받는다).
- 범위: `SetSliderRange(min, max)`는 UE처럼 값 범위도 같이 정한다(글자 입력도 잘림 — UE 187–190행). 값 범위만 따로 넓히는 `SetValueRange`는 VectorInputBox 것을 그대로 둔다(정한 순서대로 마지막이 이긴다).
- 값 API: `SetRotator(const Rotator<double>&)`, `SetComponent(int index, Optional<double>)`(비면 섞인 값), `GetComponent(index)`. 콜백 `OnRotatorChanged`·`OnRotatorCommitted`(성분이 하나라도 비면 부르지 않고 성분 콜백만 — 섞인 값을 0으로 채우지 않는다), 성분 콜백 `OnComponentChanged(index, value)`·`OnComponentCommitted(index, value, commitKind)`(UE OnRoll/Pitch/YawChanged·Committed), `OnBeginSliderMovement`·`OnEndSliderMovement`.

### 34.3 TransformInputBox(ToolElements)

- 값·모양은 UE 디테일 패널 Transform 행(ComponentTransformDetails) 기준이다(SAdvancedTransformInputBox가 아니다 — 사용자가 보는 레벨 에디터 행이 그것이다).
- 행 셋: 위치(VectorInputBox 3), 회전(RotatorInputBox), 배율(VectorInputBox 3). 행 구성 플래그 `showLocation`·`showRotation`·`showScale`(UE ConstructLocation/Rotation/Scale — 행 자체를 두지 않음). 성분 토글은 행 안 성분별(UE DisplayToggle)이고 다른 것이다. 행 이름 "Location"·"Rotation"·"Scale"은 이름 칸에 둔다(UE 디테일 패널), `showInlineLabels`는 기본 false(SAdvanced 100–109행). 디테일 격자(35장) 안에서는 행별 값 부품 API `MakeRowValue(TransformRow, allocator)`로 세 격자 행에 놓고(이름은 격자 공유 분할선, 되돌리기는 격자 오른쪽 열 — 35.6), 자기 이름 칸은 격자 밖에서 혼자 쓸 때만 그린다.
- 이름 있는 상수(UE 값):

  | 상수 | 값 | UE 출처 |
  |---|---|---|
  | `TransformValueWidth` | 375(성분 125×3, 최소=최대) | 506–507·570–571·629–630행 |
  | `TransformNameMinWidth` | 50, 오른쪽 여백 2 | 240행 |
  | `TransformLocationSpinDelta` | 1 | 471–475행 |
  | `TransformRotationSpinDelta` | 1 | 471–475행 |
  | `TransformScaleSpinDelta` | 0.0025 | 471–475행 |
  | `TransformLockPaddingLeft` | 4(투명 체크 상자, 아이콘 `Lock`·`Unlock`) | 250–268·768–771행 |
  | 잠금 툴팁 | "When locked, all axis values scale together so the object maintains its proportions in all directions." | 262행 |

- 스핀: 대상이 하나일 때만 허용(`SetMultipleTargets(true)`면 끈다 — UE 528·573·653행). 회전 슬라이더 범위는 호출자가 넘긴다(UE 메타 UIMin·UIMax).
- 구현(UW4d2b): 행 값 칸은 `TransformRowValue`(Inputs/ — 값 입력 + 배율 잠금, 디테일 격자가 행마다 쓴다), `TransformInputBox`는 [이름][TransformRowValue][ResetToDefaultButton] 세 줄과 이름 칸 오른쪽 클릭 Copy·Paste 메뉴, 클립보드 글자는 `TransformRowText`(FormatTransformRow·ParseTransformRow). Paste·기본값 복원은 성분마다 확정 콜백(Enter 사유)을 부른다.
- 값 API: 행별 `Optional<double>` 성분 아홉(위치 X·Y·Z, Roll·Pitch·Yaw, 배율 X·Y·Z) — `SetComponent(TransformRow, index, Optional<double>)`·`GetComponent`. 회전은 Euler 그대로 지킨다(yaw 190은 190 — quaternion을 거치지 않는다, UE 디테일 패널 `bEditingRotationInUI`·SAdvanced 성분 경로 55·349–355행). 편의 `SetTransform(const Transform&)`은 보조이고 회전이 정규화된다고 주석에 적는다. 콜백 `OnComponentChanged(row, index, value)`·`OnComponentCommitted(row, index, value, commitKind)`, 끌기 시작·끝.
- 배율 잠금(UE 디테일 패널 방식 — VectorInputBox `ConstrainVector`로 만든다):
  - 끌기 중: 끌기 시작 때 성분 비율을 잡아 두고(`SliderScaleRatio` 대응) 다른 축을 그 비율로 맞춘다 — 값이 0을 지나도 비율을 잃지 않는다(UE 1588–1640행).
  - 글자 확정: 새 값 / 옛 값 비율을 다른 축에 곱한다(UE 1863–1865행). 옛 값의 절댓값이 `TransformScaleRatioEpsilon`(1e-4 — UE `KINDA_SMALL_NUMBER`) 이하면 다른 축은 고치지 않는다(SAdvanced 1351–1369행 규칙).
  - 잠금 상태는 `SetPreserveScaleRatio(bool)`·`OnPreserveScaleRatioChanged`로 드러내고, 저장은 호출자가 사용자 설정 키 `TransformInput.PreserveScaleRatio`(UE `SelectionDetails.PreserveScaleRatio` 158·781행)로 한다(ColorThemeStore처럼 파일 위치는 앱이 정한다 — 갤러리는 UiDemo 설정에 쓴다).
- 기본값 되돌리기: 행마다 `ResetToDefaultButton`. 보임 = "기본과 다르거나 값이 섞였을 때"(UE 1046–1113행 — 섞인 값도 보인다). 판단과 동작은 행 콜백 `DiffersFromDefault(row)`·`ResetToDefault(row)`로 받는다(UE `FResetToDefaultOverride` — 기본값은 호출자가 안다, 없으면 위치·회전 0, 배율 1을 쓰는 기본 구현).
- 단위: 저장 cm·°. 위치 단위 표시는 옵션 `displayLocationUnits` 기본 false(UE `bDisplayUnitsOnComponentTransforms` 기본 false — `EditorProjectSettings.cpp` 77행, ComponentTransformDetails 147행), 회전 °는 기본 표시. 표시를 켜면(`displayLocationUnits`) 저장 단위 cm로 "1m"·"30cm" 입력을 받는다. 표시를 끈 상태의 단위 입력은 후속이다(NumericUnitOptions에 "단위 숨김" 표지가 필요 — UW4e 빈칸 목록).
- 행 메뉴(이름 칸 오른쪽 클릭 — UE 495–496행): Copy·Paste. 형식은 UE `FVector::ToString`·`FRotator::ToString`과 같은 글자("X=1.000 Y=2.000 Z=3.000", "P=0.000 Y=90.000 R=0.000")이고 붙여넣기는 UE `InitFromString`처럼 키 순서 무관·빠진 키 실패. 클립보드는 Platform.
- 미룸(이름을 적어 둔다): 행별 Relative/World 전환(UE 200–245행 — 대상 객체·부모가 필요, Strata ST6c), 배율 축 "Mirror {0} Axis"(UE 1129–1160행 — Transaction 뒤, Strata ST6c), 회전 표현 고르기 Euler 6종·Rotator·Quaternion·Axis And Angle(SAdvanced 918–978행 — 애니메이션 도구 단계).

### 34.4 ResetToDefaultButton(ToolElements)

- UE `SResetToDefaultPropertyEditor`: 초점 받지 않음, 버튼 스타일 `SimpleButton`, 여백 0, 안 보일 때 Hidden(자리 유지), 툴팁 "Reset to Default", 아이콘 16 `ResetToDefault`(UE Starship/Common/ResetToDefault 16 — Rocks `Engine/Content/Ui/Icons/Common/ResetToDefault.svg`를 이 단계에서 그려 더하고 CoreIcons에 등록). 접근성 Button, 이름 "Reset to Default".
- `SetDiffers(bool)`로 보임을 바꾸고 `OnReset` 콜백. 자리 맞춤 모드(`SetKeepSlot(true)` — 디테일 격자 오른쪽 열, 35.3): 기본과 같으면 Hidden 대신 빈 아이콘·비활성으로 두고, 툴팁은 "Reset this property to its default value."(UE `SDetailSingleItemRow.cpp` 739–757행). 변환 행·명령 표·디테일 패널(UW4d3)이 같이 쓴다(15장 147행 "없음"을 이 단계에서 채움).

### 34.5 명령 기반 보강(UiFramework Application — UW4d2c0, 구현 1eb6ba8d5 뒤)

표를 만들 자료가 `Commands.h`에 없었다. 표보다 먼저 넣었다.

- `CommandSet::Commands()` — 등록 순서의 명령 Span(나열). `CommandInfo`에 `category`(범주 — UE BindingContext)·`bundle`(하위 묶음)을 더했고 `Add(id, label, description, defaults, category, bundle)`로 준다. 표의 범주 머리 행과 정렬(bundle → 이름, UE 77–126·288행)에 쓴다.
- 문맥 범위: `CommandSet::SetParent`(순환이면 InvalidArgument)·`IsRelatedTo`(같은 셋·조상·자손). `BindingManager::Register(set)`로 충돌 검사·설정 읽기에 쓸 셋을 알리고, `FindByChord(chord, context) → Optional<CommandChordMatch{set, command, slot}>`는 context와 관련 셋에서 현재 바인딩만 본다(UE `bCheckDefaultChord=false`, 741–768행).
- `CommandList::Process`가 한 chord에 맞는 명령이 둘 이상이면 첫 것을 실행하고 Warning 로그로 겹침을 알린다.
- 칸 단위 지정: `SetChord(const CommandInfo&, slot, KeyChord)`(slot `CommandPrimarySlot`·`CommandSecondarySlot`, 빈 `KeyChord{}`는 의도적 해제, 마우스·패드 chord와 두 칸 같은 값은 InvalidArgument). `Override(const CommandInfo&, CommandChords)`도 같은 규칙. 결과가 기본과 같으면 덮어쓰기 항목을 지운다(`DiffersFromDefault`가 항목 유무와 같다). `RestoreDefault(id)`·`RestoreAllDefaults()`.
- 바뀜 알림: `AddOnChanged(handler) → 번호`·`RemoveOnChanged`(UE `FBindingContext::CommandsChanged`). 메뉴 단축키 열·툴바 툴팁은 열 때·보일 때 만들어 따로 묶지 않아도 따라온다.
- 저장: 이진 `Save`·`Load`(magic 0x44484352)를 지우고 JSON5 글자로 바꿨다(하위호환 없음 — UE `EditorKeyBindings.ini`도 글자). `Serialize(String&)`는 `{ version: 1, bindings: [ { command: "<GUID 32자>", primary: { key, shift, control, alt, super } | null, secondary: ... } ] }`, `Deserialize(StringView)`는 JSON5(주석·끝 쉼표 허용)로 읽고 실패하면 지금 값을 둔다(CorruptData, 판이 다르면 Unsupported — Warning 로그). 등록된 셋이 있으면 거기 없는 명령은 Warning 로그 후 건너뛴다. 파일 위치는 앱이 정한다(ColorThemeStore와 같은 방식), 저장 시점은 바뀔 때마다(표가 바뀜 알림에서 저장).

### 34.6 ChordEditBox(ToolElements)

- UE `SChordEditBox`: 폭 `ChordEditWidth` 200(UE 69행). 누르면 편집 상태가 되어 다음 키 조합을 받고, 누르는 동안 보조 키를 실시간으로 보인다(UE SChordEditor 61–73행). 힌트 글자 "Type a new binding", 편집 중 기본값이 있으면 "Default: {chord}"(불투명도 `ChordHintOpacity` 0.25, Regular 9 — UE 41–42·142–159행).
- 오른쪽 지우기 버튼(아이콘 `Close`, 테두리 없음, 여백 `ChordClearPadding` (2, 0), 초점 안 받음) — 편집 중이 아니고 바인딩이 있을 때만 보이고 없으면 Hidden(UE 84–97·179–191행).
- 받는 키: 키보드만(마우스·패드 거부 — BindingManager가 키보드 chord만 받는다). Escape도 바인딩할 수 있다(UE). 편집 취소는 초점 잃음·바깥 클릭이다. `InputKeySelector`는 게임 입력용(마우스 받음·Escape 취소·오른쪽 클릭 지움)이라 따로 둔다.
- 충돌(UE SChordEditor 210–278행): 충돌이 없으면 누르는 즉시 확정하고 편집을 끝낸다. 충돌이 있으면 확정하지 않고 칸 아래 팝업을 연다 — 경고색 글자 "{chord} is already bound to {label}"(줄바꿈 폭 `ChordConflictWrapWidth` 200)와 "Override" 버튼(아이콘 `Check`, 색 `ChordOverrideColor` (0, 0.7, 0, 0.75)). Override → 다른 명령에서 같은 chord가 든 칸만 비우고(그 명령의 다른 칸은 그대로) 이 칸에 지정한다. 팝업이 그냥 닫히면 바꾸지 않고 편집을 끝낸다.
- 접근성: Button 역할, 값 글자는 chord 글자(없으면 "Unbound").

### 34.7 CommandBindingTable(ToolElements)

- 열: 명령 이름(최소 폭 `BindingNameMinWidth` 500 — UE 402–449행), 주 chord·보조 chord(`ChordEditBox`, 사이 여백 `BindingChordGap` (1, 0, 9, 0)), `ResetToDefaultButton`(행이 기본과 다를 때). 범주 머리 행(펼침)과 bundle 머리 행, 정렬은 bundle → 이름.
- 이름 툴팁: 설명 + "Default Primary: …"·"Default Secondary: …"(UE 408–428행).
- 검색 상자(UE 232–399행): 낱말은 이름·설명·chord 글자 부분 일치, 토큰 `keybind:"Ctrl+S"`(따옴표면 chord 정확 일치), `unbound`(바인딩 없음), `context:<범주>`. 거른 뒤 빈 범주는 숨긴다.
- "Reset All": 확인 팝업(OK·Cancel — "Reset all keyboard shortcuts to their defaults?") 뒤 모든 덮어쓰기를 지운다. UE와 달리 재시작 없이 바로 적용한다(바뀜 알림).
- 적용·저장은 34.5 그대로(바뀔 때마다). 가져오기·내보내기(UE 604–644행)는 파일 대화상자가 생기면 Strata 설정 화면에서(이름을 적어 미룸).
- 접근성: 표는 List, 행 이름은 명령 이름, chord 칸은 34.6.

### 34.8 갤러리·self-test·단계

- Editor Parts 탭 행: "Rotator Input"(°·축 색·토글), "Transform Input"(배율 잠금·되돌리기·Copy/Paste), "Color Property"(ColorPickerButton — 색 막대 + 피커 열기, 디테일 행 모양), "Command Bindings"(갤러리 명령 — 표 아래 상태 글자에 마지막 실행 명령과 실행 횟수, 16.7 "실행 횟수"는 이것으로 정정). 숫자·벡터 입력은 Widgets 탭에 이미 있어 다시 두지 않는다.
- self-test(16.8 표에 더함, 255를 넘는 번호는 종료 코드 255·로그 규칙 그대로):
  - 263 RotatorInputFailed: 툴팁 "Roll: …", ° 표시, 끌기 → 값 바뀜·커밋 콜백, 섞인 값에서 Rotator 콜백 안 부름.
  - 264 TransformInputFailed: 잠금 끌기에서 비율 유지(0을 지나도), 글자 확정 비율, 섞인 값에서 되돌리기 보임, 누름 → 기본값.
  - 265 ColorPropertyFailed: 누름 → 피커 열림(지금 색을 보임), OK로 닫힘(고른 색 반영은 UW4p 색 선택 self-test가 본다).
  - 266 BindingTableFailed: 검색 토큰 거르기, chord 다시 지정(칸 누름 → F5) → 그 키로 명령 실행(마우스 버튼 거부는 단위 시험 — 칸은 키보드 chord만 받는다).
  - 267 BindingConflictFailed: 충돌 팝업, Override → 다른 명령의 그 칸만 비움(다른 칸 유지), 팝업 닫힘 → 바뀌지 않음, Reset All.
- 단위 시험: 회전 성분 대응·툴팁·색·단위·Swizzle 거부, 섞인 값 콜백 규칙, 변환 잠금 비율(끌기·확정·0 근처), 되돌리기 보임, Copy/Paste 글자 왕복·실패, 위치 "1m" 입력, 명령 나열·범주·FindByChord 범위·SetChord 기본값 같으면 항목 지움·바뀜 알림·JSON5 왕복·모르는 GUID, ChordEditBox 즉시 확정·충돌·취소·지우기 버튼 보임, 표 검색 토큰.
- 순서: UW4d2a RotatorInputBox(UiFramework — 지금 가능) → d2c0 명령 기반 보강(UiFramework) → rocks-e8 ToolElements 이동 push 뒤(32장 d1c와 같은 조건) d2b ResetToDefaultButton·TransformInputBox → d2c ChordEditBox·CommandBindingTable → d2d 갤러리 행·self-test(Color Property 행은 ColorPicker의 ToolElements 이동 뒤 경로 — RocksStrata 05장). 리뷰어 한 명은 UW4d2 끝에.
- 사람 확인(끝에 모아서): 회전·변환 끌기 느낌, 잠금 배율 끌기, 명령 표 다시 지정·충돌 흐름.

### 34.9 교차 검증 반영(2026-12-02, 개정 2)

1. 축 이름은 툴팁만, 칸 안은 색 막대(34.2). 2. `colorAxisLabels` 기본 false, 스핀 명시(34.2). 3. 슬라이더 범위가 값 범위도 정함(34.2). 4. 레이블 여백·섞인 값 글자·Swizzle 범위·LeftUpForward 미지원·출처 줄(34.1·34.2). 5. 단위 기본 Degrees·끌 수 있음, `Rotator<double>`·성분 대응 표(34.2). 6. 기준을 ComponentTransformDetails로, AnimationWidgets 경로 정정(34.1·34.3). 7. 변환 상수 표(34.3). 8. 배율 잠금을 ConstrainVector로 UE 디테일 패널 방식·0 규칙·저장 키(34.3). 9. 되돌리기 보임 규칙(섞인 값 포함)·행 콜백·공용 `ResetToDefaultButton`·아이콘(34.3·34.4). 10. 값 API를 행별 Optional 성분으로, Euler 보존(34.3). 11. 행 플래그·Copy/Paste 넣음, Relative/World·Mirror·회전 표현 미룸(34.3). 12. 위치 단위 표시 기본 끔·"1m" 입력(34.3). 13. 충돌 팝업·Override·같은 칸만 비움·취소(34.6). 14. `ChordEditBox` 분리·폭·지우기 버튼·힌트·키보드만·Escape 바인딩(34.6). 15. 명령 기반 보강 d2c0(34.5). 16. 저장을 JSON5로 바꾸고 이진 제거·즉시 저장(34.5). 17. 검색 토큰·기본값 툴팁·Reset All 확인 넣음, 가져오기·내보내기 미룸, 실행 횟수 정정(34.7·34.8). 18. 모듈 판정 확정과 ToolElements 선행 조건(34.2·34.3·34.8). 19. 263–267 확인과 시험 보강(34.8). 20. 16.7·16.8·09장·README 정합(같은 커밋).
