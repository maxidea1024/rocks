#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeDataPort.h>

namespace rocks {

// 두 번째 시험 포트다(다른 포트 타입끼리 이어지지 않음·class 불일치 시험 — 9.7.7절). 서술은
// PlumeFixtureOtherPortDesc(멤버 핀 "Other", 함수 Value).
ROCKS_CLASS()
class ROCKS_PLUMETESTFIXTURES_API PlumeFixtureOtherPort final : public PlumeDataPort {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeFixtureOtherPort(Allocator& allocator) noexcept : PlumeDataPort(allocator) {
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
