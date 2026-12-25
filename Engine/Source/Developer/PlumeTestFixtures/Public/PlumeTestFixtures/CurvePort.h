#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeDataPort.h>

namespace rocks::plume_fixture {

// 엔진 포트 이름 예약 시험 포트다(Docs/Design/Plume/09-DataPorts/09.11-Pu8eCurvePorts.ko.md
// 9.11.7·9.11.12절): 다른 namespace의 같은 이름 class("CurvePort")라 공개 Register가
// AlreadyExists다. 시험이 서술을 직접 만든다.
ROCKS_CLASS()
class ROCKS_PLUMETESTFIXTURES_API CurvePort final : public PlumeDataPort {
    ROCKS_GENERATED_BODY()

public:
    explicit CurvePort(Allocator& allocator) noexcept : PlumeDataPort(allocator) {
    }

    // 설정 필드가 없어 같은 class면 늘 참이다.
    bool Equals(const PlumeDataPort& other) const noexcept override;

    // 설정 필드가 없어 복사할 것이 없다.
    Result<void> CopyToInternal(const PlumePortCopyTarget& target,
                                PlumeDataPort& destination) const noexcept override;

    // 빈 시험 실행 객체를 만든다(등록만 시험한다).
    Result<UniquePtr<PlumePortRuntime>>
    MakeRuntime(const PlumePortRuntimeSource& source) const noexcept override;
};

} // namespace rocks::plume_fixture
