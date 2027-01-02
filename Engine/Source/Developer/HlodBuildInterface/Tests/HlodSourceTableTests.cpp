#include <Core/Memory/SystemAllocator.h>
#include <HlodBuildInterface/HlodSourceTable.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 소스 변환 표의 시험이다(Docs/Design/Hlod 4.1절): 가장 가까운 기반 클래스의 변환을 고르고, 등록이
// 없는 종류는 없다고 답한다.
using namespace rocks;
namespace hlod_source_table_tests_file {

namespace {

class NamedConverter final : public HlodSourceConverter {
public:
    explicit NamedConverter(TypeId type) noexcept : type_(type) {
    }

    TypeId ComponentType() const noexcept override {
        return type_;
    }

    Result<bool> Convert(const HlodSourceContext&, ObjectHandle, HlodSource&) noexcept override {
        return Result<bool>::Success(false);
    }

private:
    TypeId type_;
};

// World 타입을 등록한 TypeRegistry다.
struct WorldTypes {
    WorldTypes() noexcept : types(allocator), modules(types, allocator) {
        ready = RegisterWorldTypes(modules).IsOk();
    }

    ~WorldTypes() {
        CHECK(modules.Unregister());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool ready = false;
};

bool Finds(const HlodSourceTable& table, TypeRegistry& types, TypeId type,
           const HlodSourceConverter* expected) noexcept {
    auto found = table.Find(types, type);
    return found && found.Value() == expected;
}

} // namespace

TEST(HlodSourceTable_FindsTheNearestBase) {
    WorldTypes world;
    REQUIRE(world.ready);
    const TypeId scene = GeneratedType<SceneComponent>::Id();
    const TypeId primitive = GeneratedType<PrimitiveComponent>::Id();
    HlodSourceTable table(world.allocator);
    CHECK(Finds(table, world.types, primitive, nullptr));

    // PrimitiveComponent는 SceneComponent의 파생이다.
    NamedConverter ofScene(scene);
    REQUIRE(table.Add(ofScene));
    CHECK(Finds(table, world.types, scene, &ofScene));
    CHECK(Finds(table, world.types, primitive, &ofScene));
    CHECK(Finds(table, world.types, GeneratedType<Component>::Id(), nullptr));

    // 더 가까운 것이 이긴다. 빼면 다시 기반의 것이다.
    NamedConverter ofPrimitive(primitive);
    REQUIRE(table.Add(ofPrimitive));
    CHECK(Finds(table, world.types, primitive, &ofPrimitive));
    CHECK(Finds(table, world.types, scene, &ofScene));
    CHECK(table.Remove(ofPrimitive));
    CHECK(Finds(table, world.types, primitive, &ofScene));
    CHECK(table.Size() == 1);
}

TEST(HlodSourceTable_Refusals) {
    WorldTypes world;
    REQUIRE(world.ready);
    const TypeId scene = GeneratedType<SceneComponent>::Id();
    HlodSourceTable table(world.allocator);
    NamedConverter first(scene);
    NamedConverter second(scene);
    NamedConverter empty(TypeId{});
    REQUIRE(table.Add(first));
    auto taken = table.Add(second);
    CHECK((!taken && taken.Error() == ErrorCode::AlreadyExists));
    auto nameless = table.Add(empty);
    CHECK((!nameless && nameless.Error() == ErrorCode::InvalidArgument));
    // 같은 클래스라도 등록하지 않은 객체는 빼지 않는다.
    CHECK(!table.Remove(second));
    CHECK(Finds(table, world.types, scene, &first));

    // 등록하지 않은 클래스는 "변환이 없음"으로 넘기지 않는다.
    TypeId unknown = scene;
    unknown.low ^= 1;
    CHECK(!table.Find(world.types, unknown));
    CHECK(Finds(table, world.types, TypeId{}, nullptr));
}

TEST(HlodSourceTable_AddKeepsTheTableWhenMemoryRunsOut) {
    WorldTypes world;
    REQUIRE(world.ready);
    test::NFailAllocator failing(world.allocator);
    HlodSourceTable table(failing);
    NamedConverter converter(GeneratedType<SceneComponent>::Id());
    failing.FailOnAttempt(1);
    auto added = table.Add(converter);
    CHECK((!added && added.Error() == ErrorCode::OutOfMemory && table.Size() == 0));
}

} // namespace hlod_source_table_tests_file
