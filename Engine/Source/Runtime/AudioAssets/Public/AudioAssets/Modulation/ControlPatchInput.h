#pragma once

#include <CurveAssets/FloatCurveSource.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

// patch 입력 하나다(Docs/Design/AudioSystem 3.53.2·3.53.3절, UE FSoundControlModulationInput·
// FSoundModulationTransform). sample-and-hold는 UE에서 동작하지 않는 코드라 두지 않는다(07장).
//
// 참조 struct다(ObjectRef — Hard): StructRefArray의 원소로만 둔다.
namespace rocks {

class ControlBus;

// patch 곡선 종류다(UE EWaveTableCurve 중 모듈레이션이 쓰는 것 — audio::ControlCurveKind와 같은
// 순서, wavetable 파일은 들이지 않는다).
ROCKS_ENUM()
enum class ControlCurveType : uint8 {
    Linear = 0,
    LinearInverse = 1,
    Exp = 2,
    ExpInverse = 3,
    Log = 4,
    Sin = 5,
    SCurve = 6,
    SinFull = 7,
    Custom = 8
};

ROCKS_STRUCT()
struct ControlPatchInput {
    ROCKS_GENERATED_BODY()

    explicit ControlPatchInput(Allocator& allocator) noexcept : custom(allocator) {
    }

    // 입력 버스다(null이면 MakeRef가 Warning과 함께 건너뛴다 — UE도 null 입력을 뺀다).
    ROCKS_PROPERTY(Edit, Category = "Input") ObjectRef<ControlBus> bus;
    ROCKS_PROPERTY(Edit, Category = "Input", DisplayName = "Curve Type")
    ControlCurveType curve = ControlCurveType::Linear;
    // 곡선 계수 b다([0.1, 10] — UE Scalar).
    ROCKS_PROPERTY(Edit, Category = "Input", DisplayName = "Exponential Scalar", Min = 0.1,
                   Max = 10)
    float scalar = 2.5f;
    // Custom 곡선이다(X·Y 정규화 영역 — UE Curve·CurveShared).
    ROCKS_PROPERTY(Edit, Category = "Input", ShowIf = "curve == ControlCurveType::Custom")
    FloatCurveSource custom;
};

} // namespace rocks
