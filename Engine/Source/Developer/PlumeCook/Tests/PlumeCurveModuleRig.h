#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeFunctionBench.h"
#include "PlumeModuleBench.h"

#include <AssetRuntime/Package.h>
#include <Core/Memory/UniquePtr.h>
#include <Meta/GeneratedType.h>
#include <Plume/ColorCurvePort.generated.h>
#include <Plume/CurvePort.generated.h>
#include <Plume/CurvePortBase.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/PlumeCompiledPortData.h>
#include <Plume/PlumeCompiledPortSourceData.h>
#include <Plume/PlumeCompiledScriptData.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeCurveLut.h>
#include <Plume/PlumeCurveLutBake.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeDataPort.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeEngineScriptIds.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeInstanceDataRow.h>
#include <Plume/PlumeInstanceSimSettings.h>
#include <Plume/PlumeMakePortRuntime.h>
#include <Plume/PlumePortOwnerKind.h>
#include <Plume/PlumePortRuntime.h>
#include <Plume/PlumePortSourceKind.h>
#include <Plume/PlumeScriptVersion.generated.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSimulationHostSettings.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystem.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/PlumeSystemSimSettings.h>
#include <Plume/PlumeTypeRegistry.h>
#include <Plume/Vector2CurvePort.generated.h>
#include <PlumeCook/PlumeMakePortObjects.h>
#include <PlumeCook/PlumePortObjects.h>
#include <PlumeCook/PlumePortOwnerLookup.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// PU8e3b 커브 모듈 golden 실행 틀이다(Docs/Design/Plume/09-DataPorts/09.11-Pu8eCurvePorts.ko.md
// 9.11.12절): 엔진 모듈의 커브 모드를 부르는 함수 시험 이미터(BenchFunctionEmitter)를 컴파일하고,
// 9.9.6절 PlumeMakePortObjects로 포트 사본을 만든 뒤(주인 — 빈 시스템·이미터 판 객체, 스크립트 판은
// ModuleBench가 가져온 판) 근원마다 PlumeMakePortRuntime 실행 객체 테이블로 시뮬레이션 호스트에서
// 돈다(시험 DataRun은 포트 결합이 없다). 입자 경우는 이미터 갱신이 프레임마다 생성 정보(BenchRows개
// — CurveRigSpawn)를 쓰고, 두 프레임 뒤 프레임 0에 생긴 입자(Particles.UniqueID 0..2 — 행 r은
// Engine.ExecIndex r)가 갱신을 한 번 지난 값을 본다. 기대는 06.12절 모듈 식에 모듈 기본값 LUT의
// 참조 표본(PlumeSampleCurveLut)을 넣은 값이고 비트로 같다. 사본에 기본값 LUT가 구워져 왔는지(원본
// 객체를 다시 구운 값과 비트로 같음)도 본다.
namespace rocks::plume_cook_test {

// 프레임마다 생기는 입자 수다(BenchWriteRows 행 수).
inline constexpr int32 CurveRigSpawnCount = static_cast<int32>(BenchRows);
// 입자 경우가 돌리는 프레임 수다: 프레임 0에 생긴 입자가 프레임 1 갱신을 한 번 지난다(새 입자는 그
// 프레임 갱신을 건너뛴다 — 08.16절).
inline constexpr usize CurveRigFrames = 2;
// 호스트·시스템 seed다(커브 모듈 경우는 난수 결과를 기대에 넣지 않는다).
inline constexpr uint64 CurveRigHostSeed = 0x504C554D45383362ull;
inline constexpr int32 CurveRigSystemSeed = 83;
// 주인 객체 패키지 id다(시험 Registry 안에서만 쓴다).
inline constexpr AssetId CurveRigSystemId{Guid{0x504c4355525645ull, 0x3362}};
inline constexpr StringView CurveRigEmitterName = "Emitter";
inline constexpr StringView CurveRigUniqueIdName = "Particles.UniqueID";
// 스칼라 커브(CurvePort) LUT의 성분 수와 첫 성분이다(PlumeSampleCurveLut 인자).
inline constexpr uint32 CurveRigScalarComponents = 1;
inline constexpr uint32 CurveRigFirstComponent = 0;

// 이미터 갱신 사슬에 프레임마다 생성 정보(PlumeSpawnInfo — Count CurveRigSpawnCount, InterpStartDt·
// IntervalDt 0, SpawnGroup 0)를 쓴다(Finish 전에 부른다).
inline void CurveRigSpawn(BenchFunctionEmitter& function) noexcept {
    constexpr float noTime = 0.0f;
    constexpr int32 firstGroup = 0;
    Array<uint8> bytes = plume_compiler_test::IntBytes({CurveRigSpawnCount});
    const Array<uint8> times = plume_compiler_test::FloatBytes({noTime, noTime});
    const Array<uint8> group = plume_compiler_test::IntBytes({firstGroup});
    plume_compiler_test::Need(bytes.TryAppend(times.View()).IsOk() &&
                                  bytes.TryAppend(group.View()).IsOk(),
                              "curve rig spawn info bytes failed");
    function.emitterUpdate.Write("Emitter.Info", PlumeSpawnInfoTypeName, bytes);
}

// 포트 사본의 그래프 주인 찾기다: 시스템·이미터 slot 0은 빈 주인 객체, 스크립트 판은 bench가 가져온
// 엔진 스크립트의 판(고정 id 표 — id·판 모두 같아야 한다).
class CurveRigOwners final : public PlumePortOwnerLookup {
public:
    CurveRigOwners(ModuleBench& bench, ObjectHandle system, ObjectHandle emitter) noexcept
        : bench_(bench), system_(system), emitter_(emitter) {
    }

    Result<ObjectHandle> FindSystem() const noexcept override {
        return Result<ObjectHandle>::Success(system_);
    }

    Result<ObjectHandle> FindEmitter(int32 slot) const noexcept override {
        if (slot != 0) {
            return Result<ObjectHandle>::Failure(ErrorCode::NotFound); // 이미터 slot은 0 하나
        }

        return Result<ObjectHandle>::Success(emitter_);
    }

    Result<ObjectHandle> FindScript(AssetId script, Guid version) const noexcept override {
        constexpr usize count = sizeof(PlumeEngineScripts) / sizeof(PlumeEngineScripts[0]);
        for (usize index = 0; index < count && index < bench_.Count(); ++index) {
            const PlumeEngineScriptEntry& entry = PlumeEngineScripts[index];
            if (entry.id == script && entry.versionId == version) {
                return Result<ObjectHandle>::Success(bench_.Script(index).versions[0]);
            }
        }

        return Result<ObjectHandle>::Failure(ErrorCode::NotFound); // 그런 엔진 스크립트 판 없음
    }

private:
    ModuleBench& bench_;
    ObjectHandle system_;
    ObjectHandle emitter_;
};

// 실행 틀이다: 주인 객체·사본·실행 객체·호스트·인스턴스를 붙잡는다. ready가 거짓이면 실패한 단계를
// stderr에 찍었다. 멤버는 거꾸로 사라진다(호스트 → 실행 객체 → 사본 — 실행 객체는 사본과 무관하게
// 산다, PlumeMakePortRuntime 수명).
class CurveRig {
public:
    CurveRig(ModuleBench& bench, const PlumeCompiledSystemData& data) noexcept
        : bench_(bench), data_(data), objects_(bench.env.allocator), runtimes_(bench.env.allocator),
          table_(bench.env.allocator), host_(HostSettings()) {
        ready = Make();
    }

    CurveRig(const CurveRig&) = delete;
    CurveRig& operator=(const CurveRig&) = delete;

    ~CurveRig() noexcept {
        // 이 틀이 만든 객체를 모두 지운다(사본 → 이미터 판 → 시스템 → 패키지). 같은 bench에서 틀을
        // 여러 번 만들면 고정 id CurveRigSystemId 패키지가 쌓이지 않게 한다.
        for (RootRef<PlumeDataPort>& copy : objects_.objects) {
            Discard(copy);
        }

        Discard(emitterVersion_);
        Discard(system_);
        Discard(package_);
    }

    // 한 프레임(BenchDeltaTime)을 돈다.
    bool Tick() noexcept {
        if (!host_.Tick(BenchDeltaTime)) {
            fprintf(stderr, "curve rig frame failed\n");
            return false;
        }

        return true;
    }

    // frames 프레임을 돈다.
    bool Run(usize frames = CurveRigFrames) noexcept {
        for (usize frame = 0; frame < frames; ++frame) {
            if (!Tick()) {
                return false;
            }
        }

        return true;
    }

    // 근원 index의 포트 사본을 CurvePortBase로 읽어 fn(port)를 부른다(Object 근원이고 class가 T일
    // 때만 — 아니면 거짓).
    template <class T, class Fn>
    bool WithCopy(usize index, Fn&& fn) const noexcept {
        if (index >= objects_.objects.Size() || !objects_.objects[index].IsValid()) {
            return false;
        }

        ObjectRegistry& registry = bench_.env.objects;
        auto borrowed =
            registry.Resolve<T>(registry.OwnerAccess(), objects_.objects[index].Handle());
        if (!borrowed) {
            return false;
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return false;
        }

        fn(static_cast<const CurvePortBase&>(*pointer.Value()));
        return true;
    }

    // 프레임 0에 생긴 입자 가운데 행 row(Engine.ExecIndex — UniqueID = row)의 버퍼 행이다(없으면
    // −1).
    int32 FirstBatchRow(usize row) const noexcept {
        const ParticleBuffer* buffer = Emitter().Particles().CurrentData();
        if (buffer == nullptr) {
            return -1;
        }

        const PlumeDataSetVariable id = Variable(CurveRigUniqueIdName);
        for (int32 particle = 0; particle < Emitter().NumParticles(); ++particle) {
            if (buffer->Int32Component(id.int32Start)[particle] == static_cast<int32>(row)) {
                return particle;
            }
        }

        return -1;
    }

    // 입자 행 particle의 name 속성 성분 component(float)다.
    float Float(StringView name, int32 particle, uint32 component) const noexcept {
        const PlumeDataSetVariable variable = Variable(name);
        return Buffer().FloatComponent(variable.floatStart + component)[particle];
    }

    // 입자 행 particle의 name 속성(int32 — bool은 정규 mask)이다.
    int32 Int(StringView name, int32 particle) const noexcept {
        const PlumeDataSetVariable variable = Variable(name);
        return Buffer().Int32Component(variable.int32Start)[particle];
    }

    // 인스턴스 값 name(float — 예 이미터 속성 "A.X")이다.
    float InstanceFloat(StringView name) const noexcept {
        auto found = data_.instanceLayout.FindVariable(name);
        plume_compiler_test::Need(static_cast<bool>(found), "curve rig instance value is missing");
        const PlumeInstanceDataRow at = instance_->InstanceDataRow();
        plume_compiler_test::Need(at.buffer != nullptr, "curve rig instance has no data row");
        return at.buffer->FloatComponent(
            data_.instanceLayout.Variable(found.Value()).floatStart)[at.row];
    }

    const PlumeEmitterInstance& Emitter() const noexcept {
        return instance_->Emitter(0);
    }

    bool ready = false;

private:
    static PlumeSimulationHostSettings HostSettings() noexcept {
        PlumeSimulationHostSettings settings;
        settings.seed = CurveRigHostSeed;
        settings.limitDeltaTime = false; // BenchDeltaTime을 그대로 쓴다(clamp 없음)
        return settings;
    }

    // root를 놓고 그 객체를 Registry에서 지운다(빈 root면 아무것도 하지 않음).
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

    // 지금 입자 버퍼다(없으면 시험 실패 — Need).
    const ParticleBuffer& Buffer() const noexcept {
        const ParticleBuffer* buffer = Emitter().Particles().CurrentData();
        plume_compiler_test::Need(buffer != nullptr, "curve rig emitter has no particle buffer");
        return *buffer;
    }

    PlumeDataSetVariable Variable(StringView name) const noexcept {
        const PlumeCompiledEmitterData& emitter = data_.emitters[0];
        auto index = emitter.particleLayout.FindVariable(name);
        plume_compiler_test::Need(static_cast<bool>(index), "curve rig attribute is missing");
        return emitter.particleLayout.Variable(index.Value());
    }

    bool Make() noexcept {
        ObjectRegistry& registry = bench_.env.objects;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto package = NewPackage(registry, access, CurveRigSystemId, PackageKind::Editor);
        if (!package) {
            fprintf(stderr, "curve rig package failed\n");
            return false;
        }

        package_ = Move(package.Value());
        auto system = registry.NewObject<PlumeSystem>(access, TypeIdOf<PlumeSystem>(),
                                                      package_.Handle(), StringView());
        if (!system) {
            fprintf(stderr, "curve rig system failed\n");
            return false;
        }

        system_ = Move(system.Value());
        auto version = registry.NewObject<PlumeEmitterVersion>(
            access, TypeIdOf<PlumeEmitterVersion>(), system_.Handle(), CurveRigEmitterName);
        if (!version) {
            fprintf(stderr, "curve rig emitter version failed\n");
            return false;
        }

        emitterVersion_ = Move(version.Value());
        const CurveRigOwners owners(bench_, system_.Handle(), emitterVersion_.Handle());
        if (auto made =
                PlumeMakePortObjects(registry, access, data_, owners, system_.Handle(), objects_);
            !made) {
            fprintf(stderr, "curve rig port objects failed: error %u\n",
                    static_cast<uint32>(made.Error()));
            return false;
        }

        if (!objects_.issues.IsEmpty()) {
            fprintf(stderr, "curve rig port objects have %u issues\n",
                    static_cast<uint32>(objects_.issues.Size()));
            return false;
        }

        for (usize index = 0; index < data_.portSources.Size(); ++index) {
            const PlumeCompiledPortSourceData& source = data_.portSources[index];
            if (source.kind != PlumePortSourceKind::Object) {
                fprintf(stderr, "curve rig source %u is not an object source\n",
                        static_cast<uint32>(index));
                return false;
            }

            auto runtime = PlumeMakePortRuntime(registry, access, objects_.objects[index].Handle(),
                                                source.type);
            if (!runtime) {
                fprintf(stderr, "curve rig port runtime %u failed\n", static_cast<uint32>(index));
                return false;
            }

            const PlumePortRuntime* pointer = runtime.Value().Get();
            if (!runtimes_.TryPushBack(Move(runtime.Value())).IsOk() ||
                !table_.TryPushBack(pointer).IsOk()) {
                fprintf(stderr, "curve rig port runtime table failed\n");
                return false;
            }
        }

        settings_.compiled = &data_;
        settings_.randomSeed = CurveRigSystemSeed;
        settings_.emitters = Span<const PlumeEmitterSimSettings>(emitters_);
        settings_.ports = Span<const PlumePortRuntime* const>(table_.Data(), table_.Size());
        auto batch = host_.AddSystem(settings_);
        if (!batch) {
            fprintf(stderr, "curve rig system batch failed\n");
            return false;
        }

        auto instance = batch.Value()->AddInstance(PlumeInstanceSimSettings{});
        if (!instance) {
            fprintf(stderr, "curve rig instance failed\n");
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
    PlumeSystemSimSettings settings_;
    PlumeSimulationHost host_;
    PlumeSystemInstance* instance_ = nullptr;
};

// 모듈 script 판의 노드 node 기본값 원소 객체를 T로 읽어 fn(port)를 부른다(원소가 없거나 class가
// 다르면 거짓).
template <class T, class Fn>
inline bool CurveRigWithDefault(ModuleBench& bench, AssetId script, Guid node, Fn&& fn) noexcept {
    const PlumeScriptVersion& version = bench.VersionOf(script);
    ObjectHandle handle;
    for (usize index = 0; index < version.portDefaults.Size(); ++index) {
        if (version.portDefaults[index].node == node) {
            handle = version.portDefaults[index].port.Handle();
            break;
        }
    }

    if (handle.IsNull()) {
        return false;
    }

    ObjectRegistry& registry = bench.env.objects;
    auto borrowed = registry.Resolve<T>(registry.OwnerAccess(), handle);
    if (!borrowed) {
        return false;
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return false;
    }

    fn(static_cast<const CurvePortBase&>(*pointer.Value()));
    return true;
}

// LUT 두 개가 칸·값 모두 비트로 같은가.
inline bool CurveRigLutSame(const PlumeCurveLut& a, const PlumeCurveLut& b) noexcept {
    if (plume_compiler_test::FloatBits(a.minTime) != plume_compiler_test::FloatBits(b.minTime) ||
        plume_compiler_test::FloatBits(a.maxTime) != plume_compiler_test::FloatBits(b.maxTime) ||
        plume_compiler_test::FloatBits(a.invTimeRange) !=
            plume_compiler_test::FloatBits(b.invTimeRange) ||
        plume_compiler_test::FloatBits(a.samplesMinusOne) !=
            plume_compiler_test::FloatBits(b.samplesMinusOne) ||
        a.sourceHash != b.sourceHash || a.values.Size() != b.values.Size()) {
        return false;
    }

    for (usize index = 0; index < a.values.Size(); ++index) {
        if (plume_compiler_test::FloatBits(a.values[index]) !=
            plume_compiler_test::FloatBits(b.values[index])) {
            return false;
        }
    }

    return true;
}

// 원본 기본값 객체를 다시 구운 참조 LUT다(PUD273 — UE 5.8 식).
inline PlumeCurveLut CurveRigReferenceLut(const CurvePortBase& port) noexcept {
    const TangentCurve* curves[PlumeCurveMaxComponents] = {};
    const uint32 count = port.Curves(curves);
    auto lut =
        PlumeBakeCurveLut(Span<const TangentCurve* const>(curves, count), port.LutSettings());
    plume_compiler_test::Need(static_cast<bool>(lut), "curve rig reference LUT failed");
    return Move(lut.Value());
}

// 커브 모듈 한 경우의 공통 검사다: 컴파일이 깨끗하고 포트 근원 하나(class 이름 portClass — 객체
// T)이며 그 origin이 모듈 script 판(Script 주인)의 노드이고, 틀이 서고, 사본이 LUT 길(useLut)이며
// 그 LUT가 그 노드의 모듈 기본값을 다시 구운 참조와 비트로 같다. 참조 LUT를 reference에
// 둔다(돌리기는 부르는 쪽 — Run·Tick).
template <class T>
inline bool CurveRigPrepare(ModuleBench& bench, const BenchCompile& compiled, CurveRig& rig,
                            AssetId script, StringView portClass,
                            PlumeCurveLut& reference) noexcept {
    if (!compiled.succeeded || !compiled.messages.IsEmpty()) {
        compiled.PrintMessages();
        return false;
    }

    const PlumeCompiledSystemData& data = compiled.data;
    if (data.portSources.Size() != 1 ||
        PlumeTypeRegistry::Name(data.portSources[0].type) != portClass || !rig.ready) {
        return false;
    }

    const PlumeCompiledPortSourceData& source = data.portSources[0];
    const PlumeCompiledScriptData* origin = PlumeCompiledScriptAt(data, source.script);
    if (origin == nullptr || source.element < 0 ||
        static_cast<usize>(source.element) >= origin->ports.Size()) {
        return false;
    }

    const PlumeCompiledPortData& port = origin->ports[static_cast<usize>(source.element)];
    if (port.owner != PlumePortOwnerKind::Script || port.script != script) {
        fprintf(stderr, "curve rig port source is not a module default\n");
        return false;
    }

    bool defaultRead = false;
    if (!CurveRigWithDefault<T>(bench, script, port.node, [&](const CurvePortBase& value) noexcept {
            reference = CurveRigReferenceLut(value);
            defaultRead = true;
        })) {
        return false;
    }

    bool copied = false;
    const bool read = rig.WithCopy<T>(0, [&](const CurvePortBase& copy) noexcept {
        copied = copy.useLut && CurveRigLutSame(copy.lut, reference);
    });
    return defaultRead && read && copied;
}

// 입자 행 particle의 name(width 성분)이 expected와 비트로 같은가(다르면 stderr).
inline bool CurveRigSame(const CurveRig& rig, StringView name, int32 particle,
                         const float* expected, usize width) noexcept {
    bool same = true;
    for (usize component = 0; component < width; ++component) {
        const float actual = rig.Float(name, particle, static_cast<uint32>(component));
        if (plume_compiler_test::FloatBits(actual) !=
            plume_compiler_test::FloatBits(expected[component])) {
            fprintf(stderr, "%.*s row %d component %u: %.9g, expected %.9g\n",
                    static_cast<int>(name.ByteCount()), name.Data(), particle,
                    static_cast<uint32>(component), actual, expected[component]);
            same = false;
        }
    }

    return same;
}

} // namespace rocks::plume_cook_test

#endif
