#pragma once

#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::exchange_detail {

// 문서와 배치의 해시다(Docs/Design/UnrealExchange 28.5절). 재임포트가 앞 임포트 뒤에 고친 것이
// 있는지 볼 때 쓴다. 저장하고 다시 읽어도 같다. 이름의 대소문자도 본다. 문서는 정규 순서여야 한다.
// 오류: 이름의 오류.
//
//   auto hash = HashRigGraph(rig.document, rig.layout, names);
ROCKS_UNREALEXCHANGE_API Result<ContentHash>
HashRigGraph(const nodegraph::GraphDocument& document, const nodegraph::GraphDocumentLayout& layout,
             NamePool& names) noexcept;

} // namespace rocks::exchange_detail
