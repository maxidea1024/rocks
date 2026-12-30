#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <PlumeTestFixtures/PlumeFixtureTickPort.h>

namespace rocks {

// 제자리 갱신 시험 포트다(Docs/Design/Plume/09-DataPorts/09.13-Pu8f2ArrayPorts.ko.md 9.13.5절).
// PlumeFixtureTickPort와 같은 칸·실행 객체이고, 서술(PlumeFixtureRefreshPortDesc — 멤버 핀
// "Refresh")만 실행 bit에 RefreshInPlace를 더한다. 값만 바꾼 User 포트의 제자리 초기화 길과 그
// 실패 길(failInit)을 본다.
ROCKS_CLASS()
class ROCKS_PLUMETESTFIXTURES_API PlumeFixtureRefreshPort final : public PlumeFixtureTickPort {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeFixtureRefreshPort(Allocator& allocator) noexcept
        : PlumeFixtureTickPort(allocator) {
    }
};

} // namespace rocks
