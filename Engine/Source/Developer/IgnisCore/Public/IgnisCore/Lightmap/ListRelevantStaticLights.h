#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Result.h>
#include <IgnisCore/Scene/BakeScene.h>

namespace rocks::ignis {

// 할당의 인스턴스 상자를 비출 수 있는 Static 광원의 번호를 오름차순으로 out에 쓴다. 에디터가 굽기
// 결과가 아직 맞는지 판정할 때 본다(Docs/Design/Ignis 9.6·11.3절). out의 앞 내용은 지운다.
//
// 실패: OutOfMemory.
ROCKS_IGNISCORE_API Result<void> ListRelevantStaticLights(const BakeScene& scene, uint32 allocation,
                                                          Array<uint32>& out) noexcept;

// 모든 할당의 목록이다.
struct RelevantStaticLights {
    explicit RelevantStaticLights(Allocator& allocator) noexcept
        : lights(allocator), ends(allocator), bounds(allocator) {
    }

    // ListRelevantStaticLights(scene, allocation, …)의 결과와 같다.
    Span<const uint32> Of(uint32 allocation) const noexcept {
        const uint32 first = allocation > 0 ? ends[allocation - 1] : 0;
        return Span<const uint32>(lights.Data() + first, ends[allocation] - first);
    }

    // 할당 순서로 이은 광원의 번호다.
    Array<uint32> lights;
    // 할당마다 lights에서 끝나는 자리다.
    Array<uint32> ends;
    // 할당마다 광원을 고를 때 쓴 상자다. 인스턴스를 감싸고 장면 원점이 기준이다. 정점이 없는 메시면
    // 비어 있다(Box::IsEmpty).
    Array<Box<double>> bounds;
};

// 모든 할당의 목록을 한꺼번에 만든다. 메시를 여러 인스턴스가 써도 그 정점은 한 번만 훑으므로
// 할당마다 부르는 것보다 싸다. out의 앞 내용은 지운다.
//
// 실패: OutOfMemory, CapacityExceeded(번호의 수가 uint32를 넘음).
ROCKS_IGNISCORE_API Result<void> ListAllRelevantStaticLights(const BakeScene& scene,
                                                             RelevantStaticLights& out) noexcept;

} // namespace rocks::ignis
