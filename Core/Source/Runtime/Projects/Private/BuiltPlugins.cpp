#include <Projects/BuiltPlugins.h>

#include "ProjectsAllocator.h"

#include <Core/Algorithms.h>

namespace rocks {

namespace {

// 고른 플러그인을 모은다. 카탈로그의 플러그인마다 표시 하나를 두어 결과가 번호 순서로 나온다.
class PluginSelection final {
public:
    explicit PluginSelection(const PluginCatalog& catalog) noexcept
        : catalog_(catalog), chosen_(detail::ProjectsAllocator()),
          pending_(detail::ProjectsAllocator()) {
    }

    // 처음 한 번 부른다.
    Result<void> Start() noexcept {
        return chosen_.TryResize(catalog_.Count());
    }

    // plugin과 그것이 기대는 플러그인을 모두 고른다.
    Result<void> Add(usize plugin) noexcept {
        if (auto added = Choose(plugin); !added) {
            return added;
        }

        while (!pending_.IsEmpty()) {
            auto next = pending_.TryPopBack();
            if (!next) {
                return Result<void>::Failure(next.Error());
            }

            const PluginDescriptor& descriptor = catalog_.At(next.Value());
            for (usize index = 0; index < descriptor.DependencyCount(); ++index) {
                const usize found = catalog_.Find(descriptor.Dependency(index).name);
                if (found == IndexNone) {
                    return Result<void>::Failure(ErrorCode::NotFound);
                }

                if (auto added = Choose(found); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> Write(Array<usize>& plugins) const noexcept {
        for (usize index = 0; index < chosen_.Size(); ++index) {
            if (!chosen_[index]) {
                continue;
            }

            if (auto added = plugins.TryPushBack(index); !added) {
                plugins.Clear();
                return added;
            }
        }

        return Result<void>::Success();
    }

private:
    // 처음 고른 것이면 기대는 플러그인을 볼 차례에 넣는다.
    Result<void> Choose(usize plugin) noexcept {
        if (chosen_[plugin]) {
            return Result<void>::Success();
        }

        chosen_[plugin] = true;
        return pending_.TryPushBack(plugin);
    }

    const PluginCatalog& catalog_;
    Array<bool> chosen_;
    Array<usize> pending_;
};

bool HasBuiltModule(const PluginDescriptor& plugin, Span<const StringView> modules) noexcept {
    for (usize index = 0; index < plugin.ModuleCount(); ++index) {
        const StringView name = plugin.Module(index).name;
        for (const StringView module : modules) {
            if (module == name) {
                return true;
            }
        }
    }

    return false;
}

} // namespace

Result<void> FindBuiltPlugins(const PluginCatalog& catalog, Span<const StringView> modules,
                              Array<usize>& plugins) noexcept {
    plugins.Clear();
    PluginSelection selection(catalog);
    if (auto started = selection.Start(); !started) {
        return started;
    }

    for (usize index = 0; index < catalog.Count(); ++index) {
        if (!HasBuiltModule(catalog.At(index), modules)) {
            continue;
        }

        if (auto added = selection.Add(index); !added) {
            return added;
        }
    }

    return selection.Write(plugins);
}

Result<void> FindPluginWithDependencies(const PluginCatalog& catalog, StringView name,
                                        Array<usize>& plugins) noexcept {
    plugins.Clear();
    const usize found = catalog.Find(name);
    if (found == IndexNone) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    PluginSelection selection(catalog);
    if (auto started = selection.Start(); !started) {
        return started;
    }

    if (auto added = selection.Add(found); !added) {
        return added;
    }

    return selection.Write(plugins);
}

} // namespace rocks
