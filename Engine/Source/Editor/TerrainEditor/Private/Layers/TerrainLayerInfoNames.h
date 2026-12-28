#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

namespace rocks {

struct TerrainLayerInfoFolder;

// 새 layer info 에셋의 폴더와 이름이다(Docs/Design/Terrain 8.10.4절 — UE
// UE::Landscape::GetSharedAssetsPath, GetLayerInfoObjectPackageName). 에셋을 열지 않는다.
//
// 사용 예:
//   StringBuilder<128> path(allocator);
//   (void)TerrainLayerInfoNames::AppendFolder(folder, "/Game/Maps/Valley", path);
//   (void)path.TryAppend("/");
//   (void)TerrainLayerInfoNames::AppendName("Grass", 0, path);
//   // "/Game/Maps/Valley_sharedassets/Grass_LayerInfo"
struct TerrainLayerInfoNames final {
    // 폴더를 out에 붙인다. folder를 쓰면 그 경로(끝의 '/'는 뺀다), 아니면 levelPath 옆의
    // `<레벨>_sharedassets`다. 이름의 상한을 넘는 레벨 이름은 글자 경계에서 자른다. 오류:
    // folder를 쓰지 않는데 levelPath가 비면 NotFound, 할당 실패.
    static Result<void> AppendFolder(const TerrainLayerInfoFolder& folder, StringView levelPath,
                                     StringBuilderBase& out) noexcept;

    // number번째 후보의 에셋 이름을 out에 붙인다: `Grass_LayerInfo`, `Grass_LayerInfo_1`, …. 에셋
    // 이름에 쓸 수 없는 문자는 '_'로 바꾸고, 이름의 상한을 넘는 layer 이름은 글자 경계에서 자른다.
    // 오류: layerName이 UTF-8이 아니면 InvalidArgument, 할당 실패.
    static Result<void> AppendName(StringView layerName, uint32 number,
                                   StringBuilderBase& out) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
