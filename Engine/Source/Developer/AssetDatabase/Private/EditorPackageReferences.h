#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks::editor_package_detail {

// info(열린 패키지)에 아직 고치지 않은 끊긴 참조가 없는지 본다. 파일을 쓰기 전의 거부에 쓴다.
// 판정은 EditorPackageSet::FirstUnresolved와 같지만, 할당 실패를 끊긴 참조로 알리지 않고 그대로
// 돌려준다. approved에 있는 대상은 막지 않는다. allocator는 판정하는 동안만 쓴다.
//
// 사용 예(쓰기 전 거부):
//   AssetDiagnostic diagnostic;
//   if (auto checked = CheckReferences(allocator, registry, access, info, {}, diagnostic);
//       !checked) {
//       return EditorFail<void>(failure, diagnostic);
//   }
//
// 오류(diagnostic도 채운다. asset은 info의 id다):
//   - InvalidArgument: 끊긴 참조가 남았다. 코드는 MissingDependency이고 related가 그 대상이다.
//   - OutOfMemory: 판정하지 못했다.
Result<void> CheckReferences(Allocator& allocator, ObjectRegistry& registry,
                             const ObjectAccessContext& access, const EditorPackageInfo& info,
                             Span<const EditorApprovedDrop> approved,
                             AssetDiagnostic& diagnostic) noexcept;

} // namespace rocks::editor_package_detail
