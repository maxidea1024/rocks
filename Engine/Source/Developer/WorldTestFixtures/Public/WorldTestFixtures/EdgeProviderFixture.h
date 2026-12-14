#pragma once

#include <Core/Containers/Array.h>
#include <Meta/Annotations.h>
#include <World/Component.h>
#include <World/Navigation/INavEdgeProvider.h>

namespace rocks::world_fixture {

// 회피 경계 선분 제공자 fixture다(Docs/Design/AiRuntime 10.12절 Avoidance_VelocityCones): 시험이
// 넣은 선분을 그대로 준다.
ROCKS_CLASS()
class EdgeProviderFixture final : public Component, public INavEdgeProvider {
    ROCKS_GENERATED_BODY()

public:
    explicit EdgeProviderFixture(Allocator& allocator) noexcept
        : Component(allocator), edges(allocator) {
    }

    bool NavEdges(const Vec3d&, double, Array<NavEdgeSegment>& out) noexcept override {
        ++asks;
        return out.TryAppend(edges.View()).IsOk();
    }

    ROCKS_NATIVE() Array<NavEdgeSegment> edges;
    ROCKS_NATIVE() uint32 asks = 0;
};

} // namespace rocks::world_fixture
