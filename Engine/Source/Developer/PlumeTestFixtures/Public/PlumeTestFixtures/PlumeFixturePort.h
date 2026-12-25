#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeDataPort.h>

namespace rocks {

// 포트 기반 시험 포트다(Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md 9.7.6절).
// 서술은 PlumeFixturePortDesc(멤버 핀 "Fixture", 함수 Scale·Emit·Tagged·Echo). PU8b–d 시험도 같은
// 포트를 쓴다.
ROCKS_CLASS()
class ROCKS_PLUMETESTFIXTURES_API PlumeFixturePort final : public PlumeDataPort {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeFixturePort(Allocator& allocator) noexcept : PlumeDataPort(allocator) {
    }

    // scale이 같으면 참이다(other는 같은 class — 부르는 쪽이 class를 본다).
    bool Equals(const PlumeDataPort& other) const noexcept override;

    // scale을 복사한다.
    Result<void> CopyToInternal(const PlumePortCopyTarget& target,
                                PlumeDataPort& destination) const noexcept override;

    ROCKS_PROPERTY() float scale = 1.0f;
};

} // namespace rocks
