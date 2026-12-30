#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeCurveModuleRig.h"
#include "PlumeFunctionBench.h"
#include "PlumeModuleBench.h"

#include <AssetRuntime/Package.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Plume/MeshRendererInfoPort.generated.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEmitter.generated.h>
#include <Plume/PlumeEmitter.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeEmitterSlot.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeGraphPortDefault.generated.h>
#include <Plume/PlumeGraphPortDefault.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeInstanceSimSettings.h>
#include <Plume/PlumeMakePortRuntime.h>
#include <Plume/PlumeMeshRendererProperties.generated.h>
#include <Plume/PlumePortRuntime.h>
#include <Plume/PlumePortRuntimeSource.h>
#include <Plume/PlumePortSourceKind.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSimulationHostSettings.h>
#include <Plume/PlumeSpriteRendererProperties.generated.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystem.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/PlumeSystemSimSettings.h>
#include <Plume/SpriteRendererInfoPort.generated.h>
#include <PlumeCook/PlumeMakePortObjects.h>
#include <PlumeCook/PlumePortObjects.h>
#include <PlumeSchema/PlumePortDefaults.h>
#include <PlumeTestFixtures/PlumeScriptPortTestEnv.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// PU8f3 렌더러 정보 모듈 golden 실행 틀이다(Docs/Design/Plume/09-DataPorts/
// 09.14-Pu8f3RendererInfoPorts.ko.md 9.14.8·9.14.12절): Initialize Particle·SubUV Animation은
// 렌더러 정보를 모듈 매개변수(`Module.Mesh Renderer Info` 등 — Value 모드, 기본값 없음)로 읽으므로
// 함수 시험 이미터가 호출 앞에서 포트 Input → `<호출>.<입력>` override를 쓴다(InfoRigOverride —
// 스택 override와 같은 꼴, 9.8절). 컴파일한 뒤 이미터 그래프를 이 틀의 이미터 판(시스템 slot 0이
// 고른 판)으로 옮기고, 시험이 그 판에 렌더러와 Input 노드 기본값 원소를 둔다(Port — 기본값이 없으면
// 빈 참조 새 객체다). Start가 PlumeMakePortObjects(렌더러가 시스템 안이어야 한다 — rendererIssues가
// 비어야 함)·PlumeMakePortRuntime으로 실행 객체 테이블을 만들어 호스트에서 돈다.
namespace rocks::plume_cook_test {

// 주인 객체 패키지 id와 이미터 판 id다(시험 Registry 안에서만 쓴다).
inline constexpr AssetId InfoRigSystemId{Guid{0x504c494e464f5359ull, 0x3833}};
inline constexpr Guid InfoRigVersionId{0x504c494e464f5652ull, 0x3833};
inline constexpr StringView InfoRigEmitterName = "Emitter";
inline constexpr StringView InfoRigVersionName = "V1";
inline constexpr uint64 InfoRigHostSeed = 0x504C554D45383363ull;
inline constexpr int32 InfoRigSystemSeed = 84;
inline constexpr StringView InfoRigUniqueIdName = "Particles.UniqueID";
inline constexpr StringView InfoRigLabel = "Info rig port";

// chain 끝(호출 앞)에 포트 Input input(타입 type) → MapSet{alias}을 잇는다(alias는
// `<호출 이름>.<모듈 입력>`). 포트 Input 노드를 돌려준다(기본값 원소의 node).
inline Guid InfoRigOverride(BenchFunctionEmitter& function, BenchChain& chain, StringView input,
                            StringView alias, StringView type) noexcept {
    plume_compiler_test::ScriptDoc& doc = function.emitter.doc;
    const Guid port = plume_compiler_test::PortInput(doc, input, type);
    const Guid set = doc.MapSet({{alias, type}});
    doc.Connect(port, "Output", set, alias);
    chain.Then(set);
    return port;
}

// 실행 틀이다. 멤버는 거꾸로 사라진다(호스트 → 실행 객체 → 사본·주인 — 실행 객체는 사본과 무관하게
// 산다).
class InfoRig {
public:
    // compiled의 결과(function이 만든 이미터)로 주인 객체를 만든다. function의 이미터 그래프 문서를
    // 판으로 옮긴다(컴파일 뒤에는 쓰지 않는다). determinism·emitterSeed는 이미터 실행
    // 설정이다(컴파일 요청과 같은 결정성, Emitter.RandomSeed = emitterSeed — 인스턴스 seed offset
    // 0).
    InfoRig(ModuleBench& bench, const BenchFunctionCompile& compiled,
            BenchFunctionEmitter& function, bool determinism, int32 emitterSeed) noexcept
        : bench_(bench), data_(compiled.compiled.data), objects_(bench.env.allocator),
          runtimes_(bench.env.allocator), table_(bench.env.allocator), host_(HostSettings()) {
        emitters_[0].determinism = determinism;
        emitters_[0].randomSeed = emitterSeed;
        ready = compiled.Clean() && MakeOwners(function);
    }

    InfoRig(const InfoRig&) = delete;
    InfoRig& operator=(const InfoRig&) = delete;

    ~InfoRig() noexcept {
        // 사본 RootRef를 놓고 패키지를 지운다(부분 트리 — 시스템·이미터·판·렌더러·기본값
        // 객체·사본). 같은 bench에서 틀을 여러 번 만들면 고정 id 패키지가 쌓이지 않게 한다.
        ObjectRegistry& registry = bench_.env.objects;
        for (RootRef<PlumeDataPort>& copy : objects_.objects) {
            copy.Reset();
        }

        version_.Reset();
        emitter_.Reset();
        system_.Reset();
        if (package_.IsValid()) {
            const ObjectHandle handle = package_.Handle();
            package_.Reset();
            CHECK(static_cast<bool>(registry.Discard(registry.OwnerAccess(), handle)));
        }
    }

    // 판에 T 렌더러 name을 만들어 renderers에 더하고 owner Borrow를 쥔 채 edit(handle, 값)을
    // 부른다(원소 더하기 — 실패면 null).
    template <class T, class Edit>
    ObjectHandle AddRenderer(StringView name, Edit&& edit) noexcept {
        ObjectRegistry& registry = bench_.env.objects;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto made = registry.NewObject<T>(access, TypeIdOf<T>(), version_.Handle(), name);
        if (!made) {
            fprintf(stderr, "info rig renderer failed\n");
            return ObjectHandle{};
        }

        const ObjectHandle renderer = made.Value().Handle();
        const bool listed =
            With<PlumeEmitterVersion>(version_.Handle(), [&](PlumeEmitterVersion& value) noexcept {
                return registry.AddReference(access, version_.Handle(), value.renderers, renderer)
                    .IsOk();
            });
        const bool edited =
            With<T>(renderer, [&](T& value) noexcept { return edit(renderer, value); });
        if (!listed || !edited) {
            fprintf(stderr, "info rig renderer edit failed\n");
            return ObjectHandle{};
        }

        return renderer;
    }

    // 판 그래프 노드 node의 P 기본값 객체(Field 참조 칸이 renderer)를 만들어 portDefaults에 더한다.
    template <class P, class Field>
    bool PortDefault(Guid node, Field P::* field, ObjectHandle renderer) noexcept {
        ObjectRegistry& registry = bench_.env.objects;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto made = PlumeNewPortDefault(registry, access, version_.Handle(), node, TypeIdOf<P>());
        if (!made) {
            fprintf(stderr, "info rig port default failed: error %u\n",
                    static_cast<uint32>(made.Error()));
            return false;
        }

        const ObjectHandle port = made.Value().Handle();
        const bool listed =
            With<PlumeEmitterVersion>(version_.Handle(), [&](PlumeEmitterVersion& value) noexcept {
                auto added = registry.AddElement(access, version_.Handle(), value.portDefaults);
                if (!added) {
                    return false;
                }

                PlumeGraphPortDefault& entry = value.portDefaults[added.Value()];
                entry.node = node;
                return registry
                    .SetElementReference(access, version_.Handle(), value.portDefaults,
                                         added.Value(), entry.port, port)
                    .IsOk();
            });
        const bool pointed = With<P>(port, [&](P& value) noexcept {
            return registry.SetReference(access, port, value.*field, renderer).IsOk();
        });
        if (!listed || !pointed) {
            fprintf(stderr, "info rig port default edit failed\n");
            return false;
        }

        return true;
    }

    // 사본·실행 객체·묶음·인스턴스를 만들고 frames 프레임(BenchDeltaTime)을 돈다.
    bool Start(usize frames) noexcept {
        if (!ready || !MakeRuntimes()) {
            return false;
        }

        for (usize frame = 0; frame < frames; ++frame) {
            if (!host_.Tick(BenchDeltaTime)) {
                fprintf(stderr, "info rig frame failed\n");
                return false;
            }
        }

        return true;
    }

    // 프레임 0에 생긴 입자 가운데 행 row(UniqueID = row)의 버퍼 행이다(없으면 −1).
    int32 FirstBatchRow(usize row) const noexcept {
        const ParticleBuffer* buffer = Emitter().Particles().CurrentData();
        if (buffer == nullptr) {
            return -1;
        }

        const PlumeDataSetVariable id = Variable(InfoRigUniqueIdName);
        for (int32 particle = 0; particle < Emitter().NumParticles(); ++particle) {
            if (buffer->Int32Component(id.int32Start)[particle] == static_cast<int32>(row)) {
                return particle;
            }
        }

        return -1;
    }

    float Float(StringView name, int32 particle, uint32 component) const noexcept {
        const PlumeDataSetVariable variable = Variable(name);
        return Buffer().FloatComponent(variable.floatStart + component)[particle];
    }

    int32 Int(StringView name, int32 particle) const noexcept {
        const PlumeDataSetVariable variable = Variable(name);
        return Buffer().Int32Component(variable.int32Start)[particle];
    }

    const PlumeEmitterInstance& Emitter() const noexcept {
        return instance_->Emitter(0);
    }

    // 판 handle이다(렌더러·기본값의 outer).
    ObjectHandle Version() const noexcept {
        return version_.Handle();
    }

    bool ready = false;

private:
    static PlumeSimulationHostSettings HostSettings() noexcept {
        PlumeSimulationHostSettings settings;
        settings.seed = InfoRigHostSeed;
        settings.limitDeltaTime = false; // BenchDeltaTime을 그대로 쓴다(clamp 없음)
        return settings;
    }

    // owner Borrow를 쥔 채 fn(값)을 부른다(Registry 참조·원소 변경 규칙).
    template <class T, class Fn>
    bool With(ObjectHandle owner, Fn&& fn) noexcept {
        ObjectRegistry& registry = bench_.env.objects;
        auto borrowed = registry.Resolve<T>(registry.OwnerAccess(), owner);
        if (!borrowed) {
            return false;
        }

        auto pointer = borrowed.Value().Get();
        return pointer && fn(*pointer.Value());
    }

    const ParticleBuffer& Buffer() const noexcept {
        const ParticleBuffer* buffer = Emitter().Particles().CurrentData();
        plume_compiler_test::Need(buffer != nullptr, "info rig emitter has no particle buffer");
        return *buffer;
    }

    PlumeDataSetVariable Variable(StringView name) const noexcept {
        const PlumeCompiledEmitterData& emitter = data_.emitters[0];
        auto index = emitter.particleLayout.FindVariable(name);
        plume_compiler_test::Need(static_cast<bool>(index), "info rig attribute is missing");
        return emitter.particleLayout.Variable(index.Value());
    }

    // 패키지 → 시스템(slot 0: 이미터 Emitter, 판 InfoRigVersionId) → 이미터 → 판(그래프 =
    // function의 이미터 문서)이다.
    bool MakeOwners(BenchFunctionEmitter& function) noexcept {
        ObjectRegistry& registry = bench_.env.objects;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto package = NewPackage(registry, access, InfoRigSystemId, PackageKind::Editor);
        if (!package) {
            fprintf(stderr, "info rig package failed\n");
            return false;
        }

        package_ = Move(package.Value());
        auto system = registry.NewObject<PlumeSystem>(access, TypeIdOf<PlumeSystem>(),
                                                      package_.Handle(), StringView());
        if (!system) {
            fprintf(stderr, "info rig system failed\n");
            return false;
        }

        system_ = Move(system.Value());
        auto emitter = registry.NewObject<PlumeEmitter>(access, TypeIdOf<PlumeEmitter>(),
                                                        system_.Handle(), InfoRigEmitterName);
        if (!emitter) {
            fprintf(stderr, "info rig emitter failed\n");
            return false;
        }

        emitter_ = Move(emitter.Value());
        auto version = registry.NewObject<PlumeEmitterVersion>(
            access, TypeIdOf<PlumeEmitterVersion>(), emitter_.Handle(), InfoRigVersionName);
        if (!version) {
            fprintf(stderr, "info rig emitter version failed\n");
            return false;
        }

        version_ = Move(version.Value());
        const bool versioned =
            With<PlumeEmitterVersion>(version_.Handle(), [&](PlumeEmitterVersion& value) noexcept {
                value.version.id = InfoRigVersionId;
                value.graph = Move(function.emitter.doc.document);
                return true;
            });
        const bool listed =
            With<PlumeEmitter>(emitter_.Handle(), [&](PlumeEmitter& value) noexcept {
                value.exposedVersion = InfoRigVersionId;
                return registry
                    .AddReference(access, emitter_.Handle(), value.versions, version_.Handle())
                    .IsOk();
            });
        const bool slotted = With<PlumeSystem>(system_.Handle(), [&](PlumeSystem& value) noexcept {
            auto added = registry.AddElement(access, system_.Handle(), value.emitters);
            if (!added) {
                return false;
            }

            PlumeEmitterSlot& slot = value.emitters[added.Value()];
            slot.id = plume_compiler_test::StageEmitterId(0);
            slot.name = bench_.env.Intern(plume_compiler_test::SystemEmitterA);
            slot.emitterVersion = InfoRigVersionId;
            return registry
                .SetElementReference(access, system_.Handle(), value.emitters, added.Value(),
                                     slot.emitter, emitter_.Handle())
                .IsOk();
        });
        if (!versioned || !listed || !slotted) {
            fprintf(stderr, "info rig owners failed\n");
            return false;
        }

        return true;
    }

    bool MakeRuntimes() noexcept {
        ObjectRegistry& registry = bench_.env.objects;
        const ObjectAccessContext access = registry.OwnerAccess();
        const CurveRigOwners owners(bench_, system_.Handle(), version_.Handle());
        if (auto made =
                PlumeMakePortObjects(registry, access, data_, owners, system_.Handle(), objects_);
            !made) {
            fprintf(stderr, "info rig port objects failed: error %u\n",
                    static_cast<uint32>(made.Error()));
            return false;
        }

        if (!objects_.issues.IsEmpty() || !objects_.rendererIssues.IsEmpty()) {
            fprintf(stderr, "info rig port objects have %u issues and %u renderer issues\n",
                    static_cast<uint32>(objects_.issues.Size()),
                    static_cast<uint32>(objects_.rendererIssues.Size()));
            return false;
        }

        PlumePortRuntimeSource source;
        source.registry = &registry;
        source.access = &access;
        source.label = InfoRigLabel;
        for (usize index = 0; index < data_.portSources.Size(); ++index) {
            const PlumeCompiledPortSourceData& port = data_.portSources[index];
            if (port.kind != PlumePortSourceKind::Object) {
                fprintf(stderr, "info rig source %u is not an object source\n",
                        static_cast<uint32>(index));
                return false;
            }

            auto runtime =
                PlumeMakePortRuntime(source, objects_.objects[index].Handle(), port.type);
            if (!runtime) {
                fprintf(stderr, "info rig port runtime %u failed: error %u\n",
                        static_cast<uint32>(index), static_cast<uint32>(runtime.Error()));
                return false;
            }

            const PlumePortRuntime* pointer = runtime.Value().Get();
            if (!runtimes_.TryPushBack(Move(runtime.Value())).IsOk() ||
                !table_.TryPushBack(pointer).IsOk()) {
                fprintf(stderr, "info rig port runtime table failed\n");
                return false;
            }
        }

        settings_.compiled = &data_;
        settings_.randomSeed = InfoRigSystemSeed;
        settings_.emitters = Span<const PlumeEmitterSimSettings>(emitters_);
        settings_.ports = Span<const PlumePortRuntime* const>(table_.Data(), table_.Size());
        auto batch = host_.AddSystem(settings_);
        if (!batch) {
            fprintf(stderr, "info rig system batch failed\n");
            return false;
        }

        auto instance = batch.Value()->AddInstance(PlumeInstanceSimSettings{});
        if (!instance) {
            fprintf(stderr, "info rig instance failed\n");
            return false;
        }

        instance_ = instance.Value();
        return true;
    }

    ModuleBench& bench_;
    const PlumeCompiledSystemData& data_;
    RootRef<Package> package_;
    RootRef<PlumeSystem> system_;
    RootRef<PlumeEmitter> emitter_;
    RootRef<PlumeEmitterVersion> version_;
    PlumePortObjects objects_;
    Array<UniquePtr<PlumePortRuntime>> runtimes_;
    Array<const PlumePortRuntime*> table_;
    PlumeEmitterSimSettings emitters_[1];
    PlumeSystemSimSettings settings_;
    PlumeSimulationHost host_;
    PlumeSystemInstance* instance_ = nullptr;
};

} // namespace rocks::plume_cook_test

#endif
