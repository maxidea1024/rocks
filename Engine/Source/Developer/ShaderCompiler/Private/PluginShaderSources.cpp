#include <ShaderCompiler/PluginShaderSources.h>

#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <Projects/BuiltPlugins.h>
#include <Projects/PluginCatalog.h>
#include <ShaderCore/ShaderVirtualPath.h>

// 엔진 플러그인의 셰이더 폴더 연결이다(Docs/Design/ShaderSystem 16.9절). 규칙은 공개 헤더 주석을
// 따른다.
namespace rocks::shader {

namespace plugin_shader_sources {

// 플러그인의 가상 루트 앞부분과 셰이더 폴더 이름이다.
constexpr StringView PluginRootPrefix = "/Plugin/";
constexpr StringView ShaderDirectoryName = "Shaders";
// 이유 문구의 byte 수다. 기술자의 이유(경로 포함)가 들어간다.
constexpr usize ProblemBytes = PluginCatalog::ErrorTextBytes + 128;

// 이유를 적고 그 오류를 돌려준다. 이유를 적지 못하면 OutOfMemory다.
template <typename... Args>
Result<void> Fail(ErrorCode code, String& problem, StringView format,
                  const Args&... args) noexcept {
    char buffer[ProblemBytes];
    FixedStringBuilder text{Span<char>(buffer)};
    (void)text.TryAppendFormat(format, args...);
    return Result<void>::Failure(problem.TryAssign(text.View()) ? code : ErrorCode::OutOfMemory);
}

Result<void> OutOfMemory(String& problem) noexcept {
    return Fail(ErrorCode::OutOfMemory, problem, "out of memory while finding the plugin shaders");
}

ErrorCode MountErrorCode(ShaderSourceError error) noexcept {
    switch (error) {
    case ShaderSourceError::OutOfMemory:
        return ErrorCode::OutOfMemory;
    case ShaderSourceError::DuplicateMount:
        return ErrorCode::AlreadyExists;
    default:
        return ErrorCode::InvalidArgument;
    }
}

Result<void> Discover(PluginCatalog& catalog, Allocator& allocator, StringView engineDirectory,
                      String& problem) noexcept {
    String root(allocator);
    if (!root.TryAssign(engineDirectory) || !root.TryAppend("/Plugins")) {
        return OutOfMemory(problem);
    }

    const StringView roots[] = {root.View()};
    if (auto found = catalog.TryDiscover(roots, StringView()); !found) {
        return Fail(found.Error(), problem, "cannot read the engine plugins: {}",
                    catalog.ErrorText());
    }

    return Result<void>::Success();
}

// 고른 플러그인 하나의 Shaders 폴더를 연결한다(폴더가 없으면 할 일이 없다).
Result<void> MountOne(ShaderSourceTree& tree, const PluginDescriptor& plugin,
                      String& problem) noexcept {
    Allocator& allocator = tree.GetAllocator();
    String directory(allocator);
    String root(allocator);
    if (!directory.TryAssign(plugin.Directory()) || !directory.TryAppend("/") ||
        !directory.TryAppend(ShaderDirectoryName) || !root.TryAssign(PluginRootPrefix) ||
        !root.TryAppend(plugin.Name())) {
        return OutOfMemory(problem);
    }

    bool exists = false;
    const platform::FileStatus checked = platform::PhysicalFileSystem().DirectoryExists(
        directory.View().Data(), directory.View().ByteCount(), exists);
    if (!checked) {
        return Fail(ErrorCode::IoError, problem, "cannot check the folder {}", directory.View());
    }

    if (!exists) {
        return Result<void>::Success();
    }

    if (const ShaderSourceStatus mounted = tree.Mount(root.View(), directory.View()); !mounted) {
        return Fail(MountErrorCode(mounted.code), problem, "cannot mount {} at {}: {}", root.View(),
                    directory.View(), StringView(mounted.message));
    }

    return Result<void>::Success();
}

Result<void> MountAll(ShaderSourceTree& tree, const PluginCatalog& catalog,
                      Span<const usize> plugins, String& problem) noexcept {
    for (const usize plugin : plugins) {
        if (auto mounted = MountOne(tree, catalog.At(plugin), problem); !mounted) {
            return mounted;
        }
    }

    return Result<void>::Success();
}

// path가 `/Plugin/<이름>/…`이면 이름을 준다.
bool PluginNameOf(StringView path, StringView& name) noexcept {
    if (!path.StartsWith(PluginRootPrefix, StringComparison::CaseSensitive)) {
        return false;
    }

    const StringView rest(path.Data() + PluginRootPrefix.ByteCount(),
                          path.ByteCount() - PluginRootPrefix.ByteCount());
    StringView file;
    return rest.Split("/", name, file, StringComparison::CaseSensitive);
}

Result<void> ReportSelection(ErrorCode code, String& problem) noexcept {
    if (code != ErrorCode::NotFound) {
        return OutOfMemory(problem);
    }

    return Fail(code, problem,
                "an engine plugin depends on a plugin that is not in the engine Plugins folder");
}

} // namespace plugin_shader_sources

Result<void> MountBuiltPluginShaderSources(ShaderSourceTree& tree, StringView engineDirectory,
                                           ModuleTable modules, String& problem) noexcept {
    using namespace plugin_shader_sources;
    problem.Clear();
    if (modules.IsEmpty()) {
        return Result<void>::Success();
    }

    Allocator& allocator = tree.GetAllocator();
    Array<StringView> names(allocator);
    if (!names.TryReserve(modules.Size())) {
        return OutOfMemory(problem);
    }

    for (const ModuleTableRow& row : modules) {
        if (!names.TryPushBack(StringView(row.name))) {
            return OutOfMemory(problem);
        }
    }

    PluginCatalog catalog;
    if (auto discovered = Discover(catalog, allocator, engineDirectory, problem); !discovered) {
        return discovered;
    }

    Array<usize> plugins(allocator);
    if (auto found = FindBuiltPlugins(catalog, names.View(), plugins); !found) {
        return ReportSelection(found.Error(), problem);
    }

    return MountAll(tree, catalog, plugins.View(), problem);
}

Result<void> MountPluginShaderSourcesOf(ShaderSourceTree& tree, StringView engineDirectory,
                                        Span<const StringView> virtualPaths,
                                        String& problem) noexcept {
    using namespace plugin_shader_sources;
    problem.Clear();
    Allocator& allocator = tree.GetAllocator();
    PluginCatalog catalog;
    bool discovered = false;
    // 카탈로그의 번호마다 연결했는가다. 같은 플러그인을 여러 경로가 적을 수 있다.
    Array<bool> mounted(allocator);
    Array<usize> plugins(allocator);
    for (const StringView path : virtualPaths) {
        StringView name;
        if (!PluginNameOf(path, name)) {
            continue;
        }

        if (!discovered) {
            if (auto read = Discover(catalog, allocator, engineDirectory, problem); !read) {
                return read;
            }

            if (!mounted.TryResize(catalog.Count())) {
                return OutOfMemory(problem);
            }

            discovered = true;
        }

        if (catalog.Find(name) == IndexNone) {
            return Fail(ErrorCode::NotFound, problem,
                        "there is no engine plugin named '{}' (needed by {})", name, path);
        }

        if (auto found = FindPluginWithDependencies(catalog, name, plugins); !found) {
            return ReportSelection(found.Error(), problem);
        }

        for (const usize plugin : plugins) {
            if (mounted[plugin]) {
                continue;
            }

            if (auto added = MountOne(tree, catalog.At(plugin), problem); !added) {
                return added;
            }

            mounted[plugin] = true;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::shader
