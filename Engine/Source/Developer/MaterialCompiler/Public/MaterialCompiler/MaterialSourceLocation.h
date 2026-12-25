#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>

// 생성 원문 한 줄의 원인 노드다(Docs/Design/MaterialSystem 7.6·7.7절 원문 위치 지도). 하위 컴파일러
// 오류의 줄 번호를 그래프 노드로 되돌릴 때 쓴다.
namespace rocks::material {

struct MaterialSourceLocation {
    // 생성 파일의 줄 번호(1부터)다.
    uint32 line = 0;
    // 그 줄의 값을 처음 낸 노드다(IR 원인 위치 — 6.8절). Custom 함수의 줄이면 그 함수를 처음 부른
    // Custom 노드다. 머티리얼 함수 안의 노드면 펼친 사본의 id이고, 부른 노드는
    // MaterialTranslation::expandedSites에서 찾는다.
    Guid node;
    // Custom 노드가 쓴 HLSL 안의 줄 번호(1부터)다. 그 밖의 줄은 0이다.
    uint32 codeLine = 0;
};

} // namespace rocks::material
