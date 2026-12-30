#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/AssetSourceRoots.h>

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks {

// 에셋을 만들지 않고 읽은 임포트 원본 묶음이다(AssetService::ReadImportFile — Docs/Design/
// MeshEditor 10.14절 1). sources의 view는 storage를 가리키므로 이 객체가 사는 동안 유효하다.
// 이동해도 유효하다(배열 저장소의 주소는 그대로다).
struct AssetImportFile {
    // 읽은 파일 하나다.
    struct Source {
        explicit Source(Allocator& allocator) noexcept
            : role(allocator), path(allocator), bytes(allocator) {
        }

        String role;
        String path;
        Array<uint8> bytes;
    };

    explicit AssetImportFile(Allocator& allocator) noexcept
        : sources(allocator), location(allocator), storage(allocator) {
    }

    // 임포터가 받는 것과 같은 목록이다: 주 파일, 그다음 주 파일이 꼭 필요로 하는 파일들이다.
    Array<AssetImportSource> sources;
    // 주 파일의 기록 위치다(원본 루트 기준 — 임포트 기록과 같은 형식).
    AssetSourceLocation location;
    Array<Source> storage;
};

} // namespace rocks
