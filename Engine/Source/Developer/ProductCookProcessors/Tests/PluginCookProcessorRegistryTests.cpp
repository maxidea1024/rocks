#include <AssetCooker/CookProcessor.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Object/TypeRegistry.h>
#include <ProductCookProcessors/ProductCookProcessors.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 플러그인 쿠킹 처리기 묶음 목록 시험이다(Docs/Design/BuildTargets 3.13절): 제품 묶음마다 따로
// 만드는 것, 순서, 처음 실패에서 멈춤, 타입 놓기, 호스트 서비스로 찾기, 할당 실패.
namespace rocks::test::plugin_cook_processor_registry_tests_file {

namespace {

// 만든 묶음이 한 일을 적는 곳이다.
struct CookRecord {
    uint32 made = 0;
    uint32 registered = 0;
    uint32 released = 0;
    uint32 destroyed = 0;
    ProductCookProcessors* product = nullptr;
    CookProcessorTable* table = nullptr;
    ErrorCode error = ErrorCode::None;
};

class RecordingSet final : public PluginCookProcessorSet {
public:
    explicit RecordingSet(CookRecord& record) noexcept : record_(&record) {
        ++record.made;
    }

    ~RecordingSet() override {
        ++record_->destroyed;
    }

    Result<void> Register(ProductCookProcessors& product,
                          CookProcessorTable& table) noexcept override {
        ++record_->registered;
        record_->product = &product;
        record_->table = &table;
        return record_->error == ErrorCode::None ? Result<void>::Success()
                                                 : Result<void>::Failure(record_->error);
    }

    void ReleaseTypes() noexcept override {
        ++record_->released;
    }

private:
    CookRecord* record_;
};

Result<UniquePtr<PluginCookProcessorSet>> MakeSet(void* state, Allocator& allocator) noexcept {
    using Out = Result<UniquePtr<PluginCookProcessorSet>>;
    auto made = UniquePtr<RecordingSet>::TryMake(allocator, *static_cast<CookRecord*>(state));
    return made ? Out::Success(UniquePtr<PluginCookProcessorSet>(Move(made.Value())))
                : Out::Failure(made.Error());
}

const ModuleEntry& ProbeEntry() noexcept {
    static constexpr ModuleEntry entry =
        rocks::detail::MakeModuleEntry<DefaultModuleImplementation>("Probe");
    return entry;
}

constexpr ModuleTableRow Rows[] = {{"Probe", &ProbeEntry, nullptr, 0, LoadingPhase::None, false}};

} // namespace

TEST(PluginCookProcessorRegistry_MakesASetForEachProduct) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    PluginCookProcessorRegistry registry(allocator);
    CookRecord a;
    CookRecord b;
    REQUIRE(registry.Add("A", &MakeSet, &a));
    REQUIRE(registry.Add("B", &MakeSet, &b));
    CHECK(registry.Add("A", &MakeSet, &b).Error() == ErrorCode::AlreadyExists &&
          registry.Add("", &MakeSet, &b).Error() == ErrorCode::InvalidArgument &&
          registry.Add("C", nullptr, &b).Error() == ErrorCode::InvalidArgument &&
          registry.Count() == 2);
    {
        ProductCookProcessors first(allocator, nullptr);
        ProductCookProcessors second(allocator, nullptr);
        DefaultCookProcessor fallback;
        CookProcessorTable table(allocator, types, fallback);
        REQUIRE(registry.RegisterAll(first, table));
        CHECK(a.product == &first && a.table == &table && first.pluginSets.Size() == 2);
        REQUIRE(registry.RegisterAll(second, table));
        CHECK(a.product == &second && a.made == 2 && b.made == 2 && b.registered == 2);
        ReleaseProductCookTypes(first);
        CHECK(a.released == 1 && b.released == 1);
        // 빼도 이미 만든 묶음은 제품 묶음이 갖는다.
        CHECK(registry.Remove("A") && !registry.Remove("A") && registry.Count() == 1);
        CHECK(a.destroyed == 0);
    }

    CHECK(a.destroyed == 2 && b.destroyed == 2);

    // 처음 실패한 묶음에서 멈춘다.
    REQUIRE(registry.Add("A", &MakeSet, &a));
    b.error = ErrorCode::Unsupported;
    ProductCookProcessors product(allocator, nullptr);
    DefaultCookProcessor fallback;
    CookProcessorTable table(allocator, types, fallback);
    CHECK(registry.RegisterAll(product, table).Error() == ErrorCode::Unsupported);
    CHECK(b.made == 3 && a.made == 2);
    CHECK(types.Shutdown());
}

TEST(PluginCookProcessorRegistry_IsFoundAsAHostService) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    {
        auto loader = ModuleLoader::TryCreate(allocator, ModuleTable(Rows));
        REQUIRE(loader);
        ModuleLoader& modules = *loader.Value();
        ProductCookProcessors product(allocator, nullptr);
        DefaultCookProcessor fallback;
        CookProcessorTable table(allocator, types, fallback);
        REQUIRE(RegisterPluginCookProcessors(modules, product, table));
        CHECK(product.pluginSets.IsEmpty());

        PluginCookProcessorRegistry registry(allocator);
        CookRecord a;
        REQUIRE(registry.Add("A", &MakeSet, &a));
        REQUIRE(modules.Services().Register(registry));
        REQUIRE(RegisterPluginCookProcessors(modules, product, table));
        CHECK(a.registered == 1 && a.product == &product);
        CHECK(modules.Services().Unregister(registry));
        product.pluginSets.Clear();
    }

    CHECK(types.Shutdown());
}

TEST(PluginCookProcessorRegistry_AllocationFailures) {
    SystemAllocator system;
    TypeRegistry types(system);
    PluginCookProcessorRegistry registry(system);
    CookRecord record;
    REQUIRE(registry.Add("A", &MakeSet, &record));
    NFailAllocator failing(system);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        ProductCookProcessors product(failing, nullptr);
        DefaultCookProcessor fallback;
        CookProcessorTable table(system, types, fallback);
        failing.FailOnAttempt(attempt);
        auto registered = registry.RegisterAll(product, table);
        const bool triggered = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!triggered) {
            CHECK(registered);
            break;
        }

        CHECK(!registered && registered.Error() == ErrorCode::OutOfMemory &&
              product.pluginSets.IsEmpty());
        ++failures;
    }

    CHECK(failures > 0 && record.registered == 1 && record.made == record.destroyed);
    CHECK(types.Shutdown());
}

} // namespace rocks::test::plugin_cook_processor_registry_tests_file
