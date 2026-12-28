#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA && ROCKS_DEBUG_DRAWING

#include "PlumeSystemCookLoadRig.h"

#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Plume/PlumeCompiledTagData.h>
#include <World/Debug/DebugDrawView.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/Debug/LineBatcher.h>
#include <World/WorldTypes.h>

// PU8g2 DebugDrawPort 끝에서 끝 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.19-Pu8g2DebugDrawPort.ko.md 9.19.8·9.19.11절 "World"). 쿠킹한 시스템(User.Draw DebugDrawPort,
// 이미터 갱신 — 시스템 스크립트 안 이미터 단계 — 이 DrawLinePersistent를 부름)을 효과 컴포넌트로
// LineBatchSubsystem이 있는 게임 World에서 돌린다. 이미터 단계 지속 선이 공급자 batcher에 들어가고
// (PUD333 — key에 이미터 별칭), 일시정지 중 남고, 효과를 끝내면 빠지고, User 포트 다시 만들기
// (RefreshInPlace)는 다음 tick 전까지 선을 비우며, World를 끝내면 공급자가 떨어진다.
namespace rocks::plume_debug_draw_cook_test {

using namespace rocks::plume_system_cook_load_test;

namespace {

constexpr StringView DrawPortName = "Draw";
// 게임 World tick 몇 번이 지나도 선이 그대로인지 보는 횟수다.
constexpr uint32 HeldFrames = 3;
// 선 하나의 World 위치다(소유자 변환 단위·tile 0 — Local 원천이 그대로다).
constexpr Vec3d DrawStart =
    Vec3d(SystemCookDebugDrawStart[0], SystemCookDebugDrawStart[1], SystemCookDebugDrawStart[2]);
constexpr Vec3d DrawEnd =
    Vec3d(SystemCookDebugDrawEnd[0], SystemCookDebugDrawEnd[1], SystemCookDebugDrawEnd[2]);
// 선형 (1, 0, 0, 1)의 sRGB 8비트 값이다.
constexpr Color DrawColor = Color(255, 0, 0, 255);
// 끝에서 끝 길에 나오면 안 되는 DebugDrawPort 경고다(9.19.5·9.19.8절).
constexpr StringView DrawWarnings[] = {
    "Plume port DebugDrawPort of system {System} has no World; its functions return defaults",
    "Plume port DebugDrawPort of system {System} found no LineBatchSubsystem; debug lines are not "
    "drawn",
    "Plume port DebugDrawPort of system {System} dropped debug lines: out of memory",
    "Plume port DebugDrawPort of system {System} skipped debug lines with non-finite points",
};

void Settle(CookLoadRig& rig) noexcept {
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
    REQUIRE(rig.Settle());
    REQUIRE(rig.Tick());
}

LineBatchSubsystem& Lines(CookLoadRig& rig) noexcept {
    LineBatchSubsystem* lines = rig.world->GetSubsystem<LineBatchSubsystem>();
    Need(lines != nullptr, "debug draw cook world has no LineBatchSubsystem");
    return *lines;
}

// 렌더 장면이 packet마다 하듯 공급자 batcher를 다시 채우고 그 선을 돌려준다.
Span<const BatchedLine> Packet(CookLoadRig& rig) noexcept {
    const DebugDrawView view{};
    Lines(rig).DrawSources(&view);
    return Lines(rig).SourceBatcher().Lines();
}

// packet이 그 시스템의 선 하나인가다.
bool DrawsTheLine(CookLoadRig& rig) noexcept {
    const Span<const BatchedLine> packet = Packet(rig);
    return packet.Size() == 1 && packet[0].start == DrawStart && packet[0].end == DrawEnd &&
           packet[0].color == DrawColor && packet[0].depthGroup == DebugDepthGroup::World;
}

// DebugDraw 시스템 컴포넌트를 만들고 두 프레임 돌린다(활성·첫 뒤 tick).
ObjectHandle StartDrawing(CookLoadRig& rig) noexcept {
    rig.lineBatch = true;
    Need(rig.StartAssets(false, false, false, false, true) && rig.StartWorld(),
         "debug draw cook rig did not start");
    const ObjectHandle component = rig.Spawn(SystemCookId(LoadDebugDrawLow));
    Settle(rig);
    return component;
}

} // namespace

// 쿠킹한 시스템의 이미터 단계 지속 선이 공급자 batcher에 들어간다(World 위치·sRGB 색). 컴파일
// 태그 key에 이미터 별칭이 붙어 실행 찾기가 태그를 찾는다(PUD333). 경고가 없다.
TEST(PlumeDebugDrawCook_EmitterStage) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    CookLoadRig rig;
    const ObjectHandle component = StartDrawing(rig);
    REQUIRE(rig.IsActive(component));
    CHECK(DrawsTheLine(rig));
    CHECK(DrawsTheLine(rig));
    for (uint32 frame = 0; frame < HeldFrames; ++frame) {
        REQUIRE(rig.Tick());
        CHECK(DrawsTheLine(rig));
    }

    // 태그는 시스템 갱신 스크립트(이미터 단계)에 있고 이름은 이미터 별칭으로 시작한다.
    const PlumeSystemRuntimeData* data = rig.DataOf(component);
    REQUIRE(data != nullptr);
    bool aliased = false;
    for (const PlumeCompiledTagData& tag : data->compiled.systemUpdate.compileTags) {
        aliased = aliased || tag.name.View().StartsWith("A.");
    }

    CHECK(aliased);
    for (const StringView warning : DrawWarnings) {
        CHECK(logs.Count(LogLevel::Warning, warning) == 0);
    }
}

// 일시정지 중 선이 남는다(공급자는 pause 중에도 packet마다 넣는다). 효과를 바로 끝내면 다음
// packet에 선이 없다.
TEST(PlumeDebugDrawCook_PauseAndEnd) {
    CookLoadRig rig;
    const ObjectHandle component = StartDrawing(rig);
    REQUIRE(DrawsTheLine(rig));
    rig.On(component, [](EffectComponent& effect) noexcept { CHECK(effect.SetPaused(true)); });
    for (uint32 frame = 0; frame < HeldFrames; ++frame) {
        REQUIRE(rig.Tick());
        CHECK(DrawsTheLine(rig));
    }

    rig.On(component, [](EffectComponent& effect) noexcept { CHECK(effect.SetPaused(false)); });
    REQUIRE(rig.Tick());
    CHECK(DrawsTheLine(rig));
    rig.On(component, [](EffectComponent& effect) noexcept { effect.DeactivateImmediate(); });
    CHECK(Packet(rig).IsEmpty());
    REQUIRE(rig.Tick());
    CHECK(Packet(rig).IsEmpty());
}

// User 포트 override를 고치고 RefreshUserPort(RefreshInPlace — 실행 데이터를 다시 만든다): 다음
// tick 전 packet에는 선이 없고 다음 tick에 다시 그려진다. 일시정지 중이면 다시 그려지지 않는다.
TEST(PlumeDebugDrawCook_RefreshInPlace) {
    CookLoadRig rig;
    const ObjectHandle component = StartDrawing(rig);
    REQUIRE(DrawsTheLine(rig));
    auto refresh = [&]() noexcept {
        rig.On(component, [](EffectComponent& effect) noexcept {
            CHECK(effect.RefreshUserPort(DrawPortName));
        });
    };
    ObjectHandle port;
    rig.On(component, [&](EffectComponent& effect) noexcept {
        auto made = effect.UserPortOverride(DrawPortName);
        REQUIRE(made);
        port = made.Value();
    });
    constexpr uint32 EditedLimit = 4;
    rig.EditPort<DebugDrawPort>(
        port, [](DebugDrawPort& value) noexcept { value.overrideMaxLineInstances = EditedLimit; });
    refresh();
    CHECK(Packet(rig).IsEmpty());
    REQUIRE(rig.Tick());
    CHECK(rig.IsActive(component));
    CHECK(DrawsTheLine(rig));

    rig.On(component, [](EffectComponent& effect) noexcept { CHECK(effect.SetPaused(true)); });
    refresh();
    for (uint32 frame = 0; frame < HeldFrames; ++frame) {
        REQUIRE(rig.Tick());
        CHECK(Packet(rig).IsEmpty());
    }

    rig.On(component, [](EffectComponent& effect) noexcept { CHECK(effect.SetPaused(false)); });
    REQUIRE(rig.Tick());
    CHECK(DrawsTheLine(rig));
}

// 선을 그린 효과가 살아 있는 채 게임 World를 끝내면(OnWorldEndPlay) Plume 정리가 효과를 지우고
// 공급자를 뗀다(packet에 선이 없다 — 공급자 다시 붙이기는 EnginePlumeDebugDrawWorld_EndPlay가
// 본다).
TEST(PlumeDebugDrawCook_WorldEnd) {
    CookLoadRig rig;
    const ObjectHandle component = StartDrawing(rig);
    REQUIRE(rig.IsActive(component));
    REQUIRE(DrawsTheLine(rig));
    REQUIRE(rig.world->EndPlay(EndPlayReason::Quit));
    CHECK(Packet(rig).IsEmpty());
    CHECK(Packet(rig).IsEmpty());
}

} // namespace rocks::plume_debug_draw_cook_test

#endif
