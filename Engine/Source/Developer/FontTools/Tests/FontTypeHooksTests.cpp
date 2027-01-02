#include "../../../Runtime/Font/Tests/FontAssetScene.h"

#include <AssetRuntime/AssetBoundsDataExtension.h>
#include <Font/Font.generated.h>
#include <Font/FontBoundsData.h>
#include <FontTools/FontTypeHooks.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 글꼴의 타입 hook 시험이다(Docs/Design/Font 18.5절).
namespace font_type_hooks_tests_file {

using namespace rocks;

namespace {

constexpr usize MaxFailedAllocations = 256;

// 글꼴에 글자 'A' 하나와 높이 16화소를 준다.
bool FillFont(font_test::FontAssetScene& scene) noexcept {
    ObjectRegistry& registry = scene.Registry();
    return asset_test::WithBorrow<Font>(registry, scene.font, [&](Font& font) noexcept {
        font.cacheType = FontCacheType::Prebaked;
        PrebakedFontData& data = font.prebaked;
        data.emScale = 64.0f;
        data.ascent = 768.0f;
        data.descent = 256.0f;
        FontCharacter letter;
        letter.sizeU = 8;
        letter.sizeV = 10;
        letter.advance = 9.0f;
        return data.characters.TryPushBack(letter).IsOk() &&
               data.codePointMap.Insert(static_cast<uint32>('A'), uint16{0}).IsOk() &&
               data.pageInfos.TryPushBack(FontPageInfo{.width = 64, .height = 32}).IsOk() &&
               registry.AddReference(registry.OwnerAccess(), scene.font, data.pages, scene.page)
                   .IsOk();
    });
}

struct HookScene {
    HookScene() noexcept
        : table(assets.env.allocator, assets.env.types), tokens(assets.env.allocator) {
        ready = assets.ready && FillFont(assets) && RegisterFontTypeHooks(table, tokens).IsOk();
    }

    Result<SharedPtr<const AssetBoundsData>> Read(Allocator& allocator) noexcept {
        const auto* const hook = static_cast<const AssetBoundsDataHook*>(
            table.FindExtension(GeneratedType<Font>::Id(), AssetBoundsDataExtension));
        if (hook == nullptr) {
            return Result<SharedPtr<const AssetBoundsData>>::Failure(ErrorCode::NotFound);
        }

        ObjectRegistry& registry = assets.Registry();
        return hook->read(allocator, registry, registry.OwnerAccess(), assets.font);
    }

    font_test::FontAssetScene assets;
    AssetTypeHookTable table;
    Array<AssetTypeHookRegistration> tokens;
    bool ready = false;
};

} // namespace

TEST(FontTypeHooks_CopyWhatSizesText) {
    HookScene scene;
    REQUIRE(scene.ready);
    auto read = scene.Read(scene.assets.env.allocator);
    REQUIRE(read && read.Value());
    const auto& metrics = static_cast<const FontBoundsData&>(*read.Value()).metrics;
    CHECK(metrics.Height() == 16.0f);
    const FontCharacter* const letter = metrics.Find(U'A');
    CHECK(letter != nullptr && letter->advance == 9.0f);

    // 그릴 수 없는 글꼴은 빈 값이다.
    scene.assets.EditFont().cacheType = FontCacheType::OnDemand;
    read = scene.Read(scene.assets.env.allocator);
    REQUIRE(read && read.Value());
    CHECK(static_cast<const FontBoundsData&>(*read.Value()).metrics.Height() == 0.0f);
}

TEST(FontTypeHooks_RegisterOnce) {
    HookScene scene;
    REQUIRE(scene.ready);
    const usize count = scene.tokens.Size();
    CHECK(RegisterFontTypeHooks(scene.table, scene.tokens).Error() == ErrorCode::AlreadyExists);
    CHECK(scene.tokens.Size() == count);
}

TEST(FontTypeHooks_OutOfMemory) {
    HookScene scene;
    REQUIRE(scene.ready);
    test::NFailAllocator failing(scene.assets.env.allocator);
    bool finished = false;
    for (usize attempt = 1; attempt <= MaxFailedAllocations && !finished; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto read = scene.Read(failing);
        finished = read.IsOk();
        CHECK(finished ? attempt > 1 : read.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(finished);
}

} // namespace font_type_hooks_tests_file
