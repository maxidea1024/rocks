#include "PlumeEmitterExpected.h"
#include "PlumeEmitterStateExpected.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Plume/PlumeControlColumns.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeEngineValue.h>
#include <Plume/PlumeLibraryEnums.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSystemBatch.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// PU5b2 묶음 = 기대 실행 시험이다(Docs/Design/Plume/08-Simulation/08.16-Pu5bSimulationCore.ko.md
// 8.16.9절). 시스템 갱신에 System State, 이미터 갱신에 Emitter State → Spawn Rate를 둔 시스템을
// 컴파일해 런타임 묶음(PlumeSystemBatch)과 기대 모델(BatchModel — 시험 VM 실행 DataRun을 행 범위로
// 돌리고 엔진 값은 시험이 정한 프레임 값)로 같은 프레임을 돌린 뒤, 인스턴스 열 전부를 행마다 bit로
// 비교한다. 기대 쪽은 런타임과 다른 길이다: 바인딩은 시험 열(ParticleSet·매개변수 열 아님), 값은
// 이름으로 채운다(입력 계획 아님), 프레임 값은 시험이 센다(묶음의 모으기 아님). probe 열(Engine.
// System.TickCount·Age·NumSystemInstances·DeltaTime·RandomSeed, User.Rate)로 8.16.3절 값을 직접도
// 본다. 실행 상태·생성 정보 옮기기와 완료 처리는 열 값과 인스턴스 상태를 맞춰 본다.
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

constexpr float SbDelta = 1.0f / 60.0f;
constexpr float SbShortDelta = 0.0001f;
constexpr float SbShortInverse = 10000.0f;
constexpr float SbRate = 13.7f;
constexpr float SbUserRate = 2.5f;
constexpr float SbOnceDuration = 0.05f;
constexpr int32 SbSystemSeed = 77;
constexpr int32 SbOffsetStep = 7;
constexpr uint64 SbHostSeed = 11;
constexpr usize SbMaxRows = 8;
constexpr usize SbMainFrames = 10;
constexpr usize SbStaticCount = 9;
constexpr usize SbSystemStaticCount = 3;

constexpr StringView SbTickProbe = "System.TickProbe";
constexpr StringView SbAgeProbe = "System.AgeProbe";
constexpr StringView SbCountProbe = "System.CountProbe";
constexpr StringView SbDeltaProbe = "System.DeltaProbe";
constexpr StringView SbSeedProbe = "System.SeedProbe";
constexpr StringView SbRateProbe = "System.RateProbe";
constexpr StringView SbSpawnProbe = "System.Probe";
constexpr StringView SbInverseProbe = "System.InverseProbe";

// 시험 시스템이다: 시스템 생성은 User.Rate를 System.Probe에 쓰고(SystemDoc probeRead), 시스템
// 갱신은 엔진 값 다섯·User.Rate를 probe 열로 옮긴 뒤 System State(once면 Loop Behavior Once·
// Loop Duration 0.05)를 부른다.
struct SbSystem {
    SbSystem(ModuleBench& bench, bool once) noexcept
        : system(bench.env, true, "User.Rate", {}, true), update(system.doc, system.updateMap) {
        users[0] = {bench.env.Intern("User.Rate"), PlumeTypes::Float};
        system.userParameters = Span<const PlumeUserParameterDecl>(users);
        update.Copy("Engine.System.TickCount", SbTickProbe, "int");
        update.Copy("Engine.System.Age", SbAgeProbe, "float");
        update.Copy("Engine.NumSystemInstances", SbCountProbe, "int");
        update.Copy("Engine.DeltaTime", SbDeltaProbe, "float");
        update.Copy("Engine.InverseDeltaTime", SbInverseProbe, "float");
        update.Copy("Engine.System.RandomSeed", SbSeedProbe, "int");
        update.Copy("User.Rate", SbRateProbe, "float");
        if (once) {
            update.Write("SystemState.Loop Duration", "float", pct::FloatBytes({SbOnceDuration}));
        }

        const BenchStaticValue statics[SbSystemStaticCount] = {
            {"Loop Behavior", PlumeEmitterStateOptionsTypeName,
             once ? EmitterLoopOnce : EmitterLoopInfinite, once},
            {"Inactive Response", PlumeSystemInactiveModeTypeName, 0, false},
            {"UseLoopDelay", "bool", 0, false}};
        update.Then(BenchModuleCallStatics(system.doc, "SystemState",
                                           BenchEntry(PlumeEngineScriptSystemStateId),
                                           Span<const BenchStaticValue>(statics)));
        system.CloseUpdate(update.node, update.pin);
    }

    pct::SystemDoc system;
    BenchChain update;
    PlumeUserParameterDecl users[1];
};

// 시험 이미터다: 이미터 갱신이 Emitter State(static 기본 — System 수명 주기) → Spawn Rate(비율
// 13.7, 확률 끔) 차례다. 입자 단계는 통과.
struct SbEmitter {
    explicit SbEmitter(ModuleBench& bench) noexcept
        : emitter(bench.env), update(emitter.doc, emitter.map) {
        const BenchStaticValue statics[SbStaticCount] = {
            {"Life Cycle Mode", PlumeEmitterLifeCycleModeTypeName, 0, false},
            {"Scalability Mode", PlumeEmitterScalabilityModeLimitedTypeName, 0, false},
            {"Loop Behavior", PlumeEmitterStateOptionsTypeName, 0, false},
            {"Loop Duration Mode", PlumeInfiniteLoopDurationTypeName, 0, false},
            {"Inactive Response", PlumeInactiveModeTypeName, 0, false},
            {"UseLoopDelay", "bool", 0, false},
            {"Enable Distance Culling", "bool", 0, false},
            {"Enable Visibility Culling", "bool", 0, false},
            {"Scale Spawn Count", "bool", 0, false}};
        update.Then(BenchModuleCallStatics(emitter.doc, "EmitterState",
                                           BenchEntry(PlumeEngineScriptEmitterStateId),
                                           Span<const BenchStaticValue>(statics)));
        update.Write("SpawnRate.SpawnRate", "float", pct::FloatBytes({SbRate}));
        update.Then(BenchModuleCall(emitter.doc, "SpawnRate",
                                    BenchEntry(PlumeEngineScriptSpawnRateId),
                                    {{"Use Spawn Probability", false}}));
        emitter.Pass(emitter.emitterSpawn);
        update.End(emitter.emitterUpdate);
        emitter.Pass(emitter.particleSpawn);
        emitter.Pass(emitter.particleUpdate);
        entries[0] = emitter.Entry(0, pct::SystemEmitterA);
    }

    Span<const PlumeSystemCompileEmitter> Emitters() const noexcept {
        return Span<const PlumeSystemCompileEmitter>(entries);
    }

    pct::SystemEmitterDoc emitter;
    BenchChain update;
    PlumeSystemCompileEmitter entries[1];
};

// 기대 모델의 인스턴스 하나다(프레임 값의 근원).
struct SbRow {
    float age = 0.0f;
    int32 tick = 0;
    int32 offset = 0;
    float rate = 0.0f;
    int32 instanceSeed = 0;
};

// 한 실행의 프레임 값이다.
struct SbRunFrame {
    float deltaTime = 0.0f;
    float time = 0.0f;
    int32 existing = 0;
    bool shortUpdate = false;
};

// 묶음의 기대 모델이다: 인스턴스 열(성분마다 SbMaxRows 행 bit)과 행마다 프레임 값 근원을 갖고,
// 프레임마다 시스템 생성(새 행) → 시스템 갱신(기존 행) → 짧은 갱신(새 행)을 DataRun으로 돌린다.
// 완료 처리는 UE FinalizeTick_GameThread 차례다: 앞 행부터 보고 끝난 행은 마지막 행과 바꿔 지운 뒤
// 같은 번호를 다시 본다(비교는 행 차례다).
class SbModel {
public:
    explicit SbModel(const PlumeCompiledSystemData& data) noexcept
        : data_(data), floats_(pct::TestAllocator()), ints_(pct::TestAllocator()) {
        const PlumeDataSetLayout& layout = data.instanceLayout;
        pct::Need(layout.HalfComponentCount() == 0, "batch model instance layout has half columns");
        pct::Need(static_cast<bool>(floats_.TryResize(layout.FloatComponentCount() * SbMaxRows)) &&
                      static_cast<bool>(ints_.TryResize(layout.Int32ComponentCount() * SbMaxRows)),
                  "batch model columns failed");
        for (uint32& bits : floats_) {
            bits = 0;
        }

        for (uint32& bits : ints_) {
            bits = 0;
        }
    }

    void Add(const SbRow& row) noexcept {
        pct::Need(rows_ + pending_ < SbMaxRows, "batch model has too many rows");
        rowData_[rows_ + pending_] = row;
        ++pending_;
    }

    void Frame(float deltaTime, float time) noexcept {
        const usize existing = rows_;
        const usize added = pending_;
        rows_ += pending_;
        pending_ = 0;
        if (rows_ == 0) {
            return;
        }

        SbRunFrame frame{deltaTime, time, static_cast<int32>(existing), false};
        if (added > 0) {
            Run(data_.systemSpawn, existing, added, PlumeSystemRunSpawn, frame);
        }

        if (existing > 0) {
            Run(data_.systemUpdate, 0, existing, PlumeSystemRunUpdate, frame);
        }

        if (added > 0) {
            frame.shortUpdate = true;
            Run(data_.systemUpdate, existing, added, PlumeSystemRunShortUpdate, frame);
        }

        for (usize row = 0; row < rows_; ++row) {
            rowData_[row].age += deltaTime;
            ++rowData_[row].tick;
        }

        ++tick_;
        // 시스템이 끝났거나 이미터(하나)가 끝나면 행을 뺀다(UE HandleCompletion).
        usize row = 0;
        while (row < rows_) {
            if (Finished(State(row)) || Finished(EmitterState(row))) {
                Remove(row);
            } else {
                ++row;
            }
        }
    }

    // 행 row를 마지막 행과 바꿔 지운다(RemoveInstance·완료 처리).
    void Remove(usize row) noexcept {
        const usize last = rows_ - 1;
        for (uint32 component = 0; component < FloatCount(); ++component) {
            floats_[component * SbMaxRows + row] = floats_[component * SbMaxRows + last];
        }

        for (uint32 component = 0; component < IntCount(); ++component) {
            ints_[component * SbMaxRows + row] = ints_[component * SbMaxRows + last];
        }

        rowData_[row] = rowData_[last];
        rows_ = last;
    }

    usize RowCount() const noexcept {
        return rows_;
    }

    uint32 FloatBitsAt(uint32 component, usize row) const noexcept {
        return floats_[component * SbMaxRows + row];
    }

    int32 IntAt(uint32 component, usize row) const noexcept {
        return static_cast<int32>(ints_[component * SbMaxRows + row]);
    }

    int32 State(usize row) const noexcept {
        const PlumeDataSetVariable state =
            data_.instanceLayout.Variable(data_.systemExecutionState);
        return IntAt(state.int32Start, row);
    }

    int32 EmitterState(usize row) const noexcept {
        const PlumeDataSetVariable state =
            data_.instanceLayout.Variable(data_.emitters[0].executionState);
        return IntAt(state.int32Start, row);
    }

    static bool Finished(int32 state) noexcept {
        return state == static_cast<int32>(PlumeExecutionState::Complete) ||
               state == static_cast<int32>(PlumeExecutionState::Disabled);
    }

    uint32 FloatCount() const noexcept {
        return data_.instanceLayout.FloatComponentCount();
    }

    uint32 IntCount() const noexcept {
        return data_.instanceLayout.Int32ComponentCount();
    }

private:
    // 행 row의 엔진·User 값이다(8.16.3절 표 — 시험이 센 프레임 값).
    uint32 Value(const SbRow& row, const SbRunFrame& frame, PlumeUniformSourceKind kind,
                 StringView name, uint32 component, int32 emitter) const noexcept {
        if (kind == PlumeUniformSourceKind::User) {
            pct::Need(name == "User.Rate", "batch model reads an unknown user value");
            return component == 0 ? pct::FloatBits(row.rate) : 0u;
        }

        if (kind != PlumeUniformSourceKind::Engine) {
            return 0u;
        }

        PlumeEngineEmitterFrame emitterFrame;
        emitterFrame.randomSeed = PlumeSeedWithOffset(0, row.offset);
        emitterFrame.instanceSeed = row.instanceSeed;
        PlumeEngineFrame values;
        values.worldDeltaTime = frame.deltaTime;
        values.deltaTime = frame.shortUpdate ? SbShortDelta : frame.deltaTime;
        values.inverseDeltaTime = frame.shortUpdate        ? SbShortInverse
                                  : frame.deltaTime > 0.0f ? 1.0f / frame.deltaTime
                                                           : 0.0f;
        values.time = frame.time;
        values.realTime = frame.time;
        values.numSystemInstances = frame.existing;
        values.systemAge = row.age;
        values.systemTickCount = row.tick;
        values.systemNumEmitters = 1;
        values.systemNumEmittersAlive = 1;
        values.systemRandomSeed = PlumeSeedWithOffset(SbSystemSeed, row.offset);
        values.emitters = Span<const PlumeEngineEmitterFrame>(&emitterFrame, 1);
        auto value = PlumeFindEngineValue(name);
        pct::Need(static_cast<bool>(value), "batch model reads an unknown engine value");
        const PlumeEngineValueContext context{&values, emitter, true};
        return PlumeEngineValueBits(value.Value(), context, component);
    }

    void Run(const PlumeCompiledScriptData& script, usize first, usize count, uint32 run,
             const SbRunFrame& frame) noexcept {
        pct::DataRun vm(script, data_.instanceLayout, count);
        for (usize row = 0; row < count; ++row) {
            for (uint32 component = 0; component < FloatCount(); ++component) {
                vm.data.floatIn[component][row] = floats_[component * SbMaxRows + first + row];
            }

            for (uint32 component = 0; component < IntCount(); ++component) {
                vm.data.intIn[component][row] = ints_[component * SbMaxRows + first + row];
            }
        }

        pct::DataRunFill(vm, data_, nullptr,
                         [&](PlumeUniformSourceKind kind, StringView name, uint32 component,
                             int32 emitter, usize row) noexcept {
                             return Value(rowData_[first + row], frame, kind, name, component,
                                          emitter);
                         });
        vm.data.randomSeed = PlumeSystemRunSeed(tick_, run);
        vm.Execute();
        for (usize row = 0; row < count; ++row) {
            for (uint32 component = 0; component < FloatCount(); ++component) {
                floats_[component * SbMaxRows + first + row] = vm.data.floatOut[component][row];
            }

            for (uint32 component = 0; component < IntCount(); ++component) {
                ints_[component * SbMaxRows + first + row] = vm.data.intOut[component][row];
            }
        }
    }

    const PlumeCompiledSystemData& data_;
    Array<uint32> floats_;
    Array<uint32> ints_;
    SbRow rowData_[SbMaxRows];
    usize rows_ = 0;
    usize pending_ = 0;
    uint32 tick_ = 0;
};

// 묶음과 모델을 같은 설정·같은 차례로 돈다.
struct SbRunner {
    explicit SbRunner(const PlumeCompiledSystemData& data) noexcept
        : model(data), stream(SbHostSeed, PlumeHostRandomStream),
          modelStream(SbHostSeed, PlumeHostRandomStream) {
        users[0] = {
            "User.Rate", PlumeTypes::Float,
            Span<const uint8>(reinterpret_cast<const uint8*>(&defaultRate), sizeof(defaultRate))};
        PlumeSystemSimSettings settings;
        settings.compiled = &data;
        settings.determinism = true;
        settings.randomSeed = SbSystemSeed;
        settings.userParameters = Span<const PlumeSimUserParameter>(users);
        settings.emitters = Span<const PlumeEmitterSimSettings>(emitters);
        auto created = PlumeSystemBatch::Create(settings);
        CHECK(static_cast<bool>(created));
        if (created) {
            batch = Move(created.Value());
        }
    }

    // 인스턴스 하나를 둘 다에 더한다(offset = 번호 × 7, User.Rate = 2.5 + 번호).
    PlumeSystemInstance* Add(int32 index) noexcept {
        PlumeInstanceSimSettings settings;
        settings.randomSeedOffset = index * SbOffsetStep;
        auto added = batch->AddInstance(settings, stream);
        pct::Need(static_cast<bool>(added), "batch chain instance was not added");
        const float rate = SbUserRate + static_cast<float>(index);
        pct::Need(static_cast<bool>(added.Value()->Users().SetFloat("User.Rate", rate)),
                  "batch chain user value failed");
        SbRow row;
        row.offset = settings.randomSeedOffset;
        row.rate = rate;
        row.instanceSeed = PlumeHostRandom(modelStream);
        model.Add(row);
        return added.Value();
    }

    void Frame() noexcept {
        time += SbDelta;
        PlumeBatchTickArgs args;
        args.worldDeltaTime = SbDelta;
        args.deltaTime = SbDelta;
        args.time = time;
        args.realTime = time;
        CHECK(static_cast<bool>(batch->Tick(args)));
        model.Frame(SbDelta, time);
    }

    void Remove(usize row) noexcept {
        CHECK(static_cast<bool>(batch->RemoveInstance(batch->Running(row))));
        model.Remove(row);
    }

    float defaultRate = SbUserRate;
    PlumeSimUserParameter users[1];
    PlumeEmitterSimSettings emitters[1];
    UniquePtr<PlumeSystemBatch> batch;
    SbModel model;
    RandomStream stream;
    RandomStream modelStream;
    float time = 0.0f;
};

// 묶음 인스턴스 열이 모델과 행마다 bit로 같고, 실행 상태·생성 정보가 열 값과 같은가(다르면 stderr).
bool SbSame(const SbRunner& runner, const PlumeCompiledSystemData& data, usize frame) noexcept {
    const PlumeSystemBatch& batch = *runner.batch;
    const SbModel& model = runner.model;
    if (batch.RunningCount() != model.RowCount() || batch.IsDisabled()) {
        fprintf(stderr, "batch chain frame %u: %u rows (disabled %d), model %u\n",
                static_cast<uint32>(frame), static_cast<uint32>(batch.RunningCount()),
                batch.IsDisabled() ? 1 : 0, static_cast<uint32>(model.RowCount()));
        return false;
    }

    const ParticleBuffer& buffer = *batch.InstanceData().CurrentData();
    const PlumeDataSetLayout& layout = data.instanceLayout;
    bool same = true;
    for (usize row = 0; row < model.RowCount(); ++row) {
        for (int32 index = 0; index < layout.VariableCount(); ++index) {
            const PlumeDataSetVariable variable = layout.Variable(index);
            for (uint32 component = 0; component < variable.floatCount; ++component) {
                const uint32 actual =
                    pct::FloatBits(buffer.FloatComponent(variable.floatStart + component)[row]);
                const uint32 expected = model.FloatBitsAt(variable.floatStart + component, row);
                if (actual != expected) {
                    fprintf(stderr, "batch chain frame %u row %u %.*s[%u]: %08x expected %08x\n",
                            static_cast<uint32>(frame), static_cast<uint32>(row),
                            static_cast<int>(variable.name.ByteCount()), variable.name.Data(),
                            component, actual, expected);
                    same = false;
                }
            }

            for (uint32 component = 0; component < variable.int32Count; ++component) {
                const int32 actual = buffer.Int32Component(variable.int32Start + component)[row];
                const int32 expected = model.IntAt(variable.int32Start + component, row);
                if (actual != expected) {
                    fprintf(stderr, "batch chain frame %u row %u %.*s[%u]: %d expected %d\n",
                            static_cast<uint32>(frame), static_cast<uint32>(row),
                            static_cast<int>(variable.name.ByteCount()), variable.name.Data(),
                            component, actual, expected);
                    same = false;
                }
            }
        }

        const PlumeSystemInstance& instance = *batch.Running(row);
        const PlumeCompiledEmitterData& emitter = data.emitters[0];
        const PlumeDataSetVariable emitterState = layout.Variable(emitter.executionState);
        const PlumeDataSetVariable info = layout.Variable(emitter.spawnInfos[0]);
        const PlumeSpawnRequest& request = instance.Emitter(0).SpawnRequests()[0];
        const bool transferred =
            static_cast<int32>(instance.ActualExecutionState()) == model.State(row) &&
            static_cast<int32>(instance.Emitter(0).ExecutionState()) ==
                model.IntAt(emitterState.int32Start, row) &&
            request.count == model.IntAt(info.int32Start, row) &&
            request.spawnGroup == model.IntAt(info.int32Start + 1, row) &&
            pct::FloatBits(request.interpStartDt) == model.FloatBitsAt(info.floatStart, row) &&
            pct::FloatBits(request.intervalDt) == model.FloatBitsAt(info.floatStart + 1, row);
        if (!transferred) {
            fprintf(stderr,
                    "batch chain frame %u row %u: system %d (column %d), emitter %d (column %d), "
                    "spawn count %d (column %d)\n",
                    static_cast<uint32>(frame), static_cast<uint32>(row),
                    static_cast<int32>(instance.ActualExecutionState()), model.State(row),
                    static_cast<int32>(instance.Emitter(0).ExecutionState()),
                    model.IntAt(emitterState.int32Start, row), request.count,
                    model.IntAt(info.int32Start, row));
            same = false;
        }
    }

    return same;
}

int32 SbInt(const PlumeSystemBatch& batch, const PlumeCompiledSystemData& data, StringView name,
            usize row) noexcept {
    auto index = data.instanceLayout.FindVariable(name);
    pct::Need(static_cast<bool>(index), "batch chain column is missing");
    const PlumeDataSetVariable variable = data.instanceLayout.Variable(index.Value());
    return batch.InstanceData().CurrentData()->Int32Component(variable.int32Start)[row];
}

uint32 SbFloatBits(const PlumeSystemBatch& batch, const PlumeCompiledSystemData& data,
                   StringView name, usize row) noexcept {
    auto index = data.instanceLayout.FindVariable(name);
    pct::Need(static_cast<bool>(index), "batch chain column is missing");
    const PlumeDataSetVariable variable = data.instanceLayout.Variable(index.Value());
    return pct::FloatBits(
        batch.InstanceData().CurrentData()->FloatComponent(variable.floatStart)[row]);
}

// probe 열이 프레임 값인가(tick·나이·인스턴스 수·dt·1/dt·시드·User.Rate — 8.16.3절).
bool SbProbesAre(const PlumeSystemBatch& batch, const PlumeCompiledSystemData& data, usize row,
                 int32 tick, float age, int32 count, float delta, float inverse, int32 offset,
                 float rate) noexcept {
    const bool same = SbInt(batch, data, SbTickProbe, row) == tick &&
                      SbFloatBits(batch, data, SbAgeProbe, row) == pct::FloatBits(age) &&
                      SbInt(batch, data, SbCountProbe, row) == count &&
                      SbFloatBits(batch, data, SbDeltaProbe, row) == pct::FloatBits(delta) &&
                      SbFloatBits(batch, data, SbInverseProbe, row) == pct::FloatBits(inverse) &&
                      SbInt(batch, data, SbSeedProbe, row) == SbSystemSeed + offset &&
                      SbFloatBits(batch, data, SbRateProbe, row) == pct::FloatBits(rate) &&
                      SbFloatBits(batch, data, SbSpawnProbe, row) == pct::FloatBits(rate);
    if (!same) {
        fprintf(stderr,
                "batch chain probes row %u: tick %d count %d seed %d age %08x delta %08x "
                "inverse %08x rate %08x spawn %08x\n",
                static_cast<uint32>(row), SbInt(batch, data, SbTickProbe, row),
                SbInt(batch, data, SbCountProbe, row), SbInt(batch, data, SbSeedProbe, row),
                SbFloatBits(batch, data, SbAgeProbe, row),
                SbFloatBits(batch, data, SbDeltaProbe, row),
                SbFloatBits(batch, data, SbInverseProbe, row),
                SbFloatBits(batch, data, SbRateProbe, row),
                SbFloatBits(batch, data, SbSpawnProbe, row));
    }

    return same;
}

} // namespace

// System State·Emitter State·Spawn Rate 사슬: 인스턴스 넷 10프레임(프레임 0 생성·짧은 갱신), 추가
// (2프레임째 둘 — 생성 행 묶기, 새 행 짧은 갱신, NumSystemInstances = 이전 수)·가운데 행 제거,
// Loop Once 시스템의 완료(행 빠짐·이미터 Complete·생성 요청 비움). 프레임마다 묶음 = 모델(bit).
TEST(PlumeCook_SystemBatchChain) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    for (const bool once : {false, true}) {
        SbSystem system(bench, once);
        SbEmitter emitter(bench);
        BenchCompile compiled(bench, system.system, emitter.Emitters());
        if (!compiled.succeeded) {
            compiled.PrintMessages();
        }

        REQUIRE(compiled.succeeded);
        const PlumeCompiledSystemData& data = compiled.data;
        REQUIRE(data.emitters.Size() == 1);
        REQUIRE(data.emitters[0].spawnInfos.Size() == 1);
        REQUIRE(data.systemExecutionState != PlumeNoControlColumn);
        REQUIRE(data.emitters[0].executionState != PlumeNoControlColumn);
        if (!once) {
            // 인스턴스 넷 10프레임.
            SbRunner runner(data);
            REQUIRE(runner.batch.Get() != nullptr);
            for (int32 index = 0; index < 4; ++index) {
                (void)runner.Add(index);
            }

            bool same = true;
            for (usize frame = 0; frame < SbMainFrames; ++frame) {
                runner.Frame();
                same = SbSame(runner, data, frame) && same;
                if (frame == 0) {
                    CHECK(SbProbesAre(*runner.batch, data, 2, 0, 0.0f, 0, SbShortDelta,
                                      SbShortInverse, 2 * SbOffsetStep, SbUserRate + 2.0f));
                } else if (frame == 1) {
                    CHECK(SbProbesAre(*runner.batch, data, 2, 1, SbDelta, 4, SbDelta,
                                      1.0f / SbDelta, 2 * SbOffsetStep, SbUserRate + 2.0f));
                }
            }

            CHECK(same);
            CHECK(runner.batch->TickCount() == SbMainFrames);
            CHECK(runner.batch->Running(0)->Emitter(0).SpawnRequests()[0].count > 0);

            // 추가·제거.
            SbRunner grow(data);
            REQUIRE(grow.batch.Get() != nullptr);
            (void)grow.Add(0);
            (void)grow.Add(1);
            bool grown = true;
            for (usize frame = 0; frame < 8; ++frame) {
                if (frame == 2) {
                    (void)grow.Add(2);
                    (void)grow.Add(3);
                }

                grow.Frame();
                grown = SbSame(grow, data, frame) && grown;
                if (frame == 2) {
                    CHECK(SbProbesAre(*grow.batch, data, 3, 0, 0.0f, 2, SbShortDelta,
                                      SbShortInverse, 3 * SbOffsetStep, SbUserRate + 3.0f));
                    CHECK(SbProbesAre(*grow.batch, data, 0, 2, SbDelta + SbDelta, 2, SbDelta,
                                      1.0f / SbDelta, 0, SbUserRate));
                }

                if (frame == 4) {
                    grow.Remove(1);
                    grown = SbSame(grow, data, frame) && grown;
                }
            }

            CHECK(grown);
            CHECK(grow.batch->RunningCount() == 3);
            continue;
        }

        // Loop Once: 모두 같은 프레임에 Complete — 행이 빠지고 이미터는 Complete·생성 요청 0.
        SbRunner runner(data);
        REQUIRE(runner.batch.Get() != nullptr);
        PlumeSystemInstance* instances[4] = {};
        for (int32 index = 0; index < 4; ++index) {
            instances[index] = runner.Add(index);
        }

        bool same = true;
        usize frames = 0;
        while (runner.batch->RunningCount() + runner.batch->PendingCount() > 0 &&
               frames < SbMainFrames) {
            runner.Frame();
            same = SbSame(runner, data, frames) && same;
            ++frames;
        }

        CHECK(same);
        CHECK(frames > 1);
        CHECK(runner.batch->RunningCount() == 0);
        for (PlumeSystemInstance* instance : instances) {
            CHECK(instance->State() == PlumeSystemInstanceState::None);
            CHECK(instance->ActualExecutionState() == PlumeExecutionState::Complete);
            CHECK(instance->Emitter(0).ExecutionState() == PlumeExecutionState::Complete);
            CHECK(instance->Emitter(0).SpawnRequests()[0].count == 0);
            CHECK(static_cast<bool>(runner.batch->RemoveInstance(instance)));
        }
    }
}

} // namespace rocks::plume_cook_test
