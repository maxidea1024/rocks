#pragma once

#include <Meta/Annotations.h>
#include <World/Actor.h>

namespace rocks::inspector_gallery {

// 갤러리 Actor다(Docs/Design/RocksStrata 29장 ST6e2): 갤러리 장면이 둘을 만들고 각각에
// InspectorGalleryComponent를 단다(Actor 배치의 Transform·이름 행 대신 컴포넌트 행만 본다).
ROCKS_CLASS()
class InspectorGalleryActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    using Actor::Actor;
};

} // namespace rocks::inspector_gallery
