#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeDataPort.h>

namespace rocks {

// 이름 충돌 시험 포트다(같은 이름의 Plume 타입이 먼저 있으면 등록이 AlreadyExists — 9.7.7절).
// 시험이 서술을 직접 만든다.
ROCKS_CLASS()
class ROCKS_PLUMETESTFIXTURES_API PlumeFixtureClashPort final : public PlumeDataPort {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeFixtureClashPort(Allocator& allocator) noexcept : PlumeDataPort(allocator) {
    }

    // 설정 필드가 없어 같은 class면 늘 참이다.
    bool Equals(const PlumeDataPort& other) const noexcept override;

    // 설정 필드가 없어 복사할 것이 없다.
    Result<void> CopyToInternal(const PlumePortCopyTarget& target,
                                PlumeDataPort& destination) const noexcept override;

    // 시험 실행 객체를 만든다(Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md 9.10.9절 —
    // PlumeFixturePorts.h의 서술 주석이 함수별 값을 적는다).
    Result<UniquePtr<PlumePortRuntime>>
    MakeRuntime(const PlumePortRuntimeSource& source) const noexcept override;
};

} // namespace rocks
