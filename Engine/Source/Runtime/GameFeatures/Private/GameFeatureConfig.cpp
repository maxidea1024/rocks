#include "GameFeatureConfig.h"
#include "GameFeaturesLog.h"

#include <Config/ConfigContext.h>
#include <Config/ConfigLoader.h>
#include <Core/Error.h>
#include <Platform/File.h>

namespace rocks::detail {
namespace {

// from 뒤에 쌓인 진단을 남긴다. 앞의 것은 다른 쪽의 것이라 그대로 둔다.
void ReportConfigDiagnostics(config::ConfigContext& settings, StringView feature,
                             usize from) noexcept {
    const config::ConfigDiagnostics& all = settings.Diagnostics();
    for (usize index = from; index < all.Count(); ++index) {
        const config::ConfigDiagnostic item = all.Get(index);
        if (item.severity == config::ConfigSeverity::Error) {
            Log::Error(LogGameFeatures,
                       "{Feature}: {Source}:{Line}:{Column} at '{Path}': {Message}", feature,
                       item.source, item.position.line, item.position.column, item.path,
                       item.message);
        } else if (item.severity == config::ConfigSeverity::Warning) {
            Log::Warning(LogGameFeatures,
                         "{Feature}: {Source}:{Line}:{Column} at '{Path}': {Message}", feature,
                         item.source, item.position.line, item.position.column, item.path,
                         item.message);
        }
    }
}

} // namespace

Result<bool> ApplyGameFeatureConfig(config::ConfigContext& settings, StringView feature,
                                    StringView directory) noexcept {
    const usize from = settings.Diagnostics().Count();
    auto added = config::LoadTaggedConfigFiles(settings, platform::PhysicalFileSystem(),
                                               config::ConfigLayer::Feature, feature, directory);
    ErrorCode error = added ? ErrorCode::None : added.Error();
    if (added && added.Value() != 0) {
        if (auto synced = settings.Sync(); !synced) {
            error = synced.Error();
            RemoveGameFeatureConfig(settings, feature);
        }
    }

    ReportConfigDiagnostics(settings, feature, from);
    return error == ErrorCode::None ? Result<bool>::Success(added.Value() != 0)
                                    : Result<bool>::Failure(error);
}

void RemoveGameFeatureConfig(config::ConfigContext& settings, StringView feature) noexcept {
    auto removed = settings.Unset(config::ConfigLayer::Feature, feature);
    if (removed) {
        removed = settings.Sync();
    }

    if (!removed) {
        Log::Error(LogGameFeatures, "{Feature}: its settings could not be removed ({Error})",
                   feature, ErrorCodeName(removed.Error()));
    }
}

} // namespace rocks::detail
