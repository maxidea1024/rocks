#pragma once

#include <Base/Types.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class RenderSceneConnection;
class World;

namespace render {
class EngineShaderHost;
} // namespace render

} // namespace rocks

namespace sandbox {

namespace screen {
class ScreenHost;
} // namespace screen

// SourceShowcase::Update가 받는 한 프레임의 호스트 상태다. 모두 빌림이고 호출 동안만 산다.
struct SourceShowcaseFrame {
    rocks::World& world;
    const rocks::RenderSceneConnection& connection;
    const rocks::render::EngineShaderHost& shaders;
    screen::ScreenHost& screen;
    // 첫 LocalPlayer의 PlayerController다. 아직 없으면 null이다.
    rocks::ObjectHandle player;
    // 에셋 소스에 쿠킹할 일이 남았는지다.
    bool sourceBusy = false;
    // 쇼케이스를 붙인 뒤의 프레임 번호다(1부터).
    rocks::uint64 number = 0;
};

} // namespace sandbox
