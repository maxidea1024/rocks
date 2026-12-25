#include "MaterialCookLog.h"

#include <Core/Move.h>
#include <Core/Text/String.h>
#include <HostConfig/HostSettings.h>
#include <MaterialCook/MaterialCookFormats.h>
#include <Platform/File.h>
#include <ShaderCompiler/CurrentShaderHost.h>
#include <ShaderCompiler/ShaderCompileManager.h>
#include <ShaderCompilerCommon/ShaderFormatDefinition.h>
#include <TargetProfiles/TargetProfile.h>
#include <stdio.h>

// 머티리얼 쿠킹 처리기의 형식 사실 읽기다(Docs/Design/MaterialSystem 12.8절 MS3d4).
namespace rocks {

namespace {

// 엔진 폴더·형식 폴더 경로의 최대 byte다.
constexpr usize FormatPathBytes = 1024;
// 형식 정의 파일의 확장자다.
constexpr StringView FormatExtension = shader::ShaderFormatFileExtension;

struct FormatNames {
    Array<String>* names = nullptr;
    bool failed = false;
};

bool CollectFormat(const platform::DirectoryEntry& entry, void* context) noexcept {
    FormatNames& collected = *static_cast<FormatNames*>(context);
    const StringView name(entry.name, entry.nameBytes);
    if (entry.info.type != platform::FileType::File ||
        name.ByteCount() <= FormatExtension.ByteCount() ||
        !(StringView(name.Data() + name.ByteCount() - FormatExtension.ByteCount(),
                     FormatExtension.ByteCount()) == FormatExtension)) {
        return true;
    }

    String id(collected.names->GetAllocator());
    if (!id.TryAssign(StringView(name.Data(), name.ByteCount() - FormatExtension.ByteCount())) ||
        !collected.names->TryPushBack(Move(id))) {
        collected.failed = true;
        return false;
    }

    return true;
}

} // namespace

Result<void> LoadMaterialCookFormats(Allocator& allocator,
                                     Array<shader::ShaderFormatFacts>& out,
                                     Array<String>* compilable) noexcept {
    out.Clear();
    if (compilable != nullptr) {
        compilable->Clear();
    }

    char engine[FormatPathBytes] = {};
    auto found = FindEngineDirectory(Span<char>(engine, sizeof(engine)));
    if (!found) {
        Log::Error(LogMaterialCook, "The engine folder was not found; material shader formats are "
                                    "unknown");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    char directory[FormatPathBytes] = {};
    const int written = snprintf(directory, sizeof(directory), "%.*s/Config/ShaderFormats",
                                 static_cast<int>(found.Value()), engine);
    if (written <= 0 || static_cast<usize>(written) >= sizeof(directory)) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Array<String> names(allocator);
    FormatNames collected{&names, false};
    const platform::FileStatus listed = platform::PhysicalFileSystem().EnumerateDirectory(
        directory, static_cast<usize>(written), &CollectFormat, &collected);
    if (collected.failed) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!listed) {
        Log::Error(LogMaterialCook, "The shader format folder {Folder} cannot be listed",
                   StringView(directory, static_cast<usize>(written)));
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // id 순이다(설정 키가 결정적이게).
    for (usize index = 1; index < names.Size(); ++index) {
        for (usize at = index;
             at > 0 && StringView::CompareBytes(names[at].View(), names[at - 1].View()) < 0; --at) {
            String swap = Move(names[at]);
            names[at] = Move(names[at - 1]);
            names[at - 1] = Move(swap);
        }
    }

    for (const String& id : names) {
        shader::ShaderFormatSnapshot snapshot(allocator);
        if (const shader::ShaderFormatStatus loaded =
                shader::LoadShaderFormatSnapshot(directory, id.View(), snapshot);
            !loaded) {
            Log::Error(LogMaterialCook, "Shader format definition {Format} cannot be read ({Path})",
                       id.View(), StringView(loaded.path));
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto pushed = out.TryPushBack(shader::MakeShaderFormatFacts(snapshot.definition));
            !pushed) {
            return pushed;
        }

        const shader::ShaderFormatDefinition& definition = snapshot.definition;
        if (compilable == nullptr || definition.state != shader::ShaderFormatState::Supported ||
            !definition.CanProduceOn(shader::CurrentShaderHost())) {
            continue;
        }

        String named(compilable->GetAllocator());
        Result<void> kept = named.TryAssign(id.View());
        if (kept) {
            kept = compilable->TryPushBack(Move(named));
        }

        if (!kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

const shader::ShaderFormatFacts*
FindMaterialCookFormat(Span<const shader::ShaderFormatFacts> formats, StringView id) noexcept {
    for (const shader::ShaderFormatFacts& facts : formats) {
        if (facts.FormatId() == id) {
            return &facts;
        }
    }

    return nullptr;
}

const shader::ShaderFormatFacts*
FindHostMaterialFormat(const TargetProfile& profile,
                       Span<const shader::ShaderFormatFacts> formats) noexcept {
    if (ShaderCookBackendCount(profile) == 0) {
        return nullptr;
    }

    const ShaderFormatList* list = profile.shaderFormats.Find(ShaderCookBackendAt(profile, 0));
    return list == nullptr || list->formats.IsEmpty()
               ? nullptr
               : FindMaterialCookFormat(formats, list->formats[0].View());
}

} // namespace rocks
