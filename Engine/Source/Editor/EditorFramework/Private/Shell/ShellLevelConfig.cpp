#include "ShellLevelConfig.h"

#include "ShellAssets.h"

namespace rocks::editor {

EditorLevelSessionConfig MakeShellLevelConfig(ShellAssets& assets,
                                              const ShellLevelParts& parts) noexcept {
    return {.assets = &assets.Session(),
            .types = &assets.Types(),
            .names = &assets.Names(),
            .tags = parts.tags,
            .subsystemCatalog = parts.subsystemCatalog,
            .settings = parts.settings,
            .outerSubsystems = parts.outerSubsystems,
            .worldEnded = parts.worldEnded,
            .worldServices = parts.worldServices,
            .scheduler = parts.scheduler,
            // 프로젝트 WorldSettings 클래스다(41.3절 4 — ShellAssets::Open이 풀었다).
            .worldSettingsType = assets.WorldSettingsClass().Type()};
}

} // namespace rocks::editor
