#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/PackageLoad.h>
#include <AssetRuntime/PackageReader.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/SharedPtr.h>
#include <EnginePlume/PlumeRegistryMeshBoundsLookup.h>
#include <EnginePlume/PlumeSlotRenderers.h>
#include <EnginePlume/PlumeSystemRuntimeData.h>
#include <EnginePlume/PlumeSystemRuntimeInput.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Plume/MeshRendererInfoPort.generated.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeEmitterSlot.h>
#include <Plume/PlumeGraphPortDefault.generated.h>
#include <Plume/PlumeGraphPortDefault.h>
#include <Plume/PlumeInstanceSimSettings.h>
#include <Plume/PlumeMeshRendererProperties.generated.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSimulationHostSettings.h>
#include <Plume/PlumeSpriteRendererProperties.generated.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/SpriteRendererInfoPort.generated.h>
#include <PlumeCook/PlumeMakePortObjects.h>
#include <PlumeCook/PlumePortObjects.h>
#include <PlumeCook/PlumePortOwnerLookup.h>
#include <PlumeSchema/PlumePortDefaults.h>
#include <PlumeTestFixtures/PlumeCompilerTestLogs.h>

#include "PlumeSystemCookTestScene.h"

// PU8f3 렌더러 정보 포트 쿠킹 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.14-Pu8f3RendererInfoPorts.ko.md 9.14.6·9.14.12절): 이미터에 sprite·mesh 렌더러가 있는 시스템을
// 쿠킹하고(포트 기본값 객체가 그 렌더러를 가리킴), 쿠킹 패키지를 로드해 실행 설정(Registry 메시
// 경계 찾기 — 로드한 메시)으로 호스트에서 값을 읽는다. 쿠킹 뒤 참조는 쿠킹한 시스템 패키지의
// 렌더러다. 다른 slot·따로 패키지 slot 이미터의 렌더러는 되고, 시스템 밖 이미터 에셋·고르지 않은
// 판·꺼진 slot의 렌더러는 PlumePortRendererOutsideSystem이다. 사본 함수를 바로 부르면
// rendererIssues에 근원 번호를 남기고 성공한다.
//
// 포트 기본값은 이미터 그래프 Input 노드의 원소다(주인 = 이미터 판). 스택 override(모듈 입력 —
// 9.8절 `<호출>.<입력>`)도 같은 이미터 판 Input 노드의 원소라 쿠킹 사본 길이 같다. 모듈 안 읽기는
// Initialize Particle golden이 본다.
namespace rocks::plume_renderer_info_cook_test {

using namespace plume_compiler_test;
using namespace plume_system_cook_test;

namespace {

// 메시 패키지·시스템 밖 이미터 패키지 id 아래 값과 고르지 않은 판 id 아래 값이다.
constexpr uint64 InfoMeshLow = 0x31;
constexpr uint64 InfoOutsideLow = 0x32;
constexpr uint64 InfoOtherVersionLow = 0x33;
constexpr StringView InfoEmitterName = "A";
constexpr StringView InfoVersionName = "V1";
constexpr StringView InfoSpriteName = "Sprite";
constexpr StringView InfoMeshName = "Mesh";
constexpr StringView InfoSystemName = "InfoSystem";
constexpr StringView InfoFirstCopy = "PlumePort_0";
constexpr uint32 Axes = 3;
constexpr int32 VmTrue = -1;
constexpr double SubImageX = 4.0;
constexpr double SubImageY = 2.0;
constexpr double MeshLow[Axes] = {-1.0, -2.0, -3.0};
constexpr double MeshHigh[Axes] = {1.0, 2.0, 3.0};
constexpr double MeshScale[Axes] = {2.0, -1.0, 0.5};
// scale을 곱한 상자의 OutSize(최대 − 최소 — 음수 scale 축은 뒤집힌 채 음수)다(PUD304).
constexpr float ScaledSize[Axes] = {4.0f, -4.0f, 3.0f};
// 메시 원소 둘(로드한 메시·빈 참조)이다.
constexpr int32 MeshCount = 2;
constexpr int32 InfoSpawnCount = 2;
// 프레임 0에 생긴 입자가 프레임 1 갱신을 지난다.
constexpr int32 InfoFrames = 2;
constexpr float InfoDelta = 0.25f;
constexpr uint64 InfoHostSeed = 11;
constexpr usize MaxRenderers = 2;
constexpr StringView OutsideError =
    "Plume system cook of {Asset}: renderer info port {Index} points at a renderer outside the "
    "system's enabled emitters";

// 메시 패키지와 쿠킹 Registry의 로드한 메시 패키지를 더 쥔 장면이다(Mesh 타입 등록).
struct InfoCookScene : PortCookScene {
    InfoCookScene() noexcept {
        ready = ready && RegisterMeshTypes(env.modules).IsOk();
    }

    RootRef<Package> meshPackage;
    RootRef<Package> outsidePackage;
    RootRef<Package> cookedMeshPackage;
};

// 장면의 렌더러·메시·포트 기본값 객체다.
struct InfoParts {
    ObjectHandle sprite{};
    ObjectHandle meshRenderer{};
    ObjectHandle editorMesh{};
    ObjectHandle spritePort{};
    ObjectHandle meshPort{};
};

// version에 T 렌더러를 더한다. 그리기 실행 객체는 이 시험의 대상이 아니라(포트 값만 본다) 끈다 —
// 9.14.6절 시스템 안 판정은 렌더러 enabled를 보지 않는다.
template <class T>
ObjectHandle InfoRenderer(InfoCookScene& scene, ObjectHandle version, StringView name) noexcept {
    const ObjectHandle made = scene.NewInner<T>(version, name);
    scene.AddRef(version, &PlumeEmitterVersion::renderers, made);
    scene.At<T>(made).enabled = false;
    return made;
}

// owner(이미터 판) 그래프 node의 T 기본값 객체를 만들어 portDefaults에 더한다.
template <class T>
ObjectHandle InfoDefault(InfoCookScene& scene, ObjectHandle owner, Guid node) noexcept {
    auto made = PlumeNewPortDefault(scene.Objects(), scene.Access(), owner, node, TypeIdOf<T>());
    Need(static_cast<bool>(made), "renderer info port default was not made");
    const ObjectHandle port = made.Value().Handle();
    scene.WithOwner<PlumeEmitterVersion>(owner, [&](PlumeEmitterVersion& value) noexcept {
        auto added = scene.Objects().AddElement(scene.Access(), owner, value.portDefaults);
        if (!added) {
            return false;
        }

        PlumeGraphPortDefault& entry = value.portDefaults[added.Value()];
        entry.node = node;
        return scene.Objects()
            .SetElementReference(scene.Access(), owner, value.portDefaults, added.Value(),
                                 entry.port, port)
            .IsOk();
    });
    return port;
}

// sprite 포트 기본값이 renderer를 가리키게 한다.
void InfoPointSprite(InfoCookScene& scene, ObjectHandle port, ObjectHandle renderer) noexcept {
    scene.WithOwner<SpriteRendererInfoPort>(port, [&](SpriteRendererInfoPort& value) noexcept {
        return scene.Objects()
            .SetReference(scene.Access(), port, value.spriteRenderer, renderer)
            .IsOk();
    });
}

// 렌더러 정보 모양(shape에 더함)으로 에셋을 만들고 slot 0 판에 sprite(SubUV (4, 2))·mesh 렌더러
// (원소: 메시 패키지의 메시 scale (2, −1, 0.5), 빈 참조)와 두 포트 기본값(그 렌더러를 가리킴)을
// 둔다.
InfoParts InfoBuild(InfoCookScene& scene, SystemCookShape shape = {}) noexcept {
    shape.rendererInfoPort = true;
    shape.spawnCount = InfoSpawnCount;
    scene.Build(shape);
    InfoParts parts;
    parts.editorMesh = scene.NewRepresentative(SystemCookId(InfoMeshLow), TypeIdOf<StaticMesh>(),
                                               scene.meshPackage);
    parts.sprite =
        InfoRenderer<PlumeSpriteRendererProperties>(scene, scene.emitterVersion, InfoSpriteName);
    scene.At<PlumeSpriteRendererProperties>(parts.sprite).subImageSize =
        Vec2d(SubImageX, SubImageY);
    parts.meshRenderer =
        InfoRenderer<PlumeMeshRendererProperties>(scene, scene.emitterVersion, InfoMeshName);
    scene.WithOwner<PlumeMeshRendererProperties>(
        parts.meshRenderer, [&](PlumeMeshRendererProperties& value) noexcept {
            for (int32 entry = 0; entry < MeshCount; ++entry) {
                auto added =
                    scene.Objects().AddElement(scene.Access(), parts.meshRenderer, value.meshes);
                if (!added) {
                    return false;
                }

                if (entry == 0) {
                    PlumeMeshRendererMesh& element = value.meshes[added.Value()];
                    element.scale = Vec3d(MeshScale[0], MeshScale[1], MeshScale[2]);
                    if (!scene.Objects()
                             .SetElementReference(scene.Access(), parts.meshRenderer, value.meshes,
                                                  added.Value(), element.mesh, parts.editorMesh)
                             .IsOk()) {
                        return false;
                    }
                }
            }

            return true;
        });
    parts.spritePort =
        InfoDefault<SpriteRendererInfoPort>(scene, scene.emitterVersion, scene.spriteInfoNode);
    parts.meshPort =
        InfoDefault<MeshRendererInfoPort>(scene, scene.emitterVersion, scene.meshInfoNode);
    InfoPointSprite(scene, parts.spritePort, parts.sprite);
    scene.WithOwner<MeshRendererInfoPort>(
        parts.meshPort, [&](MeshRendererInfoPort& value) noexcept {
            return scene.Objects()
                .SetReference(scene.Access(), parts.meshPort, value.meshRenderer,
                              parts.meshRenderer)
                .IsOk();
        });
    return parts;
}

// 시스템 패키지를 쿠킹한다(의존: 모듈 스크립트·메시, 따로 패키지 이미터면 그 패키지).
Result<void> InfoCook(InfoCookScene& scene, SystemCookOut& out) noexcept {
    SystemCookOpener opener;
    opener.Add(SystemCookId(SystemCookScriptLow), scene.scriptPackage.Handle());
    opener.Add(SystemCookId(InfoMeshLow), scene.meshPackage.Handle());
    if (scene.emitterPackage.IsValid()) {
        opener.Add(SystemCookId(SystemCookEmitterLow), scene.emitterPackage.Handle());
    }

    return scene.Cook(out, &opener);
}

// 메시 에셋 import를 쿠킹 Registry의 로드한 메시 패키지로 푸는 resolver다.
class InfoMeshResolver final : public PackageImportResolver {
public:
    explicit InfoMeshResolver(ObjectHandle package) noexcept : package_(package) {
    }

    Result<ObjectHandle> FindPackage(AssetId asset) noexcept override {
        if (asset == SystemCookId(InfoMeshLow)) {
            return Result<ObjectHandle>::Success(package_);
        }

        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

private:
    ObjectHandle package_;
};

// 쿠킹 Registry에 메시 패키지(render data LOD 하나, 상자 MeshLow–MeshHigh — 메시 쿠킹이 만든
// 값의 자리)를 만든다.
void InfoCookedMesh(InfoCookScene& scene) noexcept {
    ObjectRegistry& registry = *scene.cooked;
    const ObjectAccessContext access = registry.OwnerAccess();
    ConstructionContext transaction(registry, access);
    auto made = NewPackage(transaction, SystemCookId(InfoMeshLow), PackageKind::Cooked);
    Need(static_cast<bool>(made), "cooked mesh package was not made");
    auto created = NewRepresentativeAsset(transaction, made.Value(), TypeIdOf<StaticMesh>());
    ObjectHandle handles[1] = {made.Value()};
    RootRef<Object> roots[1];
    Need(created && transaction.Commit(Span<ObjectHandle>(handles), Span<RootRef<Object>>(roots)),
         "cooked mesh was not made");
    auto pinned = registry.TryPin<Package>(access, made.Value());
    Need(static_cast<bool>(pinned), "cooked mesh package was not pinned");
    scene.cookedMeshPackage = Move(pinned.Value());
    auto borrowed = registry.Resolve<StaticMesh>(access, created.Value());
    Need(static_cast<bool>(borrowed), "cooked mesh was not resolved");
    auto pointer = borrowed.Value().Get();
    Need(static_cast<bool>(pointer), "cooked mesh was not read");
    StaticMesh& mesh = *pointer.Value();
    Need(static_cast<bool>(mesh.renderData.lods.TryEmplaceBack(scene.env.allocator)),
         "cooked mesh LOD failed");
    mesh.renderData.box = Box<double>(Vec3d(MeshLow[0], MeshLow[1], MeshLow[2]),
                                      Vec3d(MeshHigh[0], MeshHigh[1], MeshHigh[2]));
}

// 쿠킹 패키지를 쿠킹 Registry로 올려 대표 시스템을 찾는다(메시 import는 로드한 메시 패키지).
ObjectHandle InfoLoad(InfoCookScene& scene, Span<const uint8> bytes) noexcept {
    InfoCookedMesh(scene);
    ObjectRegistry& registry = *scene.cooked;
    Array<uint8> copy(scene.env.allocator);
    Need(copy.TryAppend(bytes).IsOk(), "copy failed");
    PackageLoadOptions options;
    options.read.expectedKind = PackageKind::Cooked;
    auto made =
        UniquePtr<PackageLoadState>::TryMake(scene.env.allocator, scene.env.allocator, registry,
                                             scene.env.types, registry.OwnerAccess(), options);
    Need(made && made.Value()->Prepare(Move(copy), nullptr), "cooked package did not prepare");
    ConstructionContext transaction(registry, registry.OwnerAccess());
    PackageLoadState* pointers[1] = {made.Value().Get()};
    ObjectHandle handles[1] = {};
    RootRef<Object> roots[1];
    InfoMeshResolver resolver(scene.cookedMeshPackage.Handle());
    Need(InstantiatePackages(transaction, Span<PackageLoadState* const>(pointers, 1), &resolver,
                             Span<ObjectHandle>(handles), nullptr) &&
             transaction.Commit(Span<ObjectHandle>(handles), Span<RootRef<Object>>(roots)),
         "cooked package was not instantiated");
    auto pinned = registry.TryPin<Package>(registry.OwnerAccess(), handles[0]);
    Need(static_cast<bool>(pinned), "cooked package was not pinned");
    scene.loadedPackage = Move(pinned.Value());
    auto child = registry.FindChild(registry.OwnerAccess(), handles[0], "");
    Need(static_cast<bool>(child), "cooked system is missing");
    return child.Value();
}

template <class T>
T& InfoCookedAt(InfoCookScene& scene, ObjectHandle handle) noexcept {
    auto borrow = scene.cooked->Resolve<T>(scene.cooked->OwnerAccess(), handle);
    Need(static_cast<bool>(borrow), "cooked object was not resolved");
    auto pointer = borrow.Value().Get();
    Need(static_cast<bool>(pointer), "cooked object was not read");
    return *pointer.Value();
}

// 쿠킹 Registry의 loaded 아래 <emitterName>/V1(/name)이다.
ObjectHandle InfoCookedChildOf(InfoCookScene& scene, ObjectHandle loaded, StringView emitterName,
                               StringView name) noexcept {
    ObjectRegistry& registry = *scene.cooked;
    auto emitter = registry.FindChild(registry.OwnerAccess(), loaded, emitterName);
    Need(static_cast<bool>(emitter), "cooked emitter is missing");
    auto version = registry.FindChild(registry.OwnerAccess(), emitter.Value(), InfoVersionName);
    Need(static_cast<bool>(version), "cooked emitter version is missing");
    if (name.IsEmpty()) {
        return version.Value();
    }

    auto child = registry.FindChild(registry.OwnerAccess(), version.Value(), name);
    Need(static_cast<bool>(child), "cooked renderer is missing");
    return child.Value();
}

// 쿠킹 Registry의 loaded 아래 A/V1(/name)이다.
ObjectHandle InfoCookedChild(InfoCookScene& scene, ObjectHandle loaded, StringView name) noexcept {
    return InfoCookedChildOf(scene, loaded, InfoEmitterName, name);
}

// 쿠킹 sprite 포트 사본(근원 하나)이 가리키는 렌더러다(없으면 Fatal).
ObjectHandle InfoCookedSpriteTarget(InfoCookScene& scene, ObjectHandle loaded) noexcept {
    for (const ObjectHandle copy : InfoCookedAt<PlumeSystem>(scene, loaded).portObjects.View()) {
        auto sprite =
            scene.cooked->Resolve<SpriteRendererInfoPort>(scene.cooked->OwnerAccess(), copy);
        if (sprite && sprite.Value().Get()) {
            return sprite.Value().Get().Value()->spriteRenderer.Handle();
        }
    }

    Need(false, "cooked sprite port copy is missing");
    return {};
}

// 쿠킹 패키지 byte의 import 수다(읽기 실패면 Fatal).
// 쿠킹 패키지가 참조하는 다른 패키지 수다: Dependencies 항목 수와 import가 가리키는 서로 다른
// 에셋 수. import는 객체 단위라(UE FObjectImport) 이미 의존하는 패키지 안 객체를 더 가리키면
// import 행은 늘지만, 이 두 수는 그대로다.
struct InfoPackageRefs {
    usize dependencies = 0;
    usize importedAssets = 0;
};

InfoPackageRefs InfoPackageRefsOf(InfoCookScene& scene, Span<const uint8> bytes) noexcept {
    PackageReadOptions read;
    read.expectedKind = PackageKind::Cooked;
    auto contents = ReadPackage(scene.env.allocator, bytes, read);
    Need(static_cast<bool>(contents), "cooked package was not read");
    const Array<PackageImportEntry>& imports = contents.Value().imports;
    InfoPackageRefs refs;
    refs.dependencies = contents.Value().dependencies.Size();
    for (usize index = 0; index < imports.Size(); ++index) {
        bool seen = false;
        for (usize before = 0; before < index && !seen; ++before) {
            seen = imports[before].asset == imports[index].asset;
        }

        refs.importedAssets += seen ? 0 : 1;
    }

    return refs;
}

// 쿠킹 시스템의 compiled 읽기 결과다.
void InfoCompiled(InfoCookScene& scene, ObjectHandle loaded,
                  PlumeCompiledSystemData& data) noexcept {
    const Array<uint8> compiled = scene.LoadedCompiled(loaded);
    Need(static_cast<bool>(ReadPlumeCompiledSystemData(compiled.View(), data)),
         "cooked compiled data was not read");
}

// compiled의 type 근원 번호다(없으면 Fatal).
uint32 InfoSourceOf(const PlumeCompiledSystemData& data, StringView type) noexcept {
    const PlumeTypeId wanted = SystemCookPortType(type);
    for (usize index = 0; index < data.portSources.Size(); ++index) {
        if (data.portSources[index].type == wanted) {
            return static_cast<uint32>(index);
        }
    }

    Need(false, "renderer info source is missing");
    return 0;
}

// 쿠킹 Registry의 시스템 loaded로 실행 설정을 만든다(Registry 메시 경계 찾기 — 로드한 메시).
Result<SharedPtr<PlumeSystemRuntimeData>> InfoRuntime(InfoCookScene& scene, ObjectHandle loaded,
                                                      PlumeCompiledSystemData&& data) noexcept {
    ObjectRegistry& registry = *scene.cooked;
    const ObjectAccessContext access = registry.OwnerAccess();
    auto system = registry.Resolve<PlumeSystem>(access, loaded);
    auto version =
        registry.Resolve<PlumeEmitterVersion>(access, InfoCookedChild(scene, loaded, {}));
    Need(system && system.Value().Get() && version && version.Value().Get(),
         "cooked info system was not read");
    const PlumeEmitterVersion* versions[1] = {version.Value().Get().Value()};
    Borrow<PlumeRendererProperties> borrows[MaxRenderers];
    const PlumeRendererProperties* renderers[MaxRenderers] = {};
    const auto handles = versions[0]->renderers.View();
    Need(handles.Size() == MaxRenderers, "cooked info renderers are missing");
    for (usize index = 0; index < MaxRenderers; ++index) {
        auto renderer = registry.Resolve<PlumeRendererProperties>(access, handles[index]);
        Need(renderer && renderer.Value().Get(), "cooked info renderer was not read");
        renderers[index] = renderer.Value().Get().Value();
        borrows[index] = Move(renderer.Value());
    }

    PlumeSlotRenderers lists[1];
    lists[0].renderers = Span<const PlumeRendererProperties* const>(renderers, MaxRenderers);
    const PlumeRegistryMeshBoundsLookup meshBounds(registry);
    PlumeSystemRuntimeInput input;
    input.name = InfoSystemName;
    input.system = system.Value().Get().Value();
    input.emitterVersions = Span<const PlumeEmitterVersion* const>(versions);
    input.emitterRenderers = Span<const PlumeSlotRenderers>(lists);
    input.names = registry.Names();
    input.registry = &registry;
    input.access = &access;
    input.meshBounds = &meshBounds;
    return MakePlumeSystemRuntimeData(Move(data), input, scene.env.allocator);
}

PlumeDataSetVariable InfoVariable(const PlumeCompiledSystemData& data, StringView name) noexcept {
    const PlumeDataSetLayout& layout = data.emitters[0].particleLayout;
    auto found = layout.FindVariable(name);
    Need(static_cast<bool>(found), "renderer info particle value is missing");
    return layout.Variable(found.Value());
}

// 쿠킹이 실패하고 에디터가 되돌아왔다(사본 Discard — portObjects 비고 첫 사본 이름 없음).
bool InfoRestored(InfoCookScene& scene) noexcept {
    return scene.At<PlumeSystem>(scene.system).portObjects.Size() == 0 &&
           !scene.Objects().FindChild(scene.Access(), scene.system, InfoFirstCopy);
}

// 정상 장면을 쿠킹·로드해 sprite 근원 번호를 얻는다(밖 렌더러 시험이 바꾸기 전 — 근원 차례는
// 그래프로 정해져 참조와 상관없다).
uint32 InfoSpriteSource(InfoCookScene& scene) noexcept {
    SystemCookOut out(scene.env.allocator);
    Need(InfoCook(scene, out).IsOk(), "renderer info system was not cooked");
    const ObjectHandle loaded = InfoLoad(scene, out.sink.Bytes());
    PlumeCompiledSystemData data;
    InfoCompiled(scene, loaded, data);
    return InfoSourceOf(data, SystemCookSpriteInfoTypeName);
}

// sprite 포트를 outside로 돌린 쿠킹은 PlumePortRendererOutsideSystem(detail = sprite 근원 번호,
// related = 시스템)이고 에디터가 되돌아온다.
void InfoExpectOutside(InfoCookScene& scene, const InfoParts& parts, ObjectHandle outside,
                       uint32 source) noexcept {
    InfoPointSprite(scene, parts.spritePort, outside);
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    SystemCookOut out(scene.env.allocator);
    auto cooked = InfoCook(scene, out);
    REQUIRE(!cooked);
    CHECK(cooked.Error() == ErrorCode::InvalidArgument);
    CHECK(out.failure.code == AssetDiagnosticCode::PlumePortRendererOutsideSystem);
    CHECK(out.failure.detail == static_cast<uint64>(source));
    CHECK(out.failure.related == scene.systemId);
    CHECK(out.sink.Bytes().IsEmpty());
    CHECK(InfoRestored(scene));
    CHECK(logs.Count(LogLevel::Error, OutsideError) == 1);
    // 에디터 기본값 객체의 참조는 그대로다(쿠킹은 사본만 고친다).
    CHECK(scene.At<SpriteRendererInfoPort>(parts.spritePort).spriteRenderer.Handle() == outside);
}

// 에디터 장면의 주인 찾기다(시스템, slot 0 이미터 판, 모듈 스크립트 판).
class InfoOwners final : public PlumePortOwnerLookup {
public:
    explicit InfoOwners(const InfoCookScene& scene) noexcept : scene_(&scene) {
    }

    Result<ObjectHandle> FindSystem() const noexcept override {
        return Result<ObjectHandle>::Success(scene_->system);
    }

    Result<ObjectHandle> FindEmitter(int32 slot) const noexcept override {
        if (slot != 0) {
            return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        }

        return Result<ObjectHandle>::Success(scene_->emitterVersion);
    }

    Result<ObjectHandle> FindScript(AssetId script, Guid version) const noexcept override {
        if (!(script == SystemCookId(SystemCookScriptLow)) ||
            !(version == SystemCookVersion(SystemCookScriptVersionLow))) {
            return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        }

        return Result<ObjectHandle>::Success(scene_->scriptVersion);
    }

private:
    const InfoCookScene* scene_;
};

} // namespace

// 정상 쿠킹: 쿠킹 사본의 참조는 쿠킹한 시스템 패키지의 렌더러(A/V1/Sprite·Mesh)이고, 실행 설정
// (Registry 메시 경계 찾기)으로 호스트에서 돌면 입자 갱신을 지난 입자가 렌더러 값을 읽는다: IsValid
// 참, SubUV (4, 2), 메시 수 2, 번호 0 메시의 OutSize = scale을 곱한 상자 크기.
TEST(PlumeSystemCook_RendererInfoPorts) {
    InfoCookScene scene;
    REQUIRE(scene.ready);
    (void)InfoBuild(scene);
    SystemCookOut out(scene.env.allocator);
    REQUIRE(InfoCook(scene, out));
    CHECK(InfoRestored(scene));
    const ObjectHandle loaded = InfoLoad(scene, out.sink.Bytes());
    const ObjectHandle cookedSprite = InfoCookedChild(scene, loaded, InfoSpriteName);
    const ObjectHandle cookedMesh = InfoCookedChild(scene, loaded, InfoMeshName);
    usize sprites = 0;
    usize meshes = 0;
    for (const ObjectHandle copy : InfoCookedAt<PlumeSystem>(scene, loaded).portObjects.View()) {
        auto sprite =
            scene.cooked->Resolve<SpriteRendererInfoPort>(scene.cooked->OwnerAccess(), copy);
        if (sprite && sprite.Value().Get()) {
            ++sprites;
            CHECK(sprite.Value().Get().Value()->spriteRenderer.Handle() == cookedSprite);
            continue;
        }

        auto mesh = scene.cooked->Resolve<MeshRendererInfoPort>(scene.cooked->OwnerAccess(), copy);
        REQUIRE((mesh && mesh.Value().Get()));
        ++meshes;
        CHECK(mesh.Value().Get().Value()->meshRenderer.Handle() == cookedMesh);
    }

    CHECK(sprites == 1);
    CHECK(meshes == 1);

    PlumeCompiledSystemData data;
    InfoCompiled(scene, loaded, data);
    auto made = InfoRuntime(scene, loaded, Move(data));
    REQUIRE(made);
    const PlumeSystemRuntimeData& runtime = *made.Value();
    const PlumeCompiledSystemData& compiled = runtime.compiled;
    PlumeSimulationHostSettings hostSettings;
    hostSettings.seed = InfoHostSeed;
    hostSettings.limitDeltaTime = false;
    PlumeSimulationHost host(hostSettings);
    auto batch = host.AddSystem(runtime.settings);
    REQUIRE(batch);
    PlumeInstanceSimSettings instanceSettings;
    instanceSettings.userPorts = runtime.userPorts.View();
    auto added = batch.Value()->AddInstance(instanceSettings);
    REQUIRE(added);
    for (int32 frame = 0; frame < InfoFrames; ++frame) {
        REQUIRE(host.Tick(InfoDelta).IsOk());
    }

    const PlumeEmitterInstance& emitter = added.Value()->Emitter(0);
    const ParticleBuffer* buffer = emitter.Particles().CurrentData();
    REQUIRE(buffer != nullptr);
    const PlumeDataSetVariable& valid = InfoVariable(compiled, "Particles.InfoValid");
    const PlumeDataSetVariable& subImage = InfoVariable(compiled, "Particles.InfoSubImage");
    const PlumeDataSetVariable& count = InfoVariable(compiled, "Particles.InfoCount");
    const PlumeDataSetVariable& size = InfoVariable(compiled, "Particles.InfoSize");
    int32 updated = 0;
    for (int32 row = 0; row < emitter.NumParticles(); ++row) {
        if (buffer->Int32Component(count.int32Start)[row] != MeshCount) {
            continue;
        }

        ++updated;
        CHECK(buffer->Int32Component(valid.int32Start)[row] == VmTrue);
        CHECK(buffer->FloatComponent(subImage.floatStart)[row] == static_cast<float>(SubImageX));
        CHECK(buffer->FloatComponent(subImage.floatStart + 1)[row] ==
              static_cast<float>(SubImageY));
        for (uint32 axis = 0; axis < Axes; ++axis) {
            CHECK(buffer->FloatComponent(size.floatStart + axis)[row] == ScaledSize[axis]);
        }
    }

    CHECK(updated == InfoSpawnCount);
}

// 된다: 다른 slot(B) 이미터의 렌더러(쿠킹 사본이 쿠킹한 B/V1/Sprite를 가리킨다), 따로 패키지 slot
// 이미터의 렌더러(시스템이 이미 그 패키지에 의존한다 — 포트가 렌더러를 가리켜도 가리키지 않을 때와
// import 수가 같다).
TEST(PlumeSystemCook_RendererInfoAllowed) {
    {
        InfoCookScene scene;
        REQUIRE(scene.ready);
        SystemCookShape shape;
        shape.secondEmitter = true;
        const InfoParts parts = InfoBuild(scene, shape);
        const ObjectHandle other = InfoRenderer<PlumeSpriteRendererProperties>(
            scene, scene.secondEmitterVersion, InfoSpriteName);
        InfoPointSprite(scene, parts.spritePort, other);
        SystemCookOut out(scene.env.allocator);
        REQUIRE(InfoCook(scene, out));
        CHECK(InfoRestored(scene));
        const ObjectHandle loaded = InfoLoad(scene, out.sink.Bytes());
        CHECK(InfoCookedSpriteTarget(scene, loaded) ==
              InfoCookedChildOf(scene, loaded, SystemEmitterB, InfoSpriteName));
    }

    InfoPackageRefs refs[2] = {};
    const bool pointedCases[] = {true, false};
    for (const bool pointed : pointedCases) {
        InfoCookScene scene;
        REQUIRE(scene.ready);
        SystemCookShape shape;
        shape.separateEmitter = true;
        const InfoParts parts = InfoBuild(scene, shape);
        if (!pointed) {
            InfoPointSprite(scene, parts.spritePort, ObjectHandle{});
        }

        SystemCookOut out(scene.env.allocator);
        REQUIRE(InfoCook(scene, out));
        CHECK(InfoRestored(scene));
        refs[pointed ? 0 : 1] = InfoPackageRefsOf(scene, out.sink.Bytes());
    }

    // 따로 패키지 이미터의 렌더러를 가리켜도 새 패키지 의존이 없다(시스템이 slot emitter로 이미
    // Hard 참조한다 — 9.14.6절).
    CHECK(refs[0].dependencies == refs[1].dependencies);
    CHECK(refs[0].importedAssets == refs[1].importedAssets);
}

// 시스템 밖 렌더러는 PlumePortRendererOutsideSystem: 시스템 밖 이미터 에셋, slot이 고르지 않은 판,
// 꺼진 slot의 렌더러.
TEST(PlumeSystemCook_RendererInfoOutside) {
    {
        InfoCookScene scene;
        REQUIRE(scene.ready);
        const InfoParts parts = InfoBuild(scene);
        const uint32 source = InfoSpriteSource(scene);
        const ObjectHandle outsideEmitter = scene.NewRepresentative(
            SystemCookId(InfoOutsideLow), TypeIdOf<PlumeEmitter>(), scene.outsidePackage);
        const ObjectHandle outsideVersion =
            scene.NewInner<PlumeEmitterVersion>(outsideEmitter, InfoVersionName);
        scene.AddRef(outsideEmitter, &PlumeEmitter::versions, outsideVersion);
        const ObjectHandle outside =
            InfoRenderer<PlumeSpriteRendererProperties>(scene, outsideVersion, InfoSpriteName);
        InfoExpectOutside(scene, parts, outside, source);
    }

    {
        InfoCookScene scene;
        REQUIRE(scene.ready);
        const InfoParts parts = InfoBuild(scene);
        const uint32 source = InfoSpriteSource(scene);
        const ObjectHandle otherVersion = scene.NewInner<PlumeEmitterVersion>(scene.emitter, "V2");
        scene.AddRef(scene.emitter, &PlumeEmitter::versions, otherVersion);
        scene.At<PlumeEmitterVersion>(otherVersion).version.id =
            SystemCookVersion(InfoOtherVersionLow);
        const ObjectHandle unselected =
            InfoRenderer<PlumeSpriteRendererProperties>(scene, otherVersion, InfoSpriteName);
        InfoExpectOutside(scene, parts, unselected, source);
    }

    InfoCookScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape;
    shape.secondEmitter = true;
    const InfoParts parts = InfoBuild(scene, shape);
    const ObjectHandle disabled = InfoRenderer<PlumeSpriteRendererProperties>(
        scene, scene.secondEmitterVersion, InfoSpriteName);
    const uint32 source = InfoSpriteSource(scene);
    scene.At<PlumeSystem>(scene.system).emitters[1].enabled = false;
    InfoExpectOutside(scene, parts, disabled, source);
}

// 사본 함수를 바로 부르면 밖 렌더러는 rendererIssues(근원 번호)로 남고 함수는 성공한다(쿠킹이
// Error로 바꾼다). 사본은 만들어진다(호출자가 Discard).
TEST(PlumeCook_MakePortObjectsRendererIssues) {
    InfoCookScene scene;
    REQUIRE(scene.ready);
    const InfoParts parts = InfoBuild(scene);
    SystemCookOut out(scene.env.allocator);
    REQUIRE(InfoCook(scene, out));
    const ObjectHandle loaded = InfoLoad(scene, out.sink.Bytes());
    PlumeCompiledSystemData data;
    InfoCompiled(scene, loaded, data);
    const uint32 source = InfoSourceOf(data, SystemCookSpriteInfoTypeName);
    const ObjectHandle otherVersion = scene.NewInner<PlumeEmitterVersion>(scene.emitter, "V2");
    scene.AddRef(scene.emitter, &PlumeEmitter::versions, otherVersion);
    const ObjectHandle unselected =
        InfoRenderer<PlumeSpriteRendererProperties>(scene, otherVersion, InfoSpriteName);
    InfoPointSprite(scene, parts.spritePort, unselected);

    const InfoOwners owners(scene);
    PlumePortObjects objects(scene.env.allocator);
    REQUIRE(
        PlumeMakePortObjects(scene.Objects(), scene.Access(), data, owners, scene.system, objects));
    REQUIRE(objects.rendererIssues.Size() == 1);
    CHECK(objects.rendererIssues[0].source == source);
    CHECK(objects.issues.IsEmpty());
    CHECK(objects.objects.Size() == data.portSources.Size());
    for (RootRef<PlumeDataPort>& object : objects.objects) {
        const ObjectHandle handle = object.Handle();
        object.Reset();
        if (!handle.IsNull()) {
            CHECK(scene.Objects().Discard(scene.Access(), handle));
        }
    }
}

} // namespace rocks::plume_renderer_info_cook_test

#endif
