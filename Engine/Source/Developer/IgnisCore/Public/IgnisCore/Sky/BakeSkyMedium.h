#pragma once

#include <Base/Types.h>
#include <IgnisCore/Sky/BakeMediumSample.h>

namespace rocks::ignis {

// sky light와 먼 표면 사이의 매질이다(Docs/Design/Ignis 14.12.5절). 대기와 안개의 식은 렌더러에
// 있어서 추출(Ignis)이 구현하고, 하늘 광선이 닿은 표면마다 부른다.
//
// 스레드: 여러 스레드가 함께 부른다.
class BakeSkyMedium {
public:
    virtual ~BakeSkyMedium() = default;

    // 하늘 광선의 시작점에서 direction(단위 벡터)으로 distance(cm)까지다.
    virtual BakeMediumSample Evaluate(const Vec3& direction, float distance) const noexcept = 0;

    // 막는 표면의 조합(BakeScene::materialCombos 번호)이 하늘 그 자체인지다(sky 재질). 참이면
    // 광선은 매질과 반사광 없이 닿은 자리만 알려 준다(BakeSkySample::backdrop, 14.14.2절).
    virtual bool IsBackdrop([[maybe_unused]] uint32 materialCombo) const noexcept {
        return false;
    }

    // 먼 표면의 점(장면 원점 기준 cm)에 닿는 광원(BakeScene::lights 번호)의 빛이 남는 비율이다.
    // 눈에 보이는 표면의 직접광에만 곱한다. 구름 그림자가 있는 구현만 재정의한다(14.13.6절).
    virtual float LightTransmittance([[maybe_unused]] uint32 light,
                                     [[maybe_unused]] const Vec3& position) const noexcept {
        return 1.0f;
    }
};

} // namespace rocks::ignis
