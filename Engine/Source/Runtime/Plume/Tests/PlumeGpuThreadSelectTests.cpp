#include <Base/InitializerList.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeGpuThreadSelect.h>
#include <Plume/PlumeUniformSourceKind.h>
#include <TestSupport/Test.h>

// GPU thread 값 고르기 시험이다(Docs/Design/Plume/08-Simulation/08.27-Pu9b1GpuCompileFormat.ko.md
// 8.27.1절 5항, 08.32-Pu10aSimulationStages.ko.md 8.32.7절): 생성·갱신 규칙은 0–4만 고르고(갱신은
// ExecutionCount만), 단계 규칙은 ExecutionCount와 단계 반복 정보 넷만 고른다. 근원 조건(엔진 근원,
// 이전 값 아님, 그 이미터, 칸 하나, 표 범위)은 두 규칙이 같다.
namespace plume_gpu_thread_select_tests_file {

using namespace rocks;

namespace {

constexpr int32 ThreadSelectEmitter = 2;

// name 엔진 상수를 읽는 그 이미터의 근원이다(없는 이름이면 번호 −1 — 시험이 본다).
PlumeUniformSource ThreadSelectSource(StringView name) noexcept {
    const PlumeEngineConstant* constant = FindPlumeEngineConstant(name);
    PlumeUniformSource source;
    source.kind = PlumeUniformSourceKind::Engine;
    source.index =
        constant != nullptr ? static_cast<int32>(constant - PlumeEngineConstants().Data()) : -1;
    source.emitter = ThreadSelectEmitter;
    return source;
}

struct ThreadSelectCase {
    StringView name;
    PlumeGpuThreadValue value;
    // 생성 규칙·갱신 규칙·단계 규칙이 고르는가.
    bool spawn;
    bool update;
    bool stage;
};

constexpr ThreadSelectCase ThreadSelectCases[] = {
    {"Engine.ExecutionCount", PlumeGpuThreadValue::ExecutionCount, true, true, true},
    {"Emitter.SpawnInterval", PlumeGpuThreadValue::SpawnInterval, true, false, false},
    {"Emitter.InterpSpawnStartDt", PlumeGpuThreadValue::InterpStartDt, true, false, false},
    {"Emitter.SpawnGroup", PlumeGpuThreadValue::SpawnGroup, true, false, false},
    {"Engine.Emitter.TotalSpawnedParticles", PlumeGpuThreadValue::TotalSpawnedParticles, true,
     false, false},
    {"Engine.SimulationStage.IterationIndex", PlumeGpuThreadValue::StageIteration, false, false,
     true},
    {"Engine.SimulationStage.NumIterations", PlumeGpuThreadValue::StageNumIterations, false, false,
     true},
    {"Engine.SimulationStage.LoopIndex", PlumeGpuThreadValue::StageLoop, false, false, true},
    {"Engine.SimulationStage.NumLoops", PlumeGpuThreadValue::StageNumLoops, false, false, true},
    {"Engine.DeltaTime", PlumeGpuThreadValue::ExecutionCount, false, false, false},
};

} // namespace

TEST(Plume_GpuThreadSelectRules) {
    CHECK(PlumeGpuThreadValueCount == 9);
    for (const ThreadSelectCase& entry : ThreadSelectCases) {
        const PlumeUniformSource source = ThreadSelectSource(entry.name);
        REQUIRE(source.index >= 0);
        PlumeGpuThreadValue spawn = PlumeGpuThreadValue::SpawnGroup;
        PlumeGpuThreadValue update = PlumeGpuThreadValue::SpawnGroup;
        PlumeGpuThreadValue stage = PlumeGpuThreadValue::SpawnGroup;
        CHECK(PlumeSelectGpuThreadValue(source, 1, ThreadSelectEmitter, true, spawn) ==
              entry.spawn);
        CHECK(PlumeSelectGpuThreadValue(source, 1, ThreadSelectEmitter, false, update) ==
              entry.update);
        CHECK(PlumeSelectGpuStageThreadValue(source, 1, ThreadSelectEmitter, stage) == entry.stage);
        CHECK(!entry.spawn || spawn == entry.value);
        CHECK(!entry.update || update == entry.value);
        CHECK(!entry.stage || stage == entry.value);
    }
}

TEST(Plume_GpuThreadSelectSourceConditions) {
    // 다른 이미터·이전 값·칸 둘·엔진 근원 아님·표 밖 번호는 단계 규칙도 고르지 않는다.
    const PlumeUniformSource base = ThreadSelectSource("Engine.SimulationStage.IterationIndex");
    REQUIRE(base.index >= 0);
    PlumeGpuThreadValue value = PlumeGpuThreadValue::ExecutionCount;
    CHECK(PlumeSelectGpuStageThreadValue(base, 1, ThreadSelectEmitter, value));
    CHECK(!PlumeSelectGpuStageThreadValue(base, 1, ThreadSelectEmitter + 1, value));
    CHECK(!PlumeSelectGpuStageThreadValue(base, 2, ThreadSelectEmitter, value));

    PlumeUniformSource previous = base;
    previous.previous = true;
    CHECK(!PlumeSelectGpuStageThreadValue(previous, 1, ThreadSelectEmitter, value));

    PlumeUniformSource user = base;
    user.kind = PlumeUniformSourceKind::User;
    CHECK(!PlumeSelectGpuStageThreadValue(user, 1, ThreadSelectEmitter, value));

    for (const int32 index : {-1, static_cast<int32>(PlumeEngineConstantCount)}) {
        PlumeUniformSource outside = base;
        outside.index = index;
        CHECK(!PlumeSelectGpuStageThreadValue(outside, 1, ThreadSelectEmitter, value));
        CHECK(!PlumeSelectGpuThreadValue(outside, 1, ThreadSelectEmitter, true, value));
    }
}

} // namespace plume_gpu_thread_select_tests_file
