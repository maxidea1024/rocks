// 메시를 놓은 레벨과 prefab이 알린 정점 입력의 유도 시험이다(Docs/Design/MaterialSystem 8.4절 개정
// 179): 레벨 태그의 에셋이 머티리얼, 그 인스턴스, 그것을 쓰는 메시면 SplineMesh가 사용 대상이 되고,
// prefab 태그는 prefab이 Hard로 참조하는 것으로 본다. 관계없는 에셋과 static 변형의 사용은 들지
// 않으며, 에셋 id가 아닌 값은 실패한다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialCookProcessorTestSupport.h"

#include <AssetNugget/NuggetKey.h>
#include <Base/InitializerList.h>
#include <MaterialSchema/VertexInputUsage.h>

namespace rocks::material_cook_test::material_placed_usage_tests_file {

using asset_fixture::TestAsset;

namespace {

constexpr uint64 PlacedMaterialId = 0xa10;
constexpr uint64 PlacedOtherMaterialId = 0xa11;
constexpr uint64 PlacedInstanceId = 0xa12;
constexpr uint64 PlacedVariantId = 0xa13;
constexpr uint64 PlacedMeshId = 0xa14;
constexpr uint64 PlacedInstanceMeshId = 0xa15;
constexpr uint64 PlacedVariantMeshId = 0xa16;
constexpr uint64 PlacedPlacerId = 0xa17;
constexpr uint64 PlacedMissingId = 0xa18;
constexpr StringView PlacedMeshInput = "TestMesh";

// label이 태그의 key, note가 값이다. label이 비면 태그가 없다.
Result<void> PlacedUsageTags(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
    auto borrow = context.registry.Resolve<TestAsset>(context.access, context.object);
    auto asset = borrow ? borrow.Value().Get() : Result<TestAsset*>::Failure(borrow.Error());
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    const TestAsset& value = *asset.Value();
    return value.label.IsEmpty() ? Result<void>::Success()
                                 : sink.Add(value.label.View(), value.note.View());
}

// 머티리얼 둘, 첫 머티리얼의 인스턴스와 static 변형, 그 셋을 하나씩 쓰는 메시, 메시를 놓는 패키지
// 하나다. 메시와 놓는 패키지는 TestAsset이 대신한다.
struct PlacedUsageScene {
    PlacedUsageScene() noexcept
        : root("material-placed-usage"), project(scene.env.allocator, root.Root()),
          hooks(scene.env.allocator, scene.env.types), tokens(scene.env.allocator),
          derived(scene.env.allocator) {
        Allocator& allocator = scene.env.allocator;
        if (!scene.ready || !root.made || !project.ready || !project.files.Ready() ||
            !project.Rebuild() || !lock.Acquire(project.layout, 0)) {
            return;
        }

        auto tags = hooks.Register(GeneratedType<TestAsset>::Id(),
                                   AssetTypeHooks{&PlacedUsageTags, nullptr, nullptr, nullptr});
        if (!tags || !tokens.TryPushBack(Move(tags.Value())) ||
            !RegisterMaterialAssetHooks(hooks, tokens)) {
            return;
        }

        EditorPackageSetConfig config = editor_set_test::Config(scene.env, project);
        config.hooks = &hooks;
        auto made = UniquePtr<EditorPackageSet>::TryMake(allocator, allocator, config);
        if (!made || !made.Value()->Initialize()) {
            return;
        }

        set = Move(made.Value());
        scene.editing = &set->Registry();
        ready =
            AddMaterial(PlacedMaterialId, "/Game/Placed") &&
            AddMaterial(PlacedOtherMaterialId, "/Game/PlacedOther") &&
            AddInstance(PlacedInstanceId, "/Game/PlacedInstance", false) &&
            AddInstance(PlacedVariantId, "/Game/PlacedVariant", true) &&
            AddMesh(PlacedMeshId, "/Game/PlacedMesh", PlacedMaterialId) &&
            AddMesh(PlacedInstanceMeshId, "/Game/PlacedInstanceMesh", PlacedInstanceId) &&
            AddMesh(PlacedVariantMeshId, "/Game/PlacedVariantMesh", PlacedVariantId) &&
            !Create(PlacedPlacerId, "/Game/PlacedPlacer", GeneratedType<TestAsset>::Id()).IsNull();
    }

    ObjectHandle Create(uint64 id, StringView path, TypeId type) noexcept {
        auto logical = ParseLogicalPath(scene.env.allocator, path);
        return logical && set->Create(logical.Value(), type, asset_test::FixedId(id)).IsOk()
                   ? editor_set_test::RepresentativeOf(*set, id)
                   : ObjectHandle{};
    }

    bool Store(uint64 id) noexcept {
        return set->Save(asset_test::FixedId(id), lock, EditorSaveOptions{}).IsOk();
    }

    bool AddMaterial(uint64 id, StringView path) noexcept {
        const ObjectHandle material = Create(id, path, GeneratedType<Material>::Id());
        return !material.IsNull() && scene.BuildGraph(material, false) && Store(id);
    }

    bool AddInstance(uint64 id, StringView path, bool isVariant) noexcept {
        const ObjectHandle instance = Create(id, path, GeneratedType<MaterialInstance>::Id());
        const ObjectHandle parent = editor_set_test::RepresentativeOf(*set, PlacedMaterialId);
        return !instance.IsNull() &&
               asset_test::WithBorrow<MaterialInstance>(
                   set->Registry(), instance,
                   [&](MaterialInstance& value) noexcept {
                       if (isVariant) {
                           material::StaticSwitchOverride flag(
                               value.staticSwitchOverrides.GetAllocator());
                           if (!value.staticSwitchOverrides.TryPushBack(Move(flag))) {
                               return false;
                           }
                       }

                       return set->Registry()
                           .SetReference(set->Access(), instance, value.parent, parent)
                           .IsOk();
                   }) &&
               Store(id);
    }

    bool AddMesh(uint64 id, StringView path, uint64 material) noexcept {
        return !Create(id, path, GeneratedType<TestAsset>::Id()).IsNull() &&
               Fill(id, material::VertexInputTypeTagKey, PlacedMeshInput, material);
    }

    // TestAsset id의 태그와 Hard 참조 하나(0이면 없음)를 바꾸어 저장한다.
    bool Fill(uint64 id, StringView key, StringView text, uint64 target) noexcept {
        const ObjectHandle asset = editor_set_test::RepresentativeOf(*set, id);
        const ObjectHandle referenced =
            target != 0 ? editor_set_test::RepresentativeOf(*set, target) : ObjectHandle{};
        return (target == 0 || !referenced.IsNull()) &&
               asset_test::WithBorrow<TestAsset>(
                   set->Registry(), asset,
                   [&](TestAsset& value) noexcept {
                       return value.label.TryAssign(key).IsOk() &&
                              value.note.TryAssign(text).IsOk() &&
                              set->Registry()
                                  .SetReference(set->Access(), asset, value.hard, referenced)
                                  .IsOk();
                   }) &&
               Store(id);
    }

    // 레벨처럼 휘어 놓은 에셋 하나를 알린다.
    bool PlaceInLevel(uint64 bent) noexcept {
        StringBuilder<> text(scene.env.allocator);
        return text.TryAppendFormat("{}", asset_test::FixedId(bent)).IsOk() &&
               Fill(PlacedPlacerId, material::SplineMeshAssetTagKey, text.View(), 0);
    }

    // 휘는 메시가 있는 prefab처럼 타입 이름을 알리고 target을 Hard로 참조한다(0이면 없음).
    bool PlaceInPrefab(uint64 target) noexcept {
        return Fill(PlacedPlacerId, material::MeshVertexInputTypeTagKey,
                    material::SplineMeshVertexInputName, target);
    }

    // material의 유도 목록에 name이 있는지다. 유도가 실패하면 거짓이고 시험이 실패한다.
    bool Derives(uint64 material, StringView name = material::SplineMeshVertexInputName) noexcept {
        const auto listed =
            DeriveMaterialVertexInputs(project.index, asset_test::FixedId(material), derived);
        CHECK(listed);
        usize found = 0;
        for (const String& one : derived) {
            found += one.View() == name ? 1u : 0u;
        }

        CHECK(found <= 1);
        return found == 1;
    }

    // material의 너겟 키에 들어가는 유도 입력의 해시다. 유도가 없으면 0이다.
    ContentHash DerivedKey(uint64 material) noexcept {
        MaterialCookProcessor processor(
            scene.env.allocator, Span<const shader::ShaderFormatFacts>(scene.formats), nullptr);
        auto entry = project.index.FindById(asset_test::FixedId(material));
        NuggetKeyWriter writer;
        auto wrote = entry ? processor.WriteDerivedKey(writer, *entry.Value(), project.index)
                           : Result<bool>::Failure(ErrorCode::NotFound);
        CHECK(wrote);
        if (!wrote || !wrote.Value()) {
            return ContentHash{};
        }

        auto key = writer.Finish();
        CHECK(key);
        return key ? key.Value() : ContentHash{};
    }

    ProcessorScene scene;
    asset_database_test::TempProject root;
    editor_set_test::Project project;
    AssetDatabaseLock lock;
    AssetTypeHookTable hooks;
    Array<AssetTypeHookRegistration> tokens;
    UniquePtr<EditorPackageSet> set;
    Array<String> derived;
    bool ready = false;
};

} // namespace

// 레벨 태그의 에셋이 머티리얼 자신, 인스턴스, 그 둘 가운데 하나를 쓰는 메시면 유도에 든다. 다른
// 머티리얼과 색인에 없는 에셋은 아니다.
TEST(MaterialCook_PlacedUsageOfLevels) {
    PlacedUsageScene scene;
    REQUIRE(scene.ready);
    CHECK(!scene.Derives(PlacedMaterialId));
    CHECK(scene.Derives(PlacedMaterialId, PlacedMeshInput));

    for (const uint64 bent :
         {PlacedMaterialId, PlacedInstanceId, PlacedMeshId, PlacedInstanceMeshId}) {
        REQUIRE(scene.PlaceInLevel(bent));
        CHECK(scene.Derives(PlacedMaterialId));
        // 메시가 알린 입력은 그대로다.
        CHECK(scene.Derives(PlacedMaterialId, PlacedMeshInput));
        CHECK(!scene.Derives(PlacedOtherMaterialId));
    }

    REQUIRE(scene.PlaceInLevel(PlacedOtherMaterialId));
    CHECK(!scene.Derives(PlacedMaterialId));
    CHECK(scene.Derives(PlacedOtherMaterialId));
    REQUIRE(scene.PlaceInLevel(PlacedMissingId));
    CHECK(!scene.Derives(PlacedMaterialId));
    CHECK(!scene.Derives(PlacedOtherMaterialId));
}

// static 변형은 자기 셰이더를 쓰므로 변형과 그것을 쓰는 메시는 부모의 사용 대상이 아니다.
TEST(MaterialCook_PlacedUsageOfVariants) {
    PlacedUsageScene scene;
    REQUIRE(scene.ready);
    for (const uint64 bent : {PlacedVariantId, PlacedVariantMeshId}) {
        REQUIRE(scene.PlaceInLevel(bent));
        CHECK(!scene.Derives(PlacedMaterialId));
        CHECK(scene.Derives(PlacedVariantId));
        REQUIRE(scene.PlaceInPrefab(bent));
        CHECK(!scene.Derives(PlacedMaterialId));
        CHECK(scene.Derives(PlacedVariantId));
    }
}

// prefab은 어느 메시를 휘었는지 말하지 않으므로 Hard로 참조하는 메시와 머티리얼을 모두 본다.
TEST(MaterialCook_PlacedUsageOfPrefabs) {
    PlacedUsageScene scene;
    REQUIRE(scene.ready);
    for (const uint64 target :
         {PlacedMaterialId, PlacedInstanceId, PlacedMeshId, PlacedInstanceMeshId}) {
        REQUIRE(scene.PlaceInPrefab(target));
        CHECK(scene.Derives(PlacedMaterialId));
        CHECK(!scene.Derives(PlacedOtherMaterialId));
    }

    REQUIRE(scene.PlaceInPrefab(PlacedOtherMaterialId));
    CHECK(!scene.Derives(PlacedMaterialId));
    CHECK(scene.Derives(PlacedOtherMaterialId));
    REQUIRE(scene.PlaceInPrefab(0));
    CHECK(!scene.Derives(PlacedMaterialId));
    CHECK(!scene.Derives(PlacedOtherMaterialId));
}

// 레벨이 메시를 휘어 놓으면 머티리얼의 너겟 키가 바뀌고, 지우면 돌아온다.
TEST(MaterialCook_PlacedUsageChangesTheKey) {
    PlacedUsageScene scene;
    REQUIRE(scene.ready);
    const ContentHash plain = scene.DerivedKey(PlacedMaterialId);
    CHECK(!(plain == ContentHash{}));
    CHECK(scene.DerivedKey(PlacedOtherMaterialId) == ContentHash{});
    REQUIRE(scene.PlaceInLevel(PlacedMeshId));
    CHECK(!(scene.DerivedKey(PlacedMaterialId) == plain));
    CHECK(scene.DerivedKey(PlacedOtherMaterialId) == ContentHash{});
    REQUIRE(scene.Fill(PlacedPlacerId, "", "", 0));
    CHECK(scene.DerivedKey(PlacedMaterialId) == plain);
}

// 레벨 태그의 값이 에셋 id가 아니면 유도가 실패하고 목록은 빈다. 관계없는 머티리얼도 같다(어느
// 머티리얼의 것인지 알 수 없다).
TEST(MaterialCook_PlacedUsageRejectsBadTags) {
    PlacedUsageScene scene;
    REQUIRE(scene.ready);
    for (const StringView text :
         {StringView("Road"), StringView("00000000-0000-0000-0000-000000000000")}) {
        REQUIRE(scene.Fill(PlacedPlacerId, material::SplineMeshAssetTagKey, text, 0));
        for (const uint64 material : {PlacedMaterialId, PlacedOtherMaterialId}) {
            const auto listed = DeriveMaterialVertexInputs(
                scene.project.index, asset_test::FixedId(material), scene.derived);
            REQUIRE(!listed);
            CHECK(listed.Error() == ErrorCode::InvalidArgument);
            CHECK(scene.derived.IsEmpty());
        }
    }
}

} // namespace rocks::material_cook_test::material_placed_usage_tests_file

#endif
