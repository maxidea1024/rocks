#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Move.h>
#include <Font/Font.generated.h>
#include <Font/Font.h>
#include <Font/FontAssetHooks.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

namespace {

// object가 속한 패키지의 에셋 id다. 오류: 패키지가 아니거나 id가 없으면 InvalidArgument, Registry의
// 오류.
Result<AssetId> PageAssetId(const AssetTypeHookContext& context, ObjectHandle object) noexcept {
    auto outermost = context.registry.GetOutermost(context.access, object);
    if (!outermost) {
        return Result<AssetId>::Failure(outermost.Error());
    }

    auto lease = context.registry.Resolve<Package>(context.access, outermost.Value());
    auto package = lease ? lease.Value().Get() : Result<Package*>::Failure(lease.Error());
    if (!package) {
        return Result<AssetId>::Failure(package.Error());
    }

    const AssetId id = package.Value()->Id();
    return id.IsNull() ? Result<AssetId>::Failure(ErrorCode::InvalidArgument)
                       : Result<AssetId>::Success(id);
}

// 페이지 텍스처는 글꼴을 읽는 두 곳에 영향을 준다. 글꼴의 쿠킹은 페이지 원본의 크기와 해시를
// 확인하고(Docs/Design/Font 16.3절), 머티리얼의 번역은 페이지의 압축 설정으로 샘플러를
// 정한다(Docs/Design/MaterialSystem 6.15절 9항). 그래서 페이지가 바뀌면 글꼴과 글꼴을 Build
// 의존으로 둔 에셋을 다시 쿠킹한다.
Result<void> FontBuildDependencies(const AssetTypeHookContext& context,
                                   AssetDependencySink& sink) noexcept {
    if (auto base = context.CallBaseBuildDependencies(sink); !base) {
        return base;
    }

    auto lease = context.registry.Resolve<Font>(context.access, context.object);
    auto font = lease ? lease.Value().Get() : Result<Font*>::Failure(lease.Error());
    if (!font) {
        return Result<void>::Failure(font.Error());
    }

    for (const ObjectHandle page : font.Value()->prebaked.pages.View()) {
        if (page.IsNull()) {
            continue;
        }

        const Result<AssetId> id = PageAssetId(context, page);
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        if (auto added = sink.Add(id.Value()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> RegisterFontAssetHooks(AssetTypeHookTable& table,
                                    Array<AssetTypeHookRegistration>& out) noexcept {
    AssetTypeHooks hooks;
    hooks.buildDependencies = &FontBuildDependencies;
    auto registered = table.Register(GeneratedType<Font>::Id(), hooks);
    return registered ? out.TryPushBack(Move(registered.Value()))
                      : Result<void>::Failure(registered.Error());
}

} // namespace rocks
