// FoliageTools 모듈의 진입점과 쿠킹 처리기 등록(Docs/Design/Foliage 8.2절).
#include "Cook/FoliageTypeHooks.h"

#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetTypeHookSetRegistry.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Module/ModuleEntry.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/FoliageType.generated.h>
#include <Foliage/FoliageType.h>
#include <FoliageTools/Cells/FoliageInstanceSource.h>
#include <FoliageTools/Cook/FoliageCellDataCooker.h>
#include <FoliageTools/Cook/FoliageTypeCook.h>
#include <LevelAssetsEditor/SavedInstanceSourceRegistry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <ProductCookProcessors/PluginCookProcessors.h>
#include <ProductCookProcessors/ProductCookProcessors.h>

namespace rocks {

namespace {

constexpr StringView FoliageToolsSetName = "FoliageTools";

// 쿠킹 하나가 갖는 식생의 처리기다.
class FoliageCookProcessors final : public PluginCookProcessorSet {
public:
    Result<void> Register(ProductCookProcessors& product,
                          CookProcessorTable& table) noexcept override {
        if (auto added = product.level.AddComponentDataCooker(
                GeneratedType<FoliageCellComponent>::Id(), cells_);
            !added) {
            return added;
        }

        return table.Register(GeneratedType<FoliageType>::Id(), types_);
    }

private:
    FoliageTypeCookProcessor types_;
    FoliageCellDataCooker cells_;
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
        // AssetDatabase, LevelAssetsEditor, ProductCookProcessors 모듈이 먼저 시작해 목록을 올렸다.
        hooks_ = context.Services().Find<AssetTypeHookSetRegistry>();
        processors_ = context.Services().Find<PluginCookProcessorRegistry>();
        instances_ = context.Services().Find<SavedInstanceSourceRegistry>();
        if (hooks_ == nullptr || processors_ == nullptr || instances_ == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto added = hooks_->Add(FoliageToolsSetName, &RegisterFoliageTypeHooks, nullptr);
            !added) {
            return added;
        }

        if (auto added = processors_->Add(FoliageToolsSetName, &MakeFoliageCookProcessors, nullptr);
            !added) {
            (void)hooks_->Remove(FoliageToolsSetName);
            return added;
        }

        auto added = instances_->Add(GeneratedType<FoliageCellComponent>::Id(), instanceSource_);
        if (!added) {
            (void)processors_->Remove(FoliageToolsSetName);
            (void)hooks_->Remove(FoliageToolsSetName);
        }

        return added;
    }

    void Shutdown() noexcept override {
        (void)instances_->Remove(GeneratedType<FoliageCellComponent>::Id());
        instances_ = nullptr;
        (void)processors_->Remove(FoliageToolsSetName);
        processors_ = nullptr;
        (void)hooks_->Remove(FoliageToolsSetName);
        hooks_ = nullptr;
    }

private:
    AssetTypeHookSetRegistry* hooks_ = nullptr;
    PluginCookProcessorRegistry* processors_ = nullptr;
    SavedInstanceSourceRegistry* instances_ = nullptr;
    FoliageInstanceSource instanceSource_;
};

} // namespace

} // namespace rocks

// FoliageTools 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::FoliageToolsModule, FoliageTools)
