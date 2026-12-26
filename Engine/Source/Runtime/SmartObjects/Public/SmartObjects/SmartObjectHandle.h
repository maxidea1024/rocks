#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 실행 중인 Smart Object 하나다(UE FSmartObjectHandle — Docs/Design/SmartObject 4.1절, SMOD3).
// SmartObjectSubsystem이 준다. 저장하지 않는다: 다른 World나 다음 실행에서는 뜻이 없으므로
// 저장 데이터에서는 늘 빈 값이다.
ROCKS_STRUCT(ScriptType)
struct SmartObjectHandle {
    ROCKS_GENERATED_BODY()

    friend constexpr bool operator==(const SmartObjectHandle&,
                                     const SmartObjectHandle&) noexcept = default;

    // 객체를 가리킨 적이 있는지다. 아직 있는지는 subsystem이 안다.
    constexpr bool IsSet() const noexcept {
        return generation != 0;
    }

    ROCKS_PROPERTY(Transient) uint32 index = 0;
    // 0은 빈 값이다.
    ROCKS_PROPERTY(Transient) uint32 generation = 0;
};

} // namespace rocks
