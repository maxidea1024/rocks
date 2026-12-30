#pragma once

#include <Base/Types.h>

// UE 머티리얼 식 클래스의 Rocks 대응 상태다(Docs/Design/MaterialSystem 19.2절 상태 — 목록 파일
// MaterialNodeCatalog.json의 status 값과 같은 이름).
namespace rocks::material {

enum class MaterialUnrealClassStatus : uint8 {
    // 엔진 노드로 구현했다(node = 등록 정의).
    Implemented,
    // 엔진 노드 정의는 있으나 선행이 없어 lowering이 PrerequisiteMissing을 낸다.
    PrerequisiteMissing,
    // 플러그인이 등록하는 노드다(등록되어 있을 때만 번역할 수 있다).
    Plugin,
    // 공용 그래프 노드다(Reroute·Composite·PinBase·Comment — Comment는 node가 비어 있다).
    CommonGraph,
    // 추상 기반 클래스다(그래프에 나오지 않는다 — node 없음).
    Abstract,
    // 대응하지 않는다(옛·편집기 전용 — node 없음).
    Excluded
};

} // namespace rocks::material
