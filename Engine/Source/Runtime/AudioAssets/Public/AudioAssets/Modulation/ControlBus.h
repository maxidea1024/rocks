#pragma once

#include <AudioAssets/Modulation/ControlGenerator.h>
#include <AudioAssets/Modulation/ControlParameter.h>
#include <Core/Text/String.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>

// 제어 버스다(Docs/Design/AudioSystem 3.53.2·3.53.3절, UE USoundControlBus — SoundControlBus.h).
// 값 = (믹스 값 ⊕ 기본값) × 생성기 곱이고, 믹스(ControlMix)와 전역 값 API가 움직인다.
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API ControlBus final : public ControlModulator {
    ROCKS_GENERATED_BODY()

public:
    explicit ControlBus(Allocator& allocator) noexcept
        : ControlModulator(allocator), address(allocator), generators(allocator) {
    }

    // 섞기·단위·기본값을 정한다(null이면 기본 매개변수 — 곱, 기본 1).
    ROCKS_PROPERTY(Edit, Category = "General") ObjectRef<ControlParameter> parameter;
    // 대상·patch에서 건너뛴다(계산과 조회는 계속 — UE bBypass).
    ROCKS_PROPERTY(Edit, Category = "General") bool bypass = false;
    // 필터 API의 address다(비면 객체 이름, 최대 MaxControlAddressBytes, `/`·공백·`#`·패턴 문자
    // 금지).
    ROCKS_PROPERTY(
        Edit, Category = "Advanced|Mix",
        Help = "Name used to find this bus with mix filter APIs. Empty uses the asset name.")
    String address;
    // 버스 값에 곱하는 생성기다(최대 MaxControlBusGenerators, 빈 칸은 Warning과 함께 건너뛴다).
    // 같은 생성기를 두 번 넣으면 UE처럼 두 번 곱한다(제곱).
    ROCKS_PROPERTY(Edit, Category = "Advanced|Generators")
    ObjectRefArray<ControlGenerator> generators;

protected:
    Result<void> FillModulator(ControlModulatorData& out, Allocator& allocator,
                               ObjectRegistry& registry,
                               const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
