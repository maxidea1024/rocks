// FoliageTools 모듈의 진입점과 쿠킹 처리기 등록(Docs/Design/Foliage 8.2절).
#include <AssetCooker/CookProcessor.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Module/ModuleEntry.h>
#include <Foliage/FoliageType.generated.h>
#include <Foliage/FoliageType.h>
#include <FoliageTools/Cook/FoliageTypeCook.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <ProductCookProcessors/PluginCookProcessors.h>

namespace rocks {

namespace {

constexpr StringView FoliageToolsSetName = "FoliageTools";

// 쿠킹 하나가 갖는 식생의 처리기다.
class FoliageCookProcessors final : public PluginCookProcessorSet {
public:
    Result<void> Register(ProductCookProcessors&, CookProcessorTable& table) noexcept override {
        return table.Register(GeneratedType<FoliageType>::Id(), types_);
    }

private:
    FoliageTypeCookProcessor types_;
};

Result<UniquePtr<PluginCookProcessorSet>> MakeFoliageCookProcessors(void*,
                                                                    Allocator& allocator) noexcept {
    auto made = UniquePtr<FoliageCookProcessors>::TryMake(allocator);
    if (!made) {
        return Result<UniquePtr<PluginCookProcessorSet>>::Failure(made.Error());
    }

    return Result<UniquePtr<PluginCookProcessorSet>>::Success(Move(made.Value()));
}

// FoliageTools 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절).
class FoliageToolsModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        // ProductCookProcessors 모듈이 먼저 시작해 목록을 올렸다.
        processors_ = context.Services().Find<PluginCookProcessorRegistry>();
        if (processors_ == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        return processors_->Add(FoliageToolsSetName, &MakeFoliageCookProcessors, nullptr);
    }

    void Shutdown() noexcept override {
        (void)processors_->Remove(FoliageToolsSetName);
        processors_ = nullptr;
    }

private:
    PluginCookProcessorRegistry* processors_ = nullptr;
};

} // namespace

} // namespace rocks

// FoliageTools 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::FoliageToolsModule, FoliageTools)
