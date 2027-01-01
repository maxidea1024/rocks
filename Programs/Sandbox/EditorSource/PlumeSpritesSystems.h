#pragma once

#include "PlumeFireScene.h"
#include "PlumeSpritesScene.h"

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

class AssetDatabaseLock;
class EditorPackageSet;

} // namespace rocks

namespace sandbox {

// 시스템 넷(PlumeSpritesScene.h의 PlumeSpritesSystems)을 packages(소스 프로젝트)의 `/Game/Plume/`
// 아래에 조립해 저장한다. 이미 있는 패키지는 열어 같은 객체를 덮어쓴다(PlumeTools
// PlumeSystemAssembly). 모듈 호출 노드의 핀은 엔진 모듈 패키지(`/Engine/Plume/Modules/...`)의 노출
// 입력에서 만든다(PlumeGraphBuilder::CallModuleFor). 머티리얼은
// `/Game/Materials/M_ParticleTranslucent`다.
//
// 오류: 엔진 모듈·머티리얼 패키지를 열지 못함(그 오류 — 경로를 Error로 남긴다), 조립·저장 오류(그
// 오류와 Error 로그). 앞에서 저장한 시스템 패키지는 남는다. 게임 스레드(packages의 스레드)
// 전용이다.
rocks::Result<void> SavePlumeSpritesSystems(rocks::Allocator& allocator,
                                            rocks::EditorPackageSet& packages,
                                            const rocks::AssetDatabaseLock& lock) noexcept;

// 불 장면의 모닥불 시스템(PlumeFireScene.h의 PlumeFireSystem — 10.22절)을 packages의 `/Game/Plume/`
// 아래에 조립해 저장한다. 머티리얼은 `/Game/Materials/M_ParticleSoft`(연기)와
// `M_ParticleSoftAdditive`(불꽃·불티)다. 오류·스레드는 SavePlumeSpritesSystems와 같다.
rocks::Result<void> SavePlumeFireSystems(rocks::Allocator& allocator,
                                         rocks::EditorPackageSet& packages,
                                         const rocks::AssetDatabaseLock& lock) noexcept;

} // namespace sandbox
