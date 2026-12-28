#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class IgnisValidityProvider;
class LevelLightingRegistry;
class World;

} // namespace rocks

namespace rocks::bake_validity {

// 다시 구워야 하는 물체를 가리는 데 쓰는 것들이다.
struct UnbuiltQuery {
    World& world;
    IgnisValidityProvider& provider;
    LevelLightingRegistry& registry;
    bool forceVolumeLightmapsOnly = false;
};

// 컴포넌트 하나가 다시 구워야 하는 물체인지다.
enum class UnbuiltKind : uint8 {
    None,
    Primitive,
    Light
};

// actor의 컴포넌트를 out에 담는다(앞의 내용은 지운다). 없어졌거나 지우는 중이면 비어 있다. 실패:
// 할당 실패.
Result<void> ListLiveComponents(World& world, ObjectHandle actor,
                                Array<ObjectHandle>& out) noexcept;

// actor에 속한 component가 구우면 받을 라이트맵 한 변의 texel 수(여백 포함)다. 받지 않거나
// provider가 아직 메시를 읽지 않았으면 0이다. "다시 구워야 함"과 밀도 보기(14.19.3절)가 같이 쓴다.
int32 FindReceivedLightmapResolution(World& world, IgnisValidityProvider& provider,
                                     bool forceVolumeLightmapsOnly, ObjectHandle actor,
                                     ObjectHandle component) noexcept;

// actor에 속한 component를 가린다. 라이트맵을 받아야 하는 메시와 굽는 광원 가운데 유효한 항목이
// 없는 것이다(Docs/Design/Ignis 14.16.7절).
UnbuiltKind ClassifyUnbuilt(const UnbuiltQuery& query, ObjectHandle actor,
                            ObjectHandle component) noexcept;

} // namespace rocks::bake_validity
