#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Mesh/Common/MeshLodImportFile.h>
#include <Meta/Annotations.h>

namespace rocks {

// 원본 LOD에 따로 넣은 morph target 하나와 그 파일의 기록이다(Docs/Design/MeshEditor 17.10절 MX9f3,
// UE FSkeletalMeshLODInfo::ImportedMorphTargetSourceFilename). 값은 원본의 morph 속성에 있다.
// 기본 메시와 함께 임포트한 morph에는 기록이 없다. 쿠킹 키에 넣지 않는다.
//
// 사용 예:
//   for (const SkeletalMeshMorphFile& entry : lod.morphFiles) { if (entry.morph == smile) { … } }
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct SkeletalMeshMorphFile {
    ROCKS_GENERATED_BODY()

    explicit SkeletalMeshMorphFile(Allocator& allocator) noexcept : file(allocator) {
    }

    // morph target의 이름이다(속성 접두사 없이). LOD 하나에서 겹치지 않는다.
    ROCKS_PROPERTY() Name morph {};
    ROCKS_PROPERTY() MeshLodImportFile file;
};

} // namespace rocks
