#pragma once

#include <AudioAssets/Modulation/ControlModulatorData.h>
#include <Meta/Annotations.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>

// 대상 하나의 설정이다(Docs/Design/AudioSystem 3.53.2절, UE FSoundModulationDestinationSettings):
// 기본 단위 값과 모듈레이터 집합.
//
// 참조 struct다(ObjectRefArray): 에셋 객체의 직접 필드(또는 그 안의 참조 struct 필드)로만 둔다.
namespace rocks {

class ControlModulator;
class ObjectRegistry;

ROCKS_STRUCT()
struct SoundModulationDestination {
    ROCKS_GENERATED_BODY()

    explicit SoundModulationDestination(Allocator& allocator) noexcept : modulators(allocator) {
    }

    // 기본 단위 값이다(Volume dB, Pitch 반음, HighPass·LowPass Hz — 유한).
    ROCKS_PROPERTY(Edit, Category = "Modulation",
                   Help = "Base value in the destination unit: decibels for volume, semitones for "
                          "pitch, hertz for filter cutoffs.")
    float value = 0.0f;
    // 최대 MaxDestinationModulators다(빈 칸은 Warning과 함께 건너뛰고, 같은 객체는 한 번만 센다).
    ROCKS_PROPERTY(Edit, Category = "Modulation") ObjectRefArray<ControlModulator> modulators;
};

// 모듈레이터 배열을 스냅숏 목록으로 평탄화한다. 오류: MakeRef 오류, 개수 초과 CapacityExceeded.
ROCKS_AUDIOASSETS_API Result<void>
MakeControlModulatorList(const ObjectRefArray<ControlModulator>& modulators,
                         ControlModulatorList& out, Allocator& allocator, ObjectRegistry& registry,
                         const ObjectAccessContext& access) noexcept;

} // namespace rocks
