// crowd 관리자 시험이다(Docs/Design/Navigation 7.6절 NV7b2a·NV7b2b1·NV7b2b2a — 공개 접점과
// subsystem으로). 공용 fixture·시험 agent는 NavCrowdWorldTestSupport.h에 있다.
#include "NavCrowdWorldTestSupport.h"

namespace rocks::test::nav_crowd_world_test_support {

namespace {

// 콜백 안에서 other를 해제하고 자기 이동 요청을 낸다(한 번 — 7.6절 NV7b2b1 칸 판단).
void UnregisterAndRequest(TestAgent& agent) noexcept {
    agent.onApplied = nullptr;
    (void)agent.crowd->UnregisterAgent(agent.otherId);
    agent.requestResult =
        agent.crowd->SetAgentMoveTarget(agent.selfId, agent.requestTarget, agent.requestFilter);
}

// 콜백 안에서 자기를 해제하고 other를 등록한다(Tick 안 등록·해제).
void SwapInCallback(TestAgent& agent) noexcept {
    CHECK(agent.crowd->UnregisterAgent(agent.selfId));
    CHECK(!agent.crowd->IsAgentValid(agent.selfId));
    agent.otherId = agent.crowd->RegisterAgent(*agent.other);
    CHECK(agent.otherId != InvalidNavCrowdAgentId);
    // Tick 끝까지 미룬다.
    CHECK(!agent.crowd->IsAgentValid(agent.otherId));
    agent.onPolyChanged = nullptr;
}

// 콜백 안에서 타일 자리를 키우고 other를 등록한다(한 번 — 7.6절 NV7b2b2a Tick 끝 넣기).
void ResizeAndRegister(TestAgent& agent) noexcept {
    agent.onApplied = nullptr;
    NavMesh& navMesh = agent.navigation->AgentNavMesh(0);
    CHECK(NavMeshBuilder::ResizeTilePool(navMesh, navMesh.TilePoolSize() * 2u));
    agent.otherId = agent.crowd->RegisterAgent(*agent.other);
}

constexpr usize JoiningCount = 48;

// 콜백 안에서 other부터 JoiningCount개를 등록한다(한 번 — 기록 배열이 커질 만큼).
void RegisterMany(TestAgent& agent) noexcept {
    agent.onApplied = nullptr;
    for (usize index = 0; index < JoiningCount; ++index) {
        CHECK(agent.crowd->RegisterAgent(agent.other[index]) != InvalidNavCrowdAgentId);
    }
}

// 콜백 안 Rebuild는 Busy다(옛 navmesh를 Tick 도중 풀지 않는다).
void RebuildInCallback(TestAgent& agent) noexcept {
    agent.rebuildError = agent.navigation->Rebuild().Error();
    agent.onPolyChanged = nullptr;
}

} // namespace

// 엔진 단계 자리: PrePhysics Actor Tick은 그 프레임 crowd 속도를 이미 받았다. navmesh 전에 등록한
// agent는 BeginPlay 빌드 다음 Tick에 들어가 OnCrowdReset과 첫 다각형 알림(앞 0, 통로 1)을 받고,
// 가만히 있으면 속도 0·다음 점 = 자기 위치다.
TEST(NavCrowdManager_EntersOnFirstTickAfterBuild) {
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    CHECK(crowd->AgentIndex() == 0u);
    CHECK(crowd->BuildSerial() == 0u);
    TestAgent agent(At(SpotA));
    const NavCrowdAgentId id = crowd->RegisterAgent(agent);
    REQUIRE(id != InvalidNavCrowdAgentId);
    CHECK(!crowd->IsAgentValid(id));
    CHECK(crowd->AgentCount() == 1u);
    REQUIRE(fixture.AddFloorAndVolume());
    REQUIRE(world.BeginPlay());
    CHECK(crowd->BuildSerial() == fixture.Navigation()->AgentNavMesh(0).BuildSerial());
    CHECK(crowd->BuildSerial() != 0u);
    CHECK(!crowd->IsAgentValid(id));
    auto reader = world.SpawnActor<CrowdReaderActor>();
    REQUIRE(reader);
    REQUIRE(world.With<CrowdReaderActor>(
        reader.Value(), [&](CrowdReaderActor& value) noexcept { value.agent = &agent; }));

    REQUIRE(fixture.Tick());
    CHECK(crowd->IsAgentValid(id));
    CHECK(agent.resets == 1u);
    CHECK(agent.rejects == 0u);
    CHECK(agent.polyChanges == 1u);
    CHECK(agent.currentPoly != 0u);
    CHECK(agent.previousPoly == 0u);
    CHECK(agent.lastCorridorCount == 1);
    CHECK(agent.applied == 1u);
    CHECK(agent.lastVelocity.Length() <= ZeroSpeed);
    CHECK(SamePlane(agent.lastCorner, agent.location));
    CHECK(math::Abs(agent.lastCorner.z - agent.location.z) <= HeightTolerance);
    CHECK(!agent.lastLink);
    CHECK(!agent.lastNearEnd);
    auto seen = world.With<CrowdReaderActor>(
        reader.Value(), [](CrowdReaderActor& value) noexcept { return value.seenApplied; });
    REQUIRE(seen);
    CHECK(seen.Value() == 1u);

    // 다각형이 그대로면 다시 알리지 않는다. 알림도 한 번뿐이다.
    REQUIRE(fixture.Tick());
    CHECK(agent.polyChanges == 1u);
    CHECK(agent.resets == 1u);
    CHECK(agent.applied == 2u);
    CHECK(crowd->UnregisterAgent(id));
    CHECK(!crowd->UnregisterAgent(id));
    CHECK(!crowd->UnregisterAgent(InvalidNavCrowdAgentId));
    CHECK(crowd->AgentCount() == 0u);
    REQUIRE(world.Shutdown());
}

// 거부: 자리 없음(maxAgents 2에 셋째), 반경 > maxAgentRadius, 비유한 매개변수, 이미 등록한 객체.
// 거부는 Warning이고 OnCrowdRejected는 다음 Tick 처음에 온다. 기록은 남는다.
TEST(NavCrowdManager_RejectsAgents) {
    LogCapture log("left out of the crowd");
    REQUIRE(log.started);
    LogInstallScope installed(log.logs);
    CrowdFixture fixture{StringView(TwoSlotsLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent a(At(SpotA));
    TestAgent b(At(SpotC));
    TestAgent c(At(SpotB));
    const NavCrowdAgentId idA = crowd->RegisterAgent(a);
    const NavCrowdAgentId idB = crowd->RegisterAgent(b);
    const NavCrowdAgentId idC = crowd->RegisterAgent(c);
    REQUIRE(idA != InvalidNavCrowdAgentId && idB != InvalidNavCrowdAgentId &&
            idC != InvalidNavCrowdAgentId);
    CHECK(idA < idB && idB < idC);
    REQUIRE(fixture.Tick());
    CHECK(crowd->IsAgentValid(idA) && crowd->IsAgentValid(idB));
    CHECK(!crowd->IsAgentValid(idC));
    CHECK(a.resets == 1u && b.resets == 1u);
    CHECK(c.resets == 0u && c.rejects == 1u);
    CHECK(log.Warnings() == 1u);
    CHECK(crowd->AgentCount() == 3u);
    CHECK(crowd->RegisterAgent(a) == InvalidNavCrowdAgentId);

    // crowd가 있을 때 Tick 밖 등록은 바로 넣는다(거부 Warning은 바로, 알림은 다음 Tick).
    CHECK(crowd->UnregisterAgent(idB));
    TestAgent wide(At(SpotC));
    wide.radius = OversizedRadius;
    const NavCrowdAgentId idWide = crowd->RegisterAgent(wide);
    REQUIRE(idWide != InvalidNavCrowdAgentId);
    CHECK(!crowd->IsAgentValid(idWide));
    CHECK(log.Warnings() == 2u);
    CHECK(wide.rejects == 0u);
    TestAgent broken(At(SpotC));
    broken.params.separationWeight = platform::PlatformMath::Infinity<float>();
    const NavCrowdAgentId idBroken = crowd->RegisterAgent(broken);
    CHECK(!crowd->IsAgentValid(idBroken));
    TestAgent fits(At(SpotC));
    const NavCrowdAgentId idFits = crowd->RegisterAgent(fits);
    CHECK(crowd->IsAgentValid(idFits));
    CHECK(fits.resets == 0u);
    CHECK(log.Warnings() == 3u);
    REQUIRE(fixture.Tick());
    CHECK(wide.rejects == 1u && broken.rejects == 1u);
    CHECK(fits.rejects == 0u && fits.resets == 0u);
    REQUIRE(fixture.world->Shutdown());
}

// Rebuild 뒤 다음 Tick에 crowd를 다시 만들어 id 차례로 다시 넣는다(용량 2에 셋이면 셋째가 다시
// 거부). 다시 만들기 전 낡은 crowd에는 요청이 거짓이다.
TEST(NavCrowdManager_RebuildReinsertsInIdOrder) {
    CrowdFixture fixture{StringView(TwoSlotsLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent a(At(SpotA));
    TestAgent b(At(SpotC));
    TestAgent c(At(SpotB));
    const NavCrowdAgentId idA = crowd->RegisterAgent(a);
    const NavCrowdAgentId idB = crowd->RegisterAgent(b);
    const NavCrowdAgentId idC = crowd->RegisterAgent(c);
    REQUIRE(fixture.Tick());
    REQUIRE(crowd->IsAgentValid(idA) && crowd->IsAgentValid(idB) && !crowd->IsAgentValid(idC));
    const uint64 serial = crowd->BuildSerial();
    REQUIRE(navigation->Rebuild());
    CHECK(crowd->BuildSerial() != serial);
    // 다음 Tick 전에는 낡은 crowd다(요청은 거짓 — 조회는 다시 만들기 전 값).
    CHECK(!crowd->UpdateAgentState(idA));
    CHECK(crowd->IsAgentValid(idA));
    REQUIRE(fixture.Tick());
    CHECK(crowd->IsAgentValid(idA) && crowd->IsAgentValid(idB));
    CHECK(!crowd->IsAgentValid(idC));
    CHECK(a.resets == 2u && b.resets == 2u);
    CHECK(c.rejects == 2u && c.resets == 0u);
    CHECK(crowd->UpdateAgentState(idA));
    REQUIRE(fixture.world->Shutdown());
}

// navmesh가 사라지면(경계 volume 없이 다시 짓기) crowd를 지우고 그 agent는 OnCrowdReset을 받는다.
TEST(NavCrowdManager_NavMeshGoneDropsCrowd) {
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent agent(At(SpotA));
    const NavCrowdAgentId id = crowd->RegisterAgent(agent);
    REQUIRE(fixture.Tick());
    REQUIRE(crowd->IsAgentValid(id));
    REQUIRE(fixture.world->DestroyActor(fixture.volumeActor));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Navigation()->Rebuild());
    CHECK(!fixture.Navigation()->AgentNavMesh(0).IsValid());
    const uint32 applied = agent.applied;
    REQUIRE(fixture.Tick());
    CHECK(!crowd->IsAgentValid(id));
    CHECK(agent.resets == 2u);
    CHECK(agent.applied == applied);
    CHECK(crowd->AgentCount() == 1u);
    CHECK(crowd->BuildSerial() == 0u);
    REQUIRE(fixture.world->Shutdown());
}

// Tick 안 해제는 접점을 바로 끊고(그 Tick 남은 콜백 없음), Tick 안 등록은 Tick 끝에 넣는다.
// 해제한 객체는 다시 등록할 수 있다.
TEST(NavCrowdManager_RegisterAndUnregisterInsideTick) {
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent leaving(At(SpotA));
    TestAgent joining(At(SpotC));
    leaving.crowd = crowd;
    leaving.other = &joining;
    leaving.onPolyChanged = &SwapInCallback;
    leaving.selfId = crowd->RegisterAgent(leaving);
    REQUIRE(leaving.selfId != InvalidNavCrowdAgentId);
    REQUIRE(fixture.Tick());
    // 다각형 알림 안에서 해제했으므로 그 Tick 속도를 받지 않는다.
    CHECK(leaving.polyChanges == 1u);
    CHECK(leaving.applied == 0u);
    CHECK(!crowd->IsAgentValid(leaving.selfId));
    CHECK(crowd->IsAgentValid(leaving.otherId));
    CHECK(crowd->AgentCount() == 1u);
    CHECK(joining.applied == 0u && joining.resets == 0u);
    REQUIRE(fixture.Tick());
    CHECK(joining.applied == 1u);
    CHECK(leaving.applied == 0u);
    const NavCrowdAgentId again = crowd->RegisterAgent(leaving);
    CHECK(again != InvalidNavCrowdAgentId && again > leaving.otherId);
    CHECK(crowd->IsAgentValid(again));
    REQUIRE(fixture.world->Shutdown());
}

// Tick 안 등록이 많아도 도는 단계의 기록을 옮기지 않는다: 남은 agent가 그 Tick의 콜백을 한 번씩
// 받고, 등록한 것은 모두 Tick 끝에 든다.
TEST(NavCrowdManager_ManyRegistrationsInsideTick) {
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    Array<TestAgent> joining(fixture.allocator);
    for (usize index = 0; index < JoiningCount; ++index) {
        REQUIRE(joining.TryPushBack(TestAgent(At(SpotC))));
    }

    TestAgent first(At(SpotA));
    TestAgent second(At(SpotB));
    first.crowd = crowd;
    first.other = joining.Data();
    first.onApplied = &RegisterMany;
    REQUIRE(crowd->RegisterAgent(first) != InvalidNavCrowdAgentId);
    REQUIRE(crowd->RegisterAgent(second) != InvalidNavCrowdAgentId);
    REQUIRE(fixture.Tick());
    CHECK(first.applied == 1u && second.applied == 1u);
    CHECK(first.positions == second.positions);
    CHECK(crowd->AgentCount() == JoiningCount + 2u);
    REQUIRE(fixture.Tick());
    CHECK(first.applied == 2u && second.applied == 2u);
    for (const TestAgent& agent : joining) {
        CHECK(agent.applied + agent.rejects != 0u);
    }

    REQUIRE(fixture.world->Shutdown());
}

// 장애물로만 있는 agent(ObstacleOnly·범위 0)는 속도·다각형 알림·근처 조회가 없다. 시뮬레이션
// agent는 근처 agent 수와 위치를 out 끝에 붙인다.
TEST(NavCrowdManager_ObstacleOnlyAndNearby) {
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent follower(At(SpotA));
    TestAgent pole(At(SpotB));
    pole.params = NavCrowdAgentParams{};
    TestAgent statue(At(SpotC));
    statue.params.simulation = NavCrowdSimulation::ObstacleOnly;
    const NavCrowdAgentId idFollower = crowd->RegisterAgent(follower);
    const NavCrowdAgentId idPole = crowd->RegisterAgent(pole);
    const NavCrowdAgentId idStatue = crowd->RegisterAgent(statue);
    REQUIRE(fixture.Tick());
    CHECK(crowd->IsAgentValid(idPole) && crowd->IsAgentValid(idStatue));
    CHECK(pole.applied == 0u && pole.polyChanges == 0u);
    CHECK(statue.applied == 0u && statue.polyChanges == 0u);
    CHECK(follower.applied == 1u);
    CHECK(crowd->NearbyAgentCount(idPole) == 0);
    CHECK(crowd->NearbyAgentCount(idStatue) == 0);
    CHECK(crowd->NearbyAgentCount(idFollower) == 1);
    SystemAllocator allocator;
    Array<Vec3d> nearby(allocator);
    REQUIRE(nearby.TryPushBack(Vec3d::Zero()));
    CHECK(crowd->NearbyAgentLocations(idFollower, nearby) == 1);
    REQUIRE(nearby.Size() == 2u);
    CHECK(SamePlane(nearby[1], pole.location));
    CHECK(crowd->NearbyAgentLocations(idPole, nearby) == 0);
    CHECK(nearby.Size() == 2u);
    REQUIRE(fixture.world->Shutdown());
}

// UpdateAgentParams: 값을 다시 읽는다(ObstacleOnly로 바꾸면 속도를 받지 않는다 — 시뮬레이션 여부는
// 넣을 때 값이라 다각형 알림은 그대로다). 거부 조건이면 거짓과 Warning이고 그대로 둔다.
TEST(NavCrowdManager_UpdateAgentParams) {
    LogCapture log("parameter update rejected");
    REQUIRE(log.started);
    LogInstallScope installed(log.logs);
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent agent(At(SpotA));
    const NavCrowdAgentId id = crowd->RegisterAgent(agent);
    CHECK(!crowd->UpdateAgentParams(id));
    REQUIRE(fixture.Tick());
    CHECK(agent.applied == 1u);
    agent.params.simulation = NavCrowdSimulation::ObstacleOnly;
    CHECK(crowd->UpdateAgentParams(id));
    REQUIRE(fixture.Tick());
    CHECK(agent.applied == 1u);
    CHECK(crowd->NearbyAgentCount(id) == 0);
    agent.radius = OversizedRadius;
    CHECK(!crowd->UpdateAgentParams(id));
    CHECK(log.Warnings() == 1u);
    CHECK(crowd->IsAgentValid(id));
    agent.radius = AgentRadius;
    agent.params.simulation = NavCrowdSimulation::Enabled;
    CHECK(crowd->UpdateAgentParams(id));
    REQUIRE(fixture.Tick());
    CHECK(agent.applied == 2u);
    CHECK(!crowd->UpdateAgentParams(InvalidNavCrowdAgentId));
    REQUIRE(fixture.world->Shutdown());
}

// 설정 바뀜: 구조 칸(maxAgents)은 다시 만들기라 OnCrowdReset, 다른 칸은 알림이 없다. setter 값은
// 다시 만들기 뒤에도 남는다.
TEST(NavCrowdManager_SettingsChanges) {
    CrowdFixture fixture{StringView(ThreeSlotsLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent agent(At(SpotA));
    const NavCrowdAgentId id = crowd->RegisterAgent(agent);
    REQUIRE(fixture.Tick());
    REQUIRE(agent.resets == 1u);
    NavCrowdAvoidanceConfig custom = NavCrowdAvoidanceHigh;
    custom.velocityBias = 0.25f;
    CHECK(crowd->SetAvoidanceConfig(5, custom));
    CHECK(!crowd->SetAvoidanceConfig(NavCrowdMaxAvoidanceConfigs, custom));
    NavCrowdAvoidanceConfig wrong = custom;
    wrong.customPatternIndex = 0;
    CHECK(!crowd->SetAvoidanceConfig(5, wrong));

    REQUIRE(fixture.AddProjectLayer("Interval", StringView(CheckIntervalLayer)));
    REQUIRE(fixture.Tick());
    CHECK(agent.resets == 1u);
    CHECK(crowd->IsAgentValid(id));

    REQUIRE(fixture.AddProjectLayer("Slots", StringView(FourSlotsLayer)));
    REQUIRE(fixture.Tick());
    CHECK(agent.resets == 2u);
    CHECK(crowd->IsAgentValid(id));
    NavCrowdAvoidanceConfig read;
    REQUIRE(crowd->AvoidanceConfig(5, read));
    CHECK(read.velocityBias == custom.velocityBias);
    CHECK(read.adaptiveRings == NavCrowdAvoidanceHigh.adaptiveRings);
    REQUIRE(crowd->AvoidanceConfig(0, read));
    CHECK(read.adaptiveDepth == NavCrowdAvoidanceLow.adaptiveDepth);
    CHECK(!crowd->AvoidanceConfig(NavCrowdMaxAvoidanceConfigs, read));
    REQUIRE(fixture.world->Shutdown());
}

// crowd.enabled 거짓이거나 Editor World면 crowd가 없다.
TEST(NavCrowdManager_DisabledOrEditorHasNoCrowd) {
    {
        CrowdFixture fixture{StringView(DisabledLayer)};
        REQUIRE(fixture.registered);
        REQUIRE(fixture.world->Initialize());
        REQUIRE(fixture.Navigation() != nullptr);
        CHECK(fixture.Crowd() == nullptr);
        REQUIRE(fixture.world->Shutdown());
    }

    CrowdFixture editor({}, WorldKind::Editor);
    REQUIRE(editor.registered);
    REQUIRE(editor.world->Initialize());
    REQUIRE(editor.Navigation() != nullptr);
    CHECK(editor.Crowd() == nullptr);
    REQUIRE(editor.world->Shutdown());
}

// EndPlay는 기록과 crowd를 알림 없이 지운다. 뒤 등록은 id를 받지만 crowd에 들지 않는다.
TEST(NavCrowdManager_EndPlayClears) {
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent agent(At(SpotA));
    const NavCrowdAgentId id = crowd->RegisterAgent(agent);
    REQUIRE(fixture.Tick());
    REQUIRE(crowd->IsAgentValid(id));
    REQUIRE(fixture.world->EndPlay(EndPlayReason::Quit));
    CHECK(crowd->AgentCount() == 0u);
    CHECK(!crowd->IsAgentValid(id));
    CHECK(agent.resets == 1u && agent.rejects == 0u);
    TestAgent late(At(SpotC));
    const NavCrowdAgentId lateId = crowd->RegisterAgent(late);
    CHECK(lateId != InvalidNavCrowdAgentId);
    CHECK(!crowd->IsAgentValid(lateId));
    CHECK(crowd->AgentCount() == 1u);
    REQUIRE(fixture.world->Shutdown());
}

// pause 중에는 crowd가 돌지 않고 단일 스텝 프레임은 돈다.
TEST(NavCrowdManager_PauseAndSingleStep) {
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent agent(At(SpotA));
    (void)crowd->RegisterAgent(agent);
    REQUIRE(fixture.Tick());
    REQUIRE(agent.applied == 1u);
    fixture.world->SetPaused(true);
    REQUIRE(fixture.Tick());
    CHECK(agent.applied == 1u);
    REQUIRE(fixture.world->Clock().RequestSingleStep());
    REQUIRE(fixture.Tick());
    CHECK(agent.applied == 2u);
    fixture.world->SetPaused(false);
    REQUIRE(fixture.world->Shutdown());
}

// crowd Tick 안 Rebuild는 Busy이고 navmesh는 그대로다.
TEST(NavCrowdManager_RebuildDuringTickIsBusy) {
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent agent(At(SpotA));
    agent.navigation = navigation;
    agent.onPolyChanged = &RebuildInCallback;
    const NavCrowdAgentId id = crowd->RegisterAgent(agent);
    const uint64 serial = crowd->BuildSerial();
    REQUIRE(fixture.Tick());
    CHECK(agent.rebuildError == ErrorCode::Busy);
    CHECK(crowd->BuildSerial() == serial);
    CHECK(agent.applied == 1u);
    CHECK(crowd->IsAgentValid(id));
    REQUIRE(fixture.world->Shutdown());
}

// 만들기 실패(시험 접점으로 주입)는 Warning 한 번 뒤 매 Tick 다시 한다. agent는 들지 못하고
// 실패가 풀리면 들어간다.
TEST(NavCrowdManager_CreationFailureRetries) {
    LogCapture log("Crowd creation failed");
    REQUIRE(log.started);
    LogInstallScope installed(log.logs);
    CrowdCreationFailureScope failure(ErrorCode::OutOfMemory);
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent agent(At(SpotA));
    const NavCrowdAgentId id = crowd->RegisterAgent(agent);
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(!crowd->IsAgentValid(id));
    CHECK(agent.applied == 0u && agent.resets == 0u && agent.rejects == 0u);
    CHECK(log.Warnings() == 1u);
    failure.Clear();
    REQUIRE(fixture.Tick());
    CHECK(crowd->IsAgentValid(id));
    CHECK(agent.resets == 1u && agent.applied == 1u);
    CHECK(log.Warnings() == 1u);
    REQUIRE(fixture.world->Shutdown());
}

// Tick 밖 낡은 crowd(다시 지은 뒤 Tick 전)에 등록하면 바로 넣지 않고 다음 Tick 다시 만들기로
// 들어간다.
TEST(NavCrowdManager_StaleRegistrationEntersNextTick) {
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent a(At(SpotA));
    const NavCrowdAgentId idA = crowd->RegisterAgent(a);
    REQUIRE(fixture.Tick());
    REQUIRE(crowd->IsAgentValid(idA));
    REQUIRE(navigation->Rebuild());
    TestAgent late(At(SpotC));
    const NavCrowdAgentId idLate = crowd->RegisterAgent(late);
    REQUIRE(idLate != InvalidNavCrowdAgentId);
    CHECK(!crowd->IsAgentValid(idLate));
    CHECK(late.resets == 0u && late.rejects == 0u);
    REQUIRE(fixture.Tick());
    CHECK(crowd->IsAgentValid(idLate));
    CHECK(late.resets == 1u && late.rejects == 0u && late.applied == 1u);
    CHECK(a.resets == 2u);
    REQUIRE(fixture.world->Shutdown());
}

// Tick 밖 거부 뒤 다음 Tick에 다시 만들어 들어가면 낡은 OnCrowdRejected 대신 OnCrowdReset만 받는다.
// 알림 전에 해제한 agent는 아무것도 받지 않는다.
TEST(NavCrowdManager_RecreationReplacesStaleReject) {
    CrowdFixture fixture{StringView(TwoSlotsLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent a(At(SpotA));
    TestAgent b(At(SpotC));
    (void)crowd->RegisterAgent(a);
    (void)crowd->RegisterAgent(b);
    REQUIRE(fixture.Tick());
    TestAgent c(At(SpotB));
    TestAgent gone(At(SpotB));
    const NavCrowdAgentId idC = crowd->RegisterAgent(c);
    const NavCrowdAgentId idGone = crowd->RegisterAgent(gone);
    REQUIRE(!crowd->IsAgentValid(idC) && !crowd->IsAgentValid(idGone));
    REQUIRE(crowd->UnregisterAgent(idGone));
    REQUIRE(fixture.AddProjectLayer("Slots", StringView(FourSlotsLayer)));
    REQUIRE(fixture.Tick());
    CHECK(crowd->IsAgentValid(idC));
    CHECK(c.resets == 1u && c.rejects == 0u);
    CHECK(gone.resets == 0u && gone.rejects == 0u);
    CHECK(a.resets == 2u && b.resets == 2u);
    REQUIRE(fixture.world->Shutdown());
}

// Tryout World(UE PIE)도 crowd가 있다.
TEST(NavCrowdManager_TryoutWorldHasCrowd) {
    CrowdFixture fixture({}, WorldKind::Tryout);
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent agent(At(SpotA));
    const NavCrowdAgentId id = crowd->RegisterAgent(agent);
    REQUIRE(fixture.Tick());
    CHECK(crowd->IsAgentValid(id));
    CHECK(agent.applied == 1u);
    REQUIRE(fixture.world->Shutdown());
}

// agent 조회 콜백 안의 등록·해제·갱신은 Error 뒤 거부되고 Rebuild는 Busy다.
TEST(NavCrowdManager_QueryCannotChangeCrowd) {
    LogCapture log("called from a crowd agent query", LogLevel::Error);
    REQUIRE(log.started);
    LogInstallScope installed(log.logs);
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent first(At(SpotA));
    TestAgent fresh(At(SpotB));
    TestAgent prober(At(SpotC));
    const NavCrowdAgentId idFirst = crowd->RegisterAgent(first);
    REQUIRE(fixture.Tick());
    const uint64 serial = crowd->BuildSerial();
    prober.crowd = crowd;
    prober.navigation = navigation;
    prober.other = &fresh;
    prober.otherId = idFirst;
    // Tick 밖 등록의 넣기(CrowdLocation 조회) 안이다.
    prober.reenterInQuery = true;
    const NavCrowdAgentId idProber = crowd->RegisterAgent(prober);
    CHECK(!prober.reenterInQuery);
    CHECK(prober.queryRegistered == InvalidNavCrowdAgentId);
    CHECK(!prober.queryUnregistered && !prober.queryUpdated && !prober.queryMoved);
    CHECK(prober.queryRebuildError == ErrorCode::Busy);
    CHECK(crowd->BuildSerial() == serial);
    CHECK(crowd->IsAgentValid(idFirst) && crowd->IsAgentValid(idProber));
    CHECK(crowd->AgentCount() == 2u);
    CHECK(log.Warnings() == 7u);

    // Tick 안 조회(PrepareAgentStep)도 같다.
    prober.queryUnregistered = true;
    prober.queryMoved = true;
    prober.queryUpdated = true;
    prober.queryRebuildError = ErrorCode::None;
    prober.reenterInQuery = true;
    REQUIRE(fixture.Tick());
    CHECK(!prober.reenterInQuery);
    CHECK(prober.queryRegistered == InvalidNavCrowdAgentId);
    CHECK(!prober.queryUnregistered && !prober.queryUpdated && !prober.queryMoved);
    CHECK(prober.queryRebuildError == ErrorCode::Busy);
    CHECK(crowd->BuildSerial() == serial);
    CHECK(crowd->AgentCount() == 2u);
    CHECK(log.Warnings() == 14u);
    CHECK(first.applied == 2u && prober.applied == 1u);
    REQUIRE(fixture.world->Shutdown());
}

// 회피 설정 칸은 바로 반영(다시 만들기 없음)이고, 패턴 수가 바뀌면 다시 만든다. setter가 없어진
// 패턴을 가리키면 그 칸은 설정 값으로 돌아가고 Warning이다.
TEST(NavCrowdManager_PatternChangeRecreatesWithFallback) {
    LogCapture log("does not exist");
    REQUIRE(log.started);
    LogInstallScope installed(log.logs);
    CrowdFixture fixture{StringView(TwoPatternsLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent agent(At(SpotA));
    const NavCrowdAgentId id = crowd->RegisterAgent(agent);
    REQUIRE(fixture.Tick());
    REQUIRE(agent.resets == 1u);

    REQUIRE(fixture.AddProjectLayer("Bias", StringView(AvoidanceBiasLayer)));
    REQUIRE(fixture.Tick());
    CHECK(agent.resets == 1u);
    NavCrowdAvoidanceConfig read;
    REQUIRE(crowd->AvoidanceConfig(0, read));
    CHECK(read.velocityBias == 0.75f);

    NavCrowdAvoidanceConfig custom = NavCrowdAvoidanceHigh;
    custom.customPatternIndex = 1;
    REQUIRE(crowd->SetAvoidanceConfig(5, custom));
    REQUIRE(fixture.AddProjectLayer("Patterns", StringView(OnePatternLayer)));
    REQUIRE(fixture.Tick());
    CHECK(agent.resets == 2u);
    CHECK(crowd->IsAgentValid(id));
    CHECK(log.Warnings() == 1u);
    REQUIRE(crowd->AvoidanceConfig(5, read));
    CHECK(read.customPatternIndex == NavCrowdAdaptiveSampling);
    REQUIRE(fixture.world->Shutdown());
}

// 매 Tick 비유한 위치는 넣지 않고 Warning은 유효해질 때까지 한 번이다.
TEST(NavCrowdManager_NonFiniteInputWarnsOnce) {
    LogCapture log("non-finite location");
    REQUIRE(log.started);
    LogInstallScope installed(log.logs);
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent agent(At(SpotA));
    const NavCrowdAgentId id = crowd->RegisterAgent(agent);
    REQUIRE(fixture.Tick());
    const Vec3d placed = agent.location;
    agent.location.x = platform::PlatformMath::QuietNaN<double>();
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(log.Warnings() == 1u);
    CHECK(crowd->IsAgentValid(id));
    CHECK(SamePlane(agent.lastCorner, placed));
    agent.location = placed;
    REQUIRE(fixture.Tick());
    agent.velocity.y = platform::PlatformMath::Infinity<double>();
    REQUIRE(fixture.Tick());
    CHECK(log.Warnings() == 2u);
    REQUIRE(fixture.world->Shutdown());
}

// 이동 요청 넷의 실패 조건(7.6절 NV7b2b1): 모르는 id·시뮬레이션 아님·비유한 값·투영 실패·잘못된
// filter·경로 검사·낡은 crowd. 잘못된 filter Warning은 navmesh당 한 번이다.
TEST(NavCrowdManager_RequestsRejectInvalid) {
    LogCapture log("filter rejected");
    REQUIRE(log.started);
    LogInstallScope installed(log.logs);
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent agent(At(SpotA));
    TestAgent obstacle(At(SpotC));
    obstacle.params.simulation = NavCrowdSimulation::ObstacleOnly;
    const NavCrowdAgentId id = crowd->RegisterAgent(agent);
    const NavCrowdAgentId obstacleId = crowd->RegisterAgent(obstacle);
    REQUIRE(fixture.Tick());
    REQUIRE(crowd->IsAgentValid(id) && crowd->IsAgentValid(obstacleId));
    const Vec3d target = At(FarX);
    const NavCrowdAgentId unknown = obstacleId + 100;
    CHECK(!crowd->SetAgentMoveTarget(unknown, target));
    CHECK(!crowd->SetAgentMoveDirection(unknown, Vec3d(1.0, 0.0, 0.0)));
    CHECK(!crowd->ClearAgentMoveTarget(unknown));
    CHECK(!crowd->PauseAgent(unknown));
    CHECK(!crowd->ResumeAgent(unknown));
    CHECK(!crowd->SetAgentMoveTarget(obstacleId, target));
    CHECK(!crowd->PauseAgent(obstacleId));

    Vec3d bad = target;
    bad.x = platform::PlatformMath::QuietNaN<double>();
    CHECK(!crowd->SetAgentMoveTarget(id, bad));
    CHECK(!crowd->SetAgentMoveDirection(id, bad));
    CHECK(!crowd->SetAgentMoveTarget(id, Vec3d(FarX, AgentY, HighAboveFloor)));

    auto missing = fixture.settings.names.TryIntern(StringView("NoSuchArea"));
    REQUIRE(missing);
    NavQueryFilter filter(fixture.allocator);
    NavFilterArea unknownArea;
    unknownArea.area = missing.Value();
    REQUIRE(filter.areas.TryPushBack(unknownArea));
    CHECK(!crowd->SetAgentMoveTarget(id, target, &filter));

    NavPathQuery query;
    query.start = At(SpotA);
    query.end = target;
    NavPathResult found = navigation->FindPath(query);
    REQUIRE(found.result == NavQueryResult::Success);
    NavPath& path = found.path;
    REQUIRE(!path.corridor.IsEmpty());
    const int32 last = static_cast<int32>(path.corridor.Size()) - 1;
    CHECK(!crowd->SetAgentMovePath(id, path, -1, last, target));
    CHECK(!crowd->SetAgentMovePath(id, path, 1, 0, target));
    CHECK(!crowd->SetAgentMovePath(id, path, 0, last + 1, target));
    CHECK(!crowd->SetAgentMovePath(id, path, 0, last, bad));
    CHECK(!crowd->SetAgentMovePath(id, path, 0, last, target, &filter));
    CHECK(!crowd->SetAgentMovePath(obstacleId, path, 0, last, target));
    path.agentIndex = 1;
    CHECK(!crowd->SetAgentMovePath(id, path, 0, last, target));
    path.agentIndex = crowd->AgentIndex();
    path.navMeshBuildSerial += 1;
    CHECK(!crowd->SetAgentMovePath(id, path, 0, last, target));
    path.navMeshBuildSerial -= 1;
    CHECK(crowd->SetAgentMovePath(id, path, 0, last, target));
    CHECK(log.Warnings() == 1u);
    REQUIRE(path.points.TryResize(1));
    CHECK(!crowd->SetAgentMovePath(id, path, 0, last, target));

    // 다시 지은 뒤 다음 Tick 전에는 낡은 crowd다.
    REQUIRE(navigation->Rebuild());
    CHECK(!crowd->SetAgentMoveTarget(id, target));
    CHECK(!crowd->SetAgentMoveDirection(id, Vec3d(1.0, 0.0, 0.0)));
    CHECK(!crowd->PauseAgent(id));
    REQUIRE(fixture.world->Shutdown());
}

// 목표로 걷고 닿으면 멈춘다. 걷는 동안 속도는 목표 쪽이고 최대 속력을 넘지 않는다.
TEST(NavCrowdManager_MoveTargetWalksAndStops) {
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent agent(At(SpotA));
    agent.moves = true;
    const NavCrowdAgentId id = crowd->RegisterAgent(agent);
    REQUIRE(fixture.Tick());
    const Vec3d target = At(SpotC);
    REQUIRE(crowd->SetAgentMoveTarget(id, target));
    REQUIRE(TickTimes(fixture, 10));
    CHECK(agent.lastVelocity.x > 0.0);
    CHECK(PlaneSpeed(agent.lastVelocity) <= AgentMaxSpeed + PlaneTolerance);
    CHECK(TickUntilArrived(fixture, agent, target));
    REQUIRE(fixture.world->Shutdown());
}

// 경로 구간을 따라간다: 구간 끝이 통로 중간이면 그 다각형 중심, 통로 끝이면 sectionEndLocation.
TEST(NavCrowdManager_MovePathSections) {
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent agent(At(-FarX));
    agent.moves = true;
    const NavCrowdAgentId id = crowd->RegisterAgent(agent);
    REQUIRE(fixture.Tick());
    NavPathQuery query;
    query.start = At(-FarX);
    query.end = At(FarX);
    NavPathResult found = navigation->FindPath(query);
    REQUIRE(found.result == NavQueryResult::Success);
    const NavPath& path = found.path;
    REQUIRE(path.corridor.Size() >= 2u);
    const int32 last = static_cast<int32>(path.corridor.Size()) - 1;
    const int32 middle = last / 2;
    Result<Vec3d> center =
        navigation->PolyCenter(crowd->AgentIndex(), path.corridor[static_cast<usize>(middle)]);
    REQUIRE(center);
    REQUIRE(crowd->SetAgentMovePath(id, path, 0, middle, query.end));
    CHECK(TickUntilArrived(fixture, agent, center.Value()));
    REQUIRE(crowd->SetAgentMovePath(id, path, middle, last, query.end));
    CHECK(TickUntilArrived(fixture, agent, query.end));
    REQUIRE(fixture.world->Shutdown());
}

// 방향 걷기는 방향 × 최대 속력이다. Clear·Pause는 속도 0, 투영 실패 요청은 pause를 풀고(UE),
// Resume은 다시 걷는다.
TEST(NavCrowdManager_DirectionPauseResume) {
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent agent(At(SpotA));
    agent.moves = true;
    const NavCrowdAgentId id = crowd->RegisterAgent(agent);
    REQUIRE(fixture.Tick());
    REQUIRE(crowd->SetAgentMoveDirection(id, Vec3d(1.0, 0.0, 0.0)));
    REQUIRE(TickTimes(fixture, 3));
    CHECK(math::Abs(agent.lastVelocity.x - AgentMaxSpeed) < DirectionSpeedTolerance);
    CHECK(math::Abs(agent.lastVelocity.y) < DirectionSpeedTolerance);
    REQUIRE(crowd->ClearAgentMoveTarget(id));
    REQUIRE(TickTimes(fixture, 2));
    CHECK(PlaneSpeed(agent.lastVelocity) < StopSpeed);

    REQUIRE(crowd->SetAgentMoveTarget(id, At(-FarX)));
    REQUIRE(TickTimes(fixture, 5));
    CHECK(agent.lastVelocity.x < -StopSpeed);
    REQUIRE(crowd->PauseAgent(id));
    REQUIRE(TickTimes(fixture, 2));
    CHECK(PlaneSpeed(agent.lastVelocity) < StopSpeed);
    CHECK(!crowd->SetAgentMoveTarget(id, Vec3d(-FarX, AgentY, HighAboveFloor)));
    REQUIRE(TickTimes(fixture, 3));
    CHECK(agent.lastVelocity.x < -StopSpeed);

    REQUIRE(crowd->PauseAgent(id));
    REQUIRE(TickTimes(fixture, 2));
    CHECK(PlaneSpeed(agent.lastVelocity) < StopSpeed);
    REQUIRE(crowd->ResumeAgent(id, false));
    REQUIRE(TickTimes(fixture, 3));
    CHECK(agent.lastVelocity.x < -StopSpeed);
    REQUIRE(crowd->PauseAgent(id));
    REQUIRE(TickTimes(fixture, 2));
    REQUIRE(crowd->ResumeAgent(id, true));
    REQUIRE(TickTimes(fixture, 5));
    CHECK(agent.lastVelocity.x < -StopSpeed);
    REQUIRE(fixture.world->Shutdown());
}

// 움직이는 목표: crowd가 매 Tick 목표를 읽어 옮기고 알린다. 비유한 목표는 Warning 한 번이다.
TEST(NavCrowdManager_MovingGoal) {
    LogCapture log("non-finite moving goal");
    REQUIRE(log.started);
    LogInstallScope installed(log.logs);
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent agent(At(SpotA));
    agent.moves = true;
    const NavCrowdAgentId id = crowd->RegisterAgent(agent);
    REQUIRE(fixture.Tick());
    REQUIRE(crowd->SetAgentMoveTarget(id, At(SpotC)));
    agent.tracksGoal = true;
    agent.goal = At(SpotC) + Vec3d(0.0, 300.0, 0.0);
    REQUIRE(fixture.Tick());
    CHECK(agent.goalUpdates == 1u);
    CHECK(SamePlane(agent.lastGoal, agent.goal));
    CHECK(TickUntilArrived(fixture, agent, agent.goal));

    const Vec3d kept = agent.goal;
    agent.goal.x = platform::PlatformMath::QuietNaN<double>();
    const uint32 updates = agent.goalUpdates;
    REQUIRE(TickTimes(fixture, 3));
    CHECK(agent.goalUpdates == updates);
    CHECK(log.Warnings() == 1u);
    agent.goal = kept;
    REQUIRE(fixture.Tick());
    agent.goal.y = platform::PlatformMath::Infinity<double>();
    REQUIRE(fixture.Tick());
    CHECK(log.Warnings() == 2u);
    REQUIRE(fixture.world->Shutdown());
}

// 마주 오는 둘은 서로 피해 지나간다(가장 가까울 때도 반경 합보다 멀다).
TEST(NavCrowdManager_HeadOnAgentsAvoid) {
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent left(At(-FarX / 2.0));
    TestAgent right(At(FarX / 2.0));
    left.moves = true;
    right.moves = true;
    const NavCrowdAgentId leftId = crowd->RegisterAgent(left);
    const NavCrowdAgentId rightId = crowd->RegisterAgent(right);
    REQUIRE(fixture.Tick());
    REQUIRE(crowd->SetAgentMoveTarget(leftId, At(FarX / 2.0)));
    REQUIRE(crowd->SetAgentMoveTarget(rightId, At(-FarX / 2.0)));
    double closest = PlaneDistance(left.location, right.location);
    for (uint32 i = 0; i < WalkTicks; ++i) {
        REQUIRE(fixture.Tick());
        const double distance = PlaneDistance(left.location, right.location);
        closest = distance < closest ? distance : closest;
    }

    CHECK(closest > 2.0 * AgentRadius);
    CHECK(left.location.x > 0.0 && right.location.x < 0.0);
    REQUIRE(fixture.world->Shutdown());
}

// filter 칸: 같은 비용은 한 칸을 나눠 쓰고, 16칸이 다른 비용으로 차면 Warning 뒤 거짓, agent가 빠져
// 칸이 비면 다시 쓴다.
TEST(NavCrowdManager_FilterSlots) {
    LogCapture log("no free crowd filter slot");
    REQUIRE(log.started);
    LogInstallScope installed(log.logs);
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    UniquePtr<TestAgent> agents[SlotAgentCount];
    NavCrowdAgentId ids[SlotAgentCount] = {};
    for (usize i = 0; i < SlotAgentCount; ++i) {
        auto made = UniquePtr<TestAgent>::TryMake(fixture.allocator,
                                                  At(-800.0 + 100.0 * static_cast<double>(i)));
        REQUIRE(made);
        agents[i] = Move(made.Value());
        ids[i] = crowd->RegisterAgent(*agents[i]);
    }

    // 칸 0은 기본 filter(null), 1–15는 include bit 하나씩 뺀 filter, 16은 exclude bit filter다.
    Array<NavQueryFilter> filters(fixture.allocator);
    for (usize i = 0; i < SlotAgentCount; ++i) {
        REQUIRE(filters.TryEmplaceBack(fixture.allocator));
        if (i > 0 && i < SlotAgentCount - 1) {
            filters[i].includeFlags = static_cast<uint16>(NavAllPolyFlags ^ (1u << i));
        }
    }

    filters[SlotAgentCount - 1].excludeFlags = static_cast<uint16>(1u << 15);
    auto filterOf = [&](usize i) noexcept -> const NavQueryFilter* {
        return i == 0 ? nullptr : &filters[i];
    };
    auto targetOf = [&](usize i) noexcept { return agents[i]->location + Vec3d(0.0, 300.0, 0.0); };

    REQUIRE(fixture.Tick());
    for (usize i = 0; i + 1 < SlotAgentCount; ++i) {
        CHECK(crowd->SetAgentMoveTarget(ids[i], targetOf(i), filterOf(i)));
    }

    const usize extra = SlotAgentCount - 1;
    CHECK(crowd->SetAgentMoveTarget(ids[extra], targetOf(extra), filterOf(3)));
    CHECK(log.Warnings() == 0u);
    CHECK(!crowd->SetAgentMoveTarget(ids[extra], targetOf(extra), filterOf(extra)));
    CHECK(log.Warnings() == 1u);
    REQUIRE(crowd->UnregisterAgent(ids[5]));
    CHECK(crowd->SetAgentMoveTarget(ids[extra], targetOf(extra), filterOf(extra)));
    REQUIRE(TickTimes(fixture, 5));
    CHECK(PlaneSpeed(agents[extra]->lastVelocity) > StopSpeed);
    CHECK(PlaneSpeed(agents[3]->lastVelocity) > StopSpeed);
    REQUIRE(fixture.world->Shutdown());
}

// Tick 콜백 안에서 해제한 agent는 Tick 끝까지 Detour 활성이라 그 칸은 쓰는 중이다: 같은 Tick의 다른
// 요청은 다른 칸을 받고 칸 Error가 없다(7.6절 NV7b2b1).
TEST(NavCrowdManager_FilterSlotOfAgentRemovedInTick) {
    LogCapture log("filter slot mismatch", LogLevel::Error);
    REQUIRE(log.started);
    LogInstallScope installed(log.logs);
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent alone(At(SpotA));
    TestAgent shared(At(SpotC));
    TestAgent mover(At(SpotB));
    mover.moves = true;
    const NavCrowdAgentId aloneId = crowd->RegisterAgent(alone);
    (void)crowd->RegisterAgent(shared);
    mover.selfId = crowd->RegisterAgent(mover);
    REQUIRE(fixture.Tick());
    NavQueryFilter first(fixture.allocator);
    first.includeFlags = static_cast<uint16>(NavAllPolyFlags ^ (1u << 1));
    NavQueryFilter second(fixture.allocator);
    second.includeFlags = static_cast<uint16>(NavAllPolyFlags ^ (1u << 2));
    REQUIRE(crowd->SetAgentMoveTarget(aloneId, At(SpotA) + Vec3d(0.0, 300.0, 0.0), &first));
    mover.crowd = crowd;
    mover.otherId = aloneId;
    mover.requestFilter = &second;
    mover.requestTarget = At(SpotB) + Vec3d(0.0, 300.0, 0.0);
    mover.onApplied = &UnregisterAndRequest;
    REQUIRE(fixture.Tick());
    CHECK(mover.requestResult);
    CHECK(!crowd->IsAgentValid(aloneId));
    REQUIRE(TickTimes(fixture, 5));
    CHECK(PlaneSpeed(mover.lastVelocity) > StopSpeed);
    CHECK(log.Warnings() == 0u);
    REQUIRE(fixture.world->Shutdown());
}

// 자리 키우기(빌드 번호 같음)는 다시 만들지 않고 다시 묶는다: 걷던 agent는 OnCrowdReset 없이 같은
// 통로로 계속 걷고, Tick 전 목표 요청도 닿는다. 같은 프레임 Tick 밖 등록·요청은 바로 된다(7.6절
// NV7b2b2a — 찾는 중 요청 되돌리기는 b2b 장면 시험).
TEST(NavCrowdManager_TilePoolResizeRebinds) {
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent walker(At(-FarX));
    walker.moves = true;
    TestAgent queued(At(SpotA) + Vec3d(0.0, 300.0, 0.0));
    queued.moves = true;
    const NavCrowdAgentId walkerId = crowd->RegisterAgent(walker);
    const NavCrowdAgentId queuedId = crowd->RegisterAgent(queued);
    REQUIRE(fixture.Tick());
    REQUIRE(walker.resets == 1u && queued.resets == 1u);
    REQUIRE(crowd->SetAgentMoveTarget(walkerId, At(FarX)));
    REQUIRE(TickTimes(fixture, 10));
    REQUIRE(walker.lastVelocity.x > StopSpeed);
    // Tick 전 요청(REQUESTING)은 다시 묶은 crowd가 다음 Tick에 찾는다.
    const Vec3d queuedTarget = At(SpotC) + Vec3d(0.0, 300.0, 0.0);
    REQUIRE(crowd->SetAgentMoveTarget(queuedId, queuedTarget));

    NavMesh& navMesh = navigation->AgentNavMesh(0);
    const uint64 serial = navMesh.BuildSerial();
    REQUIRE(NavMeshBuilder::ResizeTilePool(navMesh, navMesh.TilePoolSize() * 2u));
    REQUIRE(navMesh.BuildSerial() == serial);
    TestAgent late(At(SpotB) - Vec3d(0.0, 300.0, 0.0));
    late.moves = true;
    const NavCrowdAgentId lateId = crowd->RegisterAgent(late);
    CHECK(crowd->IsAgentValid(lateId));
    CHECK(crowd->SetAgentMoveTarget(lateId, At(-FarX) - Vec3d(0.0, 300.0, 0.0)));

    REQUIRE(fixture.Tick());
    CHECK(walker.resets == 1u && queued.resets == 1u && late.resets == 0u);
    CHECK(walker.lastVelocity.x > StopSpeed);
    CHECK(TickUntilArrived(fixture, queued, queuedTarget));
    CHECK(TickUntilArrived(fixture, walker, At(FarX)));
    CHECK(late.location.x < SpotB);
    REQUIRE(fixture.world->Shutdown());
}

// Tick 콜백 안 자리 키우기와 같은 콜백의 등록: Tick 끝 넣기가 먼저 다시 묶어 그 agent를 넣는다(다음
// Tick은 다시 묶은 crowd를 낡지 않았다고 본다 — 넣기를 빼면 영영 들어가지 않는다).
TEST(NavCrowdManager_ResizeInCallbackRegisters) {
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent host(At(SpotA));
    TestAgent late(At(SpotC));
    late.moves = true;
    host.crowd = crowd;
    host.navigation = fixture.Navigation();
    host.other = &late;
    (void)crowd->RegisterAgent(host);
    REQUIRE(fixture.Tick());
    REQUIRE(host.resets == 1u);
    host.onApplied = &ResizeAndRegister;
    REQUIRE(fixture.Tick());
    REQUIRE(host.onApplied == nullptr);
    REQUIRE(host.otherId != InvalidNavCrowdAgentId);
    CHECK(crowd->IsAgentValid(host.otherId));
    REQUIRE(fixture.Tick());
    CHECK(host.resets == 1u && late.resets == 0u && late.rejects == 0u);
    CHECK(crowd->SetAgentMoveTarget(host.otherId, At(FarX)));
    CHECK(TickUntilArrived(fixture, late, At(FarX)));
    REQUIRE(fixture.world->Shutdown());
}

// 자리 키우기와 구조 설정 바뀜이 같은 프레임이면 다시 만들기가 이긴다(OnCrowdReset).
TEST(NavCrowdManager_ResizeWithStructuralChangeRecreates) {
    CrowdFixture fixture{StringView(ThreeSlotsLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent agent(At(SpotA));
    const NavCrowdAgentId id = crowd->RegisterAgent(agent);
    REQUIRE(fixture.Tick());
    REQUIRE(agent.resets == 1u);
    NavMesh& navMesh = navigation->AgentNavMesh(0);
    REQUIRE(NavMeshBuilder::ResizeTilePool(navMesh, navMesh.TilePoolSize() * 2u));
    REQUIRE(fixture.AddProjectLayer("Slots", StringView(FourSlotsLayer)));
    REQUIRE(fixture.Tick());
    CHECK(agent.resets == 2u);
    CHECK(crowd->IsAgentValid(id));
    REQUIRE(fixture.world->Shutdown());
}

// resolveCollisions면 겹친 둘이 ApplyCrowdPosition으로 벌어지고, 끄면 부르지 않는다.
TEST(NavCrowdManager_ResolveCollisionsAppliesPosition) {
    CrowdFixture fixture{StringView(ResolveCollisionsLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(crowd != nullptr);
    TestAgent left(At(SpotA));
    TestAgent right(At(SpotA + 10.0));
    (void)crowd->RegisterAgent(left);
    (void)crowd->RegisterAgent(right);
    REQUIRE(TickTimes(fixture, 3));
    CHECK(left.positions == 3u && right.positions == 3u);
    CHECK(PlaneDistance(left.lastPosition, right.lastPosition) >
          PlaneDistance(left.location, right.location));

    REQUIRE(fixture.AddProjectLayer("Resolve", StringView(NoResolveCollisionsLayer)));
    REQUIRE(fixture.Tick());
    CHECK(left.positions == 3u && right.positions == 3u);
    REQUIRE(fixture.world->Shutdown());
}

} // namespace rocks::test::nav_crowd_world_test_support
