#pragma once

#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Platform/File.h>
#include <Projects/EngineDirectory.h>

namespace rocks::engine_content_test {

// Engine/Config/EngineContent.json5의 필수 목록이 asset(예: "/Engine/Materials/M_VertexColor")을 이
// id로 적었는지다. 코드에 고정한 id가 목록과 어긋나면 쿠킹한 게임에서 그 에셋을 찾지 못한다. 파일을
// 읽지 못하면 거짓이다.
inline bool IsRequiredEngineAsset(StringView asset, AssetId id) noexcept {
    constexpr usize EnginePathBytes = 1024;
    constexpr uint64 MaxContentBytes = 1024u * 1024u;
    // 항목 하나의 path에서 id까지의 거리 상한이다.
    constexpr usize EntryBytes = 160;
    SystemAllocator allocator;
    char engine[EnginePathBytes] = {};
    const auto found = FindEngineDirectory(Span<char>(engine));
    StringBuilder<> path(allocator);
    Array<uint8> bytes(allocator);
    bool existed = false;
    if (!found ||
        !path.TryAppendFormat("{}/Config/EngineContent.json5", StringView(engine, found.Value())) ||
        !ReadWholeFile(platform::PhysicalFileSystem(), path.View(), MaxContentBytes, bytes,
                       existed) ||
        !existed) {
        return false;
    }

    StringBuilder<> key(allocator);
    StringBuilder<> value(allocator);
    if (!key.TryAppendFormat("\"{}\"", asset) || !value.TryAppendFormat("\"{}\"", id)) {
        return false;
    }

    const StringView content(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    const usize at = content.Find(key.View());
    if (at == StringView::NotFound) {
        return false;
    }

    const usize rest = content.ByteCount() - at;
    return content.SliceBytes(at, rest < EntryBytes ? rest : EntryBytes).Contains(value.View());
}

} // namespace rocks::engine_content_test
