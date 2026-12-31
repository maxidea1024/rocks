#include "TextFontShared.h"
#include "WorldTextLog.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Move.h>
#include <Font/PrebakedFontReading.h>
#include <Object/ObjectRegistry.h>

namespace rocks::detail {

namespace {

Result<void> AssignFont(ObjectRegistry& registry, ObjectHandle object, AssetId asset,
                        Allocator& allocator, PrebakedFontMetrics& metrics) noexcept {
    auto problem =
        ReadPrebakedFontMetrics(registry, registry.OwnerAccess(), object, allocator, metrics);
    if (!problem) {
        return Result<void>::Failure(problem.Error());
    }

    if (problem.Value() != nullptr) {
        Log::Warning(LogWorldText, "Font {Asset} is not drawn by text render components: {Reason}",
                     asset, problem.Value());
    }

    return Result<void>::Success();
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
        read = AssignFont(ready.manager->Registry(), object, ready.asset, *ready.allocator,
                          font->metrics);
    });
    if (!opened || !read) {
        return FontResult::Failure(opened ? read.Error() : opened.Error());
    }

    // 나눠 쓰지 못해도 이 글자는 그린다. 다음 글자가 다시 읽을 뿐이다.
    (void)ready.loader->AddShared(ready, font);
    return FontResult::Success(SharedPtr<const TextFontShared>(Move(font)));
}

} // namespace rocks::detail
