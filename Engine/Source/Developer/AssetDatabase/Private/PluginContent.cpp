#include "PluginContent.h"

#include <AssetDatabase/ProjectLayout.h>
#include <Core/FileError.h>
#include <Platform/File.h>

// 플러그인 콘텐츠 폴더의 공용 규칙이다(해석은 Projects의 ProjectPluginSet이 한다).
namespace rocks::asset_database_detail {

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

Result<void> LoadLayoutPlugins(const ProjectLayout& layout, ProjectPluginSet& plugins) noexcept {
    return plugins.Load(layout.HasMount(AssetMount::Game) ? layout.Root() : StringView(),
                        layout.EngineDirectory());
}

Result<void> CopyPluginError(ErrorCode error, const ProjectPluginSet& plugins,
                             String& text) noexcept {
    text.Clear();
    if (error != ErrorCode::OutOfMemory && !text.TryAssign(plugins.ErrorText())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Failure(error);
}

Result<void> FailWithPath(String& text, ErrorCode error, StringView path,
                          StringView reason) noexcept {
    text.Clear();
    if (error == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(error);
    }

    if (!text.TryAppend(path) || !text.TryAppend(": ") || !text.TryAppend(reason)) {
        text.Clear();
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Failure(error);
}

} // namespace rocks::asset_database_detail
