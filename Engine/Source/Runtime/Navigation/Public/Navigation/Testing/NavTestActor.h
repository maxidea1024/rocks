#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Navigation/NavInvokerSettings.h>
#include <Navigation/Testing/NavTestCostDisplay.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/Navigation/NavAgentProperties.h>
#include <World/Navigation/NavQueryFilter.h>
#include <World/SceneComponent.h>

namespace rocks {

// 레벨에 놓아 navmesh의 질의를 시험하는 Actor다(Docs/Design/Navigation 10.4절, UE
// ANavigationTestingActor). 둘을 놓고 하나의 searchStart를 켜면 둘 사이의 경로를 그린다. 게임을
// 시작하지 않아도 레벨 에디터에서 돌고, Actor를 옮기거나 필드를 고치거나 navmesh가 바뀌면 다시
// 찾는다. 돌리는 것은 NavTestSubsystem이다.
//
// 사용 예:
//   auto end = world.SpawnActor<NavTestActor>(SpawnParams::At(endTransform));
//   auto start = world.SpawnActor<NavTestActor>(SpawnParams::At(startTransform));
//   (void)world.With<NavTestActor>(start.Value(), [&](NavTestActor& value) noexcept {
//       value.searchStart = true;
//       value.otherActor = WeakObjectRef<Actor>(end.Value());
//       value.stepToDraw = 12;   // 열두 단계까지 간 탐색도 본다
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Navigation Test", Category = "Navigation")
class ROCKS_NAVIGATION_API NavTestActor : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit NavTestActor(Allocator& allocator) noexcept;
    ~NavTestActor() noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    AssetId RootEditorSprite() const noexcept override;
#endif

    ROCKS_PROPERTY(Edit, Category = "Agent",
                   Help = "Size of the agent. It picks the navmesh to query.")
    NavAgentProperties agent;
    ROCKS_PROPERTY(Edit, Category = "Agent", Units = "Centimeters",
                   Help = "Half size of the box that is searched for the navmesh around this actor "
                          "and around both ends of the path.")
    Vec3d queryExtent = Vec3d(50.0, 50.0, 250.0);
    ROCKS_PROPERTY(Edit, Category = "Agent",
                   Help = "Filter for the path, the raycast and the closest wall.")
    NavQueryFilter filter;

    ROCKS_PROPERTY(Edit, Category = "Path", Help = "Find a path from this actor to its partner.")
    bool searchStart = false;
    // 비우면 자기를 가리키는 시험용 Actor, 그것도 없으면 searchStart가 꺼진 시험용 Actor다.
    ROCKS_PROPERTY(Edit, Category = "Path",
                   Help = "Navigation test actor at the other end of the path. When empty, a test "
                          "actor that refers to this one, or any free one, is used.")
    WeakObjectRef<Actor> otherActor;
    ROCKS_PROPERTY(Edit, Category = "Path", Min = 0,
                   Help = "Cost limit as a multiple of the estimated cost to the end. 0 means no "
                          "limit.")
    float costLimitFactor = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Path", Min = 0,
                   Help = "Lowest cost limit that Cost Limit Factor can give.")
    float minimumCostLimit = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Path",
                   Help = "Fail when the end is not on the navmesh. Otherwise the path goes as "
                          "close as it can.")
    bool requireNavigableEndLocation = true;
    ROCKS_PROPERTY(Edit, Category = "Path", Min = 0, Units = "Centimeters",
                   Help = "Move the path this far away from the corners it turns around. 0 keeps "
                          "the shortest path.")
    float cornerOffset = 0.0f;

    ROCKS_PROPERTY(Edit, Category = "Query", Help = "Draw a line to the closest navmesh wall.")
    bool showDistanceToWall = false;
    ROCKS_PROPERTY(Edit, Category = "Query",
                   Help = "Show whether the navigation data within Data Ready Radius is ready.")
    bool showDataReadyInRadius = false;
    ROCKS_PROPERTY(Edit, Category = "Query", Help = "Target of the two queries below.")
    WeakObjectRef<Actor> queryTarget;
    ROCKS_PROPERTY(Edit, Category = "Query",
                   Help = "Show whether the navigation data on the way to the target is ready.")
    bool showDataReadyToTarget = false;
    ROCKS_PROPERTY(Edit, Category = "Query", Help = "Draw a navmesh raycast to the target.")
    bool showRaycastToTarget = false;
    ROCKS_PROPERTY(Edit, Category = "Query", Min = 0, Units = "Centimeters",
                   Help = "Radius around this actor, or around the line to the target, in which "
                          "the navigation data must be ready.")
    float dataReadyRadius = 0.0f;

    // 단계의 수보다 크면 마지막 단계다.
    ROCKS_PROPERTY(Edit, Category = "Search Steps", Min = -1,
                   Help = "Step of the path search to draw. -1 draws the path instead.")
    int32 stepToDraw = -1;
    ROCKS_PROPERTY(Edit, Category = "Search Steps",
                   Help = "Fill the polygons of the open and closed sets.")
    bool showSearchedPolygons = true;
    ROCKS_PROPERTY(Edit, Category = "Search Steps", Help = "Draw the way to the best node in red.")
    bool showBestPath = true;
    ROCKS_PROPERTY(Edit, Category = "Search Steps",
                   Help = "Highlight the nodes that this step added or changed.")
    bool showChanges = false;
    ROCKS_PROPERTY(Edit, Category = "Search Steps", Help = "Cost written at each node.")
    NavTestCostDisplay costDisplay = NavTestCostDisplay::Total;

    ROCKS_PROPERTY(Edit, Category = "Invoker",
                   Help = "Build the navmesh around this actor when the project builds it only "
                          "around invokers.")
    bool actsAsInvoker = false;
    ROCKS_PROPERTY(Edit, Category = "Invoker", Min = 0, Units = "Centimeters",
                   Help = "Tiles within this radius are built.")
    double invokerGenerationRadius = NavInvokerDefaultGenerationRadius;
    ROCKS_PROPERTY(Edit, Category = "Invoker", Min = 0, Units = "Centimeters",
                   Help = "Tiles outside this radius are removed.")
    double invokerRemovalRadius = NavInvokerDefaultRemovalRadius;

    ROCKS_PROPERTY(Edit, Category = "Navigation Test",
                   Help = "Also run and draw the queries while the game is running.")
    bool runInGame = false;

protected:
    // World의 NavTestSubsystem에 들고 난다(편집 World에서도 불린다).
    void OnFrameworkComponentsRegistered() noexcept override;
    void OnFrameworkComponentsUnregistering() noexcept override;

    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SceneComponent> base;
};

} // namespace rocks
