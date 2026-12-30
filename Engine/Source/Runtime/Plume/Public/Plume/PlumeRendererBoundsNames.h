#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Plume/PlumeBoundsCalculator.h>

namespace rocks {

// 경계 서술 하나가 쓰는 열 이름을 가진 자리다(Docs/Design/Plume/10-Renderers/
// 10.14-Pu7RibbonMeshLight.ko.md 10.14.6절). PlumeBoundsCalculator의 이름은 StringView라, 계산기를
// 쓰는 동안(이미터 인스턴스를 만들 때마다 Bind가 부름 — 실행 설정 수명) 이 문자열이 살아 있어야
// 한다. 실행 설정이 서술마다 하나씩 가진다.
//
// 사용 예:
//   PlumeRendererBoundsNames names(allocator);
//   auto made = light.MakeBoundsCalculator(input, calculator, names);
//   // names를 옮긴 뒤에는 다시 가리킨다(문자열 저장소가 옮겨질 수 있다):
//   storedNames.Apply(calculator);
//
// 수명: 문자열은 allocator에서 빌린다.
struct PlumeRendererBoundsNames {
    explicit PlumeRendererBoundsNames(Allocator& allocator) noexcept
        : position(allocator), radius(allocator), size(allocator) {
    }

    // calculator의 이름 view를 이 문자열로 가리킨다(빈 문자열은 빈 view — 열 없음).
    void Apply(PlumeBoundsCalculator& calculator) const noexcept {
        calculator.positionAttribute = position.View();
        calculator.radiusAttribute = radius.View();
        calculator.sizeAttribute = size.View();
    }

    String position;
    String radius;
    String size;
};

} // namespace rocks
