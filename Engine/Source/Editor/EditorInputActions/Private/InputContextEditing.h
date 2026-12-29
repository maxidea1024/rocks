#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "InputBindingOrder.h"

#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class EditCommands;
class EditDocument;

// 고칠 입력 컨텍스트다. 모두 편집하는 동안 산다.
struct InputContextEditTarget {
    EditorPackageSet* packages = nullptr;
    EditDocument* document = nullptr;
    EditCommands* commands = nullptr;
    ObjectHandle context{};
};

// 기본 매핑 목록(InputContextData::bindings)이다. 다른 값은 프로필 번호다(profileOverrides).
inline constexpr uint32 BaseInputMappings = NumericLimits<uint32>::Max();

// 입력 컨텍스트의 매핑 편집이다(Docs/Design/InputActions 9.4절 규칙 2–8 — UE
// FActionMappingsNodeBuilderEx). 하나가 undo 하나이고, 매핑과 함께 InputContext::actions를
// 바인딩에 맞춘다(ContextActionPlan). list는 BaseInputMappings나 프로필 번호다. 소유 스레드
// 전용이다.
//
// 사용 예:
//   const InputContextEditTarget target{&packages, document, commands, context};
//   (void)AddInputMapping(target, BaseInputMappings, {});            // 액션과 키가 빈 매핑
//   auto combined = SetInputMappingAction(target, BaseInputMappings, {}, chosen);
//   if (combined && combined.Value()) { /* 이미 있던 묶음과 합쳐짐 */ }
//
// 공통 오류: 재료가 모자라거나 없는 목록·번호 InvalidArgument, 편집 거부 PermissionDenied나 그
// 까닭, 할당 실패. 실패하면 아무것도 바뀌지 않는다. 바뀔 것이 없으면 기록 없이 성공한다.

// action의 매핑 하나를 끝에 더한다. 키는 비어 있다. action이 비면 액션이 빈 매핑이다. 그 밖의
// 오류: 이 목록에 매핑이 없는 액션을 열지 못하면 그 오류다(이미 있는 묶음에는 액션 에셋이 없어도
// 더한다).
Result<void> AddInputMapping(const InputContextEditTarget& target, uint32 list,
                             const Guid& action) noexcept;
// 목록의 매핑을 모두 지운다.
Result<void> ClearInputMappings(const InputContextEditTarget& target, uint32 list) noexcept;
// 목록을 클립보드 글로 out에 쓴다(WriteInputMappings). 아무것도 바꾸지 않는다. 그 밖의 오류:
// 글로 쓸 수 없는 메타데이터 Unsupported.
Result<void> CopyInputMappings(const InputContextEditTarget& target, uint32 list,
                               StringBuilderBase& out) noexcept;
// 목록을 text의 매핑으로 통째로 바꾼다. 매핑의 커브 에셋도 함께 옮긴다. 이 프로젝트에 없는 커브는
// 비우고 Warning을 남긴다. 없는 액션은 그대로 적는다(묶음 머리가 알린다). 그 밖의 오류: 매핑의
// 글이 아님 InvalidArgument.
Result<void> PasteInputMappings(const InputContextEditTarget& target, uint32 list,
                                StringView text) noexcept;
// index 매핑 하나를 지운다.
Result<void> RemoveInputMapping(const InputContextEditTarget& target, uint32 list,
                                uint32 index) noexcept;
// index 매핑의 키를 바꾼다. key는 매핑에 적는 이름이다(InputKeyName — 비면 키 없음).
Result<void> SetInputMappingKey(const InputContextEditTarget& target, uint32 list, uint32 index,
                                StringView key) noexcept;
// action의 매핑을 모두 지운다.
Result<void> RemoveInputMappingGroup(const InputContextEditTarget& target, uint32 list,
                                     const Guid& action) noexcept;
// from의 매핑을 모두 chosen 액션으로 바꾼다. chosen이 null이면 액션을 비운다. chosen의 매핑이 이미
// 있어 묶음이 합쳐졌으면 참이다. 그 밖의 오류: chosen이 입력 액션이 아니면 TypeMismatch, 열기의
// 오류.
Result<bool> SetInputMappingAction(const InputContextEditTarget& target, uint32 list,
                                   const Guid& from, AssetId chosen) noexcept;
// from 매핑을 같은 묶음의 onto 매핑 위나 아래로 옮긴다(TryMoveInputBinding).
Result<void> MoveInputMapping(const InputContextEditTarget& target, uint32 list, uint32 from,
                              uint32 onto, InputDropSide side) noexcept;
// moved 액션의 묶음을 onto 액션의 묶음 위나 아래로 옮긴다(TryMoveInputBindingGroup).
Result<void> MoveInputMappingGroup(const InputContextEditTarget& target, uint32 list,
                                   const Guid& moved, const Guid& onto,
                                   InputDropSide side) noexcept;

// 이름과 매핑이 빈 프로필을 끝에 더한다.
Result<void> AddInputMappingProfile(const InputContextEditTarget& target) noexcept;
// profile번 프로필을 그 매핑과 함께 지운다.
Result<void> RemoveInputMappingProfile(const InputContextEditTarget& target,
                                       uint32 profile) noexcept;
// 프로필을 모두 지운다.
Result<void> ClearInputMappingProfiles(const InputContextEditTarget& target) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
