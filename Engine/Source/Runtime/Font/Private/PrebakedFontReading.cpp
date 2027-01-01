#include <Core/Containers/Array.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Font/FontValidation.h>
#include <Font/PrebakedFontMetrics.h>
#include <Font/PrebakedFontReading.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>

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

} // namespace rocks
