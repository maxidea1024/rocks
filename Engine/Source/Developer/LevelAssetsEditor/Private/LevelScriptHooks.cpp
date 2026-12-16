#include <LevelAssetsEditor/LevelScriptHooks.h>

#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelAsset.generated.h>

#include "LevelScriptBind.h"

// 레벨 본문 Sparks 클래스 연결 칸이다(Docs/Design/LevelPackage/03-SaveLoad.ko.md 3.7절 LP8a).
namespace rocks {

namespace {

constexpr LogCategory LogLevelScriptBind{"LevelAssets"};

} // namespace

const LevelScriptRegistryBinder*
FindLevelScriptRegistryBinder(const AssetTypeHookTable* table) noexcept {
    if (table == nullptr) {
        return nullptr;
    }

    return static_cast<const LevelScriptRegistryBinder*>(
        table->FindExtension(GeneratedType<LevelAsset>::Id(), LevelScriptRegistryBinderExtension));
}

namespace level_detail {

Result<void> BindLevelScriptRegistry(const LevelScriptRegistryBinder* binder,
                                     ObjectRegistry& registry, AssetId level, StringView use,
                                     bool& bound) noexcept {
    bound = false;
    if (binder == nullptr) {
        return Result<void>::Success();
    }

    if (auto bindResult = binder->Bind(registry); !bindResult) {
        Log::Error(LogLevelScriptBind,
                   "Level {Level} body for {Use} could not bind the Sparks runtime to its "
                   "temporary registry: {Error}",
                   level.value, use, ErrorCodeName(bindResult.Error()));
        return bindResult;
    }

    bound = true;
    return Result<void>::Success();
}

void ReleaseLevelScriptRegistry(const LevelScriptRegistryBinder* binder, ObjectRegistry& registry,
                                bool bound, bool shutDown, AssetId level, StringView use) noexcept {
    if (!bound) {
        return;
    }

    if (!shutDown) {
        Log::Error(LogLevelScriptBind,
                   "Level {Level} body for {Use} could not shut down its temporary registry; the "
                   "Sparks runtime stays bound to it",
                   level.value, use);
        return;
    }

    binder->Release(registry);
}

} // namespace level_detail

} // namespace rocks
