#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class MaterialInstanceObject;

// 함수 인스턴스에서 파라미터가 아닌 속성(부모 함수와 미리보기 메시)을 읽고 쓴다(Docs/Design/
// MaterialEditor 15.7절). 창은 머티리얼 인스턴스와 같은 객체로 보이고, 함수 인스턴스에 없는 속성은
// 숨긴다.
//
// 사용 예:
//   (void)ReadFunctionInstanceSettings(packages, instance, showsParent, shown);
//   ... 사용자가 shown을 고친 뒤 ...
//   auto parent = OpenMaterialAsset(packages, shown.functionParent.assetId);
//   auto changed = WriteFunctionInstanceSettings(packages, instance, shown, parent.Value());
//
// 스레드: 에셋 Registry의 소유 스레드 전용이다.

// instance의 부모와 메시를 out에 쓴다. 나머지는 그대로다. showsParent는 Parent 칸을 보이는가다.
// 오류: 객체를 읽지 못함, 부모의 패키지가 열려 있지 않음 NotFound.
Result<void> ReadFunctionInstanceSettings(EditorPackageSet& packages, ObjectHandle instance,
                                          bool showsParent, MaterialInstanceObject& out) noexcept;

// settings의 부모(연 객체는 parent)와 메시를 instance에 쓴다. 바뀐 것이 있으면 참이다. 기록과
// 통지는 하지 않는다(편집 명령 안에서 부른다). 오류: instance를 쓸 수 없음, parent가 함수도 함수
// 인스턴스도 아니면 TypeMismatch.
Result<bool> WriteFunctionInstanceSettings(EditorPackageSet& packages, ObjectHandle instance,
                                           const MaterialInstanceObject& settings,
                                           ObjectHandle parent) noexcept;

// WriteFunctionInstanceSettings가 고치는 MaterialFunctionInstance 필드의 이름이다.
Span<const StringView> FunctionInstanceSettingFields() noexcept;

// instance의 부모를 parent로 바꿔도 되는지 본다. 열린 객체의 지금 부모를 따라간다. 오류: 자기
// 자신이나 자기 자식이면 CycleDetected, 사슬이 너무 길어지면 CapacityExceeded, 객체를 읽지 못함.
Result<void> CheckFunctionInstanceParent(EditorPackageSet& packages, ObjectHandle instance,
                                         ObjectHandle parent) noexcept;

// instance의 부모 에셋이다. 부모가 없으면 null id다. 오류: 객체를 읽지 못함, 부모의 패키지가 열려
// 있지 않음 NotFound.
Result<AssetId> ReadFunctionInstanceParent(EditorPackageSet& packages,
                                           ObjectHandle instance) noexcept;

// asset(MaterialFunction이나 MaterialFunctionInstance)의 쓰임이다. 인스턴스면 사슬 끝 함수의
// 것이다. 닫힌 에셋은 연다. 부모가 없으면 비었다. 오류: 에셋을 열지 못함, 함수가 아니면
// TypeMismatch, 사슬이 돌면 CycleDetected.
Result<Optional<material::MaterialFunctionUsage>>
ReadMaterialFunctionUsage(EditorPackageSet& packages, AssetId asset) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
