#include "FontAssetScene.h"

#include <AssetRuntime/Package.h>
#include <Object/ConstructionContext.h>

namespace rocks::font_test {

FontAssetScene::FontAssetScene() noexcept {
    if (!env.Ready() || !RegisterFontTypes(env.modules)) {
        return;
    }

    struct Row {
        uint64 package;
        TypeId type;
        ObjectHandle* asset;
    };
    const Row rows[] = {
        {FacePackage, TypeIdOf<FontFace>(), &face},
        {PagePackage, TypeIdOf<Texture2D>(), &page},
        {FontPackage, TypeIdOf<Font>(), &font},
    };
    usize index = 0;
    for (const Row& row : rows) {
        if (!AddPackage(row.package, row.type, packages[index++], *row.asset)) {
            return;
        }
    }

    ready = true;
}

bool FontAssetScene::AddPackage(uint64 package, TypeId type, RootRef<Object>& root,
                                ObjectHandle& asset) noexcept {
    ObjectRegistry& registry = Registry();
    ConstructionContext transaction(registry, registry.OwnerAccess());
    auto made = NewPackage(transaction, asset_test::FixedId(package), PackageKind::Editor);
    if (!made) {
        return false;
    }

    auto created = NewRepresentativeAsset(transaction, made.Value(), type);
    if (!created) {
        return false;
    }

    auto committed = transaction.Commit();
    if (!committed) {
        return false;
    }

    root = Move(committed.Value());
    asset = created.Value();
    return true;
}

Name FontAssetScene::Intern(StringView text) noexcept {
    if (text.IsEmpty()) {
        return {};
    }

    auto name = env.names.TryIntern(text);
    ready = ready && name.IsOk();
    return name ? name.Value() : Name();
}

ObjectHandle FontAssetScene::AddSub(StringView name) noexcept {
    ObjectRegistry& registry = Registry();
    const ObjectHandle made =
        asset_test::Make<FontSubTypeface>(registry, TypeIdOf<FontSubTypeface>(), font, name);
    ready =
        ready && !made.IsNull() &&
        asset_test::WithBorrow<Font>(registry, font, [&](Font& data) noexcept {
            return registry
                .AddReference(registry.OwnerAccess(), font, data.compositeFont.subTypefaces, made)
                .IsOk();
        });
    return made;
}

void FontAssetScene::AddPage(ObjectHandle target, int32 width, int32 height) noexcept {
    ObjectRegistry& registry = Registry();
    ready =
        ready && asset_test::WithBorrow<Font>(registry, font, [&](Font& data) noexcept {
            FontPageInfo info;
            info.width = width;
            info.height = height;
            return data.prebaked.pageInfos.TryPushBack(info).IsOk() &&
                   registry.AddReference(registry.OwnerAccess(), font, data.prebaked.pages, target)
                       .IsOk();
        });
}

Array<FontIssue> FontAssetScene::Issues() noexcept {
    Array<FontIssue> issues(env.allocator);
    ready = ready && ValidateFont(Registry(), Registry().OwnerAccess(), font, issues).IsOk();
    return issues;
}

} // namespace rocks::font_test
