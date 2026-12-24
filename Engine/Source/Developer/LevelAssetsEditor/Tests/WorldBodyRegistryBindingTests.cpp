#include "RecordingRegistryBinder.h"

#include <Core/Memory/SystemAllocator.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <WorldBody/WorldBodyRegistryBinding.h>
#include <WorldBody/WorldBodyTypes.h>

// 본문 임시 Registry 묶음(WorldBodyRegistryBinding)의 시험이다(Docs/Design/ScriptRuntime/
// 54-EI11.ko.md 54.3절): 걸린 binder로 한 번 묶고 한 번 풀며, binder가 없으면 아무 일도 하지 않고,
// Bind 실패는 풀지 않고, Shutdown이 실패하면 풀지 않고 남긴다.
using namespace rocks;
using registry_binder_test::HungRegistryBinder;
using registry_binder_test::RecordingRegistryBinder;

namespace world_body_registry_binding_tests_file {

namespace {

constexpr Guid BindingAsset{0x57425242ull, 1};
constexpr uint64 BindingContextHigh = 0x57425242ull;
constexpr TypeId BindingUnknownType{0x57425242ull, 9};

} // namespace

TEST(WorldBodyRegistryBinding_BindsAndReleasesOnce) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    RecordingRegistryBinder binder;
    HungRegistryBinder hung(types, binder);
    REQUIRE(hung.ready);
    ObjectRegistry registry(allocator, types, {BindingContextHigh, 1});
    WorldBodyRegistryBinding binding("Level", BindingAsset, "testing");
    CHECK(!binding.IsBound());
    REQUIRE(binding.Bind(registry));
    CHECK(binding.IsBound());
    CHECK(binder.binds == 1u && binder.bindRegistry == &registry);

    // 둘째 Bind는 거절하고 앞 묶음이 남는다.
    CHECK(binding.Bind(registry).Error() == ErrorCode::InvalidArgument);
    CHECK(binding.IsBound() && binder.binds == 1u);
    const auto closed = registry.Shutdown(registry.OwnerAccess());
    REQUIRE(closed);
    binding.Release(closed.IsOk());
    CHECK(!binding.IsBound());
    CHECK(binder.releases == 1u && binder.releaseMatches);
    binding.Release(true);
    CHECK(binder.releases == 1u);
}

TEST(WorldBodyRegistryBinding_NoBinderDoesNothing) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ObjectRegistry registry(allocator, types, {BindingContextHigh, 2});
    WorldBodyRegistryBinding binding("Prefab", "/Game/Prefabs/Door", "testing");
    REQUIRE(binding.Bind(registry));
    CHECK(!binding.IsBound());
    REQUIRE(registry.Shutdown(registry.OwnerAccess()));
    binding.Release(true);
}

TEST(WorldBodyRegistryBinding_FailuresNeverRelease) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    RecordingRegistryBinder binder;
    HungRegistryBinder hung(types, binder);
    REQUIRE(hung.ready);
    ObjectRegistry registry(allocator, types, {BindingContextHigh, 3});
    WorldBodyRegistryBinding binding("Level", BindingAsset, "testing");
    binder.bindError = ErrorCode::Busy;
    CHECK(binding.Bind(registry).Error() == ErrorCode::Busy);
    CHECK(!binding.IsBound());
    binding.Release(true);
    CHECK(binder.binds == 1u && binder.releases == 0u);

    // 닫지 못한 Registry는 묶인 채 남긴다(runtime을 먼저 없애면 남은 객체가 깨진다).
    binder.bindError = ErrorCode::None;
    REQUIRE(binding.Bind(registry));
    binding.Release(false);
    CHECK(!binding.IsBound());
    CHECK(binder.binds == 2u && binder.releases == 0u && binder.bound);
    REQUIRE(registry.Shutdown(registry.OwnerAccess()));
}

// 묶어야 만들 수 있는 타입이 본문에 있을 때만 묶는다. binder가 없으면 묶을 것도 없다.
TEST(WorldBodyRegistryBinding_NeededOnlyWithBinder) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    WorldBodyType row;
    row.type = BindingUnknownType;
    const Span<const WorldBodyType> rows(&row, 1);
    CHECK(!WorldBodyNeedsBinding(types, rows));
    RecordingRegistryBinder binder;
    HungRegistryBinder hung(types, binder);
    REQUIRE(hung.ready);
    CHECK(WorldBodyNeedsBinding(types, rows));
    CHECK(!WorldBodyNeedsBinding(types, Span<const WorldBodyType>()));
}

} // namespace world_body_registry_binding_tests_file
