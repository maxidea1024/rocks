#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Material/MaterialModule.h>
#include <Material/ParameterCollection.generated.h>
#include <Material/ParameterCollection.h>
#include <Material/ParameterCollectionFlatten.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

// 파라미터 컬렉션 펼치기 시험이다(Docs/Design/MaterialSystem 9.7절, Docs/Design/Ignis 결정 IGD54):
// UE 배치(깊은 base부터 [scalar 묶음][vector]), 기본값, base override(가까운 것이 이김·없는 id
// 무시·다른 종류 무시), 빈 컬렉션, 오류(null·종류·순환).
using namespace rocks;

namespace parameter_collection_flatten_tests_file {

namespace {

constexpr uint64 PackageBase = 0x7c0;
constexpr usize PackageCount = 5;
constexpr usize BaseScalarCount = 5;
constexpr Guid BaseScalarId{0x7c, 1};
constexpr Guid BaseVectorId{0x7c, 0x20};
constexpr Guid MiddleScalarId{0x7c, 0x30};
constexpr Guid LeafVectorId{0x7c, 0x40};
constexpr Guid UnknownId{0x7c, 0x50};

struct CollectionScene {
    CollectionScene() noexcept {
        ready = env.Ready() && RegisterMaterialTypes(env.modules).IsOk();
    }

    template <typename T>
    ObjectHandle Make(usize slot) noexcept {
        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(),
                               asset_test::FixedId(PackageBase + slot), PackageKind::Editor);
        if (!made) {
            return ObjectHandle{};
        }

        packages[slot] = Move(made.Value());
        return asset_test::Make<T>(registry, GeneratedType<T>::Id(), packages[slot].Handle(), "");
    }

    bool SetBase(ObjectHandle collection, ObjectHandle base) noexcept {
        ObjectRegistry& registry = *env.source;
        return asset_test::WithBorrow<ParameterCollection>(
            registry, collection, [&](ParameterCollection& value) noexcept {
                return registry.SetReference(registry.OwnerAccess(), collection, value.base, base)
                    .IsOk();
            });
    }

    Result<void> Flatten(ObjectHandle collection, FlattenedParameterCollection& out) noexcept {
        ObjectRegistry& registry = *env.source;
        return FlattenParameterCollection(registry, registry.OwnerAccess(), collection, out);
    }

    asset_test::AssetEnv env;
    RootRef<Package> packages[PackageCount];
    bool ready = false;
};

bool AddScalar(ParameterCollection& collection, Guid id, float value) noexcept {
    material::ScalarCollectionParameter parameter;
    parameter.id = id;
    parameter.defaultValue = value;
    return collection.scalars.TryPushBack(parameter).IsOk();
}

bool AddVector(ParameterCollection& collection, Guid id, const LinearColor& value) noexcept {
    material::VectorCollectionParameter parameter;
    parameter.id = id;
    parameter.defaultValue = value;
    return collection.vectors.TryPushBack(parameter).IsOk();
}

bool OverrideScalar(ParameterCollection& collection, Guid id, float value) noexcept {
    material::ScalarCollectionBaseOverride change;
    change.parameterId = id;
    change.value = value;
    return collection.scalarBaseOverrides.TryPushBack(change).IsOk();
}

bool OverrideVector(ParameterCollection& collection, Guid id, const LinearColor& value) noexcept {
    material::VectorCollectionBaseOverride change;
    change.parameterId = id;
    change.value = value;
    return collection.vectorBaseOverrides.TryPushBack(change).IsOk();
}

Guid BaseScalar(usize index) noexcept {
    return Guid{BaseScalarId.high, BaseScalarId.low + index};
}

} // namespace

// base(scalar 다섯 → float4 둘, vector 하나) ← middle(scalar 하나) ← leaf(vector 하나)다. leaf와
// middle이 base의 같은 scalar를 덮으면 leaf가 이긴다.
TEST(MaterialCollection_FlattensInheritedLayoutAndValues) {
    CollectionScene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = *scene.env.source;
    const ObjectHandle base = scene.Make<ParameterCollection>(0);
    const ObjectHandle middle = scene.Make<ParameterCollection>(1);
    const ObjectHandle leaf = scene.Make<ParameterCollection>(2);
    REQUIRE(!base.IsNull() && !middle.IsNull() && !leaf.IsNull());
    REQUIRE(asset_test::WithBorrow<ParameterCollection>(
        registry, base, [&](ParameterCollection& value) noexcept {
            for (usize index = 0; index < BaseScalarCount; ++index) {
                if (!AddScalar(value, BaseScalar(index), static_cast<float>(index + 1))) {
                    return false;
                }
            }

            return AddVector(value, BaseVectorId, LinearColor(0.125f, 0.25f, 0.5f, 1.0f));
        }));
    REQUIRE(asset_test::WithBorrow<ParameterCollection>(
        registry, middle, [&](ParameterCollection& value) noexcept {
            return AddScalar(value, MiddleScalarId, 20.0f) &&
                   OverrideScalar(value, BaseScalar(0), 30.0f) &&
                   OverrideScalar(value, BaseScalar(1), 31.0f) &&
                   OverrideVector(value, BaseVectorId, LinearColor(2.0f, 3.0f, 4.0f, 5.0f));
        }));
    REQUIRE(asset_test::WithBorrow<ParameterCollection>(
        registry, leaf, [&](ParameterCollection& value) noexcept {
            return AddVector(value, LeafVectorId, LinearColor(6.0f, 7.0f, 8.0f, 9.0f)) &&
                   OverrideScalar(value, BaseScalar(0), 40.0f) &&
                   // 같은 id 둘이면 처음 것이다.
                   OverrideScalar(value, BaseScalar(0), 41.0f) &&
                   OverrideScalar(value, MiddleScalarId, 42.0f) &&
                   // 없는 id, scalar id를 vector로 덮기, 자기 항목 덮기는 쓰지 않는다.
                   OverrideScalar(value, UnknownId, 43.0f) &&
                   OverrideVector(value, BaseScalar(2), LinearColor(9.0f, 9.0f, 9.0f, 9.0f)) &&
                   OverrideVector(value, LeafVectorId, LinearColor(1.0f, 1.0f, 1.0f, 1.0f));
        }));
    REQUIRE(scene.SetBase(middle, base) && scene.SetBase(leaf, middle));

    FlattenedParameterCollection flat(scene.env.allocator);
    REQUIRE(scene.Flatten(leaf, flat));
    // base [scalar 4][scalar 1][vector], middle [scalar 1], leaf [vector]다.
    constexpr usize Vectors = 5;
    REQUIRE(flat.vectors.Size() == Vectors);
    REQUIRE(flat.entries.Size() == BaseScalarCount + 3);
    for (usize index = 0; index < BaseScalarCount; ++index) {
        CHECK(flat.entries[index].parameterId == BaseScalar(index));
        CHECK(flat.entries[index].vector == index / 4);
        CHECK(flat.entries[index].component == index % 4);
    }

    CHECK(flat.entries[5].parameterId == BaseVectorId);
    CHECK(flat.entries[5].vector == 2);
    CHECK(flat.entries[5].component == material::MaterialCollectionWholeVector);
    CHECK(flat.entries[6].parameterId == MiddleScalarId);
    CHECK(flat.entries[6].vector == 3);
    CHECK(flat.entries[6].component == 0);
    CHECK(flat.entries[7].parameterId == LeafVectorId);
    CHECK(flat.entries[7].vector == 4);

    CHECK(flat.vectors[0].x == 40.0f);
    CHECK(flat.vectors[0].y == 31.0f);
    CHECK(flat.vectors[0].z == 3.0f);
    CHECK(flat.vectors[0].w == 4.0f);
    CHECK(flat.vectors[1].x == 5.0f);
    // 쓰지 않는 scalar 칸은 0이다.
    CHECK(flat.vectors[1].y == 0.0f && flat.vectors[1].z == 0.0f && flat.vectors[1].w == 0.0f);
    CHECK(flat.vectors[2].x == 2.0f && flat.vectors[2].w == 5.0f);
    CHECK(flat.vectors[3].x == 42.0f);
    CHECK(flat.vectors[4].x == 6.0f && flat.vectors[4].w == 9.0f);

    // 같은 out으로 다시 부르면 앞의 것을 비운다. base 자신은 override를 보지 않는다.
    REQUIRE(scene.Flatten(base, flat));
    REQUIRE(flat.vectors.Size() == 3 && flat.entries.Size() == BaseScalarCount + 1);
    CHECK(flat.vectors[0].x == 1.0f);
    CHECK(flat.vectors[2].x == 0.125f);
}

// 이름과 상속 단계는 항목과 순서가 같다. base와 자식의 같은 이름은 둘 다 남고 단계로 가린다.
TEST(MaterialCollection_FlattensNamesAndLevels) {
    CollectionScene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = *scene.env.source;
    NamePool& names = *registry.Names();
    const Name fog = names.TryIntern("Fog").Value();
    const Name tint = names.TryIntern("Tint").Value();
    const ObjectHandle base = scene.Make<ParameterCollection>(0);
    const ObjectHandle leaf = scene.Make<ParameterCollection>(1);
    REQUIRE(!base.IsNull() && !leaf.IsNull());
    REQUIRE(asset_test::WithBorrow<ParameterCollection>(
        registry, base, [&](ParameterCollection& value) noexcept {
            if (!AddScalar(value, BaseScalar(0), 1.0f) ||
                !AddVector(value, BaseVectorId, LinearColor(1.0f, 1.0f, 1.0f, 1.0f))) {
                return false;
            }

            value.scalars[0].name = fog;
            value.vectors[0].name = tint;
            return true;
        }));
    REQUIRE(asset_test::WithBorrow<ParameterCollection>(
        registry, leaf, [&](ParameterCollection& value) noexcept {
            if (!AddScalar(value, MiddleScalarId, 2.0f)) {
                return false;
            }

            value.scalars[0].name = fog;
            return true;
        }));
    REQUIRE(scene.SetBase(leaf, base));

    FlattenedParameterCollection flat(scene.env.allocator);
    REQUIRE(scene.Flatten(leaf, flat));
    REQUIRE(flat.entries.Size() == 3 && flat.names.Size() == 3 && flat.levels.Size() == 3);
    CHECK(flat.names[0] == fog && flat.levels[0] == 0);
    CHECK(flat.names[1] == tint && flat.levels[1] == 0);
    CHECK(flat.names[2] == fog && flat.levels[2] == 1);

    // 다시 부르면 앞의 것을 비운다.
    REQUIRE(scene.Flatten(base, flat));
    CHECK(flat.names.Size() == 2 && flat.levels.Size() == 2);
}

TEST(MaterialCollection_FlattenFailures) {
    CollectionScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle empty = scene.Make<ParameterCollection>(0);
    const ObjectHandle first = scene.Make<ParameterCollection>(1);
    const ObjectHandle second = scene.Make<ParameterCollection>(2);
    const ObjectHandle texture = scene.Make<Texture2D>(3);
    REQUIRE(!empty.IsNull() && !first.IsNull() && !second.IsNull() && !texture.IsNull());
    REQUIRE(scene.SetBase(first, second) && scene.SetBase(second, first));

    FlattenedParameterCollection flat(scene.env.allocator);
    REQUIRE(scene.Flatten(empty, flat));
    CHECK(flat.vectors.IsEmpty() && flat.entries.IsEmpty());
    CHECK(scene.Flatten(ObjectHandle{}, flat).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.Flatten(texture, flat).Error() == ErrorCode::TypeMismatch);
    CHECK(scene.Flatten(first, flat).Error() == ErrorCode::CorruptData);
}

} // namespace parameter_collection_flatten_tests_file
