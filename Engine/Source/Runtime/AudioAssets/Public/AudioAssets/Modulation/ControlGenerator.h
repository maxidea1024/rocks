#pragma once

#include <AudioAssets/Modulation/ControlModulator.h>

// 생성기 기반이다(Docs/Design/AudioSystem 3.53.2절, UE USoundModulationGenerator). 출력은 기본
// 매개변수(정규화, 곱)이고, 버스에 걸리면 버스 값에 곱한다(3.53.3절). bypass여도 상태는 진행한다.
namespace rocks {

ROCKS_CLASS(Abstract)
class ROCKS_AUDIOASSETS_API ControlGenerator : public ControlModulator {
    ROCKS_GENERATED_BODY()

public:
    explicit ControlGenerator(Allocator& allocator) noexcept : ControlModulator(allocator) {
    }

    // 버스·대상에서 건너뛴다(UE bBypass).
    ROCKS_PROPERTY(Edit, Category = "Modulation") bool bypass = false;
};

} // namespace rocks
