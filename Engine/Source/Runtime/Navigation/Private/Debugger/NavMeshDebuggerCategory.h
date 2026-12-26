#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <GameplayDebugger/GameplayDebuggerCategory.h>
#include <GameplayDebugger/GameplayDebuggerCategoryType.h>
#include <Navigation/NavDebugGeometry.h>
#include <Navigation/NavTileCoord.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class GameplayDebuggerReport;
class NavMesh;
class NavigationWorldSubsystem;

namespace navigation {

struct NavDebuggerConfig;

// 대상의 둘레에 있는 한 agent의 navmesh를 보인다(UE FGameplayDebuggerCategory_Navmesh —
// Docs/Design/GameplayDebugger 4.5절).
class NavMeshDebuggerCategory final : public GameplayDebuggerCategory {
public:
    explicit NavMeshDebuggerCategory(Allocator& allocator) noexcept;

    static Span<const GameplayDebuggerKey> Keys() noexcept;

    void Collect(const GameplayDebuggerContext& context,
                 GameplayDebuggerReport& out) noexcept override;
    void OnKey(const GameplayDebuggerContext& context, usize key) noexcept override;

private:
    bool FollowsTarget(const GameplayDebuggerContext& context) const noexcept {
        return !context.target.IsNull() && !followsPlayer_;
    }

    // 고정하지 않았을 때 보는 자리다: 대상, 플레이어의 Pawn, 시점 순이다.
    Vec3d FollowedLocation(const GameplayDebuggerContext& context) const noexcept;

    // 처음 보는 대상이면 그 이동 컴포넌트가 쓰는 agent를 고른다.
    void ChooseAgent(const GameplayDebuggerContext& context,
                     NavigationWorldSubsystem& navigation) noexcept;

    // location 둘레의 tile을 그린다. 그릴 tile이 없으면 거짓이다. 메모리가 모자라 tile을 찾지
    // 못했으면 있는지 알 수 없으므로 참이고, out이 다 모으지 못한 것이 된다.
    bool DrawTiles(const NavMesh& navMesh, const Vec3d& location, const NavDebuggerConfig& config,
                   GameplayDebuggerReport& out) noexcept;
    void DrawTile(const NavMesh& navMesh, NavTileCoord tile, bool forbidden,
                  GameplayDebuggerReport& out) noexcept;
    void AddAgents(const GameplayDebuggerContext& context, NavigationWorldSubsystem& navigation,
                   bool drawn, GameplayDebuggerReport& out) const noexcept;
    void AddKeys(const GameplayDebuggerContext& context, usize agents,
                 GameplayDebuggerReport& out) const noexcept;

    usize agent_ = 0;
    // agent를 고를 때 본 대상이다.
    ObjectHandle agentOf_;
    // 대상이 있어도 플레이어의 둘레를 본다.
    bool followsPlayer_ = false;
    Optional<Vec3d> locked_;
    // 모으는 동안만 쓴다. 메모리를 다시 쓰려고 갖고 있다.
    Array<NavTileCoord> tiles_;
    NavDebugGeometry geometry_;
};

} // namespace navigation
} // namespace rocks
