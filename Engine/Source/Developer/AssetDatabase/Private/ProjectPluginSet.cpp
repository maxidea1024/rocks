#include "ProjectPluginSet.h"

#include <AssetDatabase/ProjectLayout.h>
#include <Base/Compiler.h>
#include <Core/FileError.h>
#include <Platform/File.h>
#include <Projects/ProjectLocation.h>

// 프로젝트 플러그인의 읽기·해석이다(규칙은 Projects가 갖는다).
namespace rocks::asset_database_detail {

namespace {

// 플러그인 폴더 이름이다.
constexpr StringView PluginsFolder = "/Plugins";

} // namespace

const PluginResolveContext ToolPluginContext{
    .targetType = DescriptorTargetType::Editor,
    .platform = ROCKS_PLATFORM_WINDOWS ? DescriptorPlatform::Windows : DescriptorPlatform::MacOS,
    .configuration = ROCKS_BUILD_DEBUG         ? DescriptorConfiguration::Debug
                     : ROCKS_BUILD_DEVELOPMENT ? DescriptorConfiguration::Development
                                               : DescriptorConfiguration::Release,
    .hostTool = true};

ProjectPluginSet::ProjectPluginSet(Allocator& allocator) noexcept
    : allocator_(&allocator), name_(allocator), directory_(allocator), error_(allocator) {
}

Result<void> ProjectPluginSet::Fail(ErrorCode error, StringView path, StringView reason) noexcept {
    error_.Clear();
    if (error == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(error);
    }

    if (!error_.TryAppend(path) || !error_.TryAppend(": ") || !error_.TryAppend(reason)) {
        error_.Clear();
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Failure(error);
}

Result<void> ProjectPluginSet::Load(const ProjectLayout& layout) noexcept {
    error_.Clear();
    if (auto found = FindProjectFrom(layout.Root(), directory_, name_); !found) {
        return Fail(found.Error(), layout.Root(), "cannot find the project file");
    }

    String descriptorPath(*allocator_);
    String projectPlugins(*allocator_);
    String enginePlugins(*allocator_);
    const StringView engine = layout.EngineDirectory();
    if (!descriptorPath.TryAppend(directory_.View()) || !descriptorPath.TryAppend("/") ||
        !descriptorPath.TryAppend(name_.View()) ||
        !descriptorPath.TryAppend(ProjectDescriptorExtension) ||
        !projectPlugins.TryAppend(directory_.View()) || !projectPlugins.TryAppend(PluginsFolder) ||
        (!engine.IsEmpty() &&
         (!enginePlugins.TryAppend(engine) || !enginePlugins.TryAppend(PluginsFolder)))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto read = project_.TryRead(descriptorPath.View()); !read) {
        return Fail(read.Error(), descriptorPath.View(), project_.ErrorText());
    }

    // 엔진 디렉터리가 없는 구성(단위 시험)은 프로젝트 플러그인만 찾는다.
    const StringView engineRoots[] = {enginePlugins.View()};
    const Span<const StringView> roots =
        engine.IsEmpty() ? Span<const StringView>() : Span<const StringView>(engineRoots);
    if (auto discovered = catalog_.TryDiscover(roots, projectPlugins.View()); !discovered) {
        return Fail(discovered.Error(), directory_.View(), catalog_.ErrorText());
    }

    return Result<void>::Success();
}

Result<void> ProjectPluginSet::Resolve(const PluginResolveContext& context,
                                       EnabledPluginSet& enabled) noexcept {
    error_.Clear();
    // 타깃 이름은 해석 문장에만 쓴다(`<프로젝트>Editor`·`<프로젝트>Game`).
    String target(*allocator_);
    if (!target.TryAppend(name_.View()) ||
        !target.TryAppend(DescriptorTargetTypeNames[static_cast<usize>(context.targetType)])) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto resolved = enabled.TryResolve(context, target.View(), Span<const PluginReference>(),
                                           project_, catalog_);
        !resolved) {
        return Fail(resolved.Error(), directory_.View(), enabled.ErrorText());
    }

    return Result<void>::Success();
}

StringView PluginFolder(const PluginDescriptor& plugin) noexcept {
    const StringView path = plugin.FilePath();
    usize end = path.ByteCount();
    while (end != 0 && path.Data()[end - 1] != '/' && path.Data()[end - 1] != '\\') {
        --end;
    }

    return path.SliceBytes(0, end == 0 ? 0 : end - 1);
}

Result<bool> HasPluginContent(Allocator& scratch, StringView folder) noexcept {
    String path(scratch);
    if (!path.TryAppend(folder) || !path.TryAppend("/") || !path.TryAppend(PluginContentFolder)) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    platform::FileInfo info;
    const platform::FileStatus status =
        platform::PhysicalFileSystem().Stat(path.View().Data(), path.View().ByteCount(), info);
    if (!status) {
        const ErrorCode error = FileErrorCode(status);
        return error == ErrorCode::NotFound ? Result<bool>::Success(false)
                                            : Result<bool>::Failure(error);
    }

    return Result<bool>::Success(info.type == platform::FileType::Directory);
}

} // namespace rocks::asset_database_detail
