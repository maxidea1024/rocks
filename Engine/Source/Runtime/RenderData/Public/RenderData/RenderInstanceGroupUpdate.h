#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderInstanceGroupValues.h>
#include <RenderData/RenderInstanceMatrix.h>
#include <RenderData/RenderInstancePayload.h>

namespace rocks::render {

// 인스턴스 묶음 하나의 갱신이다(Docs/Design/Renderer 55.2절). 한 갱신은 마지막 상태다: 바뀐 자리만
// 싣거나(all이 비어 있다), all에 모든 자리를 싣는다(자리 배열은 비어 있다). 어느 쪽인지는 양의
// 차이일 뿐이고 이전 변환이 이어지는지는 자리의 표시가 정한다.
//
// 배열은 frame arena에 있어 장면이 복사한다. all은 소유권을 나눈다.
//
// 계약(어기면 장면이 세고 그 갱신을 버린다):
// - id는 종류가 InstancedStaticMesh인 장면 인스턴스다.
// - 모든 자리 번호는 values.slotCount보다 작다. 한 배열 안에서 겹치지 않는다.
// - emptied와 transformSlots는 겹치지 않는다. 장면이 아직 모르는 자리를 비우는 것은 된다(한 packet
//   안에서 생겼다 지워진 자리다).
// - 비어 있던 자리에 온 인스턴스에는 늘 Reset 표시가 있다.
// - 변환은 모두 유한하다. float 범위를 벗어난 값은 float의 가장 큰 값이다.
struct RenderInstanceGroupUpdate {
    RenderInstanceId id;
    RenderInstanceGroupValues values;

    // 변환이 바뀌었거나 새로 생긴 자리다. 네 배열의 길이가 같다.
    Span<const uint32> transformSlots;
    Span<const RenderInstanceMatrix> transforms;
    // RenderInstanceSlotFlagBits다.
    Span<const uint8> transformFlags;
    // 자리의 지금 세대다(picking이 돌려준다). 1부터다. 0은 picking 결과에서 자리가 없다는 뜻이다.
    Span<const uint32> generations;

    // random이 바뀐 자리와 값이다. 두 배열의 길이가 같다.
    Span<const uint32> randomSlots;
    Span<const float> randoms;

    // custom data가 바뀐 자리와, 자리마다 values.customDataCount개의 값이다.
    Span<const uint32> customSlots;
    Span<const float> customData;

    // 인스턴스가 없어진 자리다.
    Span<const uint32> emptied;

    // 모든 자리다. 비어 있으면 위 배열을 쓴다.
    SharedPtr<const RenderInstancePayload> all;
    // all->flags가 비었을 때 모든 자리의 표시다.
    uint8 allFlags = 0;
    // all->generations가 비었을 때 모든 자리의 세대다. 인스턴스가 있으면 1부터다.
    uint32 allGeneration = 0;
};

} // namespace rocks::render
