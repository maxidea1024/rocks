#pragma once

#include <Plume/ParticleBuffer.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeInstanceSimSettings.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>

// PU5f 호스트 시간 시험(solo·전진·warmup·나이 갱신)이 같이 쓰는 도우미다(Docs/Design/Plume/
// 08-Simulation/08.20-Pu5fTimeAndDeterminism.ko.md 8.20.5절). 손 조립 시스템(PlumeHandSystem.h)을
// 호스트에 더하고, 인스턴스 값·입자 열을 bit로 비교한다.
namespace rocks::plume_host_time_test {

using namespace plume_hand_test;

inline constexpr float Step = 1.0f / 32.0f;
inline constexpr int32 SpawnPerStep = 3;
inline constexpr int32 WarmupTicks = 4;

// 생성 정보가 있는 조립 시스템이다(User.SpawnCount만큼 step마다 생성 — 수명은 길게).
inline HandOptions HostOptions() noexcept {
    HandOptions options;
    options.spawnInfo = true;
    options.lifetime = 100.0f;
    return options;
}

// User.SpawnCount 처음 값이다(AddInstance 설정의 userValues — 활성 전에 둔다).
struct SpawnUsers {
    explicit SpawnUsers(int32 count = SpawnPerStep) noexcept : spawnCount(count) {
        users[0] = {
            "User.SpawnCount", PlumeTypes::Int,
            Span<const uint8>(reinterpret_cast<const uint8*>(&spawnCount), sizeof(spawnCount))};
    }

    int32 spawnCount;
    PlumeSimUserParameter users[1];
};

inline PlumeSystemBatch* AddHostSystem(PlumeSimulationHost& host,
                                       const PlumeSystemSimSettings& settings) noexcept {
    auto batch = host.AddSystem(settings);
    Need(static_cast<bool>(batch), "Plume host time test system was not added");
    return batch.Value();
}

inline PlumeSystemInstance* AddSpawning(PlumeSystemBatch& batch,
                                        PlumeInstanceSimSettings settings = {}) noexcept {
    SpawnUsers users;
    settings.userValues = Span<const PlumeSimUserParameter>(users.users);
    auto instance = batch.AddInstance(settings);
    Need(static_cast<bool>(instance), "Plume host time test instance was not added");
    return instance.Value();
}

inline void SetUserInt(PlumeSystemInstance& instance, StringView name, int32 value) noexcept {
    Need(static_cast<bool>(instance.Users().SetInt(name, value)), "Plume host time user value");
}

inline void SetUserState(PlumeSystemInstance& instance, PlumeExecutionState state) noexcept {
    SetUserInt(instance, "User.State", static_cast<int32>(state));
}

// 두 입자 버퍼의 행 수와 모든 float·int 열 값이 bit로 같은가.
inline bool SameParticles(const ParticleBuffer* left, const ParticleBuffer* right) noexcept {
    if (left == nullptr || right == nullptr) {
        return left == right;
    }

    const int32 rows = left->InstanceCount();
    if (rows != right->InstanceCount()) {
        return false;
    }

    for (uint16 component = 0; component < ParticleFloats; ++component) {
        for (int32 row = 0; row < rows; ++row) {
            if (Bits(left->FloatComponent(component)[row]) !=
                Bits(right->FloatComponent(component)[row])) {
                return false;
            }
        }
    }

    for (uint16 component = 0; component < ParticleInts; ++component) {
        for (int32 row = 0; row < rows; ++row) {
            if (left->Int32Component(component)[row] != right->Int32Component(component)[row]) {
                return false;
            }
        }
    }

    return true;
}

// 두 인스턴스의 나이·tick 수·이미터 A(tick 수·입자 수·입자 열)가 bit로 같은가.
inline bool SameInstance(const PlumeSystemInstance& left,
                         const PlumeSystemInstance& right) noexcept {
    const PlumeEmitterInstance& leftEmitter = left.Emitter(0);
    const PlumeEmitterInstance& rightEmitter = right.Emitter(0);
    return Bits(left.Age()) == Bits(right.Age()) && left.TickCount() == right.TickCount() &&
           leftEmitter.TickCount() == rightEmitter.TickCount() &&
           leftEmitter.NumParticles() == rightEmitter.NumParticles() &&
           SameParticles(leftEmitter.Particles().CurrentData(),
                         rightEmitter.Particles().CurrentData());
}

// 부를 때마다 step만큼 늘어나는 가짜 시각 원천이다(PUD152 — 시간 운에 기대지 않는다).
struct FakeClock {
    double now = 0.0;
    double step = 0.0;

    static double Read(void* context) noexcept {
        FakeClock& clock = *static_cast<FakeClock*>(context);
        clock.now += clock.step;
        return clock.now;
    }

    PlumeTimeSource Source() noexcept {
        PlumeTimeSource source;
        source.function = &FakeClock::Read;
        source.context = this;
        return source;
    }
};

} // namespace rocks::plume_host_time_test
