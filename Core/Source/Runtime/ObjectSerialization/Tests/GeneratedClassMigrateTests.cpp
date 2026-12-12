#include <Base/Compiler.h>
#include <ReflectionTestFixtures/ClassMigrateFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/NativeClass.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>
#include <TestSupport/Test.h>
#include "GraphTestSupport.h"

// 클래스 마이그레이션 등록 칸 시험이다(Docs/Design/Prefab/27-Pf7g0ClassMigrate.ko.md 16.35.3절).
// 생성 ops가 클래스가 직접 선언한 Migrate를 싣는지, graph 로드가 옵션 없이 그 칸으로 옛 버전
// 노드를 올리는지, 리플렉션 파생은 물려받지 않고 native 파생은 물려받는지 본다.
using namespace rocks;
namespace generated_class_migrate_tests_file {

using reflection_fixture::MigrateChild;
using reflection_fixture::MigrateHidden;
using reflection_fixture::MigrateNode;

namespace {

// 조상 배치로 MigrateNode의 필드·버전을 빌리는 native 파생이다.
class NativeMigrateNode final : public MigrateNode {
    ROCKS_NATIVE_TYPE(NativeMigrateNode, MigrateNode, 0x2f7a91c4d05e4b38ull, 0xa61d8e3c7b0f5294ull)
};

// v1 Record가 옛 필드 ID에 담은 count 값이다.
constexpr uint32 LegacyCount = 41;
// 시험 ObjectRegistry의 Guid 발급 seed다.
constexpr Guid MigrateRegistrySeed{0x434d, 1};

// type·version Record 하나(field에 U32 LegacyCount)를 담은 graph다.
Result<Array<uint8>> LegacyGraph(Allocator& allocator, TypeId type, uint32 version,
                                 Guid field) noexcept {
    ArchiveWriter value(allocator);
    if (auto written = value.WriteU32(LegacyCount); !written) {
        return Result<Array<uint8>>::Failure(written.Error());
    }

    RecordBuilder record(allocator, type, version);
    if (auto added = record.AddField(field, WireType::U32, value.View()); !added) {
        return Result<Array<uint8>>::Failure(added.Error());
    }

    auto bytes = record.Build();
    if (!bytes) {
        return Result<Array<uint8>>::Failure(bytes.Error());
    }

    return test::graph::Single(allocator, type, bytes.Value().View());
}

// graph를 읽어 루트의 count를 돌려준다(읽은 객체는 거둔다).
Result<uint32> LoadCount(Allocator& allocator, TypeRegistry& types,
                         Span<const uint8> bytes) noexcept {
    ObjectRegistry objects(allocator, types, MigrateRegistrySeed);
    auto loaded = LoadObjectGraph(allocator, objects, types, objects.OwnerAccess(), bytes);
    if (!loaded) {
        return Result<uint32>::Failure(loaded.Error());
    }

    uint32 count = 0;
    {
        auto object = objects.Resolve<MigrateNode>(objects.OwnerAccess(), loaded.Value().Handle());
        if (!object) {
            return Result<uint32>::Failure(object.Error());
        }

        auto data = object.Value().Get();
        if (!data) {
            return Result<uint32>::Failure(data.Error());
        }

        count = data.Value()->count;
    }

    loaded.Value().Reset();
    if (auto collected = objects.Collect(objects.OwnerAccess()); !collected) {
        return Result<uint32>::Failure(collected.Error());
    }

    return Result<uint32>::Success(count);
}

// MigrateNode의 count 필드 ID다(필드는 count 하나다).
Guid CountFieldId() noexcept {
    return GeneratedType<MigrateNode>::Schema().fields[0].id;
}

} // namespace

TEST(GeneratedClassMigrate_OpsCarryDeclaredMigrate) {
    // 생성 ops는 클래스가 직접 선언한 Migrate만 싣는다(private 포함, 파생은 기반 것을 싣지
    // 않는다).
    CHECK(GeneratedType<MigrateNode>::Ops().migrate == &MigrateNode::Migrate);
    CHECK(GeneratedType<MigrateHidden>::Ops().migrate == MigrateHidden::MigrateAddress());
    CHECK(GeneratedType<MigrateChild>::Ops().migrate == nullptr);

    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(modules));
    auto token = RegisterNativeClass<NativeMigrateNode>(types);
    REQUIRE(token);
    {
        auto node = types.Acquire(TypeIdOf<MigrateNode>());
        auto child = types.Acquire(TypeIdOf<MigrateChild>());
        auto native = types.Acquire(ObjectTypeIdOf<NativeMigrateNode>());
        REQUIRE(node && child && native);
        CHECK(node.Value().Ops().migrate == &MigrateNode::Migrate);
        // 자기 Version을 가진 리플렉션 파생은 물려받지 않는다.
        CHECK(child.Value().Schema().version == 3);
        CHECK(child.Value().Ops().migrate == nullptr);
        // native 파생은 조상 버전과 조상 migrate를 함께 갖는다.
        CHECK(native.Value().Ops().ancestorFieldLayout);
        CHECK(native.Value().Schema().version == 2);
        CHECK(native.Value().Ops().migrate == &MigrateNode::Migrate);
    }
}

TEST(GeneratedClassMigrate_GraphLoadUsesRegisteredMigrate) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(modules));
    auto token = RegisterNativeClass<NativeMigrateNode>(types);
    REQUIRE(token);

    // v1 Record는 옵션 없이 등록 migrate로 올라가고 옛 필드 값이 count로 옮겨진다.
    MigrateNode::migrations = 0;
    auto legacy =
        LegacyGraph(allocator, TypeIdOf<MigrateNode>(), 1, MigrateNode::LegacyCountFieldId);
    REQUIRE(legacy);
    auto count = LoadCount(allocator, types, legacy.Value().View());
    REQUIRE(count);
    CHECK(count.Value() == LegacyCount);
    CHECK(MigrateNode::migrations == 1);
    CHECK(MigrateNode::lastType == TypeIdOf<MigrateNode>());

    // 현재 버전 Record는 migrate를 부르지 않는다.
    auto current = LegacyGraph(allocator, TypeIdOf<MigrateNode>(), 2, CountFieldId());
    REQUIRE(current);
    count = LoadCount(allocator, types, current.Value().View());
    REQUIRE(count);
    CHECK(count.Value() == LegacyCount);
    CHECK(MigrateNode::migrations == 1);

    // native 파생 노드는 물려받은 migrate가 파생 TypeId로 불린다.
    auto native = LegacyGraph(allocator, ObjectTypeIdOf<NativeMigrateNode>(), 1,
                              MigrateNode::LegacyCountFieldId);
    REQUIRE(native);
    count = LoadCount(allocator, types, native.Value().View());
    REQUIRE(count);
    CHECK(count.Value() == LegacyCount);
    CHECK(MigrateNode::migrations == 2);
    CHECK(MigrateNode::lastType == ObjectTypeIdOf<NativeMigrateNode>());

    // migrate 없는 리플렉션 파생의 옛 버전은 Unsupported다(기반 migrate를 쓰지 않는다).
    auto child = LegacyGraph(allocator, TypeIdOf<MigrateChild>(), 2, CountFieldId());
    REQUIRE(child);
    count = LoadCount(allocator, types, child.Value().View());
    CHECK(!count);
    CHECK(count.Error() == ErrorCode::Unsupported);
    CHECK(MigrateNode::migrations == 2);
}

} // namespace generated_class_migrate_tests_file
