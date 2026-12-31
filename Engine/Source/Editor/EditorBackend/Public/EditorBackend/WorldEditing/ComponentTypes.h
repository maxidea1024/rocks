#pragma once

#include <Object/TypeLease.h>

namespace rocks::editor {

// 사용자가 Actor에 더하거나 복제할 수 있는 컴포넌트 타입인지다(Docs/Design/RocksStrata/
// 62-ComponentDuplicate.ko.md 62.4절 — UE BlueprintSpawnableComponent). Component의 파생이고,
// 추상·폐기 예정이 아니고, NotPlaceable·HiddenInPicker가 아니다.
//
// 사용 예:
//   auto lease = types.Acquire(id);
//   if (lease && IsAddableComponentType(lease.Value())) {
//       // 목록에 더한다.
//   }
ROCKS_EDITORBACKEND_API bool IsAddableComponentType(const TypeLease& lease) noexcept;

} // namespace rocks::editor
