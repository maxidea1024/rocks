#pragma once

#include <Object/AssetId.h>

// 파생 컴포지션이 부모의 클립 하나를 무엇으로 바꾸는지의 임포트
// 명세다(AnimationCompositionImportSpec — Docs/Design/UnrealExchange 21.9절).
namespace rocks {

struct CompositionImportSubstitution {
    // 부모가 쓰는 클립과 대신 쓸 클립이다(둘 다 필수).
    AssetId source{};
    AssetId target{};
};

} // namespace rocks
