#include <AssetDatabase/AssetIndex.h>
#include <Core/Diagnostics/Log.h>
#include <Prefab/PrefabAsset.generated.h>
#include <PrefabEditor/PrefabCook.h>

// PrefabAsset 쿠킹 거부다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.4절 — PF8 전).
namespace rocks {

namespace {

constexpr LogCategory LogPrefabCook{"PrefabCook"};

} // namespace

Result<void> PrefabCookProcessor::Cook(CookContext& context) const noexcept {
    const AssetId asset = context.entry != nullptr ? context.entry->id : AssetId{};
    Log::Error(LogPrefabCook, "Prefab {Prefab}: Prefab cooking requires PF8 flattening",
               asset.value);
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->error = ErrorCode::Unsupported;
        context.failure->asset = asset;
    }

    return Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> RegisterPrefabCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(GeneratedType<PrefabAsset>::Id(),
                          *static_cast<const PrefabCookProcessor*>(state));
}

} // namespace rocks
