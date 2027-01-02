#pragma once

#include "PlumeCollectionCookSupport.h"
#include "PlumeSystemCookLoadRig.h"

#include <Core/Move.h>
#include <EnginePlume/PlumeChannelAccess.h>
#include <EnginePlume/PlumeChannelAccessContext.h>
#include <EnginePlume/PlumeChannelSubsystem.h>
#include <Plume/PlumeChannel.generated.h>
#include <Plume/PlumeChannel.h>
#include <World/Subsystem.h>

// 효과 채널 시험의 공용 틀이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.14-Pu11b1ChannelCore.ko.md 12.14.12절): 채널 자산 쿠킹, 단계마다 tick하는 탐침, 채널 여섯을
// 실은 World 시작과 짧은 쓰기·읽기 도움이다. PlumeChannelSubsystemTests·PlumeChannelScriptTests가
// 쓴다.
namespace rocks::plume_channel_test {

using namespace rocks::plume_system_cook_load_test;

// 패키지 id 아래 값이다(로드 틀의 다른 패키지보다 크다 — 매니페스트는 id 오름차순).
constexpr uint64 MainLow = 0x7c01;
constexpr uint64 NoKeepLow = 0x7c02;
constexpr uint64 IslandsLow = 0x7c03;
constexpr uint64 EnforceLow = 0x7c04;
constexpr uint64 BadLow = 0x7c05;
constexpr uint64 UnheldLow = 0x7c06;
constexpr usize ChannelCount = 6;

constexpr PlumeChannelVisibility Game = PlumeChannelVisibility::Game;

struct ChannelVar {
    StringView name;
    StringView type;
};

// 채널 자산 하나의 모양이다.
constexpr ChannelVar DefaultVars[] = {{"Value", "float"}, {"Where", "position"}, {"Count", "int"}};
constexpr ChannelVar BadVars[] = {{"Value", "float"}, {"Broken", "NotAType"}};
constexpr ChannelVar GrownVars[] = {
    {"Value", "float"}, {"Where", "position"}, {"Count", "int"}, {"Extra", "float"}};

struct ChannelShape {
    Span<const ChannelVar> variables = Span<const ChannelVar>(DefaultVars);
    PlumeChannelHandlerKind handler = PlumeChannelHandlerKind::Global;
    bool keepPrevious = true;
    bool enforce = false;
    PlumeChannelWritePhase finalPhase = PlumeChannelWritePhase::Physics;
};

inline Array<uint8> CopyBytes(Allocator& allocator, Span<const uint8> bytes) noexcept {
    Array<uint8> copy(allocator);
    Need(copy.TryAppend(bytes).IsOk(), "bytes were not copied");
    return copy;
}

// 시험 장면의 채널 대표 객체 made를 shape대로 채운다.
template <class Scene>
void FillChannel(Scene& scene, ObjectHandle made, const ChannelShape& shape) noexcept {
    PlumeChannel& channel = scene.template At<PlumeChannel>(made);
    for (const ChannelVar& variable : shape.variables) {
        auto added = channel.variables.TryEmplaceBack();
        Need(static_cast<bool>(added), "channel variable was not added");
        added.Value()->name = scene.env.Intern(variable.name);
        added.Value()->type = scene.env.Intern(variable.type);
    }

    channel.handler = shape.handler;
    channel.keepPreviousFrameData = shape.keepPrevious;
    channel.enforceTickGroupReadWriteOrder = shape.enforce;
    channel.finalWritePhase = shape.finalPhase;
}

// 채널 패키지(id low)를 쿠킹 byte로 쓴다.
inline Array<uint8> CookChannel(Allocator& allocator, uint64 low,
                                const ChannelShape& shape) noexcept {
    SystemCookScene scene;
    Need(scene.ready, "cook scene did not start");
    RootRef<Package> root;
    const ObjectHandle made =
        scene.NewRepresentative(SystemCookId(low), TypeIdOf<PlumeChannel>(), root);
    FillChannel(scene, made, shape);
    return CopyBytes(allocator, asset_test::Write(scene.env.allocator, scene.Objects(),
                                                  root.Handle(), CookedOptions())
                                    .View());
}

inline ChannelShape Shape(PlumeChannelHandlerKind handler = PlumeChannelHandlerKind::Global,
                          bool keepPrevious = true, bool enforce = false) noexcept {
    ChannelShape shape;
    shape.handler = handler;
    shape.keepPrevious = keepPrevious;
    shape.enforce = enforce;
    return shape;
}

// 단계마다 tick하는 탐침이다. PrePhysics·PostPhysics·LateUpdate·PreRender에 함수 하나씩 두고
// act(user, World, 단계)를 부른다(priority가 가장 작다 — 그 단계의 첫 tick).
class ChannelProbe final : public WorldSubsystem {
public:
    static constexpr TickPhase Phases[4] = {TickPhase::PrePhysics, TickPhase::PostPhysics,
                                            TickPhase::LateUpdate, TickPhase::PreRender};

    static inline void (*act)(void* user, World& world, TickPhase phase) = nullptr;
    static inline void* user = nullptr;
    static inline bool whenPaused = false;
    static inline bool registered = false;

    static void Reset() noexcept {
        act = nullptr;
        user = nullptr;
        whenPaused = false;
        registered = false;
    }

    void PostInitialize(World& world) noexcept override {
        registered = true;
        for (uint8 function = 0; function < 4; ++function) {
            TickFunctionSettings settings;
            settings.phase = Phases[function];
            settings.priority = NumericLimits<int32>::Min();
            settings.tickWhenPaused = whenPaused;
            registered =
                registered && world.RegisterSubsystemTickFunction(*this, function, settings).IsOk();
        }
    }

    void OnTickFunction(World& world, uint8, const TickContext& context) noexcept override {
        if (act != nullptr) {
            act(user, world, context.phase);
        }
    }
};

inline AssetId Id(uint64 low) noexcept {
    return SystemCookId(low);
}

// 채널 패키지 여섯과 채널 subsystem·탐침을 넣고 시작한다. UnheldLow 말고는 실어 쥔다(게임 코드가
// 자산 참조를 쥐는 것과 같다 — PUD585). system이 있으면 채널 뒤에 시스템 패키지(id systemLow —
// 채널보다 커야 한다)도 넣는다(채널 포트 시험).
inline bool StartChannels(CookLoadRig& rig, const ChannelShape& main = ChannelShape{},
                          Array<uint8>* system = nullptr, uint64 systemLow = 0) noexcept {
    ChannelProbe::Reset();
    const uint64 lows[ChannelCount] = {MainLow,    NoKeepLow, IslandsLow,
                                       EnforceLow, BadLow,    UnheldLow};
    ChannelShape enforce = Shape(PlumeChannelHandlerKind::Global, true, true);
    ChannelShape bad;
    bad.variables = Span<const ChannelVar>(BadVars);
    const ChannelShape* shapes[ChannelCount] = {&main, nullptr, nullptr, &enforce, &bad, &main};
    const ChannelShape noKeep = Shape(PlumeChannelHandlerKind::Global, false);
    const ChannelShape islands = Shape(PlumeChannelHandlerKind::Islands);
    shapes[1] = &noKeep;
    shapes[2] = &islands;
    for (usize index = 0; index < ChannelCount; ++index) {
        if (!rig.extraLows.TryPushBack(lows[index]) ||
            !rig.extraFiles.TryPushBack(CookChannel(rig.allocator, lows[index], *shapes[index]))) {
            return false;
        }
    }

    if (system != nullptr &&
        (!rig.extraLows.TryPushBack(systemLow) || !rig.extraFiles.TryPushBack(Move(*system)))) {
        return false;
    }

    rig.extraSubsystem = PlumeChannelSubsystem::Type();
    rig.secondSubsystem = MakeSubsystemType<WorldSubsystem, ChannelProbe>("ChannelProbe");
    if (!rig.StartAssets() || !rig.StartWorld() || !rig.Settle()) {
        return false;
    }

    for (usize index = 0; index + 1 < ChannelCount; ++index) {
        if (!rig.Hold(Id(lows[index]))) {
            return false;
        }
    }

    return ChannelProbe::registered;
}

inline PlumeChannelSubsystem& Channels(World& world) noexcept {
    PlumeChannelSubsystem* channels = world.GetSubsystem<PlumeChannelSubsystem>();
    Need(channels != nullptr, "channel subsystem is missing");
    return *channels;
}

inline PlumeChannelSubsystem& Channels(CookLoadRig& rig) noexcept {
    return Channels(*rig.world);
}

// channel에 Value가 value인 원소 하나를 쓴다.
inline bool WriteValue(PlumeChannelSubsystem& channels, uint64 low, double value,
                       PlumeChannelVisibility visibility = Game) noexcept {
    auto writer = channels.BeginWrite(Id(low), PlumeChannelAccessContext{}, 1, visibility);
    return writer && writer.Value().SetFloat("Value", 0, value).IsOk();
}

// 읽은 원소 수다(실패면 -1).
inline int32 Count(PlumeChannelSubsystem& channels, uint64 low, bool previous = false) noexcept {
    auto count = channels.ElementCount(Id(low), PlumeChannelAccessContext{}, previous);
    return count ? count.Value() : -1;
}

inline double ValueAt(PlumeChannelSubsystem& channels, uint64 low, int32 index,
                      bool previous = false) noexcept {
    auto reader = channels.BeginRead(Id(low), PlumeChannelAccessContext{}, previous);
    Need(static_cast<bool>(reader), "channel was not read");
    auto value = reader.Value().GetFloat("Value", index);
    Need(static_cast<bool>(value), "value was not read");
    return value.Value();
}

} // namespace rocks::plume_channel_test
