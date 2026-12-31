#include <AssetDatabase/DisabledPluginImporters.h>

#include <AssetDatabase/AssetImporter.h>
#include <Core/Move.h>

namespace rocks {

// 끈 플러그인의 묶음 하나다. 토큰이 테이블보다 먼저 사라진다(선언 순서).
struct DisabledPluginImporters::Set {
    Set(Allocator& allocator, TypeRegistry& types) noexcept
        : plugin(allocator), title(allocator), table(allocator, types), tokens(allocator) {
    }

    String plugin;
    String title;
    AssetImporterTable table;
    Array<AssetImporterRegistration> tokens;
};

DisabledPluginImporters::DisabledPluginImporters(Allocator& allocator, TypeRegistry& types) noexcept
    : allocator_(&allocator), types_(&types), sets_(allocator) {
}

DisabledPluginImporters::~DisabledPluginImporters() noexcept = default;

Result<void> DisabledPluginImporters::Add(StringView plugin, StringView title,
                                          AssetImporterSetFunction registerSet,
                                          void* state) noexcept {
    auto made = UniquePtr<Set>::TryMake(*allocator_, *allocator_, *types_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    Set& set = *made.Value();
    if (auto named = set.plugin.TryAssign(plugin); !named) {
        return named;
    }

    if (auto named = set.title.TryAssign(title.IsEmpty() ? plugin : title); !named) {
        return named;
    }

    if (auto registered = registerSet(state, set.table, set.tokens); !registered) {
        return registered;
    }

    return sets_.TryPushBack(Move(made.Value()));
}

template <class Find>
Optional<DisabledPluginImporter> DisabledPluginImporters::FindIn(const Find& find) const noexcept {
    for (const UniquePtr<Set>& set : sets_) {
        if (const AssetImporter* importer = find(set->table); importer != nullptr) {
            return DisabledPluginImporter{.importer = importer->Info().name,
                                          .plugin = set->plugin.View(),
                                          .pluginTitle = set->title.View()};
        }
    }

    return {};
}

Optional<DisabledPluginImporter> DisabledPluginImporters::FindById(Guid id) const noexcept {
    return FindIn([id](const AssetImporterTable& table) noexcept { return table.FindById(id); });
}

Optional<DisabledPluginImporter>
DisabledPluginImporters::FindByName(StringView name) const noexcept {
    return FindIn(
        [name](const AssetImporterTable& table) noexcept { return table.FindByName(name); });
}

Optional<DisabledPluginImporter>
DisabledPluginImporters::FindByExtension(StringView extension) const noexcept {
    return FindIn([extension](const AssetImporterTable& table) noexcept {
        return table.FindByExtension(extension);
    });
}

} // namespace rocks
