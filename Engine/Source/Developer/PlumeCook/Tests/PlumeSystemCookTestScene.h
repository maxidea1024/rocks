#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <PlumeTestFixtures/PlumeScriptCallTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemBindTestEnv.h>
#include <PlumeTestFixtures/PlumeSystemTestEnv.h>

#include <AssetCooker/CookProcessor.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/PackageLoad.h>
#include <AssetRuntime/PackageWriter.h>
#include <Core/Memory/UniquePtr.h>
#include <NodeGraph/NodeGraphModule.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <Plume/PlumeEmitter.generated.h>
#include <Plume/PlumeEmitter.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeEmitterVersion.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeScript.generated.h>
#include <Plume/PlumeScript.h>
#include <Plume/PlumeScriptVersion.generated.h>
#include <Plume/PlumeScriptVersion.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystem.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeCook/PlumeSystemCook.h>
#include <PlumeSchema/PlumeCallNodeProperties.h>
#include <TestSupport/Test.h>

// PU5h3b2 시스템 쿠킹 시험 장면이다(Docs/Design/Plume/08-Simulation/
// 08.22-Pu5hWorldAndComponent.ko.md 8.22.12절 PU5h3b2). 패키지 정책 Registry 둘(에디터·쿠킹 로드)이
// 컴파일 틀(ScriptEnv)의 타입 표와 이름 pool을 함께 쓴다 — 처리기는 에셋 Registry의 이름 pool로
// 노드 등록표를 만들므로 그래프 Name이 같은 pool이어야 한다. 에셋: 시스템 패키지(시스템·이미터·버전
// — 이미터는 고르면 따로 패키지), 모듈 스크립트 패키지(Module.Accel → Particles.Age 모듈).
namespace rocks::plume_system_cook_test {

using namespace rocks::plume_compiler_test;

inline constexpr ContextId SystemCookEditorContext{0x504c534b45444954ull, 1};
inline constexpr ContextId SystemCookCookedContext{0x504c534b45444954ull, 2};
inline constexpr uint64 SystemCookIdHigh = 0x504c534b434f4f4bull;
inline constexpr uint64 SystemCookVersionHigh = 0x504c534b56455253ull;
// 에셋 id 아래 값이다.
inline constexpr uint64 SystemCookSystemLow = 1;
inline constexpr uint64 SystemCookEmitterLow = 2;
inline constexpr uint64 SystemCookScriptLow = 3;
// 버전 id 아래 값이다.
inline constexpr uint64 SystemCookEmitterVersionLow = 1;
inline constexpr uint64 SystemCookScriptVersionLow = 2;
inline constexpr uint64 SystemCookInlineVersionLow = 3;
inline constexpr uint64 SystemCookMissingVersionLow = 99;
inline constexpr StringView SystemCookProfile = "Windows";
inline constexpr uint32 SystemCookCookerVersion = 1;

inline AssetId SystemCookId(uint64 low) noexcept {
    return AssetId{Guid{SystemCookIdHigh, low}};
}

inline Guid SystemCookVersion(uint64 low) noexcept {
    return Guid{SystemCookVersionHigh, low};
}

// 장면 모양이다.
struct SystemCookShape {
    // 시스템 생성이 System.ExecutionState를 쓰는가(거짓이면 컴파일 Warning SystemStateNotWritten).
    bool writeSystemState = true;
    // 이미터 입자 생성이 모듈 스크립트를 부르는가와 그 호출의 버전 Guid(빈 Guid면 노출 버전).
    bool callScript = true;
    Guid callVersion{};
    // 이미터를 따로 패키지(대표 에셋)로 두는가와 slot이 고른 이미터 버전(빈 Guid면 노출 버전).
    bool separateEmitter = false;
    Guid slotVersion{};
    // hook 시험의 이어지지 않은 호출 노드다(시스템 그래프·스크립트 버전 그래프·이미터 버전 인라인
    // 스크립트 그래프).
    Span<const AssetId> systemCalls{};
    Span<const AssetId> scriptCalls{};
    Span<const AssetId> inlineCalls{};
    // 시스템 패키지 id 아래 값이다(로드 시험이 한 매니페스트에 시스템 둘을 둔다).
    uint64 systemLow = SystemCookSystemLow;
    // slot의 이미터 참조를 비워 두는가다(이미터 없음 진단).
    bool emptySlot = false;
    // 이미터 생성이 static int Emitter.MeshLod에 meshLod를 쓰는가다(PU7d1 LOD 값 시험 — 시스템
    // 기록은 <이미터 이름>.MeshLod).
    bool writeMeshLod = false;
    int32 meshLod = 0;
    // 객체 User 선언 둘(User.Thing object·User.Mesh staticMesh — 기본 객체 없음)을 두는가다(PU7d3b
    // 컴포넌트 객체 override 로드 시험).
    bool objectUsers = false;
};

inline constexpr StringView SystemCookObjectThingName = "User.Thing";
inline constexpr StringView SystemCookObjectMeshName = "User.Mesh";

inline constexpr StringView SystemCookMeshLodName = "Emitter.MeshLod";

// 처리기 출력이다.
struct SystemCookOut {
    explicit SystemCookOut(Allocator& allocator) noexcept : sink(allocator), warnings(allocator) {
    }

    MemoryPackageSink sink;
    AssetDiagnostic failure;
    Array<CookDiagnostic> warnings;
};

// 이미 연 패키지를 돌려주는 의존 열기다(그 밖 id는 NotFound).
class SystemCookOpener final : public CookDependencyOpener {
public:
    static constexpr uint32 MaxEntries = 4;

    void Add(AssetId asset, ObjectHandle package) noexcept {
        Need(count_ < MaxEntries, "opener is full");
        assets_[count_] = asset;
        packages_[count_++] = package;
    }

    Result<ObjectHandle> Open(AssetId id, AssetDiagnostic* failure) noexcept override {
        (void)failure;
        ++opened;
        for (uint32 index = 0; index < count_; ++index) {
            if (assets_[index] == id) {
                return Result<ObjectHandle>::Success(packages_[index]);
            }
        }

        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    uint32 opened = 0;

private:
    AssetId assets_[MaxEntries] = {};
    ObjectHandle packages_[MaxEntries] = {};
    uint32 count_ = 0;
};

// 호출 노드다(모듈 꼴 — Source 맵 입력·Dest 맵 출력, version은 scriptVersion).
inline Guid SystemCookCall(ScriptDoc& doc, AssetId script, Guid version) noexcept {
    PlumeCallNodeProperties properties(doc.env.allocator);
    properties.name = doc.env.Intern("Accel");
    properties.script = script;
    properties.scriptVersion = version;
    doc.env.Pins(properties.inputs, {{"Source", "parameterMap"}});
    doc.env.Pins(properties.outputs, {{"Dest", "parameterMap"}});
    return doc.Add(PlumeNodeKind::Call, properties);
}

// 이어지지 않은 호출 노드들이다(hook 시험).
inline void SystemCookLooseCalls(ScriptDoc& doc, Span<const AssetId> calls) noexcept {
    for (const AssetId call : calls) {
        (void)SystemCookCall(doc, call, Guid{});
    }
}

struct SystemCookScene {
    SystemCookScene() noexcept
        : bulk(env.allocator), profile(env.allocator), entry(env.allocator),
          processor(env.allocator) {
        ready = RegisterAssetRuntimeTypes(env.modules).IsOk() &&
                nodegraph::RegisterNodeGraphTypes(env.modules).IsOk() &&
                RegisterPlumeTypes(env.modules).IsOk() &&
                profile.id.TryAssign(SystemCookProfile).IsOk();
        RegistryOptions options;
        options.names = &env.names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto made = UniquePtr<ObjectRegistry>::TryMake(env.allocator, env.allocator, env.types,
                                                       SystemCookEditorContext, options);
        auto other = UniquePtr<ObjectRegistry>::TryMake(env.allocator, env.allocator, env.types,
                                                        SystemCookCookedContext, options);
        if (made && other) {
            editor = Move(made.Value());
            cooked = Move(other.Value());
        }

        ready = ready && editor.Get() != nullptr && cooked.Get() != nullptr;
    }

    ~SystemCookScene() noexcept {
        systemPackage.Reset();
        emitterPackage.Reset();
        scriptPackage.Reset();
        loadedPackage.Reset();
        if (editor.Get() != nullptr) {
            CHECK(static_cast<bool>(editor->Shutdown(editor->OwnerAccess())));
        }

        if (cooked.Get() != nullptr) {
            CHECK(static_cast<bool>(cooked->Shutdown(cooked->OwnerAccess())));
        }

        editor.Reset();
        cooked.Reset();
    }

    ObjectRegistry& Objects() noexcept {
        return *editor;
    }

    ObjectAccessContext Access() const noexcept {
        return editor->OwnerAccess();
    }

    // id 패키지와 그 대표 에셋(type)을 만든다.
    ObjectHandle NewRepresentative(AssetId id, TypeId type, RootRef<Package>& root) noexcept {
        ConstructionContext transaction(Objects(), Access());
        auto made = NewPackage(transaction, id, PackageKind::Editor);
        Need(static_cast<bool>(made), "package was not made");
        auto created = NewRepresentativeAsset(transaction, made.Value(), type);
        ObjectHandle handles[1] = {made.Value()};
        RootRef<Object> roots[1];
        Need(created &&
                 transaction.Commit(Span<ObjectHandle>(handles), Span<RootRef<Object>>(roots)),
             "representative asset was not made");
        auto pinned = Objects().TryPin<Package>(Access(), made.Value());
        Need(static_cast<bool>(pinned), "package was not pinned");
        root = Move(pinned.Value());
        return created.Value();
    }

    template <class T>
    ObjectHandle NewInner(ObjectHandle outer, StringView name) noexcept {
        auto made = Objects().NewObject<T>(Access(), TypeIdOf<T>(), outer, name);
        Need(static_cast<bool>(made), "inner object was not made");
        return made.Value().Handle();
    }

    template <class T>
    T& At(ObjectHandle handle) noexcept {
        auto borrow = Objects().Resolve<T>(Access(), handle);
        Need(static_cast<bool>(borrow), "object was not resolved");
        auto pointer = borrow.Value().Get();
        Need(static_cast<bool>(pointer), "object was not read");
        return *pointer.Value();
    }

    // owner Borrow를 쥔 채 run(owner 값)을 부른다(Registry 컨테이너 변경은 owner Borrow가
    // 필요하다).
    template <class Owner, class Run>
    void WithOwner(ObjectHandle owner, Run&& run) noexcept {
        auto borrow = Objects().Resolve<Owner>(Access(), owner);
        Need(static_cast<bool>(borrow), "owner was not resolved");
        auto pointer = borrow.Value().Get();
        Need(static_cast<bool>(pointer), "owner was not read");
        Need(run(*pointer.Value()), "owner change failed");
    }

    template <class Owner, class Field>
    void AddRef(ObjectHandle owner, Field Owner::* field, ObjectHandle target) noexcept {
        WithOwner<Owner>(owner, [&](Owner& value) noexcept {
            return Objects().AddReference(Access(), owner, value.*field, target).IsOk();
        });
    }

    // 스크립트 버전 하나(version, 그래프 doc)를 script에 더한다.
    ObjectHandle AddScriptVersion(ObjectHandle script, StringView name, Guid version,
                                  ScriptDoc& doc) noexcept {
        const ObjectHandle made = NewInner<PlumeScriptVersion>(script, name);
        AddRef(script, &PlumeScript::versions, made);
        doc.Canonicalize();
        PlumeScriptVersion& value = At<PlumeScriptVersion>(made);
        value.version.id = version;
        value.graph = Move(doc.document);
        return made;
    }

    // 모양대로 에셋을 만든다.
    void Build(const SystemCookShape& shape = {}) noexcept {
        // 모듈 스크립트 패키지다.
        script = NewRepresentative(SystemCookId(SystemCookScriptLow), TypeIdOf<PlumeScript>(),
                                   scriptPackage);
        ScriptDoc accel(env);
        SystemAccelModule(accel, "float", "Particles.Age");
        SystemCookLooseCalls(accel, shape.scriptCalls);
        scriptVersion =
            AddScriptVersion(script, "V1", SystemCookVersion(SystemCookScriptVersionLow), accel);
        At<PlumeScript>(script).exposedVersion = SystemCookVersion(SystemCookScriptVersionLow);

        // 시스템 패키지(와 고르면 이미터 패키지)다.
        systemId = SystemCookId(shape.systemLow);
        system = NewRepresentative(systemId, TypeIdOf<PlumeSystem>(), systemPackage);
        emitter = shape.separateEmitter
                      ? NewRepresentative(SystemCookId(SystemCookEmitterLow),
                                          TypeIdOf<PlumeEmitter>(), emitterPackage)
                      : NewInner<PlumeEmitter>(system, "A");
        emitterVersion = NewInner<PlumeEmitterVersion>(emitter, "V1");
        AddRef(emitter, &PlumeEmitter::versions, emitterVersion);
        At<PlumeEmitter>(emitter).exposedVersion = SystemCookVersion(SystemCookEmitterVersionLow);
        At<PlumeEmitterVersion>(emitterVersion).version.id =
            SystemCookVersion(SystemCookEmitterVersionLow);

        SystemEmitterDoc emitterDoc(env);
        if (shape.writeMeshLod) {
            Guid front;
            StringView frontPin;
            emitterDoc.Front(emitterDoc.emitterSpawn, front, frontPin);
            const Guid set = emitterDoc.doc.MapSet({{SystemCookMeshLodName, "int", true}});
            emitterDoc.doc.SetValue(set, SystemCookMeshLodName, IntBytes({shape.meshLod}));
            emitterDoc.doc.Connect(front, frontPin, set, "Source");
            emitterDoc.doc.Connect(set, "Dest", emitterDoc.emitterSpawn, "Source");
        } else {
            emitterDoc.Pass(emitterDoc.emitterSpawn);
        }
        emitterDoc.Pass(emitterDoc.emitterUpdate);
        if (shape.callScript) {
            const Guid call = SystemCookCall(emitterDoc.doc, SystemCookId(SystemCookScriptLow),
                                             shape.callVersion);
            emitterDoc.doc.Connect(emitterDoc.map, "Output", call, "Source");
            emitterDoc.doc.Connect(call, "Dest", emitterDoc.particleSpawn, "Source");
        } else {
            emitterDoc.Pass(emitterDoc.particleSpawn);
        }

        emitterDoc.Pass(emitterDoc.particleUpdate);
        emitterDoc.doc.Canonicalize();
        At<PlumeEmitterVersion>(emitterVersion).graph = Move(emitterDoc.doc.document);

        if (!shape.inlineCalls.IsEmpty()) {
            const ObjectHandle inlineScript = NewInner<PlumeScript>(emitterVersion, "Inline");
            AddRef(emitterVersion, &PlumeEmitterVersion::inlineScripts, inlineScript);
            ScriptDoc inlineDoc(env);
            SystemCookLooseCalls(inlineDoc, shape.inlineCalls);
            (void)AddScriptVersion(inlineScript, "V1",
                                   SystemCookVersion(SystemCookInlineVersionLow), inlineDoc);
        }

        SystemDoc systemDoc(env, shape.writeSystemState);
        SystemCookLooseCalls(systemDoc.doc, shape.systemCalls);
        systemDoc.doc.Canonicalize();
        At<PlumeSystem>(system).graph = Move(systemDoc.doc.document);
        WithOwner<PlumeSystem>(system, [&](PlumeSystem& value) noexcept {
            auto added = Objects().AddElement(Access(), system, value.emitters);
            if (!added) {
                return false;
            }

            PlumeEmitterSlot& slot = value.emitters[added.Value()];
            slot.id = StageEmitterId(0);
            slot.name = env.Intern(SystemEmitterA);
            slot.emitterVersion = shape.slotVersion;
            if (shape.emptySlot) {
                return true;
            }

            return Objects()
                .SetElementReference(Access(), system, value.emitters, added.Value(), slot.emitter,
                                     emitter)
                .IsOk();
        });
        if (shape.objectUsers) {
            AddObjectUser(SystemCookObjectThingName, PlumeTypes::Object);
            AddObjectUser(SystemCookObjectMeshName, PlumeTypes::StaticMesh);
        }
    }

    // 객체 User 선언 하나(값 byte 없음)와 빈 객체 원소를 시스템에 더한다.
    void AddObjectUser(StringView name, PlumeTypeId type) noexcept {
        WithOwner<PlumeSystem>(system, [&](PlumeSystem& value) noexcept {
            auto added = value.userParameters.TryEmplaceBack(value.userParameters.GetAllocator());
            if (!added) {
                return false;
            }

            added.Value()->name = env.Intern(name);
            added.Value()->type = env.Intern(PlumeTypeRegistry::Name(type));
            return Objects()
                .AddReference(Access(), system, value.userParameterObjects, ObjectHandle{})
                .IsOk();
        });
    }

    // 시스템 패키지를 쿠킹한다(package가 null이 아니면 그 패키지와 id).
    Result<void> Cook(SystemCookOut& out, CookDependencyOpener* opener,
                      NuggetCache* nuggets = nullptr, bool verify = false,
                      ObjectHandle package = ObjectHandle{}, AssetId id = AssetId{}) noexcept {
        CookContext context = Context(out, opener, package, id);
        context.nuggets = nuggets;
        context.verifyNuggets = verify;
        return processor.Cook(context);
    }

    // 시스템 패키지를 다른 처리기로 쿠킹한다(로드 시험의 손상 compiled — 기본 처리기).
    Result<void> CookWith(const CookProcessor& other, SystemCookOut& out) noexcept {
        CookContext context = Context(out, nullptr, ObjectHandle{}, AssetId{});
        return other.Cook(context);
    }

    CookContext Context(SystemCookOut& out, CookDependencyOpener* opener, ObjectHandle package,
                        AssetId id) noexcept {
        entry.id = id.IsNull() ? systemId : id;
        CookContext context;
        context.dependencies = opener;
        context.allocator = &env.allocator;
        context.registry = editor.Get();
        context.access = Access();
        context.package = package.IsNull() ? systemPackage.Handle() : package;
        context.entry = &entry;
        context.profile = &profile;
        context.profileSettings = profileSettings;
        context.cookerVersion = cookerVersion;
        context.bulkSource = &bulk;
        context.sink = &out.sink;
        context.failure = &out.failure;
        context.warnings = &out.warnings;
        return context;
    }

    // 쿠킹 패키지를 쿠킹 Registry로 올려 대표 시스템을 찾는다(패키지는 loadedPackage가 쥔다).
    ObjectHandle Load(Span<const uint8> bytes) noexcept {
        Array<uint8> copy(env.allocator);
        Need(copy.TryAppend(bytes).IsOk(), "copy failed");
        PackageLoadOptions options;
        options.read.expectedKind = PackageKind::Cooked;
        auto made = UniquePtr<PackageLoadState>::TryMake(env.allocator, env.allocator, *cooked,
                                                         env.types, cooked->OwnerAccess(), options);
        Need(made && made.Value()->Prepare(Move(copy), nullptr), "cooked package did not prepare");
        ConstructionContext transaction(*cooked, cooked->OwnerAccess());
        PackageLoadState* pointers[1] = {made.Value().Get()};
        ObjectHandle handles[1] = {};
        RootRef<Object> roots[1];
        Need(InstantiatePackages(transaction, Span<PackageLoadState* const>(pointers, 1), nullptr,
                                 Span<ObjectHandle>(handles), nullptr) &&
                 transaction.Commit(Span<ObjectHandle>(handles), Span<RootRef<Object>>(roots)),
             "cooked package was not instantiated");
        auto pinned = cooked->TryPin<Package>(cooked->OwnerAccess(), handles[0]);
        Need(static_cast<bool>(pinned), "cooked package was not pinned");
        loadedPackage = Move(pinned.Value());
        auto child = cooked->FindChild(cooked->OwnerAccess(), handles[0], "");
        Need(static_cast<bool>(child), "cooked system is missing");
        return child.Value();
    }

    // 로드한 쿠킹 시스템의 compiled bulk byte다.
    Array<uint8> LoadedCompiled(ObjectHandle loaded) noexcept {
        auto owner = cooked->Resolve<Package>(cooked->OwnerAccess(), loadedPackage.Handle());
        auto value = cooked->Resolve<PlumeSystem>(cooked->OwnerAccess(), loaded);
        Need(owner && owner.Value().Get() && value && value.Value().Get(),
             "cooked system was not read");
        auto bytes = owner.Value().Get().Value()->BulkBytes(value.Value().Get().Value()->compiled);
        Need(static_cast<bool>(bytes), "compiled bulk was not read");
        Array<uint8> out(env.allocator);
        Need(out.TryAppend(bytes.Value()).IsOk(), "copy failed");
        return out;
    }

    ScriptEnv env;
    bool ready = false;
    UniquePtr<ObjectRegistry> editor;
    UniquePtr<ObjectRegistry> cooked;
    RootRef<Package> systemPackage;
    RootRef<Package> emitterPackage;
    RootRef<Package> scriptPackage;
    RootRef<Package> loadedPackage;
    AssetId systemId = SystemCookId(SystemCookSystemLow);
    ObjectHandle system{};
    ObjectHandle emitter{};
    ObjectHandle emitterVersion{};
    ObjectHandle script{};
    ObjectHandle scriptVersion{};
    MemoryBulkSource bulk;
    TargetProfile profile;
    // 쿠킹 Summary 값이다(로드 시험은 매니페스트와 맞춘다).
    ContentHash profileSettings{};
    uint32 cookerVersion = SystemCookCookerVersion;
    AssetIndexEntry entry;
    PlumeSystemCookProcessor processor;
};

} // namespace rocks::plume_system_cook_test

#endif
