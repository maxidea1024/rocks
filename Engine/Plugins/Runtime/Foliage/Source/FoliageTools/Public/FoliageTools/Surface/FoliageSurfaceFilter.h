#pragma once

namespace rocks {

// 식생을 놓을 면의 종류다(Docs/Design/Foliage 9.5절 — UE Foliage 모드의 Filters). 칠하기, 하나씩
// 놓기, 채우기, 지우기가 쓴다. 이미 놓은 것을 고치는 일은 보지 않는다.
//
// 예: 바위 위에 이끼를 칠할 때는 foliage를 켜고 terrain을 끈다.
struct FoliageSurfaceFilter {
    // 놓은 식생이다.
    bool foliage = false;
    bool terrain = true;
    // 정적 메시, 절차 메시, 편집 메시다. 지형의 풀과 지형 Polyte는 아니다.
    bool staticMeshes = true;
    // 0번 머티리얼이 반투명인 메시도 받는다. 메시의 종류는 위의 둘이 따로 정한다.
    bool translucent = false;

    bool operator==(const FoliageSurfaceFilter&) const noexcept = default;
};

} // namespace rocks
