#include <Projects/ProjectPluginSet.h>

#include "ProjectsAllocator.h"

#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Projects/ProjectLocation.h>

// 프로젝트 플러그인 목록이다(Docs/Design/ModularGameplay 6.1절). 규칙은 PluginCatalog와
// EnabledPluginSet이 갖고 여기는 읽는 순서만 정한다.
ROCKS_DEFINE_HOST_SERVICE(rocks::ProjectPluginSet)

namespace rocks {

namespace {

constexpr StringView PluginSetFolder = "/Plugins";

} // namespace

ProjectPluginSet::ProjectPluginSet() noexcept = default;
ProjectPluginSet::~ProjectPluginSet() noexcept = default;

Result<void> ProjectPluginSet::Fail(ErrorCode error, StringView path, StringView reason) noexcept {
    // 끝 NUL 한 칸을 남긴다. 넘치면 잘린다.
    FixedStringBuilder text{Span<char>(error_, ErrorTextBytes - 1)};
    (void)text.TryAppendFormat("{}: {}", path, reason);
    error_[text.ByteCount()] = '\0';
    return Result<void>::Failure(error);
}

Result<void> ProjectPluginSet::Fail(ErrorCode error, StringView reason) noexcept {
    FixedStringBuilder text{Span<char>(error_, ErrorTextBytes - 1)};
    (void)text.TryAppend(reason);
    error_[text.ByteCount()] = '\0';
    return Result<void>::Failure(error);
}

Result<void> ProjectPluginSet::Load(StringView projectDirectory,
                                    StringView engineDirectory) noexcept {
    error_[0] = '\0';
    if (loaded_) {
        return Fail(ErrorCode::AlreadyExists, projectDirectory,
                    "this plugin set has already read a project");
    }

    if (projectDirectory.IsEmpty()) {
        loaded_ = true;
        return Result<void>::Success();
    }

    Allocator& allocator = detail::ProjectsAllocator();
    String directory(allocator);
    String name(allocator);
    if (auto found = ResolveProjectArgument(projectDirectory, directory, name); !found) {
        return Fail(found.Error(), projectDirectory, "cannot find the project file");
    }

    String descriptorPath(allocator);
    String projectPlugins(allocator);
    String enginePlugins(allocator);
    if (!descriptorPath.TryAppend(directory.View()) || !descriptorPath.TryAppend("/") ||
        !descriptorPath.TryAppend(name.View()) ||
        !descriptorPath.TryAppend(ProjectDescriptorExtension) ||
        !projectPlugins.TryAppend(directory.View()) || !projectPlugins.TryAppend(PluginSetFolder) ||
        (!engineDirectory.IsEmpty() && (!enginePlugins.TryAppend(engineDirectory) ||
                                        !enginePlugins.TryAppend(PluginSetFolder)))) {
        return Fail(ErrorCode::OutOfMemory, projectDirectory, "out of memory");
    }

    if (auto read = project_.TryRead(descriptorPath.View()); !read) {
        return Fail(read.Error(), project_.ErrorText());
    }

    const StringView engineRoots[] = {enginePlugins.View()};
    const Span<const StringView> roots =
        engineDirectory.IsEmpty() ? Span<const StringView>() : Span<const StringView>(engineRoots);
    if (auto discovered = catalog_.TryDiscover(roots, projectPlugins.View()); !discovered) {
        return Fail(discovered.Error(), catalog_.ErrorText());
    }

    loaded_ = true;
    hasProject_ = true;
    return Result<void>::Success();
}

Result<void> ProjectPluginSet::Resolve(const PluginResolveContext& context) noexcept {
    error_[0] = '\0';
    if (!hasProject_) {
        targetType_ = context.targetType;
        return Result<void>::Success();
    }

    // 타깃 이름은 해석 문장에만 쓴다(`<프로젝트>Editor`·`<프로젝트>Server`).
    String target(detail::ProjectsAllocator());
    if (!target.TryAppend(project_.Name()) ||
        !target.TryAppend(DescriptorTargetTypeNames[static_cast<usize>(context.targetType)])) {
        return Fail(ErrorCode::OutOfMemory, project_.Name(), "out of memory");
    }

    if (auto resolved = enabled_.TryResolve(context, target.View(), Span<const PluginReference>(),
                                            project_, catalog_);
        !resolved) {
        return Fail(resolved.Error(), enabled_.ErrorText());
    }

    targetType_ = context.targetType;
    return Result<void>::Success();
}

Result<void> ProjectPluginSet::AppendDirectories(Array<StringView>& out) const noexcept {
    for (usize index = 0; index < Count(); ++index) {
        if (auto pushed = out.TryPushBack(At(index).Directory()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
