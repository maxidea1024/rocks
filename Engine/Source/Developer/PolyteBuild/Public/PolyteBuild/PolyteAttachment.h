#pragma once

#include <PolyteBuild/PolyteVertexFormat.h>
#include <PolyteData/PolyteAttachmentTransform.h>

namespace rocks {

// 조립 메시에 부품 하나를 놓은 것이다(Docs/Design/Polyte 11장).
struct PolyteAttachment {
    // 부품 번호다.
    uint32 part = 0;
    PolyteAttachmentTransform transform;
    // 따라갈 본이다. 본이 움직이는 메시면 하나 이상이고 가중치의 합이 0보다 크다. 아니면 0개다.
    uint32 influenceCount = 0;
    uint16 bones[PolyteMaxInfluences] = {};
    uint16 weights[PolyteMaxInfluences] = {};
    // 여기부터는 빌드가 채운다. 변환이 길이를 늘리는 배수의 상한(PolyteAttachmentStretch)과, 이
    // 붙임을 자식으로 가진 묶음이다.
    float stretch = 1.0f;
    uint32 group = 0;
};

} // namespace rocks
