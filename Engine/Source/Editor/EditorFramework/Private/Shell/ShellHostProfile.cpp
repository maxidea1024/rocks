#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellHostProfile.h>

#include <AssetDatabase/ProjectLayout.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <MaterialCook/MaterialCookFormats.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/File.h>
#include <ReflectionText/TextDiagnostics.h>
#include <ShaderCore/ShaderFormatFacts.h>
#include <TargetProfiles/TargetProfile.h>

namespace rocks::editor {

namespace {

// 프로필의 타입을 가진 모듈이다.
constexpr StringView HostProfileModule = "AssetCooker";
constexpr usize HostProfilePathBytes = 260;

} // namespace

ShellHostProfile::ShellHostProfile(Allocator& allocator, ModuleLoader& modules, TypeRegistry& types,
                                   EditorAssetSession& assets) noexcept
    : allocator_(allocator), modules_(modules), types_(types), assets_(assets) {
}

Result<void> ShellHostProfile::Read(TargetProfile& profile,
                                    Array<shader::ShaderFormatFacts>& formats) noexcept {
    if (const ModuleLoadReport loaded = modules_.Load(HostProfileModule); !loaded.IsOk()) {
        const ErrorCode error =
            loaded.error != ErrorCode::None ? loaded.error : ErrorCode::Unsupported;
        Log::Error(LogEditorFramework,
                   "The host target profile cannot be read without module {Module} ({Error})",
                   HostProfileModule, ErrorCodeName(error));
        return Result<void>::Failure(error);
    }

    StringBuilder<HostProfilePathBytes> engineConfig(allocator_);
    if (auto made = engineConfig.TryAppendFormat("{}/Config", assets_.Layout().EngineDirectory());
        !made) {
        return made;
    }

    EditorPackageSet& packages = assets_.Packages();
    reflection_text::TextDiagnostics diagnostics(allocator_);
    const TargetProfileContext context{&allocator_,
                                       &platform::PhysicalFileSystem(),
                                       &packages.Registry(),
                                       packages.Access(),
                                       &types_,
                                       engineConfig.View(),
                                       assets_.Layout().ConfigDirectory()};
    if (auto read = ReadHostTargetProfile(context, {}, profile, diagnostics, nullptr); !read) {
        for (usize index = 0; index < diagnostics.Count(); ++index) {
            const reflection_text::TextDiagnostic item = diagnostics.Get(index);
            Log::Error(LogEditorFramework, "Host target profile: {Path}: {Message}", item.path,
                       item.message);
        }

        Log::Error(LogEditorFramework, "The host target profile could not be read ({Error})",
                   ErrorCodeName(read.Error()));
        return read;
    }

    auto loaded = LoadMaterialCookFormats(allocator_, formats);
    if (!loaded) {
        Log::Error(LogEditorFramework, "The shader formats could not be read ({Error})",
                   ErrorCodeName(loaded.Error()));
    }

    return loaded;
}

} // namespace rocks::editor
