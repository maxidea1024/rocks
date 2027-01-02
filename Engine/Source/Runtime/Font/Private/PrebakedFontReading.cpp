#include <Core/Containers/Array.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Font/FontValidation.h>
#include <Font/PrebakedFontMetrics.h>
#include <Font/PrebakedFontReading.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Texture/Texture.generated.h>

namespace rocks {

Result<const char*> ReadPrebakedFontMetrics(ObjectRegistry& registry,
                                            const ObjectAccessContext& access, ObjectHandle font,
                                            Allocator& allocator,
                                            PrebakedFontMetrics& metrics) noexcept {
    using ProblemResult = Result<const char*>;
    auto borrowed = registry.Resolve<Font>(access, font);
    if (!borrowed) {
        return ProblemResult::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return ProblemResult::Failure(value.Error());
    }

    if (value.Value()->cacheType != FontCacheType::Prebaked) {
        return ProblemResult::Success("it is not a prebaked font");
    }

    Array<FontIssue> issues(allocator);
    if (auto checked = ValidateFont(registry, access, font, issues); !checked) {
        return ProblemResult::Failure(checked.Error());
    }

    for (const FontIssue& issue : issues) {
        if (IsFontError(issue.kind)) {
            return ProblemResult::Success(DescribeFontIssue(issue.kind));
        }
    }

    auto assigned = metrics.Assign(value.Value()->prebaked);
    return assigned ? ProblemResult::Success(nullptr) : ProblemResult::Failure(assigned.Error());
}

Result<void> ReadPrebakedFontPages(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle font, Array<AssetId>& pages) noexcept {
    auto borrowed = registry.Resolve<Font>(access, font);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    for (const ObjectHandle page : value.Value()->prebaked.pages.View()) {
        auto resolved = registry.Resolve<Texture2D>(access, page);
        if (!resolved) {
            return Result<void>::Failure(resolved.Error());
        }

        auto texture = resolved.Value().Get();
        if (!texture) {
            return Result<void>::Failure(texture.Error());
        }

        if (auto pushed = pages.TryPushBack(texture.Value()->Id()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<FontCacheType> ReadFontCacheType(ObjectRegistry& registry, const ObjectAccessContext& access,
                                        ObjectHandle font) noexcept {
    auto borrowed = registry.Resolve<Font>(access, font);
    if (!borrowed) {
        return Result<FontCacheType>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    return value ? Result<FontCacheType>::Success(value.Value()->cacheType)
                 : Result<FontCacheType>::Failure(value.Error());
}

} // namespace rocks
