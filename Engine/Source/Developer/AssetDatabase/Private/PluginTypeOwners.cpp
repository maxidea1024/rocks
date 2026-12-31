#include <AssetDatabase/PluginTypeOwners.h>

#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileRead.h>
#include <Core/Guid.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Object/EditorDisplayText.h>
#include <Platform/File.h>
#include <Projects/ProjectPluginSet.h>

// 플러그인 타입의 주인 찾기 구현이다(번호와 이름은 `<모듈>.rocksids.json`이 갖는다).
namespace rocks {

namespace {

inline constexpr LogCategory LogPluginTypes{"Asset.PluginTypes"};

// 번호 파일 하나의 크기 한도다. 가장 큰 엔진 모듈의 파일도 1 MiB 안팎이다.
constexpr uint64 MaxIdentityFileBytes = 64ull * 1024 * 1024;

// `rocks::terrain::TerrainActor`에서 마지막 이름만 돌려준다.
StringView LastNameSegment(StringView name) noexcept {
    usize start = 0;
    for (usize index = 0; index < name.ByteCount(); ++index) {
        if (name.Data()[index] == ':') {
            start = index + 1;
        }
    }

    return StringView(name.Data() + start, name.ByteCount() - start);
}

StringView StringOf(JsonValue owner, StringView key) noexcept {
    const JsonValue value = owner.Find(key);
    return value.IsString() ? value.GetString() : StringView();
}

} // namespace

PluginTypeOwners::PluginTypeOwners(Allocator& allocator) noexcept
    : allocator_(&allocator), plugins_(allocator), types_(allocator) {
}

Result<void> PluginTypeOwners::Read(const ProjectPluginSet& plugins,
                                    const ModuleLoader& modules) noexcept {
    plugins_.Clear();
    types_.Clear();
    Result<void> read = ReadPlugins(plugins, modules);
    if (!read) {
        plugins_.Clear();
        types_.Clear();
    }

    return read;
}

Result<void> PluginTypeOwners::ReadPlugins(const ProjectPluginSet& plugins,
                                           const ModuleLoader& modules) noexcept {
    const PluginCatalog& catalog = plugins.Catalog();
    for (usize index = 0; index < catalog.Count(); ++index) {
        const PluginDescriptor& descriptor = catalog.At(index);
        const StringView title =
            descriptor.FriendlyName().IsEmpty() ? descriptor.Name() : descriptor.FriendlyName();
        Plugin plugin{.name = String(*allocator_), .title = String(*allocator_)};
        if (!plugin.name.TryAssign(descriptor.Name()) || !plugin.title.TryAssign(title) ||
            !plugins_.TryPushBack(Move(plugin))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (usize index = 0; index < plugins.Count(); ++index) {
        plugins_[plugins.Enabled().CatalogIndex(index)].enabled = true;
    }

    for (usize index = 0; index < catalog.Count(); ++index) {
        const PluginDescriptor& descriptor = catalog.At(index);
        for (usize module = 0; module < descriptor.ModuleCount(); ++module) {
            const StringView name = descriptor.Module(module).name;
            auto path = TryFormat(*allocator_, "{}/Source/{}/{}.rocksids.json",
                                  descriptor.Directory(), name, name);
            if (!path) {
                return Result<void>::Failure(path.Error());
            }

            if (auto read = ReadModule(path.Value().View(), static_cast<uint32>(index),
                                       modules.State(name).HasValue());
                !read) {
                return read;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> PluginTypeOwners::ReadModule(StringView path, uint32 plugin, bool isLinked) noexcept {
    Array<uint8> bytes(*allocator_);
    bool existed = false;
    if (auto read = ReadWholeFile(platform::PhysicalFileSystem(), path, MaxIdentityFileBytes, bytes,
                                  existed);
        !read) {
        if (read.Error() == ErrorCode::OutOfMemory) {
            return read;
        }

        Log::Warning(LogPluginTypes,
                     "The plugin type names in '{Path}' could not be read ({Error}); missing "
                     "types of that module are shown by id",
                     path, ErrorCodeName(read.Error()));
        return Result<void>::Success();
    }

    if (!existed) {
        return Result<void>::Success();
    }

    JsonDocument document(*allocator_);
    const JsonError parsed =
        document.Parse(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
    if (parsed.code == JsonErrorCode::OutOfMemory) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const JsonValue entries = document.Root().Find("entries");
    if (!parsed.Succeeded() || !entries.IsArray()) {
        Log::Warning(LogPluginTypes,
                     "The plugin type names in '{Path}' are damaged; missing types of that module "
                     "are shown by id",
                     path);
        return Result<void>::Success();
    }

    for (usize index = 0; index < entries.Size(); ++index) {
        const JsonValue entry = entries.At(index);
        if (StringOf(entry, "kind") != "type") {
            continue;
        }

        // 번호가 틀린 항목은 어느 타입과도 맞지 않으므로 넘어간다(파일은 메타 도구가 검사한다).
        const auto id = TryParseGuid(StringOf(entry, "id"));
        if (!id) {
            continue;
        }

        const JsonValue retired = entry.Find("retired");
        Type type{.id = id.Value(),
                  .name = String(*allocator_),
                  .plugin = plugin,
                  .retired = retired.IsBool() && retired.GetBool(),
                  .isLinked = isLinked};
        if (auto named = DefaultDisplayName(LastNameSegment(StringOf(entry, "name")), type.name);
            !named) {
            return named;
        }

        if (auto pushed = types_.TryPushBack(Move(type)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Optional<PluginTypeOwner> PluginTypeOwners::Find(const TypeId& type) const noexcept {
    for (const Type& entry : types_) {
        if (entry.id != type) {
            continue;
        }

        const Plugin& plugin = plugins_[entry.plugin];
        PluginTypeState state = PluginTypeState::Available;
        if (entry.retired) {
            state = PluginTypeState::Retired;
        } else if (!plugin.enabled) {
            state = PluginTypeState::Disabled;
        } else if (!entry.isLinked) {
            state = PluginTypeState::NotInBuild;
        }

        return PluginTypeOwner{.plugin = plugin.name.View(),
                               .pluginTitle = plugin.title.View(),
                               .typeName = entry.name.View(),
                               .state = state};
    }

    return {};
}

} // namespace rocks
