#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <PoseRetargetTools/RetargetSlot.h>

namespace rocks {
class AssetDatabaseLock;
struct AssetDiagnostic;
class EditorPackageSet;
} // namespace rocks

namespace rocks::clip_retarget {

struct OpenedRetarget;

// 열린 composition이 쓰는 슬롯 가운데 대상 뼈대에 없는 것을 out에 더한다. 이미 out에 있는 슬롯과
// 원본 뼈대에도 없는 슬롯은 더하지 않는다. 오류: 빌리는 오류, 이름 조회의 오류, OutOfMemory.
Result<void> FindMissingSlots(EditorPackageSet& set, const OpenedRetarget& assets,
                              ObjectHandle composition, Array<RetargetSlot>& out) noexcept;

// slots를 대상 뼈대에 더하고 저장한다. 없는 그룹은 만든다. 비어 있으면 아무것도 하지 않는다.
// 실패하면 뼈대는 앞의 상태다. 오류(Error 로그, failure 진단): SaveSkeletonEdit의 것.
Result<void> SaveMissingSlots(EditorPackageSet& set, const AssetDatabaseLock& lock,
                              const OpenedRetarget& assets, Span<const RetargetSlot> slots,
                              AssetDiagnostic* failure) noexcept;

} // namespace rocks::clip_retarget
