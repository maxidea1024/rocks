#include "TextFontShared.h"
#include "WorldTextLog.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Move.h>
#include <Font/Font.generated.h>
#include <Font/PrebakedFontReading.h>
#include <Object/ObjectRegistry.h>
#include <Texture/Texture.generated.h>

namespace rocks::detail {

namespace {

// 글꼴이 Hard로 쥔 페이지 텍스처들의 에셋 번호를 읽는다.
Result<void> AssignPages(ObjectRegistry& registry, ObjectHandle object,
                         Array<AssetId>& pages) noexcept {
    auto resolved = registry.Resolve<Font>(registry.OwnerAccess(), object);
    if (!resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    auto font = resolved.Value().Get();
    if (!font) {
        return Result<void>::Failure(font.Error());
    }

    for (const ObjectHandle page : font.Value()->prebaked.pages.View()) {
        auto texture = registry.Resolve<Texture2D>(registry.OwnerAccess(), page);
        if (!texture) {
            return Result<void>::Failure(texture.Error());
        }

        auto value = texture.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        if (auto pushed = pages.TryPushBack(value.Value()->Id()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> AssignFont(ObjectRegistry& registry, ObjectHandle object, AssetId asset,
                        Allocator& allocator, TextFontShared& font) noexcept {
    auto problem =
        ReadPrebakedFontMetrics(registry, registry.OwnerAccess(), object, allocator, font.metrics);
    if (!problem) {
        return Result<void>::Failure(problem.Error());
    }

    if (problem.Value() != nullptr) {
        Log::Warning(LogWorldText, "Font {Asset} is not drawn by text render components: {Reason}",
                     asset, problem.Value());
        return Result<void>::Success();
    }

    return AssignPages(registry, object, font.pages);
}

} // namespace

Result<SharedPtr<const TextFontShared>> ReadTextFont(const ComponentAssetReady& ready) noexcept {
    using FontResult = Result<SharedPtr<const TextFontShared>>;
    if (ready.error != ErrorCode::None) {
        return FontResult::Failure(ready.error);
    }

    if (auto found = ready.loader->FindShared<TextFontShared>(ready); found) {
        return FontResult::Success(Move(found));
    }

    auto made = SharedPtr<TextFontShared>::TryMake(*ready.allocator, *ready.allocator);
    if (!made) {
        return FontResult::Failure(made.Error());
    }

    SharedPtr<TextFontShared> font = Move(made.Value());
    Result<void> read = Result<void>::Success();
    auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
        read = AssignFont(ready.manager->Registry(), object, ready.asset, *ready.allocator, *font);
    });
    if (!opened || !read) {
        return FontResult::Failure(opened ? read.Error() : opened.Error());
    }

    // 나눠 쓰지 못해도 이 글자는 그린다. 다음 글자가 다시 읽을 뿐이다.
    (void)ready.loader->AddShared(ready, font);
    return FontResult::Success(SharedPtr<const TextFontShared>(Move(font)));
}

} // namespace rocks::detail
