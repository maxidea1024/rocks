#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <World/Primitives/BoxComponent.h>

namespace rocks {

// 식생 볼륨(FoliageVolume, FoliageBlockingVolume)의 상자다(Docs/Design/Foliage 13.5절). 볼륨의 선언
// root로만 쓴다. 충돌이 없고 내비게이션에 들지 않는다. 볼륨이 편집기 전용이라 쿠킹한 레벨에는 없다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(HiddenInPicker)
class ROCKS_FOLIAGE_API FoliageVolumeBox final : public BoxComponent {
    ROCKS_GENERATED_BODY()

public:
    // 새 볼륨의 반 크기(cm)다.
    static constexpr double DefaultHalfExtent = 100.0;

    explicit FoliageVolumeBox(Allocator& allocator) noexcept : BoxComponent(allocator) {
    }

    // 볼륨의 기본값을 넣는다. 볼륨의 InitSubobjectDefaults가 부른다. 오류: 할당 실패.
    Result<void> InitDefaults() noexcept;
};

} // namespace rocks
