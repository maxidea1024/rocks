#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <GraphicsTypes/SparseVolumeTextureFormat.h>
#include <Texture/SparseVolumeTextureImportOptions.h>
#include <VdbCodec/VdbFile.h>

// VDB 파일의 grid 성분에 이름을 붙이고, 옵션이 가리키는 성분을 텍스처 속성의 칸에
// 잇는다(Docs/Design/Renderer 48.11절 5).
namespace rocks::vdb_import {

// 속성 하나의 성분 칸 수와 두 속성의 칸 수다(칸 번호 = 속성 × 4 + 성분).
inline constexpr usize ComponentSlots = 4;
inline constexpr usize SlotCount = usize(graphics::SparseVolumeAttributeCount) * ComponentSlots;
inline constexpr usize NoSource = IndexNone;
// 칸 번호의 옵션 경로다.
inline constexpr StringView SlotOptionNames[SlotCount] = {
    "attributesA.x", "attributesA.y", "attributesA.z", "attributesA.w",
    "attributesB.x", "attributesB.y", "attributesB.z", "attributesB.w"};

// 고를 수 있는 소스 하나(grid의 성분 하나)다.
struct Source {
    explicit Source(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    // 파일 안 grid 번호와 그 성분 번호다.
    usize grid = 0;
    uint32 component = 0;
};

// 지원하는 grid의 소스를 파일 순서로 적는다. 이름은 성분이 하나면 grid 이름, 여럿이면 `.X`·`.Y`·
// `.Z`·`.W`를 붙인 것이다. 이름이 없거나 UTF-8이 아닌 grid는 `[<파일 안 번호>]`로 부른다. 앞의
// 소스와 이름이 같으면 겹치지 않을 때까지 `[1]`, `[2]`…를 붙인다. 오류: 할당 실패.
ROCKS_TEXTURETOOLS_API Result<void> ListSources(const VdbFile& file, Array<Source>& out) noexcept;

// name인 소스의 번호다(대소문자까지 같아야 한다). 없으면 NoSource다.
ROCKS_TEXTURETOOLS_API usize FindSource(Span<const Source> sources, StringView name) noexcept;

// 칸마다 넣을 소스와 두 속성의 형식이다.
struct Assignment {
    // 소스 번호다(빈 칸은 NoSource).
    usize slots[SlotCount] = {NoSource, NoSource, NoSource, NoSource,
                              NoSource, NoSource, NoSource, NoSource};
    graphics::PixelFormat formats[graphics::SparseVolumeAttributeCount] = {
        graphics::PixelFormat::Unknown, graphics::PixelFormat::Unknown};
    // formats를 정한 옵션 값이다(칸이 빈 속성은 기본값 그대로다).
    SparseVolumeImportFormat importFormats[graphics::SparseVolumeAttributeCount] = {
        SparseVolumeImportFormat::Float16, SparseVolumeImportFormat::Float16};
    // 자동 배정에서 칸이 모자라 버린 소스 수다.
    usize ignored = 0;
};

// 옵션으로 칸을 정한다. options가 null이거나 이름이 모두 비면 자동 배정이다. 오류: 이름이 소스에
// 없으면 NotFound(missing = 그 칸 번호).
ROCKS_TEXTURETOOLS_API Result<Assignment>
AssignSources(Span<const Source> sources, const SparseVolumeTextureImportOptions* options,
              usize& missing) noexcept;

} // namespace rocks::vdb_import
