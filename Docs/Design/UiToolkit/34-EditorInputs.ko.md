## 34. 회전·변환 입력과 명령 단축키 표(UW4d2 — 9.1절)

- 상태: 설계 개정 7(2026-12-12 — 개정 7: Strata 26장 교차 검증으로 `BindingManager::Deserialize`가 등록되지 않은 명령 항목을 보존하고 늦은 `Register`에 적용, `CommandList::IsMapped` — 34.5). 개정 6(2026-12-12 — 개정 6: 단축키 표 행 모양을 UE Details 범주·그룹으로(34.7 "행 모양" — 범주 띠·깊이 들여쓰기·묶음 접기, `SetBundleExpanded`). 개정 5: `TransformRowOptions::constrainScale`(RocksStrata 29장 ST6d2c2). 개정 2: 교차 검증 지적 20건 반영, 34.9. 개정 3: 35장 검증에 따라 TransformInputBox 행별 값 API·ResetToDefaultButton 자리 맞춤 모드·Relative/World·Mirror를 Strata ST6c로. 개정 4: UW4d2 구현 리뷰 30건 반영, 34.10). 이 장이 UW4d2의 기준이다(33장은 창 호스트 UiWindowHost — rocks-e8).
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

- 이름은 툴팁 접두로만 쓴다("Roll: 값" — UE 171–178·204행). 칸 안 레이블은 `colorAxisLabels`일 때 좁은 축 색 막대, 아닐 때 없음(UE 193–196행). `colorAxisLabels` 기본 false(UE 38행). 레이블은 칸 안, 여백은 테마 키 "VectorInputBox.LabelPadding"(기본 3 — UE 191–192행, 42장 UWS2a), 섞인 값 글자 `VectorMultipleValuesText`("Multiple Values" — UE 203행) — VectorInputBox 값을 다시 쓴다.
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

- 스핀: 대상이 하나일 때만 허용(`SetMultipleTargets(true)`면 끈다 — UE 528·573·653행). 선택이 바뀌는 디테일 패널이 다시 만들지 않도록 실행 중에 바꾼다: 행 값 칸은 늘 스핀을 만들고 `NumericEntryBox::SetAllowSpin(bool)`로 숨긴다(UE AllowSpin 속성 — 스핀을 만들지 않은 칸에 켜기는 Unsupported). Initialize 옵션 `multipleTargets`는 첫 상태다. 회전 슬라이더 범위는 호출자가 넘긴다(UE 메타 UIMin·UIMax).
- 구현(UW4d2b): 행 값 칸은 `TransformRowValue`(Inputs/ — 값 입력 + 배율 잠금, 디테일 격자가 행마다 쓴다 — 격자 안에서는 `fillWidth`(값 칸을 채워 다른 행과 오른쪽 끝을 맞춤)·`embedScaleLock` 끔(잠금은 `ScaleLock()`으로 내주어 이름 칸 이름 뒤에 둔다 — UE `ComponentTransformDetails.cpp` 249–268행, 35.11.27)), `TransformInputBox`는 [이름][TransformRowValue][ResetToDefaultButton] 세 줄과 이름 칸 오른쪽 클릭 Copy·Paste 메뉴, 클립보드 글자는 `TransformRowText`(FormatTransformRow·ParseTransformRow). 회전 행은 `RotatorInputBox`의 콜백(`SetOnComponentChanged/Committed`·`SetOnBegin/EndSliderMovement`)으로 잇는다 — 안의 VectorInputBox 처리기를 덮으면 `Rotator()`로 꺼낸 상자의 Rotator 콜백이 조용히 끊긴다. Paste·기본값 복원은 세 성분을 먼저 모두 정하고(하나라도 실패하면 앞 값으로 되돌리고 그 오류) 성분마다 확정 콜백(Enter 사유)을 부르며, 콜백 값은 칸이 형식·범위로 맞춘 값(`GetComponent`)이다.
- 값 API: 행별 `Optional<double>` 성분 아홉(위치 X·Y·Z, Roll·Pitch·Yaw, 배율 X·Y·Z) — `SetComponent(TransformRow, index, Optional<double>)`·`GetComponent`. 회전은 Euler 그대로 지킨다(yaw 190은 190 — quaternion을 거치지 않는다, UE 디테일 패널 `bEditingRotationInUI`·SAdvanced 성분 경로 55·349–355행). 편의 `SetTransform(const Transform&)`은 보조이고 회전이 정규화된다고 주석에 적는다. 콜백 `OnComponentChanged(row, index, value)`·`OnComponentCommitted(row, index, value, commitKind)`, 끌기 시작·끝.
- 배율 잠금(UE 디테일 패널 방식 — VectorInputBox `ConstrainVector`로 만든다):
  - 끌기 중: 끌기 시작 때 성분 비율을 잡아 두고(`SliderScaleRatio` 대응) 다른 축을 그 비율로 맞춘다 — 값이 0을 지나도 비율을 잃지 않는다(UE 1588–1640행).
  - 글자 확정: 새 값 / 옛 값 비율을 다른 축에 곱한다(UE 1863–1865행). 옛 값의 절댓값이 `TransformScaleRatioEpsilon`(1e-4 — UE `KINDA_SMALL_NUMBER`) 이하면 다른 축은 고치지 않는다(SAdvanced 1351–1369행 규칙).
  - 알림: 비율로 바뀐 다른 축도 성분 콜백을 부른다(끄는 동안 `OnComponentChanged`, 확정은 `OnComponentCommitted` — 같은 사유). 순서는 사용자가 바꾼 성분 먼저, 나머지는 번호 순서다. UE `OnSetTransformAxis`가 잠금이면 세 축을 다 쓰는 것과 같다 — 호출자 모델이 화면과 어긋나지 않는다.
  - 잠금 상태는 `SetPreserveScaleRatio(bool)`·`OnPreserveScaleRatioChanged`로 드러내고, 저장은 호출자가 사용자 설정 키 `TransformInput.PreserveScaleRatio`(UE `SelectionDetails.PreserveScaleRatio` 158·781행)로 한다(ColorThemeStore처럼 파일 위치는 앱이 정한다 — 갤러리는 UiDemo 설정에 쓴다).
  - 비율 맞춤 끄기(개정 5 — RocksStrata 29장 ST6d2c2): 옵션 `TransformRowOptions::constrainScale`(기본 참). 끄면 잠금 버튼은 상태·아이콘·`OnPreserveScaleRatioChanged`만 바꾸고 다른 축을 고치지 않는다 — 성분 콜백은 사용자가 바꾼 성분 하나뿐이다. 값 하나가 대상 여럿을 대표하는 디테일 격자처럼 비율을 호출자가 대상마다 맞출 때 쓴다(보이는 값의 비율로 맞추면 대상마다 다른 배율이 하나로 뭉개지고, 축마다 콜백이 따로 와 Transaction이 갈라진다).
- 기본값 되돌리기: 행마다 `ResetToDefaultButton`. 보임 = "기본과 다르거나 값이 섞였을 때"(UE 1046–1113행 — 섞인 값도 보인다). 판단과 동작은 행 콜백 `DiffersFromDefault(row)`·`ResetToDefault(row)`로 받는다(UE `FResetToDefaultOverride` — 기본값은 호출자가 안다, 없으면 위치·회전 0, 배율 1을 쓰는 기본 구현).
- 단위: 저장 cm·°. 위치 단위 표시는 옵션 `displayLocationUnits` 기본 false(UE `bDisplayUnitsOnComponentTransforms` 기본 false — `EditorProjectSettings.cpp` 77행, ComponentTransformDetails 147행), 회전 °는 기본 표시. 표시를 켜면(`displayLocationUnits`) 저장 단위 cm로 "1m"·"30cm" 입력을 받는다. 표시를 끄면 저장 단위 cm만 두고 기호를 숨긴다(`hideUnits` — 24.4절, 2026-12-14 G1 해소). 그래서 표시를 꺼도 "1m"·"30cm" 입력을 받는다(UE는 끄면 단위를 Unspecified로 두어 단위 입력을 받지 않는다 — Rocks 보강).
- 행 메뉴(이름 칸 오른쪽 클릭 — UE 495–496행, 판정은 이름 칸 상자의 기하 — 최소 폭 50): Copy·Paste. 형식은 UE `FVector::ToString`("X=%3.3f" — "X=1.000 Y=2.000 Z=3.000")·`FRotator::ToString`("P=%f" 소수 6자리 — Rotator.h 819행, "P=0.000000 Y=90.000000 R=0.000000")과 같은 글자이고 붙여넣기는 UE `InitFromString`처럼 키 순서 무관·빠진 키 실패. 클립보드는 Platform.
- 미룸(이름을 적어 둔다): 행별 Relative/World 전환(UE 200–245행 — 대상 객체·부모가 필요, Strata ST6c), 배율 축 "Mirror {0} Axis"(UE 1129–1160행 — Transaction 뒤, Strata ST6c), 회전 표현 고르기 Euler 6종·Rotator·Quaternion·Axis And Angle(SAdvanced 918–978행 — 애니메이션 도구 단계).

### 34.4 ResetToDefaultButton(ToolElements)

- UE `SResetToDefaultPropertyEditor`: 초점 받지 않음, 버튼 스타일 `SimpleButton`, 여백 0, 안 보일 때 Hidden(자리 유지), 툴팁 "Reset to Default", 아이콘 16 `ResetToDefault`(UE Starship/Common/ResetToDefault 16 — Rocks `Engine/Content/Ui/Icons/Common/ResetToDefault.svg`를 이 단계에서 그려 더하고 CoreIcons에 등록). 접근성 Button, 이름 "Reset to Default".
- `SetDiffers(bool)`로 보임을 바꾸고 `OnReset` 콜백(누를 때 — 보이지 않거나 비활성이면 부르지 않는다). 자리 맞춤 모드(`SetKeepSlot(true)` — 디테일 격자 오른쪽 열, 35.3): 기본과 같으면 Hidden 대신 빈 아이콘·비활성으로 두고, 툴팁은 "Reset this property to its default value."(UE `SDetailSingleItemRow.cpp` 739–757행). 변환 행·명령 표·디테일 패널(UW4d3)이 같이 쓴다(15장 147행 "없음"을 이 단계에서 채움).

### 34.5 명령 기반 보강(UiFramework Application — UW4d2c0, 구현 1eb6ba8d5 뒤)

표를 만들 자료가 `Commands.h`에 없었다. 표보다 먼저 넣었다.

- `CommandSet::Commands()` — 등록 순서의 명령 Span(나열). `CommandInfo`에 `category`(범주 — UE BindingContext)·`bundle`(하위 묶음)을 더했고 `Add(id, label, description, defaults, category, bundle)`로 준다. 표의 범주 머리 행과 정렬(bundle → 이름, UE 77–126·288행)에 쓴다.
- 문맥 범위: `CommandSet::SetParent`(순환이면 InvalidArgument)·`IsRelatedTo`(같은 셋·조상·자손). `BindingManager::Register(set)`로 충돌 검사·설정 읽기에 쓸 셋을 알리고, `FindByChord(chord, context) → Optional<CommandChordMatch{set, command, slot}>`는 context와 관련 셋에서 현재 바인딩만 본다(UE `bCheckDefaultChord=false`, 741–768행).
- `CommandList::Process`가 한 chord에 맞는 명령이 둘 이상이면 첫 것을 실행하고 Warning 로그로 겹침을 알린다.
- 칸 단위 지정: `SetChord(const CommandInfo&, slot, KeyChord)`(slot `CommandPrimarySlot`·`CommandSecondarySlot`, 빈 `KeyChord{}`는 의도적 해제, 마우스·패드 chord와 두 칸 같은 값은 InvalidArgument). `Override(const CommandInfo&, CommandChords)`도 같은 규칙. 결과가 기본과 같으면 덮어쓰기 항목을 지운다(`DiffersFromDefault`가 항목 유무와 같다). `RestoreDefault(id)`·`RestoreAllDefaults()`.
- 원자적 다시 지정: `Reassign(from, fromSlot, to, toSlot, chord)` — from의 fromSlot을 비우고 to의 toSlot에 chord를 넣는 두 변경을 함께 검사해 함께 적용하고 바뀜 알림은 한 번이다(하나라도 규칙에 어긋나면 아무것도 바꾸지 않는다 — 알림마다 저장하는 앱에 "둘 다 없음" 중간 상태가 남지 않는다). from과 to가 같은 명령이면 칸 이동이다(34.6 같은 명령 다른 칸). 충돌 Override가 이것을 쓴다.
- 바뀜 알림: `AddOnChanged(handler) → DelegateHandle`·`RemoveOnChanged(handle)`(UE `FBindingContext::CommandsChanged`). 목록은 Core `MulticastDelegate`다 — 알림 안에서 구독을 더하거나 떼도(자기 자신 포함 — 표를 지우는 처리기) 안전하다. 직접 만든 목록을 두지 않는다(공용 유틸리티 규칙). 메뉴 단축키 열·툴바 툴팁은 열 때·보일 때 만들어 따로 묶지 않아도 따라온다.
- 저장: 이진 `Save`·`Load`(magic 0x44484352)를 지우고 JSON5 글자로 바꿨다(하위호환 없음 — UE `EditorKeyBindings.ini`도 글자). `Serialize(String&)`는 `{ version: 1, bindings: [ { command: "<GUID 32자>", primary: { key, shift, control, alt, super } | null, secondary: ... } ] }`, `Deserialize(StringView)`는 JSON5(주석·끝 쉼표 허용)로 읽고 실패하면 지금 값을 둔다(CorruptData, 판이 다르면 Unsupported). 실패 지점마다 무엇이 틀렸는지 Warning 로그를 남긴다(파싱, version 없음·숫자 아님, bindings 없음, 항목 번호와 필드 — command 모양·GUID, primary·secondary 모양·키 이름·chord 규칙, 같은 GUID 두 번). `primary`·`secondary` 키는 둘 다 있어야 한다(빠진 키를 해제로 읽지 않는다 — 해제는 `null`, 사람이 고친 파일에서 키를 빼먹어 기본 단축키가 조용히 지워지지 않는다). 등록되지 않은 명령의 항목도 쥐어(Info 로그) 그 셋이 나중에 `Register`되면 적용하고 `Serialize`가 함께 쓴다(UE `LoadFromCurrentJsonConfig`·`SaveChords` — 꺼진 모듈의 덮어쓰기를 다른 키 변경이 지우지 않는다). 등록된 명령의 기본과 같은 항목은 버리고, `Register`도 그 셋 기본과 같은 항목을 지운다(`DiffersFromDefault` = 항목 유무 불변식). `CommandList::IsMapped(id)`(UE `IsActionMapped`)는 동작 매핑 여부다. 파일 위치는 앱이 정한다(ColorThemeStore와 같은 방식), 저장 시점은 바뀔 때마다(표가 바뀜 알림에서 저장).

### 34.6 ChordEditBox(ToolElements)

- UE `SChordEditBox`: 폭 `ChordEditWidth` 200(UE 69행). 누르면 편집 상태가 되어 다음 키 조합을 받고, 누르는 동안 보조 키를 실시간으로 보인다(UE SChordEditor 61–73행). 힌트 글자 "Type a new binding" — 편집 중이 아니고 바인딩이 없을 때도 보인다(UE `OnGetChordInputHintText`). 편집 중 기본값이 있으면 "Default: {chord}"(불투명도 `ChordHintOpacity` 0.25, Regular 9 — UE 41–42·142–159행). 글자색은 테마 전경(ColorSource::Foreground — 비활성·밝은 테마를 따른다)이고 힌트는 렌더 불투명도 0.25다. 힌트일 때도 접근 글자는 chord 글자(없으면 "Unbound")다.
- 오른쪽 지우기 버튼(아이콘 `Close`, 테두리 없음, 여백 `ChordClearPadding` (2, 0), 초점 안 받음) — 편집 중이 아니고 바인딩이 있을 때만 보이고 없으면 Hidden(UE 84–97·179–191행).
- 받는 키: 키보드만(마우스·패드 거부 — BindingManager가 키보드 chord만 받는다). Escape도 바인딩할 수 있다(UE). 편집 취소는 초점 잃음·바깥 클릭이다. `InputKeySelector`는 게임 입력용(마우스 받음·Escape 취소·오른쪽 클릭 지움)이라 따로 둔다.
- 충돌(UE SChordEditor 210–278행): 충돌이 없으면 누르는 즉시 확정하고 편집을 끝낸다. 충돌이 있으면 확정하지 않고 칸 아래 팝업을 연다 — 경고색 글자 "{chord} is already bound to {label}"(줄바꿈 폭 `ChordConflictWrapWidth` 200)와 "Override" 버튼(아이콘 `Check`, 색 `ChordOverrideColor` (0, 0.7, 0, 0.75)). Override → 다른 명령에서 같은 chord가 든 칸만 비우고(그 명령의 다른 칸은 그대로) 이 칸에 지정한다(`BindingManager::Reassign` — 한 번에, 알림 한 번). 팝업이 그냥 닫히면 바꾸지 않고 편집을 끝낸다. 팝업은 초점을 받아 열린다(UE `SetIsOpen(true, true)` — Tab·Enter로 Override에 닿는다). 팝업이 열린 동안 Escape는 단축키가 아니라 팝업 닫기다.
- 같은 명령의 다른 칸에 든 chord(예: 보조 F2를 주 칸에 침): 충돌 팝업을 열지 않는다(UE `OnChordTyped`도 같은 명령은 충돌로 보지 않는다). BindingManager는 두 칸이 같은 값이 되는 것을 거부하므로 그 칸을 비우고 이 칸으로 옮긴다(`Reassign` — Rocks 정함, UE는 두 칸에 같은 chord가 남는다).
- 접근성: Button 역할, 값 글자는 chord 글자(없으면 "Unbound").

### 34.7 CommandBindingTable(ToolElements)

- 열: 명령 이름(최소 폭 `BindingNameMinWidth` 500 — UE 402–449행), 주 chord·보조 chord(`ChordEditBox`, 사이 여백 `BindingChordGap` (1, 0, 9, 0)), `ResetToDefaultButton`(행이 기본과 다를 때). 범주 머리 행(펼침)과 bundle 머리 행, 정렬은 bundle → 이름.
- 행 모양(개정 6 — UE 단축키 편집기는 바인딩 문맥마다 Details 범주(`EditCategory`), bundle마다 그룹(`AddGroup`)을 두고 명령을 그 아래 행으로 둔다 — `InputBindingEditorModule.cpp` 277–326행. 디테일 격자(35장 Inspector)와 같은 모양을 쓴다):
  - 모든 행은 바탕과 아래 1 px 구분선(`Recessed`, `PropertyGridRowSeparator`)을 그리고 높이는 `PropertyGridRowMinHeight` 26 이상이다. 범주 머리는 `Header` 띠, 묶음 머리·명령 행은 깊이별 `Panel`(`PropertyGridDepthColor`)이고 마우스가 오르면 `Header`다(UE 디테일 행).
  - 깊이: 범주 0, 묶음 없는 명령·묶음 머리 1, 묶음 안 명령 2. 행 앞은 [깊이 띠(`PropertyGridRowIndent` — 깊이 2부터 단계마다 "CommandBindingTable.BundleIndent" 폭, UE SDetailRowIndent)][펼침 칸(`PropertyGridExpanderWidth`, 앞 "PropertyGrid.ExpanderPadding")][이름(앞 범주는 "PropertyGrid.CategoryNamePadding", 나머지는 "PropertyGrid.NamePadding")]이다. 그래서 명령 이름은 범주 이름 아래로 들여 쓰이고, 묶음 안 명령은 한 단계 더 들어간다.
  - 이름 칸 최소 폭은 `nameMinWidth`에서 깊이 띠 폭을 뺀 값이라 chord 열은 모든 행에서 같은 x다(UE 이름 열 경계).
  - 범주 이름은 굵게·`ForegroundHeader`, 묶음 이름은 보통 글자다(UE 그룹 머리 STextBlock, 위아래 여백은 행 여백). 화살표는 `ExpanderArrow` 그림이고 누름은 머리 행 전체(단추)가 받는다.
  - 묶음은 접고 펼 수 있고 처음에는 접혀 있다(UE `AddGroup` bStartExpanded=false). 검색 글자가 있으면 맞는 명령이 든 묶음은 펼쳐 보인다(UE 디테일 거르기). `SetBundleExpanded(category, bundle, expanded)` — 같음은 범주·묶음 Text 같음. 묶음 머리를 누르면 다음 프레임에 다시 짓는다(범주와 같다).
  - 범주 띠 사이 간격은 두지 않는다(UE `FDetailsViewStyle` TopCategoryPadding 기본 0 — 구분선만).
  - 여백 키(42.7절 UWS3a2를 이 개정으로 바꿈): "CommandBindingTable.RowPadding"은 묶음 머리·명령 행 안 여백(0, hairline, small, hairline), "CommandBindingTable.HeaderPadding"은 범주 띠 안 여백(0, hairline, small, hairline), "CommandBindingTable.BundleIndent"는 깊이 띠 한 단계 폭(xLarge 16 — UE 16)이다. 왼쪽 0은 펼침 칸 앞 여백이 PropertyGrid 키에서 오기 때문이다.
- 이름 툴팁: UE 형식 그대로 `{설명}\n\nDefault Primary: "{주}"\nDefault Secondary: "{보조}"`(기본값이 없어도 두 줄 모두 — 빈 따옴표, UE 408–428행).
- 정렬: 범주 → UE `FChordSort` — 기본 글자(묶음이 있으면 묶음 이름, 없으면 자기 이름)를 비교하고 같으면 이름을 비교한다(그 창의 언어 순 — Localization 5.11절). 묶음 없는 명령은 묶음 사이에 이름 순서로 섞인다. 범주가 빈 명령의 머리 행은 "General"(`BindingDefaultCategoryLabel`)이다.
- 검색 상자(UE 232–399행): 낱말은 이름·설명·chord 글자 부분 일치(낱말끼리 AND, ASCII 대소문자 무시 — 토큰 이름과 값도), 토큰 `keybind:"Ctrl+S"`(따옴표면 chord 정확 일치), `unbound`(바인딩 없음), `context:<범주>`(따옴표면 범주 정확 일치). 거른 뒤 빈 범주는 숨긴다.
- "Reset All": 확인 팝업(OK·Cancel — "Reset all keyboard shortcuts to their defaults?") 뒤 모든 덮어쓰기를 지운다. UE와 달리 재시작 없이 바로 적용한다(바뀜 알림).
- 적용·저장은 34.5 그대로(바뀔 때마다). 가져오기·내보내기(UE 604–644행)는 파일 대화상자가 생기면 Strata 설정 화면에서(이름을 적어 미룸).
- 접근성: 표는 List, 명령 행은 ListItem이고 이름은 명령 이름, chord 칸은 34.6.
- 수명: 표는 명령을 {셋, GUID}로 들고 쓸 때 셋에서 찾는다(셋 안 `CommandInfo` 주소를 들지 않는다 — 표를 만든 뒤 셋에 Add가 있어도 안전하다. 새 명령은 표를 다시 만들 때 보인다).

### 34.8 갤러리·self-test·단계

- Editor Parts 탭 행: "Rotator Input"(°·축 색·토글 — `displayToggle` 켬), "Transform Input"(배율 잠금·되돌리기·Copy/Paste), "Color Property"(ColorPickerButton — 색 막대 + 피커 열기, 디테일 행 모양), "Command Bindings"(갤러리 명령 — 표 아래 상태 글자에 마지막 실행 명령과 실행 횟수, 16.7 "실행 횟수"는 이것으로 정정). 숫자·벡터 입력은 Widgets 탭에 이미 있어 다시 두지 않는다.
- 갤러리 설정 저장(UiDemo — DemoColorThemes와 같은 방식, `Saved/UiDemo/`): 단축키는 `KeyBindings.json5`(BindingManager 바뀜 알림마다 원자적 쓰기), 배율 잠금은 `EditorSettings.json5`의 `TransformInput.PreserveScaleRatio`(`OnPreserveScaleRatioChanged`마다). 시작 때 읽고, 손상 파일은 첫 저장 전에 `.corrupt.json5`로 남기며(남기지 못하면 저장하지 않는다), 읽지 못한 파일은 덮어쓰지 않는다. self-test·스냅샷은 저장을 켜지 않는다.
- self-test(16.8 표에 더함, 255를 넘는 번호는 종료 코드 255·로그 규칙 그대로):
  - 263 RotatorInputFailed: 툴팁 앞말 "Roll: ", ° 표시(칸 글자), 끌기 → 값 바뀜·커밋 콜백, 섞인 값에서 Rotator 콜백 안 부름(성분 콜백만).
  - 264 TransformInputFailed: 잠금 끌기에서 비율 유지(0을 지나도), 비율로 바뀐 축도 성분 콜백, 섞인 값에서 되돌리기 보임, 누름 → 기본값.
  - 265 ColorPropertyFailed: 누름 → 피커 열림(지금 색을 보임), OK로 닫힘(고른 색 반영은 UW4p 색 선택 self-test가 본다).
  - 266 BindingTableFailed: 검색 토큰 거르기, chord 다시 지정(칸 누름 → F5) → 그 키로 명령 실행(마우스 버튼 거부는 단위 시험 — 칸은 키보드 chord만 받는다).
  - 267 BindingConflictFailed: 충돌 팝업(초점이 팝업으로), Escape → 팝업 닫힘·바뀌지 않음, Override 버튼 누름 → 다른 명령의 그 칸만 비움(다른 칸 유지), Reset All 버튼 → 확인 팝업 OK → 모두 기본.
- 단위 시험: 회전 성분 대응·툴팁·색·단위·Swizzle 거부, 섞인 값 콜백 규칙, 변환 잠금 비율(끌기·확정·0 근처), 되돌리기 보임, Copy/Paste 글자 왕복·실패, 위치 "1m" 입력, 명령 나열·범주·FindByChord 범위·SetChord 기본값 같으면 항목 지움·바뀜 알림(알림 안에서 자기·다른 구독 떼기·더하기)·Reassign 원자성·JSON5 왕복(보조 키 플래그 포함)·모르는 GUID·항목 오류(잘못된 chord·중복 GUID·빠진 칸 키)·기본과 같은 항목 버림·겹친 단축키 Warning(로그 수집), ChordEditBox 즉시 확정·충돌·취소(초점 잃음)·같은 명령 다른 칸 이동·Escape 팝업 닫기·지우기 버튼 보임·힌트, 표 검색 토큰(대소문자 무시·context 정확 일치)·이름 툴팁 형식·정렬, 회전 행 Rotator 콜백, 잠금 확정 세 성분 콜백, 스핀 실행 중 끄기, Paste 범위 자름.
- 순서: UW4d2a RotatorInputBox(UiFramework — 지금 가능) → d2c0 명령 기반 보강(UiFramework) → rocks-e8 ToolElements 이동 push 뒤(32장 d1c와 같은 조건) d2b ResetToDefaultButton·TransformInputBox → d2c ChordEditBox·CommandBindingTable → d2d 갤러리 행·self-test(Color Property 행은 ColorPicker의 ToolElements 이동 뒤 경로 — RocksStrata 05장). 리뷰어 한 명은 UW4d2 끝에.
- 사람 확인(끝에 모아서): 회전·변환 끌기 느낌, 잠금 배율 끌기, 명령 표 다시 지정·충돌 흐름.

### 34.9 교차 검증 반영(2026-12-02, 개정 2)

1. 축 이름은 툴팁만, 칸 안은 색 막대(34.2). 2. `colorAxisLabels` 기본 false, 스핀 명시(34.2). 3. 슬라이더 범위가 값 범위도 정함(34.2). 4. 레이블 여백·섞인 값 글자·Swizzle 범위·LeftUpForward 미지원·출처 줄(34.1·34.2). 5. 단위 기본 Degrees·끌 수 있음, `Rotator<double>`·성분 대응 표(34.2). 6. 기준을 ComponentTransformDetails로, AnimationWidgets 경로 정정(34.1·34.3). 7. 변환 상수 표(34.3). 8. 배율 잠금을 ConstrainVector로 UE 디테일 패널 방식·0 규칙·저장 키(34.3). 9. 되돌리기 보임 규칙(섞인 값 포함)·행 콜백·공용 `ResetToDefaultButton`·아이콘(34.3·34.4). 10. 값 API를 행별 Optional 성분으로, Euler 보존(34.3). 11. 행 플래그·Copy/Paste 넣음, Relative/World·Mirror·회전 표현 미룸(34.3). 12. 위치 단위 표시 기본 끔·"1m" 입력(34.3). 13. 충돌 팝업·Override·같은 칸만 비움·취소(34.6). 14. `ChordEditBox` 분리·폭·지우기 버튼·힌트·키보드만·Escape 바인딩(34.6). 15. 명령 기반 보강 d2c0(34.5). 16. 저장을 JSON5로 바꾸고 이진 제거·즉시 저장(34.5). 17. 검색 토큰·기본값 툴팁·Reset All 확인 넣음, 가져오기·내보내기 미룸, 실행 횟수 정정(34.7·34.8). 18. 모듈 판정 확정과 ToolElements 선행 조건(34.2·34.3·34.8). 19. 263–267 확인과 시험 보강(34.8). 20. 16.7·16.8·09장·README 정합(같은 커밋).

### 34.10 UW4d2 구현 리뷰 반영(2026-12-04, 개정 4)

리뷰어 한 명이 d2a–d2d(1eb6ba8d5·d4b8c1bdf·47744bf76·5b6a07a27·352e14226)를 UE 5.8 원문과 대조했다. 30건 모두 반영한다.

| 번호 | 지적 | 반영 |
|---|---|---|
| 1 | ChordEditBox.cpp include에 역슬래시 | `/`로, 자기 헤더를 첫 줄로 |
| 2 | 바뀜 알림 안에서 구독 추가·제거 시 실행 중 Delegate 이동(Fatal) | `MulticastDelegate`·`DelegateHandle`(34.5) |
| 3 | 회전 행이 RotatorInputBox 내부 처리기를 덮음 | RotatorInputBox 콜백으로 연결(34.3) |
| 4 | 배율 잠금이 바꾼 다른 축을 알리지 않음 | 다른 축도 성분 콜백(34.3) |
| 5 | 충돌 팝업 중 Escape 삼킴, 팝업에 초점 없음 | 팝업 열림이면 MenuAnchor로 넘김, `OpenFocused`(34.6) |
| 6 | Override 두 번 커밋·알림 두 번·부분 실패 | `Reassign`(34.5) |
| 7 | Deserialize 실패 대부분 로그 없음 | 실패 지점마다 Warning(34.5) |
| 8 | 표가 `CommandInfo` 주소를 들음(Add 뒤 dangling) | {셋, GUID}(34.7) |
| 9 | 같은 명령 다른 칸도 충돌 팝업(자기 자신을 가리킴) | 칸 이동(34.6) |
| 10 | 바인딩 없는 칸에 힌트 없음 | "Type a new binding"(34.6) |
| 11 | 글자색 흰색 고정 | 테마 전경 + 렌더 불투명도(34.6) |
| 12 | 이름 툴팁 형식 | UE 형식(34.7) |
| 13 | 정렬이 UE와 다름·대소문자 구분 | `FChordSort` 규칙(34.7) |
| 14 | `context:` 따옴표 무시 | 따옴표면 정확 일치(34.7) |
| 15 | 명령 행 접근성 없음 | ListItem·명령 이름(34.7) |
| 16 | 스핀 끄기를 실행 중에 못 바꿈 | `SetMultipleTargets`·`NumericEntryBox::SetAllowSpin`(34.3) |
| 17 | 메뉴 판정이 행 전체 | 이름 칸 상자(34.3) |
| 18 | Paste·복원 콜백이 자르기 전 값, 부분 실패 | 칸 값·전부 아니면 되돌림(34.3) |
| 19 | 갤러리 토글·잠금 저장·단축키 저장 없음 | 34.8 갤러리 설정 저장 |
| 20 | 15장 "없음", 회전 글자 예시, 상수 출처 | 15장 "있음(34.4)", 6자리 예시, `ChordConflictWrapWidth` 출처 SChordEditBox `OnGetContentForConflictPopup` |
| 21 | 반환값 `(void)` 버림 | 실패 Warning 로그 |
| 22 | "General" 글자 | `BindingDefaultCategoryLabel` |
| 23 | `TransformRotationSpinDelta` 안 씀 | 회전 행에 명시 |
| 24 | 잠금 아이콘을 자식 캐스트로 찾음 | 멤버로 |
| 25 | 행 지우기 루프가 실패하면 무한 | 실패 로그 후 중단 |
| 26 | 공개 API 주석 누락 | 목적·오류·수명 주석 |
| 27 | 빠진 칸 키를 해제로 읽음, 기본과 같은 항목 남김 | CorruptData, 버림(34.5) |
| 28–30 | 시험 공백 | 34.8 단위 시험·self-test 목록 |

- 리뷰 밖에서 찾은 것: 표 검색의 "대소문자 무시"가 실제로는 byte 비교였다(`EqualsIgnoreCase`가 길이 같고 앞이 같으면 참 — 대소문자 구분). ASCII 대소문자 무시로 고치고 시험한다.
