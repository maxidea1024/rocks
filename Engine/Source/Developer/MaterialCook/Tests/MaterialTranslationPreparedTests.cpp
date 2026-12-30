#include "MaterialCookProcessorTestSupport.h"

#include <MaterialCompiler/MaterialTranslation.h>
#include <MaterialCompiler/MaterialTranslator.h>
#include <MaterialCook/MaterialCookTarget.h>
#include <MaterialCook/MaterialTranslationPrepared.h>

namespace rocks::material_cook_test {

namespace {

constexpr uint64 PreparedInstanceBase = 0xb10;
constexpr Guid PreparedGeneration{0x77, 1};

// 대표 에셋 하나다(package·MaterialInstance — 부모는 parent, edit으로 override를 채운다).
struct PreparedInstance {
    template <typename Edit>
    bool Make(ProcessorScene& scene, uint64 id, ObjectHandle parent, Edit&& edit) noexcept {
        ObjectRegistry& registry = *scene.env.source;
        const ObjectAccessContext access = registry.OwnerAccess();
        auto made = NewPackage(registry, access, asset_test::FixedId(id), PackageKind::Editor);
        if (!made) {
            return false;
        }

        package = Move(made.Value());
        handle = asset_test::Make<MaterialInstance>(registry, GeneratedType<MaterialInstance>::Id(),
                                                    package.Handle(), "");
        if (handle.IsNull() || !scene.opener.Add(asset_test::FixedId(id), package.Handle())) {
            return false;
        }

        return asset_test::WithBorrow<MaterialInstance>(
            registry, handle, [&](MaterialInstance& value) noexcept {
                return edit(registry, value) &&
                       (parent.IsNull() ||
                        registry.SetReference(access, handle, value.parent, parent).IsOk());
            });
    }

    RootRef<Package> package;
    ObjectHandle handle;
};

struct PreparedScene {
    PreparedScene() noexcept : catalog(scene.env.allocator, *scene.env.source->Names()) {
        ready = scene.ready && static_cast<bool>(catalog.Initialize());
        target =
            MakeMaterialTranslationTarget(material::MaterialQualityLevel::None, scene.formats[0]);
        target.lightBake = true;
    }

    MaterialCookGatherContext Gather() noexcept {
        return MaterialCookGatherContext{scene.env.source.Get(), scene.env.source->OwnerAccess(),
                                         &scene.opener, &catalog.Nodes()};
    }

    Result<ContentHash> Key(const MaterialTranslationPrepared& prepared) noexcept {
        ObjectRegistry& registry = *scene.env.source;
        return prepared.TranslationKey(registry, registry.OwnerAccess(), catalog, nullptr, target,
                                       PreparedGeneration);
    }

    ProcessorScene scene;
    MaterialCookCatalog catalog;
    material::MaterialTranslationTarget target{};
    bool ready = false;
};

constexpr auto NoOverride = [](ObjectRegistry&, MaterialInstance&) noexcept { return true; };

} // namespace

// Material: 자기 그래프·traits, static 값·레이어 없음, 참조 닫힘(벽돌 텍스처 하나), lightBake 대상
// 번역이 성공한다. 키는 같은 입력이면 같고 대상이 다르면 다르다.
TEST(MaterialCook_TranslationPreparedMaterial) {
    PreparedScene prepared;
    REQUIRE(prepared.ready);
    ProcessorScene& scene = prepared.scene;
    MaterialTranslationPrepared value(scene.env.allocator);
    REQUIRE(value.Prepare(prepared.Gather(), prepared.catalog, scene.material));
    CHECK(!value.IsInstance());
    REQUIRE(value.Root() != nullptr);
    CHECK(value.RootId() == asset_test::FixedId(MaterialIdValue));
    REQUIRE(value.References().textures.Size() == 1);
    CHECK(value.References().textures[0] == scene.brick);
    CHECK(value.Statics().IsEmpty());
    CHECK(value.Layers().IsEmpty());
    CHECK(!value.OverridesLayers());
    REQUIRE(value.Sources().Textures().Size() == 1);
    CHECK(value.Sources().Textures()[0].asset == asset_test::FixedId(BrickIdValue).value);

    NamePool& names = *scene.env.source->Names();
    material::MaterialTranslation translation(scene.env.allocator);
    const material::MaterialTranslationInput input =
        value.Input(prepared.catalog, names, nullptr, prepared.target);
    CHECK(&input.document == &value.Root()->graph);
    REQUIRE(material::TranslateMaterial(scene.env.allocator, input, translation));
    CHECK(translation.succeeded);

    auto first = prepared.Key(value);
    auto second = prepared.Key(value);
    REQUIRE(first && second);
    CHECK(first.Value() == second.Value());
    material::MaterialTranslationTarget realtime = prepared.target;
    realtime.lightBake = false;
    ObjectRegistry& registry = *scene.env.source;
    auto other = value.TranslationKey(registry, registry.OwnerAccess(), prepared.catalog, nullptr,
                                      realtime, PreparedGeneration);
    REQUIRE(other);
    CHECK(other.Value() != first.Value());

    // 다시 Prepare하면 앞의 것을 비운다(같은 키).
    REQUIRE(value.Prepare(prepared.Gather(), prepared.catalog, scene.material));
    auto again = prepared.Key(value);
    REQUIRE(again);
    CHECK(again.Value() == first.Value());
}

// MaterialInstance: 루트·유효 traits·거른 static 값. override 없는 인스턴스와 루트 그래프에 없는
// static 키만 덮은 인스턴스는 루트와 같은 키(같은 번역)이고, trait 변형은 다른 키다.
TEST(MaterialCook_TranslationPreparedInstance) {
    PreparedScene prepared;
    REQUIRE(prepared.ready);
    ProcessorScene& scene = prepared.scene;
    PreparedInstance plain;
    PreparedInstance unknownStatic;
    PreparedInstance masked;
    REQUIRE(plain.Make(scene, PreparedInstanceBase, scene.material, NoOverride));
    REQUIRE(
        unknownStatic.Make(scene, PreparedInstanceBase + 1, scene.material,
                           [](ObjectRegistry& registry, MaterialInstance& value) noexcept {
                               material::StaticSwitchOverride item(registry.ObjectAllocator());
                               item.key.parameterId = Guid{0x67, 30};
                               item.value = true;
                               return value.staticSwitchOverrides.TryPushBack(Move(item)).IsOk();
                           }));
    REQUIRE(masked.Make(scene, PreparedInstanceBase + 2, plain.handle,
                        [](ObjectRegistry&, MaterialInstance& value) noexcept {
                            value.traitOverrides.blendMode = BlendMode::Masked;
                            return true;
                        }));

    MaterialTranslationPrepared root(scene.env.allocator);
    REQUIRE(root.Prepare(prepared.Gather(), prepared.catalog, scene.material));
    auto rootKey = prepared.Key(root);
    REQUIRE(rootKey);

    const auto keyOf = [&](ObjectHandle asset, MaterialTranslationPrepared& out) noexcept {
        auto done = out.Prepare(prepared.Gather(), prepared.catalog, asset);
        return done ? prepared.Key(out) : Result<ContentHash>::Failure(done.Error());
    };

    MaterialTranslationPrepared first(scene.env.allocator);
    auto plainKey = keyOf(plain.handle, first);
    REQUIRE(plainKey);
    CHECK(first.IsInstance());
    CHECK(first.RootId() == asset_test::FixedId(MaterialIdValue));
    CHECK(first.Root() == root.Root());
    CHECK(first.Statics().IsEmpty());
    CHECK(plainKey.Value() == rootKey.Value());

    MaterialTranslationPrepared second(scene.env.allocator);
    auto unknownKey = keyOf(unknownStatic.handle, second);
    REQUIRE(unknownKey);
    CHECK(second.Statics().IsEmpty());
    CHECK(unknownKey.Value() == rootKey.Value());

    MaterialTranslationPrepared third(scene.env.allocator);
    auto maskedKey = keyOf(masked.handle, third);
    REQUIRE(maskedKey);
    CHECK(third.Traits().blendMode == BlendMode::Masked);
    CHECK(third.RootId() == asset_test::FixedId(MaterialIdValue));
    CHECK(maskedKey.Value() != rootKey.Value());
    material::MaterialTranslation translation(scene.env.allocator);
    REQUIRE(material::TranslateMaterial(
        scene.env.allocator,
        third.Input(prepared.catalog, *scene.env.source->Names(), nullptr, prepared.target),
        translation));
    CHECK(translation.succeeded);
}

// 실패: 대표 에셋이 머티리얼이 아니면 TypeMismatch, null이면 InvalidArgument, 부모 없는 인스턴스는
// 오류, opener가 없으면 InvalidArgument다. Prepare 전 키는 InvalidArgument다. 저장된 참조 표를
// 지운 Material은 실패가 아니다. 표를 그래프에서 다시 만들어 벽돌 텍스처가 다시 든다.
TEST(MaterialCook_TranslationPreparedFailures) {
    PreparedScene prepared;
    REQUIRE(prepared.ready);
    ProcessorScene& scene = prepared.scene;
    MaterialTranslationPrepared value(scene.env.allocator);
    CHECK(prepared.Key(value).Error() == ErrorCode::InvalidArgument);
    CHECK(value.Prepare(prepared.Gather(), prepared.catalog, scene.brick).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(value.Prepare(prepared.Gather(), prepared.catalog, ObjectHandle{}).Error() ==
          ErrorCode::InvalidArgument);
    MaterialCookGatherContext closed = prepared.Gather();
    closed.opener = nullptr;
    CHECK(value.Prepare(closed, prepared.catalog, scene.material).Error() ==
          ErrorCode::InvalidArgument);

    PreparedInstance orphan;
    REQUIRE(orphan.Make(scene, PreparedInstanceBase + 3, ObjectHandle{}, NoOverride));
    CHECK(!value.Prepare(prepared.Gather(), prepared.catalog, orphan.handle));
    CHECK(value.Root() == nullptr);

    REQUIRE(asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& material) noexcept {
            return scene.env.source
                ->ClearReferences(scene.env.source->OwnerAccess(), scene.material,
                                  material.referencedTextures)
                .IsOk();
        }));
    REQUIRE(value.Prepare(prepared.Gather(), prepared.catalog, scene.material));
    // 저장된 표를 비워도 그래프에서 다시 만든다.
    REQUIRE(value.References().textures.Size() == 1);
    CHECK(value.References().textures[0] == scene.brick);
}

} // namespace rocks::material_cook_test
