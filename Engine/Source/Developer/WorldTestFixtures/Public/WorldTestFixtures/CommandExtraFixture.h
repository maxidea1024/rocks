#pragma once

#include <Meta/Annotations.h>
#include <WorldTestFixtures/CommandFixture.h>

namespace rocks::world_fixture {

// 파생 타입이 섞인 다중 대상 명령 시험 fixture다(Docs/Design/RocksStrata/19-EditDocuments.ko.md
// 19.10절 ST4e2b2): 기반 CommandProbeComponent의 필드는 함께 쓰이고, 파생 필드 extra는 기반
// 대상에서 풀리지 않는다(UnknownField).
ROCKS_CLASS()
class CommandProbeExtraComponent final : public CommandProbeComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit CommandProbeExtraComponent(Allocator& allocator) noexcept
        : CommandProbeComponent(allocator) {
    }

    ROCKS_PROPERTY(Edit) int32 extra = 0;
};

} // namespace rocks::world_fixture
