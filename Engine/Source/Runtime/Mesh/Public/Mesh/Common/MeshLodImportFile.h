#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

// 메시 LOD 하나를 따로 임포트한 원본 파일의 기록이다(Docs/Design/MeshEditor 10장 MXD17, UE
// FStaticMeshSourceModel·FSkeletalMeshLODInfo::SourceImportFilename).
namespace rocks {

// 원본 파일의 자리다. 임포트 기록(ImportRecord sources[])과 같은 형식이라 다른 기기에서도 찾는다.
// 기본 메시와 함께 임포트한 LOD는 비어 있다(메시의 임포트 기록이 그 파일을 안다).
//
// 사용 예:
//   if (!lod.importFile.path.IsEmpty()) { /* AssetSourceRoots로 절대 경로를 얻는다 */ }
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct MeshLodImportFile {
    ROCKS_GENERATED_BODY()

    explicit MeshLodImportFile(Allocator& allocator) noexcept : root(allocator), path(allocator) {
    }

    // 원본 루트 이름이다(비면 루트 없음 — path가 절대 경로다).
    ROCKS_PROPERTY() String root;
    // 루트 기준 `/` 상대 경로다. 비면 기록이 없다.
    ROCKS_PROPERTY() String path;
};

} // namespace rocks
