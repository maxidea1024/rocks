#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {

class AssetDatabaseLock;
class EditorPackageSet;

} // namespace rocks

namespace sandbox {

// plume-sprites 장면의 효과 시스템 하나다(Docs/Design/Plume/10-Renderers/
// 10.20-Pu6eSandboxScene.ko.md 10.20.3절 표). id는 다시 저장해도 바뀌지 않는다.
struct PlumeSpritesSystem {
    rocks::AssetId id;
    rocks::StringView path;
    // 레벨에서 자동 활성하는지다(PS_SpriteMany는 거짓 — 레벨 검사가 켠다).
    bool autoActivate = true;
};

// 장면의 시스템 넷이다(레벨에 두는 차례).
rocks::Span<const PlumeSpritesSystem> PlumeSpritesSystems() noexcept;

// 시스템 넷을 packages(소스 프로젝트)의 `/Game/Plume/` 아래에 조립해 저장한다. 이미 있는 패키지는
// 열어 같은 객체를 덮어쓴다(PlumeTools PlumeSystemAssembly). 모듈 호출 노드의 핀은 엔진 모듈
// 패키지(`/Engine/Plume/Modules/...`)의 노출 입력에서 만든다(PlumeGraphBuilder::CallModuleFor).
// 머티리얼은 `/Game/Materials/M_ParticleTranslucent`다.
//
// 오류: 엔진 모듈·머티리얼 패키지를 열지 못함(그 오류 — 경로를 Error로 남긴다), 조립·저장 오류(그
// 오류와 Error 로그). 앞에서 저장한 시스템 패키지는 남는다. 게임 스레드(packages의 스레드)
// 전용이다.
rocks::Result<void> SavePlumeSpritesSystems(rocks::Allocator& allocator,
                                            rocks::EditorPackageSet& packages,
                                            const rocks::AssetDatabaseLock& lock) noexcept;

} // namespace sandbox
