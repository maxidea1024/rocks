#pragma once

#include <Inspector/InspectorPreferences.h>
#include <Inspector/InspectorValueEditors.h>

namespace rocks::editor {

// 기본 값 칸 공장이다(Docs/Design/RocksStrata 29장 STD112 — RegisterDefaultValueEditors가
// 등록한다). 대상 값이 다르면(item.undetermined) "Multiple Values" 모양이다(29.4절 3).

// bool: 체크 상자(다르면 미정 상태 — UE SPropertyEditorBool).
Result<InspectorValueCell> MakeBoolValue(const InspectorValueArgs& args) noexcept;

// 정수 8종·실수 2종: 숫자 칸(끌기는 끌기 명령 하나 — UE SPropertyEditorNumeric).
Result<InspectorValueCell> MakeNumericValue(const InspectorValueArgs& args) noexcept;

// Utf8String·Name: 글자 상자(Enter·초점 잃음에 쓴다, 다르면 빈 글자 + 힌트 — UE
// SPropertyEditorText).
Result<InspectorValueCell> MakeTextBoxValue(const InspectorValueArgs& args) noexcept;

// enum: 콤보(숨김 열거자 제외, 표시 이름 — UE SPropertyEditorCombo).
Result<InspectorValueCell> MakeEnumValue(const InspectorValueArgs& args) noexcept;

// 컴포넌트의 Mobility: Static·Stationary·Movable 분할 단추(다르면 고름 없음 — UE
// FMobilityCustomization). 대상에 빛이 있으면 툴팁이 빛의 것이다.
Result<InspectorValueCell> MakeMobilityValue(const InspectorValueArgs& args) noexcept;

// 벡터(Vec2·Vec2d·Vec3·Vec3d·Vec4·Vec4d·IntVec2·IntVec3): 성분 칸(축 색 — 성분 확정은 그 멤버 Set,
// 끌기는 그 멤버 끌기 — UE FMathStructCustomization, 29장 ST6b3a 세부 4).
Result<InspectorValueCell> MakeVectorValue(const InspectorValueArgs& args) noexcept;

// 비율 행 배율 칸(원본이 부른다 — 구획 행 keepsRatio, 29장 ST6d2c2): x·y·z 숫자 멤버 struct의
// TransformRowValue 배율 행(격자 폭, 잠금 버튼은 ScaleLock()으로 내주고 이름 칸에 둔다 — 원본
// MakeNameExtension). 성분 쓰기는 벡터 칸과 같이 멤버로 가고 잠금은 원본이 대상마다 맞춘다. 잠금
// 버튼은 preferences를 바꾸고 다시 보이기가 preferences를 따른다(null이면 잠금은 칸 안에서만
// 바뀐다). 오류: x·y·z 멤버가 없으면 NotFound, 숫자가 아니면 TypeMismatch, 칸 만들기 오류.
Result<InspectorValueCell> MakeScaleValue(const InspectorValueArgs& args,
                                          InspectorPreferences* preferences) noexcept;

// Rotator·Rotatord: Roll·Pitch·Yaw 칸(벡터와 같은 규칙).
Result<InspectorValueCell> MakeRotatorValue(const InspectorValueArgs& args) noexcept;

// Quat·Quatd: Euler 칸(확정은 새 quaternion 네 멤버 SetMembers, 끌기는 ST6d까지 끔).
Result<InspectorValueCell> MakeQuatValue(const InspectorValueArgs& args) noexcept;

// Color·LinearColor: 색 견본 + 선택기(닫힐 때 네 채널 SetMembers 한 번, 취소는 쓰지 않음 — UE
// FColorStructCustomization).
Result<InspectorValueCell> MakeColorValue(const InspectorValueArgs& args) noexcept;

// Optional(원본이 부른다 — 모양이 원본 몫이라 등록부 밖): 모두 unset이면 "Set to Value" 단추,
// 대상마다 다르면 "Multiple States" 콤보("Set all to Value"·"Set all to None"), 모두 set이면 안쪽
// 칸(inner — 안쪽 형식 공장, 없으면 생략) 뒤 지우기 단추, 읽지 못하면 빈 칸이다(UE
// SPropertyEditorOptional — 29장 ST6b3c 세부 3). platforms면 안쪽이 플랫폼별 값이라 안쪽 칸이
// MakePlatformHeaderValue다(ST6d8).
Result<InspectorValueCell> MakeOptionalValue(const InspectorValueArgs& args,
                                             const InspectorShape& shape,
                                             InspectorValueFactory inner, bool platforms) noexcept;

// 플랫폼별 값(PerPlatformFloat·Int32·Bool) 머리 행(원본이 부른다 — 29장 ST6d8): 기본값 칸(inner) 뒤
// 더하기 단추다. 누르면 덮어쓰지 않은 플랫폼 메뉴를 펼치고, 고르면 AddPlatform이다(UE
// SPerPlatformPropertiesWidget의 기본값 칸·콤보 단추).
Result<InspectorValueCell> MakePlatformHeaderValue(const InspectorValueArgs& args,
                                                   InspectorValueFactory inner) noexcept;

// 플랫폼 덮어쓰기 행(원본이 부른다 — 29장 ST6d8): 값 칸(inner) 뒤 지우기 단추(RemovePlatform)다.
// partial(일부 대상에만 있는 이름)이면 값 칸은 꺼지고 지우기만 된다. platform은 툴팁의 이름이다.
Result<InspectorValueCell> MakePlatformOverrideValue(const InspectorValueArgs& args,
                                                     InspectorValueFactory inner, bool partial,
                                                     StringView platform) noexcept;

// InstancedStruct: 형 콤보("None" + 담을 수 있는 struct 후보 표시 이름 — 고르면 SetInstancedType,
// 대상마다 형이 다르면 고름 없음 — UE SInstancedStructPicker, 29장 ST6b3c 세부 4).
Result<InspectorValueCell> MakeInstancedStructValue(const InspectorValueArgs& args) noexcept;

// ClassReference: 클래스 콤보("None"(NoClear면 없음) + 고를 수 있는 클래스 표시 이름 — 고르면 Set,
// 대상마다 다르면 고름 없음 — UE SPropertyEditorClass, 29장 ST6b3d 세부 3).
Result<InspectorValueCell> MakeClassValue(const InspectorValueArgs& args) noexcept;

// ObjectReference·WeakObjectReference: 검색 콤보("None"(NoClear면 없음) + 레벨 객체 후보 — 펼칠
// 때마다 다시 읽는다, 고르면 Set) 뒤 Use Selected·찾아가기 단추(UE SPropertyMenuActorPicker·
// SPropertyEditorAsset Actor 모양, 29장 ST6b3d 세부 4).
Result<InspectorValueCell> MakeObjectValue(const InspectorValueArgs& args) noexcept;

// AssetId·SoftObjectReference: 객체 참조 칸과 같은 모양이다(후보는 에셋 색인, Use Selected는 Asset
// Browser 선택, 찾아가기는 Asset Browser에서 보이기 — UE SPropertyEditorAsset, 29장 ST6b3d 세부 5).
// Soft 값의 객체 경로가 비어 있지 않으면 고름 없음이다.
Result<InspectorValueCell> MakeAssetValue(const InspectorValueArgs& args) noexcept;

// 에셋 문서의 ObjectReference·WeakObjectReference(FieldHandle::PicksAssets): 에셋 칸 모양이고
// 고르면 그 에셋을 열어 대표 객체 handle을 쓴다(UE SPropertyEditorAsset UObject 모양, 29장 ST6b3d
// 세부 6). MakeObjectValue가 고른다(등록부 공장이 아니다).
Result<InspectorValueCell> MakeAssetObjectValue(const InspectorValueArgs& args) noexcept;

// Text: 원문 글자 상자 + 고급 메뉴 단추(Localize·Code Text·Unlink·읽기 전용 줄 — Docs/Design/
// Localization 6.4절 "LZ5c1 구현 규칙", UE STextPropertyEditableTextBox). 코드 문구·잎 형태가 없는
// 값(Format·숫자 이력)이 섞이면 상자는 읽기 전용이다. 서식 오류는 상자 오류 표시다.
Result<InspectorValueCell> MakeTextValue(const InspectorValueArgs& args) noexcept;

// String·Name 후보 콤보(Docs/Design/EditorMetadata 2.5절 Options — UE GetOptions,
// Localization 8.4절 LZ5e3): 검색 콤보다. 후보는 FieldHandle::ValueOptions이고 칸을 만들 때와 펼칠
// 때마다 다시 읽는다. 지금 값이 후보에 없으면 맨 앞에 더한다(빈 값은 더하지 않고 고름 없음). 대상
// 값이 다르면 고름 없음이다. 후보 함수 실패는 칸마다 Warning 한 번 뒤 지금 값만 있는 목록이다. 읽기
// 전용 행은 꺼진 콤보다.
Result<InspectorValueCell> MakeOptionsValue(const InspectorValueArgs& args) noexcept;

// Guid·Digest256: 읽기 전용 글자.
Result<InspectorValueCell> MakeReadOnlyValue(const InspectorValueArgs& args) noexcept;

// PropertyBag: 읽기 전용 요약 "PropertyBag (n)"(n = 서술 수 — 대상마다 배치가 다르면 "Multiple
// Values", Docs/Design/ReflectionExtensions.ko.md 28.6절 B9n4b). 묶음 편집기는 StateTree 편집
// 단계다.
Result<InspectorValueCell> MakePropertyBagValue(const InspectorValueArgs& args) noexcept;

} // namespace rocks::editor
