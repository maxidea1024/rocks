#include "RuntimeMaterialTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Materials/RuntimeMaterialStore.h>

// 런타임 머티리얼 값 저장소 시험이다(Docs/Design/Terrain 14.4.1절 TNR1c1).
using namespace rocks;
using namespace rocks::test::runtime_material_test_support;

// 만들기·사용자 수·지우기와 번호의 범위다: 지운 번호와 다른 저장소의 번호는 모르는 번호다.
TEST(WorldIntegration_RuntimeMaterialStoreLifetime) {
    SystemAllocator allocator;
    RuntimeMaterialStore store(allocator);
    RuntimeMaterialStore other(allocator);
    CHECK(store.StoreId() != 0 && store.StoreId() != other.StoreId());
    auto none = store.Create(AssetId{});
    REQUIRE(!none);
    CHECK(none.Error() == ErrorCode::InvalidArgument);

    auto made = store.Create(ParentAsset);
    auto foreign = other.Create(ParentAsset);
    REQUIRE((made && foreign));
    const RuntimeMaterialId id = made.Value();
    CHECK(!id.IsNull() && !(id == foreign.Value()));
    REQUIRE(store.Find(id) != nullptr);
    CHECK(store.Find(id)->parent == ParentAsset);
    CHECK(store.Find(foreign.Value()) == nullptr);

    REQUIRE(store.AddUser(id));
    REQUIRE(store.Release(id));
    CHECK(store.Find(id) != nullptr);
    REQUIRE(store.Release(id));
    CHECK(store.Find(id) == nullptr && store.Count() == 0);
    auto stale = store.Release(id);
    REQUIRE(!stale);
    CHECK(stale.Error() == ErrorCode::NotFound);

    // 같은 slot을 다시 써도 옛 번호는 새 머티리얼이 아니다.
    auto again = store.Create(ParentAsset);
    REQUIRE(again);
    CHECK(!(again.Value() == id) && store.Find(id) == nullptr);

    // 에셋과 런타임 머티리얼은 같은 값 안에서 갈린다.
    const SceneMaterialRef asset = ParentAsset;
    const SceneMaterialRef runtime = again.Value();
    CHECK(!asset.IsRuntime() && runtime.IsRuntime() && !(asset == runtime));
    CHECK(SceneMaterialRef{}.IsNull() && !asset.IsNull() && !runtime.IsNull());
}

// 값: 비트가 같으면 version이 그대로고, 바꾸거나 지우면 오른다. 종류가 바뀌면 새 serial이다.
TEST(WorldIntegration_RuntimeMaterialStoreValues) {
    SystemAllocator allocator;
    ParentMaterial parent(allocator);
    REQUIRE(parent.ready);
    RuntimeMaterialStore store(allocator);
    auto made = store.Create(ParentAsset);
    REQUIRE(made);
    const RuntimeMaterialId id = made.Value();
    const RuntimeMaterialParameter wetness = parent.Named("Wetness");

    REQUIRE(store.SetScalar(id, wetness, 0.5f));
    CHECK(store.Find(id)->version == 1);
    REQUIRE(store.SetScalar(id, wetness, 0.5f));
    CHECK(store.Find(id)->version == 1);
    REQUIRE(store.SetScalar(id, wetness, 0.75f));
    CHECK(store.Find(id)->version == 2 && store.Find(id)->values.Size() == 1);
    REQUIRE(store.FindValue(id, wetness) != nullptr);
    CHECK(store.FindValue(id, wetness)->numbers[0] == 0.75);
    const uint32 serial = store.FindValue(id, wetness)->serial;
    REQUIRE(store.SetBool(id, wetness, true));
    CHECK(store.FindValue(id, wetness)->serial != serial);

    // 함수 호출 scope는 키로 찾고 이름 값과 섞이지 않는다.
    const material::ParameterKey& key = parent.parameters[CallWetnessParameter].key;
    REQUIRE(store.SetScalar(id, key, 3.0f));
    CHECK(store.Find(id)->values.Size() == 2);
    REQUIRE(store.FindValue(id, key) != nullptr);
    CHECK(store.FindValue(id, key)->byKey && store.FindValue(id, key)->numbers[0] == 3.0);

    REQUIRE(store.SetTexture(id, parent.Named("Weights"), RuntimeMaterialTexture(FirstTexture)));
    CHECK(store.FindValue(id, parent.Named("Weights"))->texture.asset == FirstTexture);

    auto empty = store.SetScalar(id, RuntimeMaterialParameter(Name{}), 1.0f);
    REQUIRE(!empty);
    CHECK(empty.Error() == ErrorCode::InvalidArgument);
    auto unknown = store.SetScalar(RuntimeMaterialId{}, wetness, 1.0f);
    REQUIRE(!unknown);
    CHECK(unknown.Error() == ErrorCode::NotFound);

    // 값 옮기기는 받는 쪽의 값을 모두 바꾸고 보낸 쪽과 이어지지 않는다.
    auto target = store.Create(ParentAsset);
    REQUIRE(target);
    REQUIRE(store.SetVector(target.Value(), parent.Named("Tint"), LinearColor(1.0f, 0.0f, 0.0f)));
    REQUIRE(store.CopyValues(id, target.Value()));
    CHECK(store.Find(target.Value())->values.Size() == 3);
    CHECK(store.FindValue(target.Value(), parent.Named("Tint")) == nullptr);
    REQUIRE(store.FindValue(target.Value(), key) != nullptr);
    CHECK(store.FindValue(target.Value(), key)->numbers[0] == 3.0);
    REQUIRE(store.SetScalar(id, key, 4.0f));
    CHECK(store.FindValue(target.Value(), key)->numbers[0] == 3.0);

    const uint64 version = store.Find(id)->version;
    REQUIRE(store.Clear(id, parent.Named("Tint")));
    CHECK(store.Find(id)->version == version);
    REQUIRE(store.Clear(id, key));
    CHECK(store.Find(id)->version == version + 1 && store.FindValue(id, key) == nullptr);
    REQUIRE(store.ClearAll(id));
    CHECK(store.Find(id)->values.IsEmpty() && store.Find(id)->version == version + 2);
}
