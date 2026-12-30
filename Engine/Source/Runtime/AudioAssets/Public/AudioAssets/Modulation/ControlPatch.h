#pragma once

#include <AudioAssets/Modulation/ControlModulator.h>
#include <AudioAssets/Modulation/ControlParameter.h>
#include <AudioAssets/Modulation/ControlPatchInput.h>
#include <Object/StructRefArray.h>

// patch다(Docs/Design/AudioSystem 3.53.2·3.53.3절, UE USoundModulationPatch). 값 = 출력 매개변수
// 기본 n에 입력마다 곡선(버스 값)을 출력 매개변수 섞기로 더한 것이다.
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API ControlPatch final : public ControlModulator {
    ROCKS_GENERATED_BODY()

public:
    explicit ControlPatch(Allocator& allocator) noexcept
        : ControlModulator(allocator), inputs(allocator) {
    }

    // 대상에서 건너뛰고 갱신하지 않는다(UE 기본값 그대로 true — 새 patch는 꺼진 채 만들어진다).
    ROCKS_PROPERTY(Edit, Category = "Inputs") bool bypass = true;
    // 섞기·기본값·clamp를 정한다(null이면 기본 매개변수).
    ROCKS_PROPERTY(Edit, Category = "Output", DisplayName = "Parameter")
    ObjectRef<ControlParameter> outputParameter;
    // 최대 MaxControlPatchInputs다.
    ROCKS_PROPERTY(Edit, Category = "Inputs") StructRefArray<ControlPatchInput> inputs;

protected:
    Result<void> FillModulator(ControlModulatorData& out, Allocator& allocator,
                               ObjectRegistry& registry,
                               const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
