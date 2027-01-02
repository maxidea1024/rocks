#include "../../../Runtime/AssetRuntime/Tests/AssetTestSupport.h"

#include <LevelAssetsEditor/SavedInstanceSource.h>
#include <LevelAssetsEditor/SavedInstanceSourceRegistry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Object/NativeClass.h>
#include <TestSupport/NFailAllocator.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/CookedComponentFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 저장한 인스턴스를 내는 소스의 표 시험이다(Docs/Design/Ignis 14.8.11절): 넣기, 겹침, 빼기, 파생
// 타입이 가장 가까운 base의 소스를 쓰는 것, 호스트 서비스로 찾기, 할당 실패.
using namespace rocks;
namespace saved_instance_source_registry_tests_file {

using namespace rocks::asset_test;
using world_fixture::CookedEditorPayloadComponent;
using world_fixture::CookedPayloadChildComponent;
using world_fixture::CookedPayloadComponent;

namespace {

// 표가 어느 소스를 돌려주는지만 본다.
class EmptySource final : public SavedInstanceSource {
public:
    Result<void> ListGroups(const SavedInstanceInput&,
                            SavedInstanceGroups&) const noexcept override {
        return Result<void>::Success();
    }

    Result<void> ReadInstances(const SavedInstanceInput&, const SavedInstanceGroup&, uint32, uint32,
                               SavedInstances&) const noexcept override {
        return Result<void>::Success();
    }
};

// type의 소스가 expected인지다.
bool Finds(const SavedInstanceSourceRegistry& registry, AssetEnv& env, TypeId type,
           const SavedInstanceSource* expected) noexcept {
    auto found = registry.Find(env.types, type);
    return found && found.Value() == expected;
}

} // namespace

TEST(SavedInstanceSourceRegistry_DerivedTypesUseTheNearestBase) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    const TypeId base = ObjectTypeIdOf<CookedPayloadComponent>();
    const TypeId child = ObjectTypeIdOf<CookedPayloadChildComponent>();
    const TypeId sibling = ObjectTypeIdOf<CookedEditorPayloadComponent>();
    SavedInstanceSourceRegistry registry(env.allocator);
    const EmptySource first;
    const EmptySource second;
    CHECK(Finds(registry, env, child, nullptr));

    REQUIRE(registry.Add(base, first));
    CHECK(registry.Add(base, second).Error() == ErrorCode::AlreadyExists);
    CHECK(registry.Add(TypeId{}, second).Error() == ErrorCode::InvalidArgument);
    CHECK(registry.Count() == 1);
    CHECK(Finds(registry, env, base, &first) && Finds(registry, env, child, &first));
    CHECK(Finds(registry, env, ObjectTypeIdOf<Component>(), nullptr));

    // 파생 타입에 따로 넣으면 그것만 바뀐다.
    REQUIRE(registry.Add(child, second));
    CHECK(Finds(registry, env, child, &second) && Finds(registry, env, sibling, &first));
    CHECK(registry.Remove(base) && !registry.Remove(base) && registry.Count() == 1);
    CHECK(Finds(registry, env, child, &second) && Finds(registry, env, sibling, nullptr));
    CHECK(registry.Remove(child) && registry.Count() == 0);

    // 등록되지 않은 타입은 오류다.
    CHECK(!registry.Find(env.types, TypeId{0x7777, 0x7777}));
}

TEST(SavedInstanceSourceRegistry_IsFoundAsAHostService) {
    SystemAllocator allocator;
    static constexpr ModuleTableRow Rows[] = {
        {"Probe",
         +[]() noexcept -> const ModuleEntry& {
             static constexpr ModuleEntry entry =
                 rocks::detail::MakeModuleEntry<DefaultModuleImplementation>("Probe");
             return entry;
         },
         nullptr, 0, LoadingPhase::None, false}};
    auto loader = ModuleLoader::TryCreate(allocator, ModuleTable(Rows));
    REQUIRE(loader);
    HostServices& services = loader.Value()->Services();
    CHECK(services.Find<SavedInstanceSourceRegistry>() == nullptr);
    SavedInstanceSourceRegistry registry(allocator);
    REQUIRE(services.Register(registry));
    CHECK(services.Find<SavedInstanceSourceRegistry>() == &registry);
    CHECK(services.Unregister(registry));
}

TEST(SavedInstanceSourceRegistry_AllocationFailureKeepsTheTable) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    SavedInstanceSourceRegistry registry(failing);
    const EmptySource source;
    failing.FailOnAttempt(1);
    CHECK(registry.Add(TypeId{1, 1}, source).Error() == ErrorCode::OutOfMemory);
    failing.DisableFailure();
    CHECK(registry.Count() == 0);
    REQUIRE(registry.Add(TypeId{1, 1}, source));
    CHECK(registry.Count() == 1);
}

} // namespace saved_instance_source_registry_tests_file
