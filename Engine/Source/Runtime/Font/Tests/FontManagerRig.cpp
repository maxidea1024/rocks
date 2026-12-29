#include "FontManagerRig.h"

namespace rocks::font_test {

namespace {

// assets를 scene의 노드로 더한다. 쿠킹은 부른 쪽이 한다. 준비자가 함께 넘길 것을 알게, 쿠킹한
// 패키지에 적힌 Hard 의존을 노드에도 적는다(assets에 없는 것은 뺀다).
bool AddCookedNodes(asset_test::LoaderScene& scene, Span<const CookedAsset> assets) noexcept {
    for (const CookedAsset& asset : assets) {
        asset_test::LoaderNode& node = scene.Add(asset.id);
        node.cookedPackage = asset.package.View();
        node.cookedSidecar = asset.sidecar.View();
    }

    for (const CookedAsset& asset : assets) {
        const auto contents =
            ReadPackage(asset.package.GetAllocator(), asset.package.View(), PackageReadOptions{});
        if (!contents) {
            return false;
        }

        for (const PackageDependencyEntry& dependency : contents.Value().dependencies) {
            for (const CookedAsset& target : assets) {
                if (dependency.kind == PackageDependencyKind::Hard &&
                    dependency.asset == asset_test::FixedId(target.id)) {
                    scene.Hard(asset.id, target.id);
                }
            }
        }
    }

    return true;
}

} // namespace

CookedAsset CookFace(FontAssetScene& scene, uint64 id, ObjectHandle package, ObjectHandle face,
                     Span<const uint8> source, PackageBulkPlacement placement) noexcept {
    Allocator& allocator = scene.env.allocator;
    asset_test::TestBulkSource bulk;
    MemoryPackageSink sidecar(allocator);
    PackageWriteOptions options = asset_test::CookedOptions();
    options.bulkSource = &bulk;
    options.sidecar = &sidecar;
    asset_test::Pointer<FontFace>(scene.Registry(), face)->sourceData =
        source.IsEmpty() ? BulkDataRef{} : bulk.Add(1, source, placement);
    CookedAsset cooked(allocator);
    cooked.id = id;
    cooked.package = asset_test::Write(allocator, scene.Registry(), package, options);
    cooked.sidecar = sidecar.Take();
    scene.ready = scene.ready && !cooked.package.IsEmpty();
    return cooked;
}

CookedAsset CookFace(FontAssetScene& scene, Span<const uint8> source,
                     PackageBulkPlacement placement) noexcept {
    return CookFace(scene, FontAssetScene::FacePackage, scene.packages[0].Handle(), scene.face,
                    source, placement);
}

CookedAsset CookFont(FontAssetScene& scene) noexcept {
    return CookFont(scene, FontAssetScene::FontPackage, scene.packages[2].Handle());
}

CookedAsset CookFont(FontAssetScene& scene, uint64 id, ObjectHandle package) noexcept {
    CookedAsset cooked(scene.env.allocator);
    cooked.id = id;
    cooked.package = asset_test::Write(scene.env.allocator, scene.Registry(), package,
                                       asset_test::CookedOptions());
    scene.ready = scene.ready && !cooked.package.IsEmpty();
    return cooked;
}

bool SavedFonts::Cook(Span<const CookedAsset> assets) noexcept {
    if (!env.Ready()) {
        return false;
    }

    return AddCookedNodes(scene, assets) && scene.Cook();
}

bool FontManagerRig::Start(Span<const CookedAsset> assets, const FontRigOptions& options) noexcept {
    if (!env.Ready() || !RegisterFontTypes(env.modules)) {
        return false;
    }

    if (!AddCookedNodes(rig.scene, assets) || !rig.Cook() ||
        (options.sidecars && !AddSidecars(rig.scene))) {
        return false;
    }

    const auto addKorean = [&](uint64 source, uint64 variant) noexcept {
        CookedManifest& manifest = rig.scene.manifest;
        return variant == 0 || (asset_test::AddLocalizedVariant(manifest, source, "ko", variant) &&
                                ValidateCookedManifest(manifest, env.allocator));
    };
    if (!addKorean(FontAssetScene::FacePackage, options.koreanFace) ||
        !addKorean(FontAssetScene::FontPackage, options.koreanFont)) {
        return false;
    }

    if (options.streamedIo) {
        rig.config.streamedIo = &streamed;
    }

    if (options.refreshable) {
        for (const CookedAsset& asset : assets) {
            preparer.Know({asset.id});
        }

        asset_test::FillManifestHeader(emptyManifest);
        preparer.scene = &rig.scene;
        preparer.allocator = &env.allocator;
        preparer.autoCook = true;
        rig.config.loader.manifest = &emptyManifest;
        rig.config.preparer = &preparer;
    }

    return rig.Start();
}

bool FontManagerRig::AddSidecars(asset_test::LoaderScene& scene) noexcept {
    for (usize index = 0; index < scene.FileCount(); ++index) {
        if (!scene.SidecarAt(index).IsEmpty() &&
            !streamed.Add(scene.SidecarPathAt(index), scene.SidecarAt(index).View())) {
            return false;
        }
    }

    return true;
}

AssetLease FontManagerRig::Load(uint64 id) noexcept {
    auto lease = rig.manager->LoadBlocking(asset_test::RequestOf(id), "FontManagerRig");
    return lease ? Move(lease.Value()) : AssetLease();
}

UniquePtr<ResolvedFontSpec> FontManagerRig::Resolve(FontAssetProvider& provider) noexcept {
    const AssetLease lease = Load(FontAssetScene::FontPackage);
    auto spec = provider.Resolve(lease);
    return spec ? Move(spec.Value()) : UniquePtr<ResolvedFontSpec>();
}

bool FontManagerRig::Drain() noexcept {
    // 내려갈 것이 없을 때까지 한 단계씩 내려가므로 두 번 이어 그대로면 끝이다.
    usize previous = MaxSize;
    for (uint32 same = 0; same < 2;) {
        if (!rig.Settle() || !rig.Pump()) {
            return false;
        }

        const usize now = rig.UnitCount();
        same = now == previous ? same + 1 : 0;
        previous = now;
    }

    return true;
}

bool FontManagerRig::Refresh(SavedFonts& saved, uint64 id) noexcept {
    preparer.scene = &saved.scene;
    const AssetId changed[] = {asset_test::FixedId(id)};
    return rig.io.AddScene(saved.scene) && rig.manager->RefreshAssets(changed) && rig.Pump();
}

} // namespace rocks::font_test
