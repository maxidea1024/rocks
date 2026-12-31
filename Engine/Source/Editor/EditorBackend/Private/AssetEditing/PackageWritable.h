#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor::detail {

// objects의 패키지를 모두 고쳐 저장할 수 있는지다(기록하는 에셋 편집의 첫 검사). 아무것도 바꾸지
// 않는다. 오류: 열린 패키지에 없는 객체 NotFound, 읽기 전용이거나 쓰기 보호된 패키지
// PermissionDenied, 객체 조회 오류.
Result<void> CheckPackagesWritable(EditorPackageSet& packages,
                                   Span<const ObjectHandle> objects) noexcept;

} // namespace rocks::editor::detail
