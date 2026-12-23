#include <AssetDatabase/ProjectCookPluginMounts.h>

#include "ProjectPluginSet.h"

#include <AssetDatabase/ProjectLayout.h>
#include <Core/Text/StringBuilder.h>

namespace rocks {

namespace {

using asset_database_detail::HasPluginContent;
using asset_database_detail::PluginFolder;
using asset_database_detail::ProjectPluginSet;
using asset_database_detail::ToolPluginContext;

// 이유 문장의 inline byte 수다(넘으면 allocator로 자란다).
constexpr usize ReasonBytes = 256;

// 대상 프로파일과 기술자 플랫폼의 짝이다(엔진 `Config/TargetProfiles`의 이름).
struct ProfilePlatform {
    StringView profile;
    DescriptorPlatform platform;
};

constexpr ProfilePlatform ProfilePlatforms[] = {{"Windows", DescriptorPlatform::Windows},
                                                {"Mac", DescriptorPlatform::MacOS},
                                                {"Android", DescriptorPlatform::Android},
                                                {"IOS", DescriptorPlatform::IOS},
                                                {"IOSSimulator", DescriptorPlatform::IOS}};

constexpr DescriptorConfiguration CookConfigurations[] = {DescriptorConfiguration::Debug,
                                                          DescriptorConfiguration::Development,
                                                          DescriptorConfiguration::Release};

const ProfilePlatform* FindProfilePlatform(StringView profile) noexcept {
    for (const ProfilePlatform& entry : ProfilePlatforms) {
        if (entry.profile == profile) {
            return &entry;
        }
    }

    return nullptr;
}

} // namespace

ProjectCookPluginMounts::ProjectCookPluginMounts(Allocator& allocator) noexcept
    : allocator_(&allocator), disabled_(allocator), error_(allocator) {
}

Result<void> ProjectCookPluginMounts::CollectDisabled(const ProjectLayout& layout,
                                                      StringView profileId) noexcept {
    ProjectPluginSet plugins(*allocator_);
    const auto fail = [&](const Result<void>& step) noexcept {
        if (auto copied = error_.TryAssign(plugins.ErrorText()); !copied) {
            return copied;
        }

        return Result<void>::Failure(step.Error());
    };
    if (auto loaded = plugins.Load(layout); !loaded) {
        return fail(loaded);
    }

    const PluginCatalog& catalog = plugins.Catalog();
    if (catalog.Count() == 0) {
        return Result<void>::Success();
    }

    const ProfilePlatform* profile = FindProfilePlatform(profileId);
    if (profile == nullptr) {
        return fail(plugins.Fail(ErrorCode::Unsupported, profileId,
                                 "the target profile has no plugin platform, so the plugins of the "
                                 "game cannot be resolved"));
    }

    // 카탈로그 순서로, 대상에서 켜지는지다.
    Array<bool> enabledInGame(*allocator_);
    if (auto sized = enabledInGame.TryResize(catalog.Count()); !sized) {
        return sized;
    }

    for (bool& entry : enabledInGame) {
        entry = false;
    }

    for (const DescriptorConfiguration configuration : CookConfigurations) {
        // 호스트 도구 규칙으로 본다: 프로젝트가 대상으로 하지 않는 플랫폼도 시험 삼아 쿠킹할 수
        // 있고, 대상 플랫폼을 지원하지 않는 플러그인은 빌드가 알린다.
        const PluginResolveContext context{.targetType = DescriptorTargetType::Game,
                                           .platform = profile->platform,
                                           .configuration = configuration,
                                           .hostTool = true};
        EnabledPluginSet enabled;
        if (auto resolved = plugins.Resolve(context, enabled); !resolved) {
            return fail(resolved);
        }

        for (usize index = 0; index < enabled.Count(); ++index) {
            enabledInGame[enabled.CatalogIndex(index)] = true;
        }
    }

    // 배치에 걸린 마운트는 카탈로그의 플러그인 이름과 짝이 맞는다(ProjectPluginMounts가 걸었다).
    for (usize index = 0; index < catalog.Count(); ++index) {
        const PluginDescriptor& plugin = catalog.At(index);
        String name(*allocator_);
        if (!name.TryAppend("/") || !name.TryAppend(plugin.Name())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        auto mount = layout.ParseMount(name.View());
        if (!mount) {
            return Result<void>::Failure(mount.Error());
        }

        if (mount.Value() != AssetMount::None) {
            if (!enabledInGame[index]) {
                if (auto pushed = disabled_.TryPushBack(mount.Value()); !pushed) {
                    return pushed;
                }
            }

            continue;
        }

        if (!enabledInGame[index]) {
            continue;
        }

        auto content = HasPluginContent(*allocator_, PluginFolder(plugin));
        if (!content) {
            return fail(plugins.Fail(content.Error(), PluginFolder(plugin),
                                     "cannot read the plugin folder"));
        }

        if (content.Value()) {
            StringBuilder<ReasonBytes> reason(*allocator_);
            if (auto made = reason.TryAppendFormat(
                    "the plugin has a Content folder and is on for the {} game, but it is off in "
                    "the {} editor on {}, so its content cannot be cooked; enable it for the "
                    "Editor target, that configuration and that platform too",
                    profileId,
                    DescriptorConfigurationNames[static_cast<usize>(
                        ToolPluginContext.configuration)],
                    DescriptorPlatformNames[static_cast<usize>(ToolPluginContext.platform)]);
                !made) {
                return made;
            }

            return fail(plugins.Fail(ErrorCode::InvalidArgument, plugin.FilePath(), reason.View()));
        }
    }

    return Result<void>::Success();
}

Result<void> ProjectCookPluginMounts::Collect(const ProjectLayout& layout,
                                              StringView profileId) noexcept {
    disabled_.Clear();
    error_.Clear();
    if (!layout.HasMount(AssetMount::Game)) {
        return Result<void>::Success();
    }

    Result<void> collected = CollectDisabled(layout, profileId);
    if (!collected) {
        disabled_.Clear();
    }

    return collected;
}

} // namespace rocks
