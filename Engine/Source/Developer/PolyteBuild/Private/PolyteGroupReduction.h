#pragma once

#include <Core/Result.h>
#include <PolyteBuild/PolyteDag.h>

// 묶음 하나를 줄여 부모 cluster를 만든다(Docs/Design/Polyte 2.4절 3·4, UE
// FClusterDAG::ReduceGroup).
namespace rocks::polyte_build {

struct GroupReductionInput {
    const PolyteClusterSet* set = nullptr;
    // 자식 cluster 번호다.
    Span<const uint32> children;
    // 자식 차례로 이어 붙인 정점마다의 잠금 표시다. 다른 묶음과 함께 쓰는 위치가 1이다.
    Span<const uint8> locked;
    // 섹션 번호의 상한(가장 큰 번호 + 1)이다.
    uint32 sectionCount = 0;
    bool lerpUvs = true;
    bool preserveArea = false;
    float maxEdgeLengthFactor = 0.0f;
};

struct GroupReduction {
    explicit GroupReduction(Allocator& allocator) noexcept : parents(allocator) {
    }

    // 부모 cluster다. reduced가 거짓이면 비어 있다. lodSphere·lodError·level·generatingGroup은
    // 호출자가 채운다.
    PolyteClusterSet parents;
    // 이번 축소의 오차(cm)다.
    float error = 0.0f;
    // cluster 수가 자식보다 줄었는지다.
    bool reduced = false;
    PolyteDagIssue issue = PolyteDagIssue::None;
};

// 자식을 합쳐 절반으로 줄이고 다시 나눈다. 임시 메모리는 out의 할당기에서 받는다. 오류: 할당 실패,
// 섹션이 지나치게 많음(Unsupported).
Result<void> ReducePolyteGroup(const GroupReductionInput& input, GroupReduction& out) noexcept;

} // namespace rocks::polyte_build
