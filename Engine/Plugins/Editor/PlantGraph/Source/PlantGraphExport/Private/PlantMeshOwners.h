#pragma once

#include <AssetDatabase/AssetService.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks::plant {

// 메시 mesh를 만든 다른 식물 그래프나 인스턴스의 논리 경로를 path에
// 적는다(Docs/Design/Foliage 21.9절). self가 만든 것이거나 아무도 기록하지 않았으면 비운다. 복사할
// 때 따라온 기록과 지워진 노드의 기록은 보지 않는다. 연 것은 부른 쪽이 닫는다. 오류: 할당 실패.
Result<void> FindOtherPlantOwner(AssetService& service, AssetId mesh, AssetId self,
                                 String& path) noexcept;

} // namespace rocks::plant
