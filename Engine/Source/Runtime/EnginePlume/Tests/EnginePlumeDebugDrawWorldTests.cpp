#include <Base/Compiler.h>

#include <Core/Containers/Span.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/Color.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Plume/PlumeInstanceSimSettings.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>
#include <World/Debug/DebugDrawView.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/Debug/LineBatcher.h>
#include <World/WorldTypes.h>

#include "../Private/PlumeDebugLineSource.h"
#include "EnginePlumeDebugDrawHarness.h"
#include "EnginePlumeDebugDrawSwitchAllocator.h"
#include "EnginePlumeEffectFixture.h"

#include <string.h>

// PU8g2 DebugDrawPort World 그리기 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.19-Pu8g2DebugDrawPort.ko.md 9.19.8·9.19.11절 "World"): 포트 실행 객체를 World 효과 인스턴스에
// 붙여 결합·tick을 직접 부른다. 뒤 tick이 넘긴 선이 World 공급자로 LineBatchSubsystem 공급자
// batcher에 들어가는지(tile 원점 + 시뮬레이션 좌표·sRGB 색·packet마다 새로 채움), 바꾸기·남기·
// 빼기, 등록 차례, LineBatch·World 없음 경고, 유한하지 않은 끝점, 넘기기 할당 실패, World 해체
// 차례를 본다. 실제 효과 흐름(일시정지·지우기·RefreshInPlace·이미터 단계 끝에서 끝)은
// PlumeCook/Tests/PlumeDebugDrawCookTests.cpp가 본다.
namespace engine_plume_debug_draw_world_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_test;
using namespace rocks::engine_plume_debug_draw_test;
namespace goldens = rocks::plume_debug_draw_goldens;

#if ROCKS_DEBUG_DRAWING

// 효과 자리(tile (3, −1, 0) — 9.19.8절 위치는 tile 원점 + 시뮬레이션 좌표).
constexpr double TileSize = static_cast<double>(PlumeLwcTileSize);
constexpr double FarX = 3.4;
constexpr double FarY = -1.2;
constexpr Vec3 FarTile = Vec3(3.0f, -1.0f, 0.0f);
constexpr Vec3d FarOrigin = Vec3d(3.0 * TileSize, -1.0 * TileSize, 0.0);
constexpr uint32 BoxLines = 12;
// DrawLine 입력 자리다(Execute, Start xyz, End xyz, Color rgba — 9.19.2절 표).
constexpr uint32 LineStartX = 1;
constexpr uint32 LineEndX = 4;
constexpr uint32 LineColorR = 7;
constexpr float CustomStart[] = {1.5f, -2.0f, 3.0f};
constexpr float CustomEnd[] = {4.0f, 5.0f, -6.0f};
constexpr float CustomColor[] = {0.5f, 0.25f, 1.0f, 0.5f};
// quiet NaN의 float bit다.
constexpr uint32 NaNBits = 0x7FC00000u;
// UE 묶음 색의 channel 자리다(R<<24|G<<16|B<<8|A).
constexpr uint32 PackedRedShift = 24;
constexpr uint32 PackedGreenShift = 16;
constexpr uint32 PackedBlueShift = 8;
constexpr uint32 PackedByteMask = 0xFFu;
constexpr float PackedByteScale = 255.0f;
// 해체 시험이 packet을 다시 만드는 횟수다.
constexpr uint32 RepeatedPackets = 3;

constexpr const char* NoWorldWarning =
    "Plume port DebugDrawPort of system {System} has no World; its functions return defaults";
constexpr const char* NoLineBatchWarning =
    "Plume port DebugDrawPort of system {System} found no LineBatchSubsystem; debug lines are not "
    "drawn";
constexpr const char* NonFiniteWarning =
    "Plume port DebugDrawPort of system {System} skipped debug lines with non-finite points";
constexpr const char* OutOfMemoryWarning =
    "Plume port DebugDrawPort of system {System} dropped debug lines: out of memory";

// location에 효과를 더하고 World를 두 번 tick한다(첫 tick 모으기가 LWC tile을 정한다).
PlumeSystemInstance* AddEffectAt(EffectFixture& fixture, const Vec3d& location) noexcept {
    PlumeInstanceSimSettings settings;
    settings.transform.translation = location;
    auto added = fixture.plume->AddEffect(fixture.data, PlumeLateUpdatePhase, {}, settings);
    plume_hand_test::Need(static_cast<bool>(added), "debug draw effect was not added");
    plume_hand_test::Need(fixture.Tick() && fixture.Tick(), "debug draw world did not tick");
    return fixture.plume->FindInstance(added.Value());
}

PlumeSystemInstance* AddFarEffect(EffectFixture& fixture) noexcept {
    return AddEffectAt(fixture, Vec3d(FarX * TileSize, FarY * TileSize, 0.0));
}

// 렌더 장면이 packet마다 하듯 공급자 batcher를 다시 채우고 그 선을 돌려준다.
Span<const BatchedLine> Packet(LineBatchSubsystem& lines) noexcept {
    const DebugDrawView view{};
    lines.DrawSources(&view);
    return lines.SourceBatcher().Lines();
}

// UE 묶음 색(선형 8비트)의 batcher 색(sRGB 8비트)이다(9.19.8절).
Color ExpectedColor(uint32 packed) noexcept {
    const auto channel = [packed](uint32 shift) noexcept {
        return static_cast<float>((packed >> shift) & PackedByteMask) / PackedByteScale;
    };
    return LinearColor(channel(PackedRedShift), channel(PackedGreenShift), channel(PackedBlueShift),
                       channel(0))
        .ToSRGB();
}

// packet 선이 실행 객체 선(시뮬레이션 좌표)을 origin에 놓은 것과 같은가(차례·위치·색·깊이 그룹).
bool PacketMatches(Span<const BatchedLine> packet, Span<const DebugDrawPortLine> lines,
                   const Vec3d& origin) noexcept {
    if (packet.Size() != lines.Size()) {
        return false;
    }

    for (usize index = 0; index < lines.Size(); ++index) {
        const DebugDrawPortLine& line = lines[index];
        const BatchedLine& got = packet[index];
        const Vec3d start = origin + Vec3d(line.start.x, line.start.y, line.start.z);
        const Vec3d end = origin + Vec3d(line.end.x, line.end.y, line.end.z);
        if (got.start != start || got.end != end || got.color != ExpectedColor(line.color) ||
            got.depthGroup != DebugDepthGroup::World || got.thickness != 0.0f) {
            return false;
        }
    }

    return true;
}

// DrawLine 한 행이다(Execute 참, 위치·색은 float 값).
struct LineRow {
    uint32 bits[goldens::MaxImmediateInputs] = {};
};

LineRow MakeLine(const float* start, const float* end, const float* color) noexcept {
    const goldens::ImmediateCase& line = ImmediateCaseNamed("LineDefault");
    LineRow row;
    memcpy(row.bits, line.inputs, line.inputCount * sizeof(uint32));
    for (uint32 axis = 0; axis < 3; ++axis) {
        row.bits[LineStartX + axis] = FloatBits(start[axis]);
        row.bits[LineEndX + axis] = FloatBits(end[axis]);
    }

    for (uint32 channel = 0; channel < 4; ++channel) {
        row.bits[LineColorR + channel] = FloatBits(color[channel]);
    }

    return row;
}

bool RunLine(DebugDrawHarness& harness, const LineRow& row) noexcept {
    const goldens::ImmediateCase& line = ImmediateCaseNamed("LineDefault");
    return harness.Run(line.function, line.inputCount, line.floatMask,
                       Span<const uint32>(row.bits, line.inputCount));
}

// 게임 World(LineBatch·Plume)의 tile (3, −1, 0) 효과: 뒤 tick이 넘긴 선이 World 위치(tile 원점 +
// 시뮬레이션 좌표)와 sRGB 색으로 공급자 batcher에 들어간다. DrawSources를 거듭 불러도 겹치지 않고,
// 공급자는 첫 등록에 한 번 붙는다.
TEST(EnginePlumeDebugDrawWorld_Lines) {
    EffectFixture fixture(HandOptions(), true, true, EffectFixtureLineBatch::First);
    REQUIRE(fixture.started);
    REQUIRE(fixture.lines != nullptr);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeSystemInstance* instance = AddFarEffect(fixture);
    REQUIRE(instance != nullptr);
    REQUIRE(instance->LwcTile() == FarTile);
    SystemAllocator allocator;
    const DebugDrawPortRuntime runtime(allocator, 0);
    DebugDrawHarness harness(runtime, instance);
    REQUIRE(harness.initialized);
    CHECK(Packet(*fixture.lines).IsEmpty());

    CHECK(!harness.Tick());
    REQUIRE(harness.RunCase(ImmediateCaseNamed("BoxDefault")));
    REQUIRE(RunLine(harness, MakeLine(CustomStart, CustomEnd, CustomColor)));
    REQUIRE(harness.Lines().Size() == BoxLines + 1);
    // 뒤 tick 전에는 넘긴 선이 없다.
    CHECK(Packet(*fixture.lines).IsEmpty());
    CHECK(!harness.PostTick());
    CHECK(harness.State().source == fixture.plume->DebugLines());
    CHECK(fixture.plume->DebugLines()->EntryCount() == 1);
    for (uint32 packet = 0; packet < RepeatedPackets; ++packet) {
        CHECK(PacketMatches(Packet(*fixture.lines), harness.Lines(), FarOrigin));
    }

    // 사용자 색 선: 선형 (0.5, 0.25, 1, 0.5)의 8비트 값이 sRGB로 바뀐다(흰색은 그대로).
    const Span<const BatchedLine> packet = Packet(*fixture.lines);
    REQUIRE(packet.Size() == BoxLines + 1);
    CHECK(packet[0].color == Color(255, 255, 255, 255));
    const Color custom = packet[BoxLines].color;
    CHECK(custom == ExpectedColor(harness.Lines()[BoxLines].color));
    CHECK(custom.r > static_cast<uint8>(CustomColor[0] * PackedByteScale));
    CHECK(custom.a == static_cast<uint8>(harness.Lines()[BoxLines].color & PackedByteMask));
    CHECK(packet[BoxLines].start ==
          FarOrigin + Vec3d(CustomStart[0], CustomStart[1], CustomStart[2]));
    // 공급자는 이미 붙어 있다(두 번째 AddSource는 AlreadyExists).
    CHECK(fixture.lines->AddSource(*fixture.plume->DebugLines()).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(logs.Count(NoLineBatchWarning) == 0);
    CHECK(logs.Count(NoWorldWarning) == 0);
}

// 다음 tick이 선을 바꾸고(빈 tick이면 비운다), tick하지 않는 동안 선이 남고(World tick·packet을
// 거듭해도), 실행 객체를 없애면 다음 packet에 선이 없고 공급자 목록에서 빠진다.
TEST(EnginePlumeDebugDrawWorld_ReplaceKeepRemove) {
    EffectFixture fixture(HandOptions(), true, true, EffectFixtureLineBatch::First);
    REQUIRE(fixture.started);
    PlumeSystemInstance* instance = AddFarEffect(fixture);
    REQUIRE(instance != nullptr);
    SystemAllocator allocator;
    const DebugDrawPortRuntime runtime(allocator, 0);
    {
        DebugDrawHarness harness(runtime, instance);
        REQUIRE(harness.initialized);
        CHECK(!harness.Tick());
        REQUIRE(harness.RunCase(ImmediateCaseNamed("BoxDefault")));
        CHECK(!harness.PostTick());
        REQUIRE(Packet(*fixture.lines).Size() == BoxLines);

        CHECK(!harness.Tick());
        REQUIRE(RunLine(harness, MakeLine(CustomStart, CustomEnd, CustomColor)));
        CHECK(!harness.PostTick());
        CHECK(PacketMatches(Packet(*fixture.lines), harness.Lines(), FarOrigin));
        CHECK(Packet(*fixture.lines).Size() == 1);

        // tick하지 않는 동안(World가 돌아도) 선이 남는다.
        for (uint32 frame = 0; frame < RepeatedPackets; ++frame) {
            REQUIRE(fixture.Tick());
            CHECK(Packet(*fixture.lines).Size() == 1);
        }

        // 그리지 않은 tick은 지난 선을 지운다(UE도 빈 버퍼를 넘긴다).
        CHECK(!harness.Tick());
        CHECK(!harness.PostTick());
        CHECK(Packet(*fixture.lines).IsEmpty());
        CHECK(!harness.Tick());
        REQUIRE(harness.RunCase(ImmediateCaseNamed("BoxDefault")));
        CHECK(!harness.PostTick());
        CHECK(Packet(*fixture.lines).Size() == BoxLines);
        CHECK(fixture.plume->DebugLines()->EntryCount() == 1);
    }

    CHECK(fixture.plume->DebugLines()->EntryCount() == 0);
    CHECK(Packet(*fixture.lines).IsEmpty());
}

// 두 실행 객체의 선이 등록(첫 뒤 tick) 차례로 들어간다. 뒤 tick 차례가 바뀌어도 등록 차례다. 한쪽을
// 없애도 다른 쪽 선이 남는다.
TEST(EnginePlumeDebugDrawWorld_Order) {
    EffectFixture fixture(HandOptions(), true, true, EffectFixtureLineBatch::First);
    REQUIRE(fixture.started);
    PlumeSystemInstance* near = AddEffectAt(fixture, Vec3d::Zero());
    PlumeSystemInstance* far = AddFarEffect(fixture);
    REQUIRE(near != nullptr);
    REQUIRE(far != nullptr);
    REQUIRE(near->LwcTile() == Vec3::Zero());
    SystemAllocator allocator;
    const DebugDrawPortRuntime runtime(allocator, 0);
    DebugDrawHarness second(runtime, far);
    REQUIRE(second.initialized);
    {
        DebugDrawHarness first(runtime, near);
        REQUIRE(first.initialized);
        CHECK(!first.Tick());
        CHECK(!second.Tick());
        REQUIRE(first.RunCase(ImmediateCaseNamed("BoxDefault")));
        REQUIRE(RunLine(second, MakeLine(CustomStart, CustomEnd, CustomColor)));
        CHECK(!first.PostTick());
        CHECK(!second.PostTick());
        Span<const BatchedLine> packet = Packet(*fixture.lines);
        REQUIRE(packet.Size() == BoxLines + 1);
        CHECK(PacketMatches(packet.Slice(0, BoxLines), first.Lines(), Vec3d::Zero()));
        CHECK(PacketMatches(packet.Slice(BoxLines, 1), second.Lines(), FarOrigin));

        // 뒤 tick 차례가 바뀌어도 등록 차례다.
        CHECK(!second.Tick());
        CHECK(!first.Tick());
        REQUIRE(RunLine(second, MakeLine(CustomEnd, CustomStart, CustomColor)));
        REQUIRE(first.RunCase(ImmediateCaseNamed("BoxRotated")));
        CHECK(!second.PostTick());
        CHECK(!first.PostTick());
        packet = Packet(*fixture.lines);
        REQUIRE(packet.Size() == BoxLines + 1);
        CHECK(PacketMatches(packet.Slice(0, BoxLines), first.Lines(), Vec3d::Zero()));
        CHECK(PacketMatches(packet.Slice(BoxLines, 1), second.Lines(), FarOrigin));
        CHECK(fixture.plume->DebugLines()->EntryCount() == 2);
    }

    CHECK(fixture.plume->DebugLines()->EntryCount() == 1);
    CHECK(PacketMatches(Packet(*fixture.lines), second.Lines(), FarOrigin));
}

// LineBatchSubsystem 없는 World: 경고 한 줄(초기화마다), 선 없음. World 밖(PlumeSimulationHost)
// 인스턴스: "has no World" 경고 한 줄.
TEST(EnginePlumeDebugDrawWorld_Missing) {
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    const DebugDrawPortRuntime runtime(allocator, 0);
    {
        EffectFixture fixture;
        REQUIRE(fixture.started);
        REQUIRE(fixture.lines == nullptr);
        PlumeSystemInstance* instance = AddEffectAt(fixture, Vec3d::Zero());
        REQUIRE(instance != nullptr);
        DebugDrawHarness harness(runtime, instance);
        REQUIRE(harness.initialized);
        for (uint32 tick = 0; tick < RepeatedPackets; ++tick) {
            CHECK(!harness.Tick());
            REQUIRE(harness.RunCase(ImmediateCaseNamed("BoxDefault")));
            CHECK(!harness.PostTick());
        }

        CHECK(harness.State().source == nullptr);
        CHECK(harness.State().submitted.IsEmpty());
        CHECK(fixture.plume->DebugLines()->EntryCount() == 0);
        CHECK(logs.Count(NoLineBatchWarning) == 1);
        // 새 초기화는 다시 한 번 남긴다.
        DebugDrawHarness again(runtime, instance);
        REQUIRE(again.initialized);
        CHECK(!again.PostTick());
        CHECK(logs.Count(NoLineBatchWarning) == 2);
    }

    EffectFixture fixture;
    REQUIRE(fixture.started);
    auto batch = PlumeSystemBatch::Create(fixture.data->settings);
    REQUIRE(batch);
    RandomStream stream(SystemSeed, PlumeHostRandomStream);
    auto added = batch.Value()->AddInstance(PlumeInstanceSimSettings{}, stream);
    REQUIRE(added);
    {
        DebugDrawHarness harness(runtime, added.Value());
        REQUIRE(harness.initialized);
        CHECK(!harness.Tick());
        REQUIRE(harness.RunCase(ImmediateCaseNamed("BoxDefault")));
        CHECK(!harness.PostTick());
        CHECK(!harness.PostTick());
        CHECK(harness.State().source == nullptr);
        CHECK(logs.Count(NoWorldWarning) == 1);
        CHECK(logs.Count(NoLineBatchWarning) == 2);
    }

    CHECK(batch.Value()->RemoveInstance(added.Value()));
}

// 유한하지 않은 끝점의 선만 빠지고 경고는 초기화마다 한 줄이다.
TEST(EnginePlumeDebugDrawWorld_NonFinite) {
    EffectFixture fixture(HandOptions(), true, true, EffectFixtureLineBatch::First);
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeSystemInstance* instance = AddFarEffect(fixture);
    REQUIRE(instance != nullptr);
    SystemAllocator allocator;
    const DebugDrawPortRuntime runtime(allocator, 0);
    DebugDrawHarness harness(runtime, instance);
    REQUIRE(harness.initialized);
    const float bad[] = {BitsFloat(NaNBits), 0.0f, 0.0f};
    for (uint32 tick = 0; tick < 2; ++tick) {
        CHECK(!harness.Tick());
        REQUIRE(RunLine(harness, MakeLine(bad, CustomEnd, CustomColor)));
        REQUIRE(RunLine(harness, MakeLine(CustomStart, CustomEnd, CustomColor)));
        CHECK(!harness.PostTick());
        REQUIRE(harness.Lines().Size() == 2);
        const Span<const BatchedLine> packet = Packet(*fixture.lines);
        REQUIRE(packet.Size() == 1);
        CHECK(PacketMatches(packet, harness.Lines().Slice(1, 1), FarOrigin));
    }

    CHECK(logs.Count(NonFiniteWarning) == 1);
}

// 넘기기 할당 실패: 그 tick 선이 없고 경고 한 줄이다. 다음 tick은 다시 넘긴다.
TEST(EnginePlumeDebugDrawWorld_SubmitAllocationFailure) {
    EffectFixture fixture(HandOptions(), true, true, EffectFixtureLineBatch::First);
    REQUIRE(fixture.started);
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    PlumeSystemInstance* instance = AddFarEffect(fixture);
    REQUIRE(instance != nullptr);
    SystemAllocator inner;
    DebugDrawSwitchAllocator allocator(inner);
    const DebugDrawPortRuntime runtime(allocator, 0);
    DebugDrawHarness harness(runtime, instance);
    REQUIRE(harness.initialized);
    CHECK(!harness.Tick());
    REQUIRE(harness.RunCase(ImmediateCaseNamed("BoxDefault")));
    allocator.failing = true;
    CHECK(!harness.PostTick());
    allocator.failing = false;
    CHECK(harness.State().submitted.IsEmpty());
    CHECK(Packet(*fixture.lines).IsEmpty());
    CHECK(logs.Count(OutOfMemoryWarning) == 1);
    CHECK(!harness.Tick());
    REQUIRE(harness.RunCase(ImmediateCaseNamed("BoxDefault")));
    CHECK(!harness.PostTick());
    CHECK(PacketMatches(Packet(*fixture.lines), harness.Lines(), FarOrigin));
    CHECK(logs.Count(OutOfMemoryWarning) == 1);
}

// 게임 World 끝내기(OnWorldEndPlay 길): 선을 넘긴 실행 객체가 등록된 채 World를 끝내면 Plume 정리가
// 공급자를 뗀다(packet에 선이 없고 다시 붙일 수 있다). LineBatch가 Plume 앞·뒤 두 차례 모두다.
TEST(EnginePlumeDebugDrawWorld_EndPlay) {
    for (const EffectFixtureLineBatch order :
         {EffectFixtureLineBatch::First, EffectFixtureLineBatch::Last}) {
        EffectFixture fixture(HandOptions(), true, true, order);
        REQUIRE(fixture.started);
        PlumeSystemInstance* instance = AddFarEffect(fixture);
        REQUIRE(instance != nullptr);
        SystemAllocator allocator;
        const DebugDrawPortRuntime runtime(allocator, 0);
        DebugDrawHarness harness(runtime, instance);
        REQUIRE(harness.initialized);
        CHECK(!harness.Tick());
        REQUIRE(harness.RunCase(ImmediateCaseNamed("BoxDefault")));
        CHECK(!harness.PostTick());
        REQUIRE(Packet(*fixture.lines).Size() == BoxLines);
        REQUIRE(fixture.world->EndPlay(EndPlayReason::Quit));
        // 정리가 인스턴스를 지웠다. 실행 객체 블록은 아직 공급자에 등록돼 있지만 공급자가 떨어졌다.
        CHECK(fixture.plume->DebugLines()->EntryCount() == 1);
        CHECK(Packet(*fixture.lines).IsEmpty());
        REQUIRE(fixture.lines->AddSource(*fixture.plume->DebugLines()));
        CHECK(fixture.lines->RemoveSource(*fixture.plume->DebugLines()));
    }
}

// 편집 World 없애기(Deinitialize 길 — BeginPlay 없음): 선을 넘긴 효과가 살아 있는 채 World를
// 없앤다. LineBatch가 Plume 앞이면 Plume 정리가 공급자를 떼고, 뒤면 LineBatch가 먼저 정리돼
// 떼지 않는다. 두 차례 모두 깨지지 않는다(실행 객체 블록은 정리 전에 없앤다 — 실제 효과는 정리가
// 인스턴스와 함께 없앤다).
TEST(EnginePlumeDebugDrawWorld_Deinitialize) {
    for (const EffectFixtureLineBatch order :
         {EffectFixtureLineBatch::First, EffectFixtureLineBatch::Last}) {
        EffectFixture fixture(HandOptions(), false, true, order);
        REQUIRE(fixture.started);
        auto added = fixture.plume->AddEffect(fixture.data, PlumeLateUpdatePhase, {}, {});
        REQUIRE(added);
        PlumeSystemInstance* instance = fixture.plume->FindInstance(added.Value());
        REQUIRE(instance != nullptr);
        SystemAllocator allocator;
        const DebugDrawPortRuntime runtime(allocator, 0);
        {
            DebugDrawHarness harness(runtime, instance);
            REQUIRE(harness.initialized);
            CHECK(!harness.Tick());
            REQUIRE(harness.RunCase(ImmediateCaseNamed("BoxDefault")));
            CHECK(!harness.PostTick());
            CHECK(Packet(*fixture.lines).Size() == BoxLines);
        }

        CHECK(Packet(*fixture.lines).IsEmpty());
        CHECK(fixture.plume->FindInstance(added.Value()) == instance);
        fixture.world.Reset();
    }
}

#endif

} // namespace engine_plume_debug_draw_world_tests_file
