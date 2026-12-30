#include <PlumeTestFixtures/PlumeHandSystem.h>

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeEngineFrame.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumeLwcTile.h>
#include <Plume/PlumeLwcTileUpdateMode.h>
#include <Plume/PlumeResetMode.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>

#include <math.h>
#include <string.h>

// PU5e1·PU5e2 공간 값 시험이다(Docs/Design/Plume/08-Simulation/08.19-Pu5eSpaceAndBounds.ko.md
// 8.19.2·8.19.3·8.19.5절). 손으로 조립한 시스템(PlumeHandSystem.h — positions 옵션은 인스턴스
// System.Where·입자 Particles.Position 열)으로 LWC tile 식, tile 기준 상대 변환 값, 소유자 속도
// 규칙(첫 활성화·이동·dt 0·재설정·일시정지), tile 다시 정하기(문턱·Rebase 대상·ResetSimulation·
// RebaseOrReset), 잘못된 입력 거절을 본다. 기대값은 스펙 식을 이 파일에서 다시 계산한다(bit 비교).
namespace plume_space_tests_file {

using namespace rocks;
using namespace plume_hand_test;

constexpr double TileSize = static_cast<double>(PlumeLwcTileSize);
constexpr int32 SpawnPerFrame = 2;
constexpr float SpaceDelta = 0.25f;
constexpr const char* RecacheResetTemplate =
    "System {Name} instance required LWC tile recache and was reset";

HandOptions SpaceOptions(bool positions = false, bool secondEmitter = false) noexcept {
    HandOptions options;
    options.spawnInfo = true;
    options.positions = positions;
    options.secondEmitter = secondEmitter;
    options.secondEmitterColumn = EmitterStateVariable; // B도 A.ExecutionState로 돈다
    options.lifetime = 100.0f;
    return options;
}

// 스펙 식(8.19.2절): 성분마다 floor(float(p / 크기 + 0.5)).
float ExpectTileComponent(double position) noexcept {
    return floorf(static_cast<float>(position / TileSize + 0.5));
}

Vec3 ExpectTile(const Vec3d& position) noexcept {
    return Vec3(ExpectTileComponent(position.x), ExpectTileComponent(position.y),
                ExpectTileComponent(position.z));
}

Transform MakeTransform(const Vec3d& translation) noexcept {
    Transform transform;
    transform.translation = translation;
    return transform;
}

Transform Relative(const Transform& world, const Vec3& tile) noexcept {
    Transform relative = world;
    relative.translation = world.translation - Vec3d(tile) * TileSize;
    return relative;
}

bool SameBits(float a, float b) noexcept {
    return Bits(a) == Bits(b);
}

bool SameVec(const Vec3& a, const Vec3& b) noexcept {
    return SameBits(a.x, b.x) && SameBits(a.y, b.y) && SameBits(a.z, b.z);
}

bool SameMatrix(const Mat4& a, const Mat4& b) noexcept {
    return memcmp(a.m, b.m, sizeof(a.m)) == 0;
}

// 소유자 변환 값이 relative로 계산한 값과 bit로 같다.
bool SameOwner(const PlumeEngineFrame& frame, const Transform& relative) noexcept {
    PlumeEngineFrame expected;
    PlumeSetEngineOwnerTransform(expected, relative);
    return SameVec(frame.ownerPosition, expected.ownerPosition) &&
           SameMatrix(frame.ownerLocalToWorld, expected.ownerLocalToWorld) &&
           SameMatrix(frame.ownerWorldToLocal, expected.ownerWorldToLocal) &&
           SameMatrix(frame.ownerLocalToWorldNoScale, expected.ownerLocalToWorldNoScale) &&
           SameMatrix(frame.ownerWorldToLocalNoScale, expected.ownerWorldToLocalNoScale);
}

void SetInt(PlumeSystemInstance& instance, StringView name, int32 value) noexcept {
    Need(static_cast<bool>(instance.Users().SetInt(name, value)), "Plume space user value");
}

void Place(PlumeSystemInstance& instance, const Vec3d& position) noexcept {
    Need(static_cast<bool>(instance.SetTransform(MakeTransform(position))),
         "Plume space transform");
}

// 최대 dt clamp는 끈다(SpaceDelta 0.25를 그대로 쓴다 — 8.20.2절).
PlumeBatchTickArgs SpaceArgs(float deltaTime, float time) noexcept {
    PlumeBatchTickArgs args;
    args.limitDeltaTime = false;
    args.worldDeltaTime = deltaTime;
    args.deltaTime = deltaTime;
    args.time = time;
    args.realTime = time;
    return args;
}

void TickArgs(PlumeSystemBatch& batch, float deltaTime, float& time,
              PlumeBatchTickArgs args) noexcept {
    time += deltaTime;
    args.worldDeltaTime = deltaTime;
    args.deltaTime = deltaTime;
    args.time = time;
    args.realTime = time;
    Need(static_cast<bool>(batch.Tick(args)), "Plume space tick failed");
}

// 속도 식(8.19.2절 — UE TVector::operator/(스칼라)는 역수 곱): double (L − 이전) × (1 / dt)를
// float로.
Vec3 ExpectVelocity(const Vec3d& location, const Vec3d& previous, float deltaTime) noexcept {
    return Vec3((location - previous) * (1.0 / static_cast<double>(deltaTime)));
}

float UserWhereFloat(const PlumeSystemInstance& instance, uint32 component) noexcept {
    auto index = instance.Users().FindIndex("User.Where");
    Need(static_cast<bool>(index), "User.Where is missing");
    const Span<const uint8> bytes = instance.Users().ValueAt(index.Value());
    float value = 0.0f;
    memcpy(&value, bytes.Data() + component * sizeof(float), sizeof(float));
    return value;
}

usize RowOf(const PlumeSystemBatch& batch, const PlumeSystemInstance* instance) noexcept {
    for (usize row = 0; row < batch.RunningCount(); ++row) {
        if (batch.Running(row) == instance) {
            return row;
        }
    }

    platform::Fatal("Plume space instance is not running");
}

float WhereAt(const PlumeSystemBatch& batch, usize row, uint32 component) noexcept {
    auto variable = batch.Compiled().instanceLayout.FindVariable("System.Where");
    Need(static_cast<bool>(variable), "System.Where is missing");
    const uint32 start = batch.Compiled().instanceLayout.Variable(variable.Value()).floatStart;
    return batch.InstanceData().CurrentData()->FloatComponent(start + component)[row];
}

// 입자 position 열 성분이다(손 조립 layout — Particles.Position은 float 3..5).
float ParticlePosition(const PlumeEmitterInstance& emitter, int32 row, uint32 component,
                       uint32 column = 0) noexcept {
    const uint32 start = ParticleFloats + column * HandPositionComponents;
    return emitter.Particles().CurrentData()->FloatComponent(start + component)[row];
}

float ParticleAge(const PlumeEmitterInstance& emitter, int32 row) noexcept {
    return emitter.Particles().CurrentData()->FloatComponent(ParticleAgeFloat)[row];
}

// tile 식: ±0.5 tile 경계·음수·큰 값이 스펙 식(double 나눗셈·더하기 → float → floor)과 같다.
TEST(Plume_LwcTileFor) {
    const double half = TileSize * 0.5;
    const double cases[] = {0.0,
                            half - 1.0,
                            half,
                            -half,
                            -half - 1.0,
                            3.0 * TileSize,
                            -2.75 * TileSize,
                            1.0e12,
                            -1.0e12,
                            1.5 * TileSize,
                            1.49 * TileSize,
                            123.456};
    for (const double value : cases) {
        const Vec3 tile = PlumeLwcTileFor(Vec3d(value, -value, value * 0.5));
        CHECK(SameVec(tile, ExpectTile(Vec3d(value, -value, value * 0.5))));
    }

    CHECK(PlumeLwcTileFor(Vec3d(half - 1.0, 0.0, 0.0)).x == 0.0f);
    CHECK(PlumeLwcTileFor(Vec3d(half, 0.0, 0.0)).x == 1.0f);
    CHECK(PlumeLwcTileFor(Vec3d(-half, 0.0, 0.0)).x == 0.0f);
    CHECK(PlumeLwcTileFor(Vec3d(-half - 1.0, 0.0, 0.0)).x == -1.0f);
    CHECK(PlumeLwcTileFor(Vec3d(1.49 * TileSize, 0.0, 0.0)).x == 1.0f);
    CHECK(PlumeLwcTileFor(Vec3d(1.5 * TileSize, 0.0, 0.0)).x == 2.0f);
}

// 먼 위치(PUD147 — AddInstance 뒤 SetTransform해도 첫 tick부터 그 tile): 변환 값은 tile 기준 상대
// 변환이고 LWCTile = (tile, 크기), User position float 값 = 세계 − tile × 크기. LWC를 끄면 tile 0.
TEST(Plume_OwnerFarTransform) {
    PlumeCompiledSystemData data;
    MakeSystem(data, SpaceOptions());
    for (const bool large : {true, false}) {
        HandSettings hand(data);
        hand.settings.supportLargeWorld = large;
        UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
        RandomStream stream(HostSeed, PlumeHostRandomStream);
        PlumeSystemInstance* instance = Add(*batch, stream, 0);
        Transform world;
        world.translation = Vec3d(3.4 * TileSize + 12.5, -1.2 * TileSize, 0.25 * TileSize);
        world.rotation = Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.7);
        world.scale = Vec3d(2.0, 0.5, 1.5);
        REQUIRE(static_cast<bool>(instance->SetTransform(world)));
        float time = 0.0f;
        Tick(*batch, FrameDelta, time);
        const Vec3 tile = large ? ExpectTile(world.translation) : Vec3::Zero();
        CHECK(SameVec(instance->LwcTile(), tile));
        if (large) {
            CHECK(instance->LwcTile() == Vec3(3.0f, -1.0f, 0.0f));
        }

        const PlumeEngineFrame& frame = instance->Frame();
        CHECK(SameOwner(frame, Relative(world, tile)));
        CHECK(SameBits(frame.ownerLwcTile.x, tile.x) && SameBits(frame.ownerLwcTile.y, tile.y) &&
              SameBits(frame.ownerLwcTile.z, tile.z));
        CHECK(frame.ownerLwcTile.w == PlumeLwcTileSize);
        CHECK(instance->Users().LwcTileOrigin() == Vec3d(tile) * TileSize);
        const Vec3d where = hand.where - Vec3d(tile) * TileSize;
        CHECK(SameBits(UserWhereFloat(*instance, 0), static_cast<float>(where.x)));
        CHECK(SameBits(UserWhereFloat(*instance, 1), static_cast<float>(where.y)));
        CHECK(SameBits(UserWhereFloat(*instance, 2), static_cast<float>(where.z)));
        CHECK(instance->GetTransform().translation == world.translation);
    }
}

// 속도(8.19.1절 2): 첫 활성화 첫 tick은 이전 위치가 없어 actor 속도(SetOwnerVelocity), 그다음은
// 이전 위치 차 / dt, dt 0이면 그대로(이전 위치는 바뀜). initialOwnerVelocityFromActor가 거짓이면
// 나이 0 tick은 0.
TEST(Plume_OwnerVelocity) {
    PlumeCompiledSystemData data;
    MakeSystem(data, SpaceOptions());
    for (const bool fromActor : {true, false}) {
        HandSettings hand(data);
        hand.settings.initialOwnerVelocityFromActor = fromActor;
        UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
        RandomStream stream(HostSeed, PlumeHostRandomStream);
        PlumeSystemInstance* instance = Add(*batch, stream, 0);
        const Vec3d actor(5.0, -7.0, 9.0);
        REQUIRE(static_cast<bool>(instance->SetOwnerVelocity(actor)));
        const Vec3d p0(100.0, 0.0, 0.0);
        const Vec3d p1(130.0, 4.0, -2.0);
        const Vec3d p2(150.0, 4.0, -8.0);
        const Vec3d p3(160.0, 1.0, -8.0);
        float time = 0.0f;
        Place(*instance, p0);
        Tick(*batch, FrameDelta, time);
        CHECK(SameVec(instance->Frame().ownerVelocity, fromActor ? Vec3(actor) : Vec3::Zero()));
        Place(*instance, p1);
        Tick(*batch, FrameDelta, time);
        CHECK(SameVec(instance->Frame().ownerVelocity, ExpectVelocity(p1, p0, FrameDelta)));
        // dt 0: 속도는 그대로, 이전 위치는 p2.
        Place(*instance, p2);
        Tick(*batch, 0.0f, time);
        CHECK(SameVec(instance->Frame().ownerVelocity, ExpectVelocity(p1, p0, FrameDelta)));
        Place(*instance, p3);
        Tick(*batch, FrameDelta, time);
        CHECK(SameVec(instance->Frame().ownerVelocity, ExpectVelocity(p3, p2, FrameDelta)));
    }
}

// 재설정은 이전 위치를 지우지 않는다(UE): 재설정 뒤 첫 tick은 initialOwnerVelocityFromActor면
// 재설정 전 마지막 위치와의 차다. 일시정지 동안은 모으지 않아 풀린 뒤 첫 속도는 멈추기 전 위치와의
// 차다.
TEST(Plume_OwnerVelocityResetAndPause) {
    PlumeCompiledSystemData data;
    MakeSystem(data, SpaceOptions());
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    float time = 0.0f;
    const Vec3d p0(10.0, 20.0, 30.0);
    const Vec3d p1(40.0, 20.0, 30.0);
    const Vec3d p2(45.0, 25.0, 30.0);
    const Vec3d p3(70.0, 25.0, 10.0);
    Place(*instance, p0);
    Tick(*batch, SpaceDelta, time);
    REQUIRE(static_cast<bool>(instance->Activate(PlumeResetMode::ResetAll)));
    Place(*instance, p1);
    Tick(*batch, SpaceDelta, time);
    CHECK(instance->TickCount() == 1);
    CHECK(SameVec(instance->Frame().ownerVelocity, ExpectVelocity(p1, p0, SpaceDelta)));
    REQUIRE(static_cast<bool>(instance->SetPaused(true)));
    Place(*instance, p2);
    Tick(*batch, SpaceDelta, time);
    REQUIRE(static_cast<bool>(instance->SetPaused(false)));
    Place(*instance, p3);
    Tick(*batch, SpaceDelta, time);
    CHECK(SameVec(instance->Frame().ownerVelocity, ExpectVelocity(p3, p1, SpaceDelta)));
}

// tile이 바뀐 재설정(PUD146 6): ResetSystem은 입자를 남기고, 다음 모으기가 tile을 정하며 이전
// 위치·남은 세계 공간 입자를 새 tile로 옮긴다(속도에 tile 차가 들어가지 않고 입자가 튀지 않는다).
TEST(Plume_OwnerResetTileChange) {
    PlumeCompiledSystemData data;
    MakeSystem(data, SpaceOptions(true));
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    SetInt(*instance, "User.SpawnCount", SpawnPerFrame);
    PlumeBatchTickArgs args = SpaceArgs(SpaceDelta, 0.0f);
    args.lwcTileRecache = 0.0f; // 달리는 동안 판정하지 않는다(재설정만 본다)
    float time = 0.0f;
    const Vec3d before(50.0, 0.0, 0.0);
    Place(*instance, before);
    TickArgs(*batch, SpaceDelta, time, args);
    TickArgs(*batch, SpaceDelta, time, args);
    const int32 kept = instance->Emitter(0).NumParticles();
    REQUIRE(kept == 2 * SpawnPerFrame);
    const Vec3d after(2.0 * TileSize + 80.0, 0.0, 0.0);
    Place(*instance, after);
    REQUIRE(static_cast<bool>(instance->Activate(PlumeResetMode::ResetSystem)));
    TickArgs(*batch, SpaceDelta, time, args);
    const Vec3 tile = ExpectTile(after);
    CHECK(instance->LwcTile() == tile);
    // 이전 위치(tile 0 기준 before)를 새 tile로 옮긴 값과의 차다.
    const Vec3d shift = Vec3d(Vec3::Zero() - tile) * TileSize;
    const Vec3d previous = before + shift;
    const Vec3d location = after - Vec3d(tile) * TileSize;
    CHECK(SameVec(instance->Frame().ownerVelocity, ExpectVelocity(location, previous, SpaceDelta)));
    // 남은 입자(나이 > 0)는 HandPosition + Sf, 새 입자는 HandPosition이다.
    const Vec3 shiftFloat(shift);
    const float shifts[HandPositionComponents] = {shiftFloat.x, shiftFloat.y, shiftFloat.z};
    const PlumeEmitterInstance& emitter = instance->Emitter(0);
    int32 moved = 0;
    for (int32 row = 0; row < emitter.NumParticles(); ++row) {
        const bool old = ParticleAge(emitter, row) > 0.0f;
        moved += old ? 1 : 0;
        for (uint32 component = 0; component < HandPositionComponents; ++component) {
            const float expected =
                old ? HandPosition[component] + shifts[component] : HandPosition[component];
            CHECK(SameBits(ParticlePosition(emitter, row, component), expected));
        }
    }

    CHECK(moved == kept);
}

// 잘못된 입력: NaN·무한 변환·속도는 InvalidArgument이고 값 그대로다. tick 인자·호스트 설정이
// 조건을 어기면 Tick이 InvalidArgument(호스트 시간 그대로)다.
TEST(Plume_SpaceInvalidInputs) {
    PlumeCompiledSystemData data;
    MakeSystem(data, SpaceOptions());
    HandSettings hand(data);
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    const Vec3d kept(1.0, 2.0, 3.0);
    Place(*instance, kept);
    const double nan = static_cast<double>(platform::BitCast<float>(QuietNaNBits));
    const double infinity = static_cast<double>(platform::BitCast<float>(InfinityBits));
    Transform bad = MakeTransform(Vec3d(nan, 0.0, 0.0));
    CHECK(instance->SetTransform(bad).Error() == ErrorCode::InvalidArgument);
    bad = MakeTransform(kept);
    bad.scale = Vec3d(1.0, infinity, 1.0);
    CHECK(instance->SetTransform(bad).Error() == ErrorCode::InvalidArgument);
    bad = MakeTransform(kept);
    bad.rotation = Quatd(nan, 0.0, 0.0, 1.0);
    CHECK(instance->SetTransform(bad).Error() == ErrorCode::InvalidArgument);
    CHECK(instance->GetTransform().translation == kept);
    CHECK(instance->SetOwnerVelocity(Vec3d(0.0, infinity, 0.0)).Error() ==
          ErrorCode::InvalidArgument);
    struct BadArgs {
        float recache;
        int32 maxTiles;
        float snap;
        float expand;
        float fixedExpand;
    };

    const float nanFloat = platform::BitCast<float>(QuietNaNBits);
    const float infinityFloat = platform::BitCast<float>(InfinityBits);
    const BadArgs cases[] = {
        {nanFloat, 4, 0.0f, 1.1f, 1.0f},      {infinityFloat, 4, 0.0f, 1.1f, 1.0f},
        {2.0f, -1, 0.0f, 1.1f, 1.0f},         {2.0f, 4, -1.0f, 1.1f, 1.0f},
        {2.0f, 4, 0.0f, infinityFloat, 1.0f}, {2.0f, 4, 0.0f, 1.1f, nanFloat}};
    for (const BadArgs& item : cases) {
        PlumeBatchTickArgs args = SpaceArgs(FrameDelta, FrameDelta);
        args.lwcTileRecache = item.recache;
        args.lwcMaxTilesBeforeReset = item.maxTiles;
        args.boundsDynamicSnap = item.snap;
        args.boundsDynamicExpand = item.expand;
        args.boundsFixedExpand = item.fixedExpand;
        CHECK(!PlumeBatchTickArgsValid(args));
        CHECK(batch->Tick(args).Error() == ErrorCode::InvalidArgument);
    }

    // 0 이하 문턱은 판정 안 함이고 유효하다.
    PlumeBatchTickArgs off = SpaceArgs(FrameDelta, FrameDelta);
    off.lwcTileRecache = -1.0f;
    CHECK(PlumeBatchTickArgsValid(off));
    PlumeSimulationHostSettings hostSettings;
    hostSettings.lwcMaxTilesBeforeReset = -2;
    PlumeSimulationHost host(hostSettings);
    CHECK(host.Tick(FrameDelta).Error() == ErrorCode::InvalidArgument);
    CHECK(host.Time() == 0.0f);
}

// 판정 문턱(8.19.3절): tile 5 중심에서 1.49 tile이면 새 tile 6(차 1 < 2)이라 그대로, 1.5 tile이면
// 새 tile 7이라 다시 정한다(ResetSimulation 모드 — 재설정·경고). pending 인스턴스는 판정하지
// 않는다(첫 tick은 모으기가 먼 tile을 정함 — 경고·재설정 없음).
TEST(Plume_TileRecacheThreshold) {
    PlumeCompiledSystemData data;
    MakeSystem(data, SpaceOptions());
    HandSettings hand(data);
    hand.settings.lwcTileUpdateMode = PlumeLwcTileUpdateMode::ResetSimulation;
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    float time = 0.0f;
    Place(*instance, Vec3d(5.0 * TileSize, 0.0, 0.0));
    Tick(*batch, FrameDelta, time);
    CHECK(instance->LwcTile() == Vec3(5.0f, 0.0f, 0.0f));
    CHECK(instance->TickCount() == 1);
    CHECK(logs.Count(RecacheResetTemplate) == 0);
    Place(*instance, Vec3d(6.49 * TileSize, 0.0, 0.0));
    Tick(*batch, FrameDelta, time);
    CHECK(instance->LwcTile() == Vec3(5.0f, 0.0f, 0.0f));
    CHECK(instance->TickCount() == 2);
    Place(*instance, Vec3d(6.5 * TileSize, 0.0, 0.0));
    Tick(*batch, FrameDelta, time);
    CHECK(instance->LwcTile() == Vec3(7.0f, 0.0f, 0.0f));
    CHECK(instance->TickCount() == 1); // ResetSimulation: 같은 프레임 다시 모아 첫 tick
    CHECK(logs.Count(RecacheResetTemplate) == 1);
}

// Rebase(PUD146 1·2·4): 세계 공간 이미터 입자·인스턴스 데이터셋 position 열 += Sf, 로컬 공간
// 이미터는 그대로(로컬 이미터가 앞에 있어도 뒤 세계 이미터는 옮김), User position은 새 tile 기준.
// 이번 프레임 소유자 값은 새 tile로 다시 쓰고 속도는 옮기기 전 이동 그대로다.
TEST(Plume_TileRebase) {
    PlumeCompiledSystemData data;
    MakeSystem(data, SpaceOptions(true, true));
    // 이미터 B도 A의 생성 정보 열로 입자를 만든다.
    REQUIRE(
        static_cast<bool>(data.emitters[1].spawnInfos.TryPushBack(data.emitters[0].spawnInfos[0])));
    HandSettings hand(data);
    hand.emitters[0].localSpace = true;
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    SetInt(*instance, "User.SpawnCount", SpawnPerFrame);
    float time = 0.0f;
    const Vec3d start(30.0, 0.0, 0.0);
    Place(*instance, start);
    Tick(*batch, SpaceDelta, time);
    Tick(*batch, SpaceDelta, time);
    // 읽기 참조가 있는 버퍼(렌더러가 쥔 버퍼)는 rebase가 바꾸지 않는다.
    ParticleBuffer* held =
        const_cast<ParticleBuffer*>(instance->Emitter(1).Particles().CurrentData());
    ParticleBuffer* heldRows = const_cast<ParticleBuffer*>(batch->InstanceData().CurrentData());
    held->AddReadRef();
    heldRows->AddReadRef();
    const int32 heldCount = held->InstanceCount();
    const usize heldRow = RowOf(*batch, instance);
    const uint32 whereStart =
        batch->Compiled()
            .instanceLayout
            .Variable(batch->Compiled().instanceLayout.FindVariable("System.Where").Value())
            .floatStart;
    const Vec3d far(2.0 * TileSize + 7.0, -3.0, 0.0);
    Place(*instance, far);
    Tick(*batch, SpaceDelta, time);
    REQUIRE(heldCount == 2 * SpawnPerFrame);
    for (int32 row = 0; row < heldCount; ++row) {
        CHECK(SameBits(held->FloatComponent(ParticleFloats)[row], HandPosition[0]));
    }

    CHECK(SameBits(heldRows->FloatComponent(whereStart)[heldRow], HandPosition[0]));
    held->ReleaseReadRef();
    heldRows->ReleaseReadRef();
    const Vec3 tile = ExpectTile(far);
    REQUIRE(tile == Vec3(2.0f, 0.0f, 0.0f));
    CHECK(instance->LwcTile() == tile);
    CHECK(instance->TickCount() == 3); // Rebase는 재설정하지 않는다
    const Vec3d shift = Vec3d(Vec3::Zero() - tile) * TileSize;
    const Vec3 shiftFloat(shift);
    const float shifts[HandPositionComponents] = {shiftFloat.x, shiftFloat.y, shiftFloat.z};
    const usize row = RowOf(*batch, instance);
    for (uint32 component = 0; component < HandPositionComponents; ++component) {
        CHECK(
            SameBits(WhereAt(*batch, row, component), HandPosition[component] + shifts[component]));
    }

    for (usize index = 0; index < instance->EmitterCount(); ++index) {
        const PlumeEmitterInstance& emitter = instance->Emitter(index);
        const bool world = index == 1;
        REQUIRE(emitter.NumParticles() == 3 * SpawnPerFrame);
        for (int32 row = 0; row < emitter.NumParticles(); ++row) {
            const bool old = ParticleAge(emitter, row) > 0.0f;
            for (uint32 component = 0; component < HandPositionComponents; ++component) {
                const float expected = old && world ? HandPosition[component] + shifts[component]
                                                    : HandPosition[component];
                for (uint32 column = 0; column < HandParticlePositionColumns; ++column) {
                    CHECK(SameBits(ParticlePosition(emitter, row, component, column), expected));
                }
            }
        }
    }

    CHECK(SameOwner(instance->Frame(), Relative(MakeTransform(far), tile)));
    CHECK(SameVec(instance->Frame().ownerVelocity, ExpectVelocity(far, start, SpaceDelta)));
    const Vec3d where = hand.where - Vec3d(tile) * TileSize;
    CHECK(SameBits(UserWhereFloat(*instance, 0), static_cast<float>(where.x)));
    // 다음 tick 속도는 새 tile 기준 이전 위치와의 차다(tile 차 없음).
    const Vec3d next = far + Vec3d(10.0, 0.0, 0.0);
    Place(*instance, next);
    Tick(*batch, SpaceDelta, time);
    CHECK(SameVec(
        instance->Frame().ownerVelocity,
        ExpectVelocity(next - Vec3d(tile) * TileSize, far - Vec3d(tile) * TileSize, SpaceDelta)));
}

// 이전 프레임 사본 rebase(PUD146 3): LocalToWorld 이동 += Sf(float), WorldToLocal = float 역행렬,
// 위치 += Sf, LWCTile = (새 tile, 크기 — UE는 w 1).
TEST(Plume_RebaseOwnerFrame) {
    Transform relative;
    relative.translation = Vec3d(1500.0, -20.0, 75.0);
    relative.rotation = Quatd::FromUnitAxisAngle(Vec3d(0.0, 1.0, 0.0), 0.3);
    relative.scale = Vec3d(1.0, 2.0, 3.0);
    PlumeEngineFrame frame;
    PlumeSetEngineOwnerTransform(frame, relative);
    const PlumeEngineFrame before = frame;
    const Vec3 shift(-4194304.0f, 2097152.0f, 0.0f);
    const Vec3 tile(2.0f, -1.0f, 0.0f);
    PlumeRebaseEngineOwnerFrame(frame, shift, tile);
    Mat4 localToWorld = before.ownerLocalToWorld;
    localToWorld.m[12] += shift.x;
    localToWorld.m[13] += shift.y;
    localToWorld.m[14] += shift.z;
    CHECK(SameMatrix(frame.ownerLocalToWorld, localToWorld));
    auto inverse = localToWorld.TryInverse();
    REQUIRE(static_cast<bool>(inverse));
    CHECK(SameMatrix(frame.ownerWorldToLocal, inverse.Value()));
    Mat4 noScale = before.ownerLocalToWorldNoScale;
    noScale.m[12] += shift.x;
    noScale.m[13] += shift.y;
    noScale.m[14] += shift.z;
    CHECK(SameMatrix(frame.ownerLocalToWorldNoScale, noScale));
    CHECK(SameVec(frame.ownerPosition, before.ownerPosition + shift));
    CHECK(frame.ownerLwcTile.x == 2.0f && frame.ownerLwcTile.y == -1.0f &&
          frame.ownerLwcTile.z == 0.0f);
    CHECK(frame.ownerLwcTile.w == PlumeLwcTileSize);
    // 세 축이 모두 0이면 항등이다(UE FMatrix44f::Inverse).
    PlumeEngineFrame zero;
    zero.ownerLocalToWorld = Mat4::Zero();
    PlumeRebaseEngineOwnerFrame(zero, shift, tile);
    CHECK(SameMatrix(zero.ownerWorldToLocal, Mat4::Identity()));
}

// ResetSimulation(8.19.3절): 여러 Running 인스턴스 중 가운데 것만 tile이 바뀌면 그것만 경고 한 번과
// 함께 재설정하고 같은 프레임에 다시 모은다(나이 dt·tick 수 1·생성 스크립트). 다른 인스턴스는 행이
// 바뀌어도 값·tick 수 그대로다.
TEST(Plume_TileRecacheResetSimulation) {
    PlumeCompiledSystemData data;
    MakeSystem(data, SpaceOptions());
    HandSettings hand(data);
    hand.settings.lwcTileUpdateMode = PlumeLwcTileUpdateMode::ResetSimulation;
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeSystemInstance* instances[3] = {};
    for (int32 index = 0; index < 3; ++index) {
        instances[index] = Add(*batch, stream, index * OffsetStep);
        Place(*instances[index], Vec3d(100.0 * index, 0.0, 0.0));
    }

    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    Tick(*batch, FrameDelta, time);
    Place(*instances[1], Vec3d(3.0 * TileSize, 0.0, 0.0));
    Tick(*batch, FrameDelta, time);
    CHECK(logs.Count(RecacheResetTemplate) == 1);
    CHECK(batch->RunningCount() == 3);
    CHECK(instances[1]->LwcTile() == Vec3(3.0f, 0.0f, 0.0f));
    CHECK(instances[1]->TickCount() == 1);
    CHECK(instances[1]->Age() == FrameDelta);
    // 생성 스크립트 0 + 같은 프레임 short update 1.
    CHECK(IntAt(*batch, FramesInt, RowOf(*batch, instances[1])) == 1);
    // 이번 프레임 Engine.NumSystemInstances는 모두 프레임 시작 Running 수(3)다.
    for (const PlumeSystemInstance* instance : instances) {
        CHECK(instance->Frame().numSystemInstances == 3);
        CHECK(IntAt(*batch, CountInt, RowOf(*batch, instance)) == 3);
    }
    for (const int32 index : {0, 2}) {
        CHECK(instances[index]->TickCount() == 3);
        CHECK(instances[index]->LwcTile() == Vec3::Zero());
        CHECK(IntAt(*batch, FramesInt, RowOf(*batch, instances[index])) == 3);
    }
}

// RebaseOrResetSimulation: tile 차가 lwcMaxTilesBeforeReset(4) 아래면 Rebase(tick 수 이어짐),
// 이상이면 재설정이다. 비활성 요청 인스턴스는 판정하지 않는다.
TEST(Plume_TileRecacheRebaseOrReset) {
    PlumeCompiledSystemData data;
    MakeSystem(data, SpaceOptions());
    HandSettings hand(data);
    hand.settings.lwcTileUpdateMode = PlumeLwcTileUpdateMode::RebaseOrResetSimulation;
    UniquePtr<PlumeSystemBatch> batch = MakeBatch(hand.settings);
    RandomStream stream(HostSeed, PlumeHostRandomStream);
    PlumeSystemInstance* instance = Add(*batch, stream, 0);
    float time = 0.0f;
    Tick(*batch, FrameDelta, time);
    Place(*instance, Vec3d(3.0 * TileSize, 0.0, 0.0));
    Tick(*batch, FrameDelta, time);
    CHECK(instance->LwcTile() == Vec3(3.0f, 0.0f, 0.0f));
    CHECK(instance->TickCount() == 2);
    Place(*instance, Vec3d(7.0 * TileSize, 0.0, 0.0));
    Tick(*batch, FrameDelta, time);
    CHECK(instance->LwcTile() == Vec3(7.0f, 0.0f, 0.0f));
    CHECK(instance->TickCount() == 1);
    instance->Deactivate(false);
    Place(*instance, Vec3d(10.0 * TileSize, 0.0, 0.0));
    Tick(*batch, FrameDelta, time);
    CHECK(instance->LwcTile() == Vec3(7.0f, 0.0f, 0.0f));
}

} // namespace plume_space_tests_file
