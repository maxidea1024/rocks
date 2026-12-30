#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Engine/Engine.h>
#include <Engine/EngineSubsystemCatalog.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <TestSupport/Test.h>
#include <World/SubsystemCatalogOffer.h>

// 모듈이 올린 엔진 Subsystem의 수집 시험이다(Docs/Design/EngineRuntime 40장 ERD135).
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

using namespace rocks;
namespace engine_subsystem_catalog_tests_file {

namespace {

class ListedSubsystem final : public EngineSubsystem {};

class OfferedSubsystem final : public EngineSubsystem {
public:
    // 의존하는 Subsystem이 먼저 시작한다.
    Result<void> Initialize(Engine& engine) noexcept override {
        sawListed = engine.GetSubsystem<ListedSubsystem>() != nullptr;
        return Result<void>::Success();
    }

    bool sawListed = false;
};

const SubsystemKey NeedsListed[] = {SubsystemKeyOf<ListedSubsystem>()};
const EngineSubsystemType ListedTypes[] = {
    MakeSubsystemType<EngineSubsystem, ListedSubsystem>("Listed")};
const EngineSubsystemType OfferedTypes[] = {MakeSubsystemType<EngineSubsystem, OfferedSubsystem>(
    "Offered", Span<const SubsystemKey>(NeedsListed))};

// 엔진 묶음을 살려 두는 Engine과, 그 catalog에 올린 시험 설명이다. 시험할 Engine은 이 뒤에 만든다.
struct Offered {
    explicit Offered(Span<const EngineSubsystemType> types) noexcept : host(allocator) {
        EngineConfig config;
        config.modules = &rocks::test::ProcessModules();
        started = host.Initialize(config).IsOk();
        ready = started &&
                offer.Offer(rocks::test::ProcessModules().Services().Find<EngineSubsystemCatalog>(),
                            "CatalogTests", types);
    }

    ~Offered() {
        offer.Withdraw();
        if (started) {
            CHECK(host.Shutdown().IsOk());
        }
    }

    SystemAllocator allocator;
    Engine host;
    SubsystemCatalogOffer<EngineSubsystemCatalog> offer;
    bool started = false;
    bool ready = false;
};

EngineConfig ConfigWith(Span<const EngineSubsystemType> listed, bool moduleSubsystems) noexcept {
    EngineConfig config;
    config.modules = &rocks::test::ProcessModules();
    config.subsystems = listed;
    config.moduleSubsystems = moduleSubsystems;
    return config;
}

} // namespace

// 올린 항목은 moduleSubsystems를 켠 Engine에만 생기고, 의존 순서로 시작한다.
TEST(EngineSubsystemCatalog_CollectsOffers) {
    Offered offered(OfferedTypes);
    REQUIRE(offered.ready);
    for (const bool collects : {false, true}) {
        Engine engine(offered.allocator);
        REQUIRE(engine.Initialize(ConfigWith(ListedTypes, collects)));
        const OfferedSubsystem* subsystem = engine.GetSubsystem<OfferedSubsystem>();
        CHECK((subsystem != nullptr) == collects);
        CHECK(!collects || subsystem->sawListed);
        CHECK(engine.Shutdown().IsOk());
    }
}

// 필수 의존을 고르지 않은 호스트에서는 그 항목만 빠진다.
TEST(EngineSubsystemCatalog_SkipsOffersWithoutTheirDependency) {
    Offered offered(OfferedTypes);
    REQUIRE(offered.ready);
    Engine engine(offered.allocator);
    REQUIRE(engine.Initialize(ConfigWith({}, true)));
    CHECK(engine.GetSubsystem<OfferedSubsystem>() == nullptr);
    CHECK(engine.Shutdown().IsOk());
}

// 설정 목록과 모듈이 같은 Subsystem을 주면 시작하지 않는다.
TEST(EngineSubsystemCatalog_RejectsListedDuplicate) {
    Offered offered(ListedTypes);
    REQUIRE(offered.ready);
    Engine engine(offered.allocator);
    auto initialized = engine.Initialize(ConfigWith(ListedTypes, true));
    CHECK(!initialized && initialized.Error() == ErrorCode::InvalidArgument);
}

} // namespace engine_subsystem_catalog_tests_file
