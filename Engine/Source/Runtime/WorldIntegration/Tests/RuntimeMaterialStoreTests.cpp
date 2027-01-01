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

// 삽입 텍스처 값만 지우기, 쓰는지 묻기, 텍스처가 바뀔 때만 오르는 textureVersion이다. optional은
// 값과 함께 적힌다.
TEST(WorldIntegration_RuntimeMaterialStoreLaneTextures) {
    SystemAllocator allocator;
    ParentMaterial parent(allocator);
    REQUIRE(parent.ready);
    RuntimeMaterialStore store(allocator);
    auto made = store.Create(ParentAsset);
    REQUIRE(made);
    const RuntimeMaterialId id = made.Value();
    const RuntimeMaterialParameter weights = parent.Named("Weights");
    const RuntimeMaterialParameter detail = parent.Named("Detail");
    const RuntimeMaterialParameter wetness = parent.Named("Wetness");
    const render::RenderHandle lane{SlotHandle{70, 3}};

    REQUIRE(store.SetScalar(id, wetness, 0.5f, true));
    CHECK(store.FindValue(id, wetness)->optional && store.Find(id)->textureVersion == 0);
    REQUIRE(store.SetTexture(id, weights, RuntimeMaterialTexture(lane, LaneExtent)));
    REQUIRE(store.SetTexture(id, detail, RuntimeMaterialTexture(FirstTexture)));
    const uint64 textures = store.Find(id)->textureVersion;
    CHECK(textures == 2 && store.UsesLaneTexture(lane));
    CHECK(!store.UsesLaneTexture(render::RenderHandle{SlotHandle{70, 4}}));
    REQUIRE(store.SetScalar(id, wetness, 0.75f));
    CHECK(store.Find(id)->textureVersion == textures);
    CHECK(!store.FindValue(id, wetness)->optional);

    // 가리키는 값이 하나라도 남으면 쓰는 것이다: 옮겨 적은 값, 두 칸, 지우기, 마지막 사용자 놓기.
    auto other = store.Create(ParentAsset);
    REQUIRE(other);
    REQUIRE(store.CopyValues(id, other.Value()));
    REQUIRE(store.CopyValues(id, other.Value()));
    REQUIRE(store.SetTexture(id, weights, RuntimeMaterialTexture(FirstTexture)));
    CHECK(store.UsesLaneTexture(lane));
    REQUIRE(store.SetTexture(other.Value(), detail, RuntimeMaterialTexture(lane, LaneExtent)));
    REQUIRE(store.Clear(other.Value(), weights));
    CHECK(store.UsesLaneTexture(lane));
    REQUIRE(store.SetScalar(other.Value(), detail, 1.0f));
    CHECK(!store.UsesLaneTexture(lane));
    REQUIRE(store.SetTexture(other.Value(), weights, RuntimeMaterialTexture(lane, LaneExtent)));
    REQUIRE(store.ClearAll(other.Value()));
    CHECK(!store.UsesLaneTexture(lane));
    REQUIRE(store.SetTexture(other.Value(), weights, RuntimeMaterialTexture(lane, LaneExtent)));
    REQUIRE(store.Release(other.Value()));
    CHECK(!store.UsesLaneTexture(lane));
    REQUIRE(store.SetTexture(id, weights, RuntimeMaterialTexture(lane, LaneExtent)));
    CHECK(store.UsesLaneTexture(lane));

    const uint64 version = store.Find(id)->version;
    store.DropLaneTextures();
    CHECK(store.FindValue(id, weights) == nullptr && !store.UsesLaneTexture(lane));
    CHECK(store.FindValue(id, detail) != nullptr && store.FindValue(id, wetness) != nullptr);
    CHECK(store.Find(id)->version > version && store.Find(id)->textureVersion > textures);
    const uint64 dropped = store.Find(id)->version;
    store.DropLaneTextures();
    CHECK(store.Find(id)->version == dropped);
}

// 글꼴 페이지: 이름 값과 따로 있고, 옮겨 적기·지우기·삽입 텍스처의 사용 수에 함께 든다.
TEST(WorldIntegration_RuntimeMaterialStoreFontPage) {
    SystemAllocator allocator;
    ParentMaterial parent(allocator);
    REQUIRE(parent.ready);
    RuntimeMaterialStore store(allocator);
    auto made = store.Create(ParentAsset);
    auto copy = store.Create(ParentAsset);
    REQUIRE((made && copy));
    const RuntimeMaterialId id = made.Value();
    const RuntimeMaterialId other = copy.Value();
    const RuntimeMaterialParameter weights = parent.Named("Weights");
    const auto page = [&](RuntimeMaterialId material) noexcept {
        const RuntimeMaterialStore::Record* record = store.Find(material);
        return record->hasFontPage ? record->fontPage.texture : RuntimeMaterialTexture{};
    };
    CHECK(!store.Find(id)->hasFontPage);
    REQUIRE(store.SetFontPage(id, RuntimeMaterialTexture(FirstTexture)));
    CHECK(page(id).asset == FirstTexture && store.Find(id)->values.IsEmpty());
    CHECK(store.Find(id)->version == 1 && store.Find(id)->textureVersion == 1);
    REQUIRE(store.SetFontPage(id, RuntimeMaterialTexture(FirstTexture)));
    CHECK(store.Find(id)->version == 1);
    // 없음(null)도 정한 값이다.
    REQUIRE(store.SetFontPage(id, RuntimeMaterialTexture{}));
    CHECK(store.Find(id)->hasFontPage && store.Find(id)->version == 2);

    // 이름으로 지우면 페이지는 남는다.
    REQUIRE(store.SetFontPage(id, RuntimeMaterialTexture(SecondTexture)));
    REQUIRE(store.SetTexture(id, weights, RuntimeMaterialTexture(FirstTexture)));
    REQUIRE(store.Clear(id, weights));
    CHECK(page(id).asset == SecondTexture);

    REQUIRE(store.CopyValues(id, other));
    CHECK(page(other).asset == SecondTexture);
    REQUIRE(store.ClearFontPage(id));
    const uint64 version = store.Find(id)->version;
    CHECK(!store.Find(id)->hasFontPage);
    REQUIRE(store.ClearFontPage(id));
    CHECK(store.Find(id)->version == version);
    // 원본에 없으면 사본에서도 없어진다.
    REQUIRE(store.CaptureValues(id, other));
    CHECK(!store.Find(other)->hasFontPage);

    // 삽입 텍스처: 두 머티리얼이 쓰는 동안 남고, 지우기·놓기·연결 끊기가 모두 센다.
    const render::RenderHandle lane{SlotHandle{70, 3}};
    const RuntimeMaterialTexture inserted(lane, LaneExtent);
    REQUIRE(store.SetFontPage(id, inserted));
    REQUIRE(store.CopyValues(id, other));
    REQUIRE(store.CopyValues(id, other));
    REQUIRE(store.ClearAll(id));
    CHECK(!store.Find(id)->hasFontPage && store.UsesLaneTexture(lane));
    REQUIRE(store.SetFontPage(other, RuntimeMaterialTexture(FirstTexture)));
    CHECK(!store.UsesLaneTexture(lane));
    REQUIRE(store.SetFontPage(other, inserted));
    REQUIRE(store.Release(other));
    CHECK(!store.UsesLaneTexture(lane));
    REQUIRE(store.SetFontPage(id, inserted));
    const uint64 textures = store.Find(id)->textureVersion;
    store.DropLaneTextures();
    CHECK(!store.Find(id)->hasFontPage && !store.UsesLaneTexture(lane));
    CHECK(store.Find(id)->textureVersion == textures + 1);

    auto unknown = store.SetFontPage(RuntimeMaterialId{}, RuntimeMaterialTexture(FirstTexture));
    REQUIRE(!unknown);
    CHECK(unknown.Error() == ErrorCode::NotFound);
    CHECK(store.ClearFontPage(other).Error() == ErrorCode::NotFound);
}
