#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeDataPort.h>

namespace rocks {

// 칸을 빠뜨리는 시험 포트다(Docs/Design/Plume/09-DataPorts/09.9-Pu8cPortCook.ko.md 9.9.9절
// Plume_PortCopy): Equals는 scale을 비교하지만 CopyToInternal은 아무것도 복사하지 않아,
// PlumeCopyPort의 복사 뒤 Equals 확인이 Unsupported를 낸다. 포트 등록표에는 넣지 않는다(복사
// 시험만 쓴다).
ROCKS_CLASS()
class ROCKS_PLUMETESTFIXTURES_API PlumeFixtureLossyPort final : public PlumeDataPort {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeFixtureLossyPort(Allocator& allocator) noexcept : PlumeDataPort(allocator) {
    }

    // scale이 같으면 참이다.
    bool Equals(const PlumeDataPort& other) const noexcept override;

    // 일부러 아무것도 복사하지 않는다.
    Result<void> CopyToInternal(const PlumePortCopyTarget& target,
                                PlumeDataPort& destination) const noexcept override;

    ROCKS_PROPERTY() float scale = 1.0f;
};

} // namespace rocks
