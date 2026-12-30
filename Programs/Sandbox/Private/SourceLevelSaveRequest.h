#pragma once

#include <Core/Text/StringView.h>

namespace sandbox {

// 소스 쇼케이스를 레벨로 저장할 때(`--save-level` — Docs/Design/Terrain 9.7.7절) 받는 값이다.
// 문자열은 저장이 끝날 때까지 산다.
struct SourceLevelSaveRequest {
    // 레벨의 논리 경로다(예: "/Game/Maps/Mountain"). 그 경로에 레벨이 이미 있으면 같은 에셋에 다시
    // 저장해 AssetId를 지킨다.
    rocks::StringView level;
    // 비지 않으면 레벨의 모든 지형이 쓸 머티리얼의 논리 경로다
    // (`--save-level-terrain-material=<경로>` — 16.11절).
    rocks::StringView terrainMaterial;
    // 레벨의 모든 지형에 Polyte 메시를 켠다(`--save-level-polyte` — 16.11절).
    bool usesPolyte = false;
};

} // namespace sandbox
