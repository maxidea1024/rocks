#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

// VDB 임포터(sparse_volume·sparse_volume_sequence)의 옵션이다(Docs/Design/Renderer 48.11절 5).
// 기록에 남아 재임포트가 같은 데이터를 고른다. 이 모듈에 두는 까닭은 TextureImportOptions와 같다.
namespace rocks {

// voxel 하나를 저장하는 형식이다. 성분 수는 채운 칸이 정한다.
ROCKS_ENUM()
enum class SparseVolumeImportFormat : uint8 {
    // 8비트 [0, 1]이다. 밀도처럼 범위가 정해진 값에 쓴다.
    Unorm8 = 0,
    // 16비트 float다.
    Float16 = 1,
    // 32비트 float다.
    Float32 = 2,
};

// 속성 하나(텍스처의 네 성분)에 넣을 소스다. 소스 이름은 성분이 하나인 grid면 grid 이름(`density`),
// 벡터 grid면 `<grid>.X`·`.Y`·`.Z`·`.W`다. 빈 칸에는 0이 들어간다.
ROCKS_STRUCT()
struct SparseVolumeAttributeImport {
    ROCKS_GENERATED_BODY()

    explicit SparseVolumeAttributeImport(Allocator& allocator) noexcept
        : x(allocator), y(allocator), z(allocator), w(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Import Settings", Help = "Storage format of the attribute.")
    SparseVolumeImportFormat format = SparseVolumeImportFormat::Float16;
    ROCKS_PROPERTY(Edit, Category = "Import Settings",
                   Help = "Grid (or grid component such as velocity.X) stored in the X channel.")
    String x;
    ROCKS_PROPERTY(Edit, Category = "Import Settings",
                   Help = "Grid (or grid component such as velocity.X) stored in the Y channel.")
    String y;
    ROCKS_PROPERTY(Edit, Category = "Import Settings",
                   Help = "Grid (or grid component such as velocity.X) stored in the Z channel.")
    String z;
    ROCKS_PROPERTY(Edit, Category = "Import Settings",
                   Help = "Grid (or grid component such as velocity.X) stored in the W channel.")
    String w;
};

// 여덟 이름이 모두 비면 자동 배정이다: density가 있고 나머지 성분이 네 칸에 맞으면 A.x에 density를
// Unorm8로, 나머지를 B에 Float16으로 넣고, 아니면 파일 순서로 A.x부터 B.w까지 Float16으로 넣는다.
// 이때 format은 쓰지 않는다.
ROCKS_STRUCT()
struct SparseVolumeTextureImportOptions {
    ROCKS_GENERATED_BODY()

    explicit SparseVolumeTextureImportOptions(Allocator& allocator) noexcept
        : attributesA(allocator), attributesB(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Import Settings", DisplayName = "Attributes A",
                   Help = "Leave every channel of both attributes empty to assign the grids "
                          "automatically.")
    SparseVolumeAttributeImport attributesA;
    ROCKS_PROPERTY(Edit, Category = "Import Settings", DisplayName = "Attributes B",
                   Help = "Leave every channel of both attributes empty to assign the grids "
                          "automatically.")
    SparseVolumeAttributeImport attributesB;
};

} // namespace rocks
