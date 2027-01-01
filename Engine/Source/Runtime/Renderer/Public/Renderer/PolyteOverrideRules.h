#pragma once

namespace rocks::render {

// 장면이 Polyte 대체 머티리얼을 쓰는 규칙이다(Docs/Design/Polyte 12.3.3절). RendererPolyte가 설정과
// 장치에서 만들고, 렌더러가 장면을 적용할 때 준다.
struct PolyteOverrideRules {
    // 거짓이면 모든 물체를 원래 머티리얼로 판정하고 그린다. Polyte를 그릴 수 없는 장치도 거짓이다.
    bool enabled = false;
    // Masked 머티리얼과 스킨 메시를 Polyte로 그리는가다(PolyteSettings와 같은 뜻). Polyte로 그리지
    // 않을 물체의 거리장과 카드가 대체 머티리얼로 남지 않게 한다.
    bool allowMasked = true;
    bool allowSkinned = true;

    bool operator==(const PolyteOverrideRules&) const noexcept = default;
};

} // namespace rocks::render
