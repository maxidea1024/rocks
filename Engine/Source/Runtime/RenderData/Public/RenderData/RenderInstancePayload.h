#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderInstanceMatrix.h>

namespace rocks::render {

// 묶음의 모든 자리를 담은 공유 객체다(Docs/Design/Renderer 55.2절). 워커나 게임 스레드가 만들고
// SharedPtr<const RenderInstancePayload>로 넘긴다. 만든 뒤에는 바꾸지 않으므로 여러 스레드가 함께
// 읽는다. 마지막 참조가 사라지는 스레드(보통 렌더 lane)가 지우므로 allocator는 여러 스레드에서 쓸
// 수 있어야 한다.
//
// 배열은 자리 순서다. occupied·generations·flags는 비어 있을 수 있다. 빈 배열의 뜻은 칸마다 적었다.
struct RenderInstancePayload {
    explicit RenderInstancePayload(Allocator& allocator) noexcept
        : transforms(allocator), randoms(allocator), customData(allocator), occupied(allocator),
          generations(allocator), flags(allocator) {
    }

    // 자리마다 하나다(길이 = slotCount). 빈 자리의 값은 뜻이 없다.
    Array<RenderInstanceMatrix> transforms;
    // [0, 1) 값이다(길이 = slotCount).
    Array<float> randoms;
    // 자리마다 customDataCount개를 이어 붙였다.
    Array<float> customData;
    // 자리 64개마다 한 칸이다. bit가 1이면 인스턴스가 있다. 비었으면 모든 자리에 있다.
    Array<uint64> occupied;
    // 자리의 세대다. 비었으면 모든 자리가 RenderInstanceGroupUpdate::allGeneration이다.
    Array<uint32> generations;
    // RenderInstanceSlotFlagBits다. 비었으면 모든 자리가 RenderInstanceGroupUpdate::allFlags다.
    Array<uint8> flags;
};

} // namespace rocks::render
