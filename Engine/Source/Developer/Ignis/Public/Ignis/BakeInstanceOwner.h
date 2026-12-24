#pragma once

#include <Base/Guid.h>

namespace rocks {

// 구운 결과가 속한 저장 단위다(Docs/Design/Ignis 14.17.3절). 쿠킹이 이 값으로 결과를 그 Actor나
// 배치가 든 스트리밍 셀에 싣는다. StreamingActorDescriptor의 entity·kind와 같은 값이다.
struct BakeInstanceOwner {
    friend constexpr bool operator==(const BakeInstanceOwner&,
                                     const BakeInstanceOwner&) noexcept = default;

    // World 안 Entity Guid이거나 배치의 인스턴스 Guid다. 셀에 이 값이 없으면 결과는 주 본문에
    // 남는다(저장하지 않는 생성 Actor는 늘 그렇다).
    Guid id{};
    // 참이면 배치(prefab 인스턴스)다. Actor와 배치의 Guid가 같을 수 있어 함께 본다.
    bool isPlacement = false;
};

} // namespace rocks
