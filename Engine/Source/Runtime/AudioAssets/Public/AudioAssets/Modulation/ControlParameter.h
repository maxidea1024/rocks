#pragma once

#include <AssetRuntime/Package.h>
#include <Audio/ControlModulationMath.h>

// 제어 매개변수다(Docs/Design/AudioSystem 3.53.2절, UE USoundModulationParameter —
// SoundModulationParameter.h). 버스 값의 정규화 ↔ 단위 변환과 섞기 함수를 정한다. 이 클래스 자체는
// 기본 매개변수(u = n, 곱, 기본 1)이고, 하위 클래스가 종류와 단위 범위를 바꾼다. 버스·patch는
// ObjectRef로 가리키고 스냅숏에 값으로 복사한다(UE 이름 기반 전역 등록부는 두지 않는다).
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다.
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API ControlParameter : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit ControlParameter(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // 기본 정규화 값이다(UE ValueNormalized — 대상·버스에서 소리를 바꾸지 않는 값으로 둔다).
    ROCKS_PROPERTY(Edit, Category = "General", DisplayName = "Value Normalized", Min = 0, Max = 1)
    float defaultNormalized = 1.0f;
    // 버스·patch 값을 [0, 1]로 자를지다(UE bClampToNormalizedRange).
    ROCKS_PROPERTY(Edit, Category = "General") bool clampToNormalizedRange = true;

    // 믹스 필터(ControlMixFilter::parameterKey)가 견주는 키다. 에셋 id에서 나온다(3.60c.4절).
    uint64 Key() const noexcept;

    // 스냅숏 값이다(검사는 ValidateControlParameter — 호출자가 한다).
    virtual audio::ControlParameterValues Values() const noexcept;

protected:
    // 종류 기본값에 이 객체의 공통 필드를 덮은 값이다(하위 클래스가 단위 범위를 더 덮는다).
    audio::ControlParameterValues BaseValues(audio::ControlParameterKind kind) const noexcept;
};

} // namespace rocks
