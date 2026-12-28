#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <TerrainTools/Files/TerrainFileReport.h>
#include <TerrainTools/Files/TerrainFileTile.h>

namespace rocks {

namespace platform {

class FileSystem;

} // namespace platform

// 타일로 나눈 파일을 찾는다(Docs/Design/Terrain 7.9.5절 — UE FLandscapeTiledImage). 파일 이름의
// `<x>`와 `<y>`(0부터)나 `<u>`와 `<v>`(1부터)가 타일의 자리다. 폴더 이름의 것은 보지 않는다.
//
// 예: "Maps/Alps_x<x>_y<y>.png"는 Alps_x0_y0.png, Alps_x1_y0.png, …이다.
struct ROCKS_TERRAINTOOLS_API TerrainFileTiles {
    // path의 파일 이름에 자리 표시가 있는지다.
    static bool IsPattern(StringView path) noexcept;

    // path의 타일을 행 우선으로 tiles에 담고 count에 가로와 세로 타일 수를 준다. 자리 표시가 없는
    // path는 그 파일 하나다(있는지 보지 않는다). flipY면 세로 순서를 뒤집는다. 음수 자리의 파일은
    // 뺀다. Error: 맞는 파일이 없음 NotFound, 빠진 자리 NotFound, 두 파일이 같은 자리
    // AlreadyExists, 너무 많음 CapacityExceeded, 폴더를 읽지 못하거나 할당 실패.
    static TerrainFileReport Find(platform::FileSystem& files, StringView path, bool flipY,
                                  Array<TerrainFileTile>& tiles, IntVec2& count) noexcept;

    // path의 타일 가운데 count 격자의 밖에 있는 첫 파일(행 우선)의 경로를 found에 준다. 없으면
    // found는 비어 있다. 더 큰 격자로 쓴 파일이 폴더에 남았는지 볼 때 쓴다: 함께 가져오면 섞인다.
    // 두 축의 자리 표시가 없는 path는 InvalidArgument다. 오류: 폴더를 읽지 못함, 할당 실패.
    static Result<void> FindOutside(platform::FileSystem& files, StringView path, IntVec2 count,
                                    String& found) noexcept;

    // 고른 파일이 타일 가운데 하나면(이름이 x0_y0이나 u1_v1 꼴이고 이웃 타일이 있다) 자리 표시가 든
    // 경로를 pattern에 준다. 아니면 pattern은 비어 있다. 축마다 가장 작은 수가 0이면 0부터 세는
    // 표시, 아니면 1부터 세는 표시다. 빠진 타일이 있는지는 Find가 알린다. 오류: 폴더를 읽지 못함,
    // 할당 실패.
    //
    // 예: "Maps/Alps_x0_y3.png" → "Maps/Alps_x<x>_y<y>.png", x와 y가 1부터면
    // "Maps/Alps_x<u>_y<v>.png".
    static Result<void> MakePattern(platform::FileSystem& files, StringView path,
                                    String& pattern) noexcept;
};

} // namespace rocks
