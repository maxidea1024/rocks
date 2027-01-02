#include <LevelMeshBatching/Tests/MeshBatchTestScene.h>

#include <Hlod/HlodLayerAsset.generated.h>
#include <Hlod/HlodLayerAsset.h>
#include <Hlod/HlodModule.h>
#include <HlodBuild/CheckHlodLayerBeforeSave.h>

// 층 에셋을 저장하기 전의 검사다(Docs/Design/Hlod 2.1절).
namespace rocks::mesh_batch_test::check_hlod_layer_before_save_file {

namespace {

constexpr uint64 SavedNear = 6101;
constexpr uint64 SavedFar = 6102;
constexpr uint64 LostParent = 6103;

struct LayerScene : MeshBatchScene {
    explicit LayerScene(const char* name) noexcept : MeshBatchScene(name) {
        ready = ready && RegisterHlodTypes(scene.env.modules).IsOk() &&
                Create("/Game/Hlod/Near", SavedNear) && Create("/Game/Hlod/Far", SavedFar);
    }

    bool Create(StringView path, uint64 id) noexcept {
        auto logical = ParseLogicalPath(scene.env.allocator, path);
        return logical &&
               scene.set->Create(logical.Value(), GeneratedType<HlodLayerAsset>::Id(), FixedId(id))
                   .IsOk();
    }

    bool Set(uint64 id, HlodLayerKind kind, AssetId parent) noexcept {
        const EditorPackageInfo* info = scene.set->Find(FixedId(id));
        if (info == nullptr) {
            return false;
        }

        ObjectRegistry& registry = scene.set->Registry();
        auto object = registry.FindChild(scene.set->Access(), info->package, "");
        if (!object) {
            return false;
        }

        auto borrowed =
            registry.ResolveForWrite<HlodLayerAsset>(scene.set->Access(), object.Value());
        auto layer =
            borrowed ? borrowed.Value().Get() : Result<HlodLayerAsset*>::Failure(borrowed.Error());
        if (!layer) {
            return false;
        }

        layer.Value()->kind = kind;
        return layer.Value()->parentLayer.TryAssign(parent, StringView()).IsOk();
    }

    Result<void> Check(uint64 id) noexcept {
        return CheckHlodLayerBeforeSave(*scene.set, FixedId(id));
    }
};

} // namespace

TEST(CheckHlodLayerBeforeSave_RefusesWhatThisLayerCanFix) {
    LayerScene scene("hlod-layer-save");
    REQUIRE((scene.ready && scene.Set(SavedNear, HlodLayerKind::Instances, FixedId(SavedFar)) &&
             scene.Set(SavedFar, HlodLayerKind::Wrap, AssetId{})));
    CHECK((scene.Check(SavedNear) && scene.Check(SavedFar)));

    REQUIRE(scene.Set(SavedFar, HlodLayerKind::Wrap, FixedId(SavedNear)));
    auto cycle = scene.Check(SavedFar);
    CHECK((!cycle && cycle.Error() == ErrorCode::InvalidArgument));

    // 머티리얼을 굽는 층의 부모가 소스의 머티리얼을 쓴다.
    REQUIRE((scene.Set(SavedNear, HlodLayerKind::Wrap, FixedId(SavedFar)) &&
             scene.Set(SavedFar, HlodLayerKind::Instances, AssetId{})));
    CHECK((!scene.Check(SavedNear) && scene.Check(SavedFar)));

    // 빌더 이름이 없다.
    REQUIRE(scene.Set(SavedFar, HlodLayerKind::Custom, AssetId{}));
    CHECK(!scene.Check(SavedFar));
}

TEST(CheckHlodLayerBeforeSave_AllowsWhatOnlyTheParentCanFix) {
    LayerScene scene("hlod-layer-save-parent");
    REQUIRE((scene.ready && scene.Set(SavedNear, HlodLayerKind::Instances, FixedId(SavedFar)) &&
             scene.Set(SavedFar, HlodLayerKind::Custom, AssetId{})));
    CHECK(scene.Check(SavedNear));
    REQUIRE(scene.Set(SavedNear, HlodLayerKind::Instances, FixedId(LostParent)));
    CHECK(scene.Check(SavedNear));
}

} // namespace rocks::mesh_batch_test::check_hlod_layer_before_save_file
