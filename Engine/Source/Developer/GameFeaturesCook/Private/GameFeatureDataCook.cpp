#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/StringBuilder.h>
#include <GameFeatures/GameFeatureData.generated.h>
#include <GameFeatures/GameFeatureValidation.h>
#include <GameFeaturesCook/GameFeatureDataCook.h>
#include <Object/ObjectRegistry.h>

namespace rocks {
namespace {

inline constexpr LogCategory LogGameFeaturesCook{"GameFeatures.Cook"};

// 문제 문장의 inline byte 수다(넘으면 allocator로 자란다).
constexpr usize ProblemBytes = 256;

Result<void> FeatureCookFail(CookContext& context, AssetDiagnosticCode code,
                             ErrorCode error) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = code;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
    }

    return Result<void>::Failure(error);
}

} // namespace

Result<void> GameFeatureDataCookProcessor::Cook(CookContext& context) const noexcept {
    ObjectRegistry& registry = *context.registry;
    auto data = registry.FindChild(context.access, context.package, StringView());
    if (!data) {
        return FeatureCookFail(context, AssetDiagnosticCode::None, data.Error());
    }

    StringBuilder<ProblemBytes> problem(*context.allocator);
    auto valid = ValidateGameFeatureData(registry, context.access, data.Value(), *context.allocator,
                                         problem);
    if (valid) {
        return WriteCookedPackage(context, 0);
    }

    // 문제 문장이 없으면 데이터의 문제가 아니라 읽기 오류다.
    if (valid.Error() != ErrorCode::InvalidArgument || problem.View().IsEmpty()) {
        return FeatureCookFail(context, AssetDiagnosticCode::None, valid.Error());
    }

    Log::Error(LogGameFeaturesCook, "{Path}: the game feature data is not valid: {Problem}",
               context.entry != nullptr ? context.entry->path.View() : StringView("(unknown)"),
               problem.View());
    return FeatureCookFail(context, AssetDiagnosticCode::InvalidGameFeatureData, valid.Error());
}

Result<void> RegisterGameFeatureDataCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<GameFeatureData>(),
                          *static_cast<const GameFeatureDataCookProcessor*>(state));
}

} // namespace rocks
