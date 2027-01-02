#pragma once

#include <Base/Compiler.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Optional.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <StaticLighting/LightBakeInstanceGroup.h>

namespace rocks {

// 인스턴스 여럿을 대신하는 구운 항목 하나를 찾는 물음이다(Docs/Design/Ignis 14.8.12절).
// LevelLightingRegistry::FindValidInstances에 준다.
struct LightBakeInstanceQuery {
    // 굽기 키를 만드는 컴포넌트(인스턴스를 저장한 것)다.
    ObjectHandle component;
    // 그 컴포넌트가 묶음을 여럿 저장하면 찾을 묶음이다. 인스턴스 정적 메시면 비운다.
    Optional<LightBakeInstanceGroup> group;
    // 인스턴스가 지금 그리는 메시다.
    AssetId mesh;
#if ROCKS_WITH_EDITOR_DATA
    // 인스턴스가 지금 놓인 자리 전부의 해시다(PlacementHasher).
    ContentHash placedHash;
#endif
};

} // namespace rocks
