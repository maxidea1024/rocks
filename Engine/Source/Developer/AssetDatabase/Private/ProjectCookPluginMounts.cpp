#include <AssetDatabase/ProjectCookPluginMounts.h>

#include "PluginContent.h"
#include "PluginTypeFile.h"

#include <AssetDatabase/ProjectLayout.h>
#include <Core/Algorithms.h>
#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>

namespace rocks {

namespace {

using asset_database_detail::CopyPluginError;
using asset_database_detail::FailWithPath;
using asset_database_detail::HasPluginContent;
using asset_database_detail::LoadLayoutPlugins;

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
    : allocator_(&allocator), disabled_(allocator), unavailable_(allocator), error_(allocator) {
}

Result<void> ProjectCookPluginMounts::CollectDisabled(const ProjectLayout& layout,
                                                      StringView profileId) noexcept {
    ProjectPluginSet plugins;
    if (auto loaded = LoadLayoutPlugins(layout, plugins); !loaded) {
        return CopyPluginError(loaded.Error(), plugins, error_);
    }

    const PluginCatalog& catalog = plugins.Catalog();
    if (catalog.Count() == 0) {
        return Result<void>::Success();
    }

    const ProfilePlatform* profile = FindProfilePlatform(profileId);
    if (profile == nullptr) {
        return FailWithPath(error_, ErrorCode::Unsupported, profileId,
                            "the target profile has no plugin platform, so the plugins of the "
                            "game cannot be resolved");
    }

    // 카탈로그 순서로, 대상에서 켜지는지다.
    Array<bool> enabledInGame(*allocator_);
    if (auto sized = enabledInGame.TryResize(catalog.Count()); !sized) {
        return sized;
    }

    for (bool& entry : enabledInGame) {
        entry = false;
    }

    // 플러그인마다 모듈 순서로, 대상의 게임에 드는지다(firstModule이 그 플러그인의 첫 자리다).
    Array<usize> firstModule(*allocator_);
    Array<bool> includedInGame(*allocator_);
    for (usize index = 0; index < catalog.Count(); ++index) {
        if (auto pushed = firstModule.TryPushBack(includedInGame.Size()); !pushed) {
            return pushed;
        }

        for (usize module = 0; module < catalog.At(index).ModuleCount(); ++module) {
            if (auto pushed = includedInGame.TryPushBack(false); !pushed) {
                return pushed;
            }
        }
    }

    for (const DescriptorConfiguration configuration : CookConfigurations) {
        // 호스트 도구 규칙으로 본다: 프로젝트가 대상으로 하지 않는 플랫폼도 시험 삼아 쿠킹할 수
        // 있고, 대상 플랫폼을 지원하지 않는 플러그인은 빌드가 알린다.
        const PluginResolveContext context{.targetType = DescriptorTargetType::Game,
                                           .platform = profile->platform,
                                           .configuration = configuration,
                                           .hostTool = true};
        if (auto resolved = plugins.Resolve(context); !resolved) {
            return CopyPluginError(resolved.Error(), plugins, error_);
        }

        for (usize index = 0; index < plugins.Count(); ++index) {
            const usize plugin = plugins.Enabled().CatalogIndex(index);
            enabledInGame[plugin] = true;
            const PluginDescriptor& descriptor = catalog.At(plugin);
            for (usize module = 0; module < descriptor.ModuleCount(); ++module) {
                bool& included = includedInGame[firstModule[plugin] + module];
                included = included ||
                           EnabledPluginSet::IncludesModule(descriptor.Module(module), context);
            }
        }
    }

    for (usize index = 0; index < catalog.Count(); ++index) {
        const PluginDescriptor& plugin = catalog.At(index);
        for (usize module = 0; module < plugin.ModuleCount(); ++module) {
            if (includedInGame[firstModule[index] + module]) {
                continue;
            }

            if (auto collected =
                    CollectModuleTypes(plugin, plugin.Module(module).name, enabledInGame[index]);
                !collected) {
                return collected;
            }
        }
    }

    algo::Sort(unavailable_.View(),
               [](const CookUnavailableType& left, const CookUnavailableType& right) noexcept {
                   return GuidLess(left.type, right.type);
               });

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

        auto content = HasPluginContent(*allocator_, plugin.Directory());
        if (!content) {
            return FailWithPath(error_, content.Error(), plugin.Directory(),
                                "cannot read the plugin folder");
        }

        if (content.Value()) {
            constexpr PluginResolveContext Tool = MakeToolPluginContext();
            StringBuilder<ReasonBytes> reason(*allocator_);
            if (auto made = reason.TryAppendFormat(
                    "the plugin has a Content folder and is on for the {} game, but it is off in "
                    "the {} editor on {}, so its content cannot be cooked; enable it for the "
                    "Editor target, that configuration and that platform too",
                    profileId, DescriptorConfigurationNames[static_cast<usize>(Tool.configuration)],
                    DescriptorPlatformNames[static_cast<usize>(Tool.platform)]);
                !made) {
                return made;
            }

            return FailWithPath(error_, ErrorCode::InvalidArgument, plugin.FilePath(),
                                reason.View());
        }

        if (plugin.IsGameFeature()) {
            StringBuilder<ReasonBytes> reason(*allocator_);
            if (auto made = reason.TryAppendFormat(
                    "the plugin is a game feature but has no Content folder, so its data asset "
                    "/{}/{} is missing",
                    plugin.Name(), plugin.Name());
                !made) {
                return made;
            }

            return FailWithPath(error_, ErrorCode::InvalidArgument, plugin.FilePath(),
                                reason.View());
        }
    }

    return Result<void>::Success();
}

Result<void> ProjectCookPluginMounts::CollectModuleTypes(const PluginDescriptor& plugin,
                                                         StringView module,
                                                         bool isPluginEnabled) noexcept {
    String path(*allocator_);
    Array<asset_database_detail::PluginTypeRow> rows(*allocator_);
    if (auto made = asset_database_detail::MakePluginTypeFilePath(plugin.Directory(), module, path);
        !made) {
        return made;
    }

    // 넘어가면 이 모듈의 타입을 아무도 검사하지 않는다. 번호 하나만 읽지 못해도 같다.
    usize damaged = 0;
    Result<void> read =
        asset_database_detail::ReadPluginTypeFile(*allocator_, path.View(), rows, &damaged);
    if (read && damaged != 0) {
        read = Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (!read) {
        return FailWithPath(error_, read.Error(), path.View(),
                            "cannot read the types of a plugin module that is not part of the "
                            "game, so the cook cannot check for them");
    }

    const StringView title =
        plugin.FriendlyName().IsEmpty() ? plugin.Name() : plugin.FriendlyName();
    for (asset_database_detail::PluginTypeRow& row : rows) {
        if (row.retired) {
            continue;
        }

        CookUnavailableType entry{.type = row.id,
                                  .typeName = Move(row.name),
                                  .plugin = String(*allocator_),
                                  .module = String(*allocator_),
                                  .isPluginEnabled = isPluginEnabled};
        if (!entry.plugin.TryAssign(title) || !entry.module.TryAssign(module) ||
            !unavailable_.TryPushBack(Move(entry))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> ProjectCookPluginMounts::Collect(const ProjectLayout& layout,
                                              StringView profileId) noexcept {
    disabled_.Clear();
    unavailable_.Clear();
    error_.Clear();
    if (!layout.HasMount(AssetMount::Game)) {
        return Result<void>::Success();
    }

    Result<void> collected = CollectDisabled(layout, profileId);
    if (!collected) {
        disabled_.Clear();
        unavailable_.Clear();
    }

    return collected;
}

const CookUnavailableType* FindCookUnavailableType(Span<const CookUnavailableType> types,
                                                   TypeId type) noexcept {
    const usize at =
        algo::LowerBound(types, type, [](const CookUnavailableType& row, TypeId key) noexcept {
            return GuidLess(row.type, key);
        });
    return at < types.Size() && types[at].type == type ? &types[at] : nullptr;
}

} // namespace rocks
