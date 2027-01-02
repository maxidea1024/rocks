#include "PlumePortRuntimeRig.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Plume/PlumeCollectionLayout.h>
#include <Plume/PlumeCollectionStore.h>
#include <Plume/PlumeInstanceSimSettings.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeParameterCollection.generated.h>
#include <Plume/PlumeParameterCollection.h>
#include <Plume/PlumeTypeRegistry.h>
#include <TestSupport/Test.h>

// PU11a2 컬렉션 포트 근원 시험이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.12-Pu11a2CollectionRuntime.ko.md 12.12.6·12.12.8·12.12.12절): Collection 근원의 실행 객체는
// 인스턴스가 묶은 저장소가 주고(공유 표 자리는 null), 같은 저장소로 다시 묶으면 재설정이 없으며,
// 실행 객체가 다른 저장소로 바꾸면(RefreshInPlace 없는 class) 옛 객체로 해제하고 새 객체로
// 초기화한다. 읽기 풀이가 실패하면 바꾸지 않는다.
namespace rocks::plume_compiler_test::port_runtime_collection_test {

using namespace port_runtime_test;

namespace {

constexpr uint64 CollectionPortPackage = 0x9B00;
constexpr uint64 CollectionPortAsset = 0x9B01;
constexpr StringView CollectionPortName = "NPC.Wind.Tick";

// Tick 포트 매개변수 하나(NPC.Wind.Tick)의 컬렉션 자산과 그 저장소를 만든다.
struct CollectionPortScene {
    CollectionPortScene() noexcept {
        ready = assets.Ready() && RegisterPlumeTypes(assets.modules).IsOk();
        if (!ready) {
            return;
        }

        ObjectRegistry& registry = *assets.source;
        auto made = NewPackage(registry, registry.OwnerAccess(),
                               asset_test::FixedId(CollectionPortPackage), PackageKind::Editor);
        if (!made) {
            ready = false;
            return;
        }

        package = made.Value().Handle();
        packageRoot = Move(made.Value());
        collection =
            asset_test::Make<Asset>(registry, TypeIdOf<PlumeParameterCollection>(), package, "");
        ready = !collection.IsNull() && Fill();
    }

    bool Fill() noexcept {
        ObjectRegistry& registry = *assets.source;
        auto space = assets.names.TryIntern("Wind");
        auto name = assets.names.TryIntern(CollectionPortName);
        auto type = assets.names.TryIntern(RuntimeTickType);
        if (!space || !name || !type) {
            return false;
        }

        return asset_test::WithBorrow<PlumeParameterCollection>(
            registry, collection, [&](PlumeParameterCollection& value) noexcept {
                value.collectionNamespace = space.Value();
                auto added = value.parameters.TryEmplaceBack(assets.allocator);
                if (!added) {
                    return false;
                }

                added.Value()->name = name.Value();
                added.Value()->type = type.Value();
                // DataPort 매개변수의 객체다(레이아웃은 객체 표 칸 수만 본다 — 실행 객체는
                // 만드는 쪽이 SetPortRuntime으로 채운다).
                return registry
                    .AddReference(registry.OwnerAccess(), collection, value.parameterObjects,
                                  package)
                    .IsOk();
            });
    }

    // runtime을 포트 실행 객체로 쥔 새 저장소다(runtime이 null이면 포트 실행 객체가 없다).
    SharedPtr<PlumeCollectionStore> Store(UniquePtr<PlumePortRuntime> runtime) noexcept {
        const PlumeParameterCollection* value =
            asset_test::Pointer<PlumeParameterCollection>(*assets.source, collection);
        auto layout = PlumeCollectionLayout::Make(
            assets.allocator, *value, asset_test::FixedId(CollectionPortAsset), assets.names);
        if (!layout) {
            return {};
        }

        auto store = PlumeCollectionStore::Create(assets.allocator, layout.Value());
        if (!store) {
            return {};
        }

        if (runtime && !store.Value()->SetPortRuntime(0, Move(runtime)).IsOk()) {
            return {};
        }

        return store.Value();
    }

    asset_test::AssetEnv assets;
    RootRef<Package> packageRoot;
    ObjectHandle package{};
    ObjectHandle collection{};
    bool ready = false;
};

// 입자 갱신 Tick 포트 근원 하나(InitCount → Particles.X1)를 컬렉션 근원으로 바꾼다: 형식 컬렉션
// 표·매개변수 표에 NPC.Wind 하나를 더하고 근원 이름을 그 매개변수로 한다.
void MakeCollectionSource(RuntimeRun& run, PortScriptEnv& env) noexcept {
    Need(run.data.portSources.Size() == 1, "collection port scene has one source");
    PlumeCompiledPortSourceData& source = run.data.portSources[0];
    source.kind = PlumePortSourceKind::Collection;
    source.script = -1;
    source.element = -1;
    source.name.Clear();
    Need(source.name.TryAppend(CollectionPortName).IsOk(), "collection port name failed");
    auto collection = run.data.collections.TryEmplaceBack(env.allocator);
    Need(static_cast<bool>(collection), "collection port table failed");
    collection.Value()->asset = asset_test::FixedId(CollectionPortAsset);
    Need(collection.Value()->collectionNamespace.TryAppend("Wind").IsOk(),
         "collection port namespace failed");
    auto parameter = run.data.collectionParameters.TryEmplaceBack(env.allocator);
    Need(static_cast<bool>(parameter), "collection port parameter failed");
    parameter.Value()->collection = 0;
    parameter.Value()->type = source.type;
    Need(parameter.Value()->name.TryAppend(CollectionPortName).IsOk(),
         "collection port parameter name failed");
}

PlumeSystemInstance* AddCollectionInstance(PlumeSystemBatch& batch,
                                           const SharedPtr<PlumeCollectionStore>& store) noexcept {
    PlumeInstanceSimSettings settings;
    settings.collections = Span<const SharedPtr<PlumeCollectionStore>>(&store, 1);
    auto added = batch.AddInstance(settings);
    Need(static_cast<bool>(added), "collection port AddInstance failed");
    return added.Value();
}

} // namespace

TEST(PlumePortRuntime_CollectionSource) {
    CollectionPortScene scene;
    REQUIRE(scene.ready);
    PortScriptEnv env;
    RuntimeLog firstLog;
    RuntimeLog secondLog;
    RuntimeLog unusedLog;
    RuntimeLog scaleLog;
    const LogRuntime unused(unusedLog, LogSettings());
    const ScaleRuntime scale(scaleLog, false);
    auto first = UniquePtr<LogRuntime>::TryMake(env.allocator, firstLog, LogSettings());
    auto second = UniquePtr<LogRuntime>::TryMake(env.allocator, secondLog, LogSettings());
    REQUIRE(static_cast<bool>(first));
    REQUIRE(static_cast<bool>(second));
    const SharedPtr<PlumeCollectionStore> firstStore =
        scene.Store(UniquePtr<PlumePortRuntime>(Move(first.Value())));
    const SharedPtr<PlumeCollectionStore> secondStore =
        scene.Store(UniquePtr<PlumePortRuntime>(Move(second.Value())));
    const SharedPtr<PlumeCollectionStore> emptyStore = scene.Store(UniquePtr<PlumePortRuntime>());
    REQUIRE(static_cast<bool>(firstStore));
    REQUIRE(static_cast<bool>(secondStore));
    REQUIRE(static_cast<bool>(emptyStore));

    RuntimeScene graph(env);
    const Guid port = graph.ParticleTickInput("PTick");
    graph.ParticleTickFrom(false, port, "InitCount", "Particles.X1");
    // 보간 생성이라 갓 생긴 입자도 그 tick에 갱신을 거친다(아니면 새 입자의 X1은 0 — UE와 같다,
    // PlumePortRuntime_Interpolated의 둘째 경우).
    graph.interpolation = PlumeInterpolatedSpawnMode::Interpolation;
    RuntimeRun run(env, graph);
    REQUIRE(run.data.portSources.Size() == 1);
    REQUIRE(PlumeTypeRegistry::Name(run.data.portSources[0].type) == RuntimeTickType);
    MakeCollectionSource(run, env);

    // 공유 표의 Collection 자리에 실행 객체를 주면 InvalidArgument다(자리는 인스턴스 것).
    RuntimeTable shared = run.Pick(&unused, &unused, &scale);
    CHECK(!run.Add(shared));

    RuntimeTable table = run.Pick(&unused, &unused, &scale);
    table.entries[0] = nullptr;
    auto batch = run.Add(table);
    REQUIRE(static_cast<bool>(batch));
    PlumeSystemInstance* instance = AddCollectionInstance(*batch.Value(), firstStore);
    CHECK(firstLog.inits == 1);
    run.Tick();
    run.Tick();
    CHECK(run.AllParticles(*instance, "Particles.X1", 1.0f));
    CHECK(firstLog.binds >= 1);
    CHECK(unusedLog.inits == 0);

    // 같은 저장소로 다시 묶으면(값만 바뀜) 재설정·다시 초기화가 없다(PUD540).
    const uint32 firstBinds = firstLog.binds;
    REQUIRE(instance->SetCollections(Span<const SharedPtr<PlumeCollectionStore>>(&firstStore, 1))
                .IsOk());
    CHECK(firstLog.inits == 1);
    CHECK(firstLog.destroys == 0);
    CHECK(firstLog.binds == firstBinds);

    // 포트 실행 객체가 없는 저장소는 읽기 풀이가 CorruptData로 막고 묶인 저장소를 바꾸지 않는다.
    CHECK(instance->SetCollections(Span<const SharedPtr<PlumeCollectionStore>>(&emptyStore, 1))
              .Error() == ErrorCode::CorruptData);
    REQUIRE(instance->Collections().Size() == 1);
    CHECK(instance->Collections()[0].Get() == firstStore.Get());

    // 실행 객체가 다른 저장소(Tick class는 RefreshInPlace 없음)면 실행 인스턴스는 ReInit이다: 옛
    // 객체로 해제하고 새 객체로 초기화한다.
    REQUIRE(instance->SetCollections(Span<const SharedPtr<PlumeCollectionStore>>(&secondStore, 1))
                .IsOk());
    CHECK(firstLog.destroys == 1);
    CHECK(secondLog.inits == 1);
    CHECK(Paired(firstLog));
    CHECK(instance->Collections()[0].Get() == secondStore.Get());
    run.Tick();
    run.Tick();
    CHECK(run.AllParticles(*instance, "Particles.X1", 1.0f));
    CHECK(firstLog.inits == 1);
    CHECK(secondLog.binds >= 1);

    // 지우면 새 객체로 해제한다.
    REQUIRE(batch.Value()->RemoveInstance(instance).IsOk());
    CHECK(Paired(secondLog));
}

} // namespace rocks::plume_compiler_test::port_runtime_collection_test
