#include <AssetRuntime/AssetBoundsDataExtension.h>
#include <Core/Move.h>
#include <Font/Font.generated.h>
#include <Font/FontBoundsData.h>
#include <Font/PrebakedFontReading.h>
#include <FontTools/FontTypeHooks.h>

namespace rocks {

namespace {

Result<SharedPtr<const AssetBoundsData>> ReadFontBoundsData(Allocator& allocator,
                                                            ObjectRegistry& registry,
                                                            const ObjectAccessContext& access,
                                                            ObjectHandle object) noexcept {
    using DataResult = Result<SharedPtr<const AssetBoundsData>>;
    auto data = SharedPtr<FontBoundsData>::TryMake(allocator, allocator);
    if (!data) {
        return DataResult::Failure(data.Error());
    }

    // 그릴 수 없는 글꼴이면 값이 빈 채로 둔다. 글꼴을 읽은 컴포넌트도 그때 크기가 0이다. 까닭은
    // 컴포넌트가 읽을 때와 쿠킹이 알린다.
    auto problem =
        ReadPrebakedFontMetrics(registry, access, object, allocator, data.Value()->metrics);
    if (!problem) {
        return DataResult::Failure(problem.Error());
    }

    return DataResult::Success(SharedPtr<const AssetBoundsData>(Move(data.Value())));
}

constexpr AssetBoundsDataHook FontBoundsDataHook{&ReadFontBoundsData};

} // namespace

Result<void> RegisterFontTypeHooks(AssetTypeHookTable& table,
                                   Array<AssetTypeHookRegistration>& tokens) noexcept {
    AssetTypeHooks hooks;
    hooks.extension = &FontBoundsDataHook;
    hooks.extensionKind = AssetBoundsDataExtension;
    auto registered = table.Register(GeneratedType<Font>::Id(), hooks);
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    return tokens.TryPushBack(Move(registered.Value()));
}

} // namespace rocks
