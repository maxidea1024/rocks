#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeCurveModuleRig.h"
#include "PlumeFunctionBench.h"
#include "PlumeModuleBench.h"

#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <Object/AssetId.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>
#include <Plume/ExportPort.generated.h>
#include <Plume/ExportPort.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/PlumeBasicParticleData.h>
#include <Plume/PlumeCompiledPortData.h>
#include <Plume/PlumeCompiledPortSourceData.h>
#include <Plume/PlumeCompiledScriptData.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeEngineScriptIds.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeExportGpuAllocationMode.h>
#include <Plume/PlumeInstanceSimSettings.h>
#include <Plume/PlumeMakePortRuntime.h>
#include <Plume/PlumeObjectSpace.h>
#include <Plume/PlumePortCallContext.h>
#include <Plume/PlumePortDeferredCall.h>
#include <Plume/PlumePortDeferredCalls.h>
#include <Plume/PlumePortOwnerKind.h>
#include <Plume/PlumePortRuntime.h>
#include <Plume/PlumePortSourceKind.h>
#include <Plume/PlumeSimUserParameter.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSimulationHostSettings.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystem.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/PlumeSystemSimSettings.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCook/PlumeMakePortObjects.h>
#include <PlumeCook/PlumePortObjects.h>
#include <PlumeTestFixtures/PlumeFixtureExportHandler.generated.h>
#include <PlumeTestFixtures/PlumeFixtureExportHandler.h>
#include <PlumeTestFixtures/PlumeFixturePorts.h>
#include <PlumeTestFixtures/PlumeScriptPortTestEnv.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// PU8f4 Export Particle Data To Blueprint golden이다(Docs/Design/Plume/09-DataPorts/
// 09.15-Pu8f4ExportPort.ko.md 9.15.7절): 엔진 원본 Modules/ExportParticleData/
// ExportParticleDataToBlueprint를 입자 갱신에 부르고(입력은 모두 명시), 이미터 그래프의 Export 포트
// Input(UE 스택이 DI 입력마다 만드는 override — 모듈에는 DI 기본값이 없다) 사본의 handler
// 매개변수를 User.H(World handler)로 맞춰 시뮬레이션 호스트에서 돈다. tick마다 호스트 보관함을 꺼내
// 부르고(World 전달 대신) handler가 받은 입자 수·값과 모듈 출력 DataWasExportedThisFrame을 UE
// 그래프 식(SetBoolByTimer 포함)을 손으로 푼 기대와 견준다. 입자는 프레임마다 BenchRows개
// 생기고(CurveRigSpawn) 생긴 프레임의 갱신은 건너뛴다(08.16절).
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

constexpr StringView ExportModuleCall = "Export";
constexpr StringView ExportModuleTimerPin = "UseDelayTimer";
constexpr StringView ExportModulePositionInput = "Export.Vector to Send (As Struct Position)";
constexpr StringView ExportModuleSizeInput = "Export.Float To Send (As Struct Size)";
constexpr StringView ExportModuleVelocityInput = "Export.Vector To Send (As Struct Velocity)";
constexpr StringView ExportModuleConditionInput = "Export.Condition To Export Data";
constexpr StringView ExportModuleDelayInput = "Export.Delay Between Data Exports";
constexpr StringView ExportModuleExportedOutput = "Output.Export.DataWasExportedThisFrame";
constexpr StringView ExportModuleExportedProbe = "Particles.ExportedProbe";
constexpr StringView ExportModuleHandlerName = "User.H";
constexpr StringView ExportModuleClass = "ExportPort";
// 모듈 DI 입력(별칭 Module. → 호출 이름)과 이미터 그래프의 포트 Input 이름이다.
constexpr StringView ExportModuleInterfaceInput = "Export.Export Particle Data Interface";
constexpr StringView ExportModulePortInput = "ExportInterface";
constexpr float ExportModulePosition[] = {1.5f, -2.0f, 3.25f};
constexpr float ExportModuleSize = 4.5f;
constexpr float ExportModuleVelocity[] = {-5.0f, 6.5f, 7.0f};
// 모듈 기본 Delay Between Data Exports다(UE 원본 0.1 — 변환 결과 단언).
constexpr float ExportModuleDefaultDelay = 0.1f;
// BenchDeltaTime(0.25)보다 긴 delay다: 보냄 → 두 tick 막힘 → 다시 보냄(3 tick 주기).
constexpr float ExportModuleLongDelay = 0.6f;
// SetBoolByTimer의 Max·CmpGT B 핀 기본값이다(UE 그래프 그대로 0).
constexpr float ExportModuleTimerFloor = 0.0f;
constexpr int32 ExportModuleFrames = 8;
constexpr uint64 ExportModuleHostSeed = 0x504C554D45384634ull;
constexpr int32 ExportModuleSystemSeed = 84;
constexpr AssetId ExportModuleSystemId{Guid{0x504c4558504f5254ull, 0x3466}};
constexpr usize ExportModuleUserCount = 1;
constexpr usize ExportModuleOnlySource = 0;

// golden 경우다.
struct ExportModuleCase {
    bool useDelayTimer = false;
    bool condition = true;
    // 거짓이면 Delay 입력을 쓰지 않는다(모듈 기본값 0.1).
    bool writeDelay = false;
    float delay = ExportModuleDefaultDelay;
};

// UE SetBoolByTimer 식이다: r = max(t − dt, 0), 활성 = r > 0, 보냄 = 조건 ∧ ¬활성, t' = 보냄 ?
// delay : r. 처음 t는 0이다(갱신만 쓰는 입자 속성 — 생성 값 0).
struct ExportModuleTimer {
    float timer = 0.0f;

    bool Step(const ExportModuleCase& test, float delay) noexcept {
        if (!test.useDelayTimer) {
            // static 거짓: 보냄 = 조건 ∧ 참(Static Switch 거짓 입력 기본값 참).
            return test.condition;
        }

        const float remaining = timer - BenchDeltaTime;
        const float clamped =
            remaining > ExportModuleTimerFloor ? remaining : ExportModuleTimerFloor;
        const bool active = clamped > ExportModuleTimerFloor;
        const bool store = test.condition && !active;
        timer = store ? delay : clamped;
        return store;
    }
};

// 생긴 지 k번째 갱신(1부터)에서 보내는가의 표다(세대마다 같다 — 처음 값·dt가 같다).
struct ExportModuleSchedule {
    bool stores[ExportModuleFrames] = {};

    explicit ExportModuleSchedule(const ExportModuleCase& test) noexcept {
        ExportModuleTimer timer;
        const float delay = test.writeDelay ? test.delay : ExportModuleDefaultDelay;
        for (int32 update = 0; update < ExportModuleFrames; ++update) {
            stores[update] = timer.Step(test, delay);
        }
    }

    // 프레임 frame(0부터)에 보내는 입자 수다: 앞 프레임 b에 생긴 BenchRows개가 frame − b번째 갱신을
    // 지난다.
    usize ExportedAt(int32 frame) const noexcept {
        usize count = 0;
        for (int32 born = 0; born < frame; ++born) {
            if (stores[frame - born - 1]) {
                count += BenchRows;
            }
        }

        return count;
    }
};

// handler가 받은 기록의 사본이다(Borrow를 단언 동안 쥐지 않는다).
struct ExportModuleRecord {
    int32 calls = 0;
    usize total = 0;
    PlumeBasicParticleData first{};
    AssetId lastSystem;
};

// 실행 틀이다: CurveRig와 같은 주인 객체·사본·실행 객체·호스트를 만들고, Export 사본의 handler
// 매개변수를 User.H로 맞추며 User.H(object) 선언과 World handler 처음 값을 준다. 멤버는 거꾸로
// 사라진다.
class ExportModuleRig {
public:
    ExportModuleRig(ModuleBench& bench, const PlumeCompiledSystemData& data, Guid portInput,
                    ObjectHandle handler) noexcept
        : bench_(bench), data_(data), objects_(bench.env.allocator), runtimes_(bench.env.allocator),
          table_(bench.env.allocator), host_(HostSettings()) {
        ready = Make(portInput, handler);
    }

    ExportModuleRig(const ExportModuleRig&) = delete;
    ExportModuleRig& operator=(const ExportModuleRig&) = delete;

    ~ExportModuleRig() noexcept {
        for (RootRef<PlumeDataPort>& copy : objects_.objects) {
            Discard(copy);
        }

        Discard(emitterVersion_);
        Discard(system_);
        Discard(package_);
    }

    // 한 프레임을 돌고 보관함을 꺼내 넣은 차례로 부른다. 부른 수다(프레임 실패면 시험 실패).
    usize TickAndDeliver() noexcept {
        pct::Need(static_cast<bool>(host_.Tick(BenchDeltaTime)), "export module frame failed");
        PlumePortDeferredCalls& calls = host_.DeferredCalls();
        Array<PlumePortDeferredCall> taken = calls.Take();
        const PlumePortCallContext context{.objects = &bench_.env.objects, .calls = &calls};
        for (PlumePortDeferredCall& entry : taken) {
            entry.call(context);
        }

        return taken.Size();
    }

    // name(bool) 속성이 참인 입자 수다.
    usize CountTrue(StringView name) const noexcept {
        const PlumeEmitterInstance& emitter = instance_->Emitter(0);
        const ParticleBuffer* buffer = emitter.Particles().CurrentData();
        if (buffer == nullptr) {
            return 0;
        }

        const PlumeCompiledEmitterData& compiled = data_.emitters[0];
        auto index = compiled.particleLayout.FindVariable(name);
        pct::Need(static_cast<bool>(index), "export module attribute is missing");
        const PlumeDataSetVariable variable = compiled.particleLayout.Variable(index.Value());
        usize count = 0;
        for (int32 particle = 0; particle < emitter.NumParticles(); ++particle) {
            if (buffer->Int32Component(variable.int32Start)[particle] == BenchBool(true)) {
                ++count;
            }
        }

        return count;
    }

    bool ready = false;
    // 사본에 온 모듈 기본값(handler 매개변수를 맞추기 전)이다.
    bool defaultBindingEmpty = false;
    PlumeExportGpuAllocationMode defaultMode = PlumeExportGpuAllocationMode::PerParticle;

private:
    static PlumeSimulationHostSettings HostSettings() noexcept {
        PlumeSimulationHostSettings settings;
        settings.seed = ExportModuleHostSeed;
        settings.limitDeltaTime = false; // BenchDeltaTime을 그대로 쓴다(clamp 없음)
        return settings;
    }

    template <class T>
    void Discard(RootRef<T>& root) noexcept {
        if (!root.IsValid()) {
            return;
        }

        ObjectRegistry& registry = bench_.env.objects;
        const ObjectHandle handle = root.Handle();
        root.Reset();
        CHECK(static_cast<bool>(registry.Discard(registry.OwnerAccess(), handle)));
    }

    // 근원 하나가 이미터 그래프 포트 Input(portInput — 스크립트 판 주인이 아님)의 Export 포트인가.
    bool SourceIsEmitterInput(Guid portInput) const noexcept {
        if (data_.portSources.Size() != 1) {
            fprintf(stderr, "export module has %u port sources\n",
                    static_cast<uint32>(data_.portSources.Size()));
            return false;
        }

        const PlumeCompiledPortSourceData& source = data_.portSources[ExportModuleOnlySource];
        if (source.kind != PlumePortSourceKind::Object ||
            PlumeTypeRegistry::Name(source.type) != ExportModuleClass) {
            fprintf(stderr, "export module source is not an ExportPort object\n");
            return false;
        }

        const PlumeCompiledScriptData* origin = PlumeCompiledScriptAt(data_, source.script);
        if (origin == nullptr || source.element < 0 ||
            static_cast<usize>(source.element) >= origin->ports.Size()) {
            return false;
        }

        const PlumeCompiledPortData& port = origin->ports[static_cast<usize>(source.element)];
        return port.owner != PlumePortOwnerKind::Script && port.node == portInput;
    }

    // 사본의 기본값을 읽고 handler 매개변수를 User.H로 맞춘다.
    bool BindCopy() noexcept {
        ObjectRegistry& registry = bench_.env.objects;
        auto writable = registry.ResolveForWrite<ExportPort>(
            registry.OwnerAccess(), objects_.objects[ExportModuleOnlySource].Handle());
        if (!writable) {
            return false;
        }

        auto pointer = writable.Value().Get();
        if (!pointer) {
            return false;
        }

        ExportPort& port = *pointer.Value();
        defaultBindingEmpty = port.callbackHandlerParameter.name.IsNone();
        defaultMode = port.gpuAllocationMode;
        port.callbackHandlerParameter.name = bench_.env.Intern(ExportModuleHandlerName);
        return true;
    }

    bool Make(Guid portInput, ObjectHandle handler) noexcept {
        if (!SourceIsEmitterInput(portInput)) {
            return false;
        }

        ObjectRegistry& registry = bench_.env.objects;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto package = NewPackage(registry, access, ExportModuleSystemId, PackageKind::Editor);
        if (!package) {
            fprintf(stderr, "export module package failed\n");
            return false;
        }

        package_ = Move(package.Value());
        auto system = registry.NewObject<PlumeSystem>(access, TypeIdOf<PlumeSystem>(),
                                                      package_.Handle(), StringView());
        if (!system) {
            fprintf(stderr, "export module system failed\n");
            return false;
        }

        system_ = Move(system.Value());
        auto version = registry.NewObject<PlumeEmitterVersion>(
            access, TypeIdOf<PlumeEmitterVersion>(), system_.Handle(), CurveRigEmitterName);
        if (!version) {
            fprintf(stderr, "export module emitter version failed\n");
            return false;
        }

        emitterVersion_ = Move(version.Value());
        const CurveRigOwners owners(bench_, system_.Handle(), emitterVersion_.Handle());
        if (auto made =
                PlumeMakePortObjects(registry, access, data_, owners, system_.Handle(), objects_);
            !made || !objects_.issues.IsEmpty()) {
            fprintf(stderr, "export module port objects failed\n");
            return false;
        }

        if (!BindCopy()) {
            fprintf(stderr, "export module copy binding failed\n");
            return false;
        }

        auto runtime = PlumeMakePortRuntime(registry, access,
                                            objects_.objects[ExportModuleOnlySource].Handle(),
                                            data_.portSources[ExportModuleOnlySource].type);
        if (!runtime) {
            fprintf(stderr, "export module port runtime failed\n");
            return false;
        }

        const PlumePortRuntime* pointer = runtime.Value().Get();
        if (!runtimes_.TryPushBack(Move(runtime.Value())).IsOk() ||
            !table_.TryPushBack(pointer).IsOk()) {
            fprintf(stderr, "export module port runtime table failed\n");
            return false;
        }

        users_[0] = {ExportModuleHandlerName, PlumeTypes::Object, {}, {}};
        settings_.compiled = &data_;
        settings_.randomSeed = ExportModuleSystemSeed;
        settings_.emitters = Span<const PlumeEmitterSimSettings>(emitters_);
        settings_.ports = Span<const PlumePortRuntime* const>(table_.Data(), table_.Size());
        settings_.userParameters = Span<const PlumeSimUserParameter>(users_, ExportModuleUserCount);
        auto batch = host_.AddSystem(settings_);
        if (!batch) {
            fprintf(stderr, "export module system batch failed\n");
            return false;
        }

        initial_[0] = {
            ExportModuleHandlerName, PlumeTypes::Object, {}, handler, PlumeObjectSpace::World};
        PlumeInstanceSimSettings instanceSettings;
        instanceSettings.systemAsset = ExportModuleSystemId;
        instanceSettings.userValues =
            Span<const PlumeSimUserParameter>(initial_, ExportModuleUserCount);
        auto instance = batch.Value()->AddInstance(instanceSettings);
        if (!instance) {
            fprintf(stderr, "export module instance failed\n");
            return false;
        }

        instance_ = instance.Value();
        return true;
    }

    ModuleBench& bench_;
    const PlumeCompiledSystemData& data_;
    RootRef<Package> package_;
    RootRef<PlumeSystem> system_;
    RootRef<PlumeEmitterVersion> emitterVersion_;
    PlumePortObjects objects_;
    Array<UniquePtr<PlumePortRuntime>> runtimes_;
    Array<const PlumePortRuntime*> table_;
    PlumeEmitterSimSettings emitters_[1];
    PlumeSimUserParameter users_[ExportModuleUserCount];
    PlumeSimUserParameter initial_[ExportModuleUserCount];
    PlumeSystemSimSettings settings_;
    PlumeSimulationHost host_;
    PlumeSystemInstance* instance_ = nullptr;
};

RootRef<PlumeFixtureExportHandler> ExportModuleHandler(ModuleBench& bench) noexcept {
    ObjectRegistry& registry = bench.env.objects;
    auto made = registry.NewObject<PlumeFixtureExportHandler>(
        registry.OwnerAccess(), TypeIdOf<PlumeFixtureExportHandler>());
    pct::Need(static_cast<bool>(made), "export module handler failed");
    return Move(made.Value());
}

ExportModuleRecord ExportModuleRead(ModuleBench& bench, ObjectHandle handle) noexcept {
    ObjectRegistry& registry = bench.env.objects;
    auto writable =
        registry.ResolveForWrite<PlumeFixtureExportHandler>(registry.OwnerAccess(), handle);
    pct::Need(static_cast<bool>(writable), "export module handler read failed");
    auto pointer = writable.Value().Get();
    pct::Need(static_cast<bool>(pointer), "export module handler pointer failed");
    const PlumeFixtureExportHandler& handler = *pointer.Value();
    ExportModuleRecord record;
    record.calls = handler.calls;
    record.total = handler.total;
    record.first = handler.first[0];
    record.lastSystem = handler.lastSystem;
    return record;
}

// 입자 갱신 사슬: 입력을 모두 쓰고(Delay는 writeDelay일 때 — DI 입력은 이미터 포트 Input) 모듈을
// 부른 뒤 출력 DataWasExportedThisFrame을 probe로 옮긴다. 포트 Input 노드 id다.
Guid ExportModuleBuild(BenchFunctionEmitter& function, const ExportModuleCase& test) noexcept {
    BenchChain& update = function.update;
    const Guid port =
        pct::PortInput(function.emitter.doc, ExportModulePortInput, ExportModuleClass, false);
    update.Store(port, "Output", ExportModuleInterfaceInput, ExportModuleClass);
    update.Write(ExportModulePositionInput, "vec3",
                 pct::FloatBytes(
                     {ExportModulePosition[0], ExportModulePosition[1], ExportModulePosition[2]}));
    update.Write(ExportModuleSizeInput, "float", pct::FloatBytes({ExportModuleSize}));
    update.Write(ExportModuleVelocityInput, "vec3",
                 pct::FloatBytes(
                     {ExportModuleVelocity[0], ExportModuleVelocity[1], ExportModuleVelocity[2]}));
    update.Write(ExportModuleConditionInput, "bool", pct::IntBytes({BenchBool(test.condition)}));
    if (test.writeDelay) {
        update.Write(ExportModuleDelayInput, "float", pct::FloatBytes({test.delay}));
    }

    const Guid call =
        function.Call(ExportModuleCall, PlumeEngineScriptExportParticleDataToBlueprintId,
                      {{"Source", "parameterMap"}, {ExportModuleTimerPin, "bool", true}},
                      {{"Dest", "parameterMap"}});
    function.SetBool(call, ExportModuleTimerPin, test.useDelayTimer);
    update.Then(call);
    update.Copy(ExportModuleExportedOutput, ExportModuleExportedProbe, "bool");
    return port;
}

bool ExportModuleSameParticle(const PlumeBasicParticleData& particle) noexcept {
    return particle.position ==
               Vec3d(ExportModulePosition[0], ExportModulePosition[1], ExportModulePosition[2]) &&
           particle.size == ExportModuleSize &&
           particle.velocity ==
               Vec3d(ExportModuleVelocity[0], ExportModuleVelocity[1], ExportModuleVelocity[2]);
}

void ExportModuleCheck(const ExportModuleCase& test) noexcept {
    ModuleBench bench;
    REQUIRE(bench.ready && RegisterPlumeTestFixturesTypes(bench.env.modules).IsOk());
    REQUIRE(bench.ImportAll());
    BenchFunctionEmitter function(bench);
    CurveRigSpawn(function);
    const Guid portInput = ExportModuleBuild(function, test);
    BenchFunctionCompile compiled(function, false);
    REQUIRE(compiled.Clean());
    RootRef<PlumeFixtureExportHandler> handler = ExportModuleHandler(bench);
    {
        ExportModuleRig rig(bench, compiled.compiled.data, portInput, handler.Handle());
        REQUIRE(rig.ready);
        // 사본 기본값은 class 기본값이다(UE 스택이 새로 만드는 DI): handler 매개변수 없음(사용자가
        // 고른다), GPU 칸 FixedSize.
        CHECK(rig.defaultBindingEmpty);
        CHECK(rig.defaultMode == PlumeExportGpuAllocationMode::FixedSize);
        const ExportModuleSchedule schedule(test);
        int32 expectedCalls = 0;
        usize expectedTotal = 0;
        for (int32 frame = 0; frame < ExportModuleFrames; ++frame) {
            const usize exported = schedule.ExportedAt(frame);
            const usize delivered = rig.TickAndDeliver();
            CHECK(delivered == (exported > 0 ? 1u : 0u));
            if (exported > 0) {
                ++expectedCalls;
            }

            expectedTotal += exported;
            const ExportModuleRecord record = ExportModuleRead(bench, handler.Handle());
            const bool same = record.calls == expectedCalls && record.total == expectedTotal &&
                              rig.CountTrue(ExportModuleExportedProbe) == exported;
            CHECK(same);
            if (!same) {
                fprintf(stderr,
                        "export module frame %d: calls %d (expected %d), total %u (%u), probe %u "
                        "(%u)\n",
                        frame, record.calls, expectedCalls, static_cast<uint32>(record.total),
                        static_cast<uint32>(expectedTotal),
                        static_cast<uint32>(rig.CountTrue(ExportModuleExportedProbe)),
                        static_cast<uint32>(exported));
            }
        }

        const ExportModuleRecord record = ExportModuleRead(bench, handler.Handle());
        if (record.calls > 0) {
            CHECK(ExportModuleSameParticle(record.first));
            CHECK(record.lastSystem == ExportModuleSystemId);
        }
    }

    ObjectRegistry& registry = bench.env.objects;
    const ObjectHandle handle = handler.Handle();
    handler.Reset();
    CHECK(static_cast<bool>(registry.Discard(registry.OwnerAccess(), handle)));
}

} // namespace

// UseDelayTimer 거짓: 조건 참이면 갱신을 지나는 입자마다 보내고 출력이 참, 거짓이면 아무것도 가지
// 않고 출력이 거짓이다.
TEST(PlumeCook_ExportModuleNoTimer) {
    ExportModuleCase sends;
    ExportModuleCheck(sends);
    ExportModuleCase silent;
    silent.condition = false;
    ExportModuleCheck(silent);
}

// UseDelayTimer 참: delay 0.6(> dt 0.25)은 보냄 → 두 tick 막힘 → 다시 보냄이고, 모듈 기본 delay
// 0.1(< dt)은 tick마다 보낸다. 조건 거짓은 timer와 무관하게 보내지 않는다.
TEST(PlumeCook_ExportModuleDelayTimer) {
    ExportModuleCase longDelay;
    longDelay.useDelayTimer = true;
    longDelay.writeDelay = true;
    longDelay.delay = ExportModuleLongDelay;
    const ExportModuleSchedule schedule(longDelay);
    // 기대 표 자체: 첫 갱신 보냄, 둘째·셋째 막힘, 넷째 다시 보냄.
    CHECK(schedule.stores[0]);
    CHECK(!schedule.stores[1]);
    CHECK(!schedule.stores[2]);
    CHECK(schedule.stores[3]);
    ExportModuleCheck(longDelay);
    ExportModuleCase defaultDelay;
    defaultDelay.useDelayTimer = true;
    ExportModuleCheck(defaultDelay);
    ExportModuleCase silent;
    silent.useDelayTimer = true;
    silent.condition = false;
    ExportModuleCheck(silent);
}

} // namespace rocks::plume_cook_test

#endif
