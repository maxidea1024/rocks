#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 실행 설정이 복사한 섹션 머티리얼 덮어쓰기 하나다(PlumeMeshMaterialOverride 사본 — Docs/Design/
// Plume/10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.5절).
// - material: explicit 머티리얼 handle이다(비면 없음).
// - materialUser: User 머티리얼 binding 이름이다(비면 없음 — 값이 있으면 material보다 먼저).
//
// 사용 예:
//   const PlumeMeshOverrideSettings& slot = settings.overrides[0];
//
// 수명: materialUser는 allocator에서 빌린다.
struct PlumeMeshOverrideSettings {
    explicit PlumeMeshOverrideSettings(Allocator& allocator) noexcept : materialUser(allocator) {
    }

    ObjectHandle material{};
    String materialUser;
};

} // namespace rocks
