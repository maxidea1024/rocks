#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct MaterialCookGatherContext;

} // namespace rocks

namespace rocks::detail {

// material의 그래프에서 callPath(바깥 호출부터)가 부르는 함수 에셋이다. 함수 안 파라미터의 키가
// 이것을 소유 에셋으로 갖는다. 함수 인스턴스를 부르면 그 인스턴스다. 저장한 키의 소유 에셋은 호출이
// 다른 함수를 부르게 되면 낡으므로 지금 그래프에서 다시 읽을 때 쓴다.
//
// material은 Material이거나 그 인스턴스다. 인스턴스면 부모를 그대로 따라간다. 호출을 따라갈 수
// 없으면(없어진 노드, 열 수 없는 함수) null id다. 오류: 할당 실패, Registry 조회 오류.
Result<AssetId> FindMaterialFunctionCallOwner(const MaterialCookGatherContext& context,
                                              ObjectHandle material,
                                              Span<const Guid> callPath) noexcept;

} // namespace rocks::detail

#endif // ROCKS_WITH_EDITOR_DATA
