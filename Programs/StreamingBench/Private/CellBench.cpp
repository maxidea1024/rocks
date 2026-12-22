#include "CellBench.h"

#include "BenchAllocator.h"

#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelBody.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Object/ModuleTypeRegistrations.h>
#include <Object/TypeRegistry.h>
#include <Platform/Clock.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <stdio.h>

namespace streaming_bench {

namespace {

using namespace rocks;

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr uint32 Rounds = 50;

// 한 단계의 평균과 가장 긴 시간이다.
struct Timing {
    void Add(uint64 nanoseconds) noexcept {
        total += nanoseconds;
        longest = nanoseconds > longest ? nanoseconds : longest;
    }

    double AverageMilliseconds() const noexcept {
        return static_cast<double>(total) * 1.0e-6 / Rounds;
    }

    double LongestMilliseconds() const noexcept {
        return static_cast<double>(longest) * 1.0e-6;
    }

    uint64 total = 0;
    uint64 longest = 0;
};

UniquePtr<World> MakeWorld(Allocator& memory, TypeRegistry& types, StringView name,
                           uint64 salt) noexcept {
    WorldDesc desc;
    desc.name = name;
    desc.context = {0x53424e4348ull, salt};
    desc.timeStep = {FrameSeconds, 0.25, 8};
    auto created = UniquePtr<World>::TryMake(memory, memory, types, desc);
    return created && created.Value()->Initialize() ? Move(created.Value()) : UniquePtr<World>();
}

bool EncodeCell(Allocator& memory, TypeRegistry& types, uint32 actors,
                LevelBodyEncodeResult& body) noexcept {
    UniquePtr<World> source = MakeWorld(memory, types, "StreamingBenchSource", 1);
    if (!source) {
        return false;
    }

    auto level = source->CreateLevel("Cell");
    if (!level) {
        return false;
    }

    SpawnParams params;
    params.level = level.Value();
    for (uint32 number = 0; number < actors; ++number) {
        auto actor = source->SpawnActor<Actor>(params);
        if (!actor || !source->AddComponent<SceneComponent>(actor.Value()) ||
            !source->AddComponent<SceneComponent>(actor.Value())) {
            return false;
        }
    }

    // 여기 Actor에는 편집 전용 자료를 넣지 않아 두 구성의 본문이 거의 같다. 이 도구는 쿠킹하지
    // 않으므로 편집 구성을 쓴다.
    const bool encoded = EncodeLevelBody(memory, source->Objects(), types, source->Access(),
                                         level.Value(), LevelSaveConfig::Editor, body)
                             .IsOk();
    return source->Shutdown().IsOk() && encoded;
}

bool Run(Allocator& memory, TypeRegistry& types, uint32 actors) noexcept {
    LevelBodyEncodeResult body(memory);
    if (!EncodeCell(memory, types, actors, body)) {
        return false;
    }

    UniquePtr<World> world = MakeWorld(memory, types, "StreamingBenchTarget", 2);
    if (!world || !world->BeginPlay()) {
        return false;
    }

    Timing prepare;
    Timing adopt;
    Timing start;
    Timing remove;
    for (uint32 round = 0; round < Rounds; ++round) {
        uint64 started = platform::MonotonicNanoseconds();
        WorldBodyLoadOptions load;
        load.configuration = ClassDefaultsConfiguration::Editor;
        auto stage = BeginLevelBody(
            memory, world->Objects(), types, world->Access(), body.bytes.View(),
            WorldBodyTables{body.description.types.View(), body.description.subobjects.View()},
            load);
        if (!stage || !ValidateWorldBody(*stage.Value())) {
            return false;
        }

        auto prepared = PrepareLevelBody(memory, *world, *stage.Value());
        prepare.Add(platform::MonotonicNanoseconds() - started);
        if (!prepared) {
            return false;
        }

        started = platform::MonotonicNanoseconds();
        auto adopted = AdoptPreparedLevel(*world, Move(prepared.Value()));
        adopt.Add(platform::MonotonicNanoseconds() - started);
        if (!adopted || adopted.Value().actors != actors) {
            return false;
        }

        // 편입한 Actor의 OnStart가 도는 프레임이다.
        started = platform::MonotonicNanoseconds();
        if (!world->Tick(FrameSeconds)) {
            return false;
        }

        start.Add(platform::MonotonicNanoseconds() - started);
        started = platform::MonotonicNanoseconds();
        if (!world->DestroyLevel(adopted.Value().level) || !world->Settle()) {
            return false;
        }

        remove.Add(platform::MonotonicNanoseconds() - started);
    }

    printf("cell actors=%u bytes=%zu prepare=%.3f/%.3fms adopt=%.3f/%.3fms startFrame=%.3f/%.3fms "
           "remove=%.3f/%.3fms (average/longest)\n",
           actors, body.bytes.Size(), prepare.AverageMilliseconds(), prepare.LongestMilliseconds(),
           adopt.AverageMilliseconds(), adopt.LongestMilliseconds(), start.AverageMilliseconds(),
           start.LongestMilliseconds(), remove.AverageMilliseconds(), remove.LongestMilliseconds());
    return world->Shutdown().IsOk();
}

} // namespace

bool MeasureCell(ModuleLoader& modules, uint32 actors) noexcept {
    BenchAllocator memory;
    bool measured = false;
    {
        // 리플렉션 타입은 모듈 로더가 등록한다(ModuleLoader 3.11절). 등록기는 레지스트리보다 먼저
        // 뗀다.
        const ModuleLoadReport loaded = modules.Load("LevelAssets");
        if (!loaded.IsOk()) {
            printf("cell module load failed: %s\n", loaded.message);
            return false;
        }

        TypeRegistry types(memory);
        ModuleTypeRegistrations registrations(types, memory);
        const ModuleLoadReport attached = modules.AttachTypeRegistrar(registrations);
        if (!attached.IsOk()) {
            printf("cell type registration failed: %s\n", attached.message);
            return false;
        }

        measured = Run(memory, types, actors);
        modules.DetachTypeRegistrar(registrations);
    }

    if (memory.Live() != 0) {
        printf("cell actors=%u leaked %llu allocations\n", actors,
               static_cast<unsigned long long>(memory.Live()));
        return false;
    }

    return measured;
}

} // namespace streaming_bench
