#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/AssetSourceRoots.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageReader.h>
#include <Base/Compiler.h>
#include <Core/FileRead.h>
#include <Core/Text/String.h>
#include <Platform/File.h>

// 저장소 Engine 폴더의 파일(에셋, 원본, 설정)을 읽는 시험 도우미다. 여러 시험 파일에 있던 사본을
// 모았다.
namespace rocks::material_cook_test {

// 시험이 읽는 엔진 파일의 크기 상한이다.
inline constexpr uint64 MaxEngineFileBytes = 1024u * 1024u;

// 저장소 Engine 폴더 아래 relative 파일 경로다(이 파일의 위치 기준 — Engine/Source/Developer/
// MaterialCook/Tests에서 네 단계 위).
inline bool EnginePath(StringView relative, String& out) noexcept {
    // 파일 이름과 디렉터리 넷(Tests·MaterialCook·Developer·Source)을 걷어 낸다. __FILE__가 뿌리
    // 기준 상대 경로면(-fmacro-prefix-map) 앞부분이 "Engine/"이 된다(작업 디렉터리 = 저장소 뿌리).
    constexpr uint32 LevelsBelowEngine = 5;
    const StringView source(__FILE__);
    usize cut = source.ByteCount();
    for (uint32 level = 0; level < LevelsBelowEngine && cut > 0; ++level) {
        --cut;
        while (cut > 0 && source.Data()[cut - 1] != '/' && source.Data()[cut - 1] != '\\') {
            --cut;
        }
    }

    return out.TryAssign(StringView(source.Data(), cut)).IsOk() && out.TryAppend(relative).IsOk();
}

// 저장소 파일을 읽는다(예: "Config/EngineContent.json5"). 없거나 MaxEngineFileBytes를 넘으면
// 거짓이다.
inline bool ReadEngineFile(StringView relative, Allocator& allocator, Array<uint8>& out) noexcept {
    String path(allocator);
    bool existed = false;
    return EnginePath(relative, path) &&
           ReadWholeFile(platform::PhysicalFileSystem(), path.View(), MaxEngineFileBytes, out,
                         existed)
               .IsOk() &&
           existed;
}

#if ROCKS_WITH_EDITOR_DATA
// 엔진 에셋 package(예: "Content/Materials/M_TextOpaque.rasset")의 id가 asset이고, 지금의 원본
// source(예: "SourceArt/Materials/M_TextOpaque.rmaterial")로 임포트한 것인가다. 원본만 고치고 다시
// 임포트하지 않으면 거짓이다.
inline bool IsEngineAssetImportedFrom(StringView package, StringView source, AssetId asset,
                                      Allocator& allocator) noexcept {
    Array<uint8> bytes(allocator);
    if (!ReadEngineFile(package, allocator, bytes)) {
        return false;
    }

    PackageReadOptions options;
    options.expectedKind = PackageKind::Editor;
    auto contents = ReadPackage(allocator, bytes.View(), options);
    if (!contents || contents.Value().header.assetId != asset) {
        return false;
    }

    auto record = ReadImportRecord(allocator, asset, contents.Value().importRecord);
    if (!record || record.Value().sources.Size() != 1) {
        return false;
    }

    const ImportSource& imported = record.Value().sources[0];
    String path(allocator);
    Array<uint8> buffer(allocator);
    if (imported.relativePath.View() != source || !EnginePath(source, path) ||
        !buffer.TryResize(ImportStatusReadBytes)) {
        return false;
    }

    ErrorCode error = ErrorCode::None;
    return CheckImportSource(platform::PhysicalFileSystem(), path.View(), imported.bytes,
                             imported.hash, buffer.View(), error) == AssetDiagnosticCode::None;
}
#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks::material_cook_test
