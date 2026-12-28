#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class TerrainToolSettings;
struct TerrainFileLayer;
struct TerrainNewLayer;

// Import/Export 도구에서 체크한 파일들이다(Docs/Design/Terrain 8.10.6절 TN8e2). 도구 설정과 대상
// 지형의 칠 layer에서 그때마다 만든다. 지형에 없거나 layer info가 없는 칠 layer는 체크했어도 들지
// 않는다. 새 지형의 파일(ReadNew)과 Copy/Paste 상자의 파일(ReadRegion)도 담는다.
//
// 사용 예:
//   TerrainTransferSelection selection;
//   auto read = selection.Read(settings, layers.View(), isExporting);
//   if (read && selection.HasEveryFile()) { ... }
struct TerrainTransferSelection {
    // 체크한 칠 layer 하나다.
    struct Layer {
        friend bool operator==(const Layer& left, const Layer& right) noexcept {
            return left.name == right.name && left.layerInfo == right.layerInfo &&
                   left.file.View() == right.file.View();
        }

        Name name;
        // ReadNew가 채운 것은 null일 수 있다.
        AssetId layerInfo;
        // 정하지 않았으면 비어 있다.
        String file{TerrainAllocator()};
    };

    // 설정을 읽는다. isExporting이면 파일은 내보낼 것이고 아니면 가져올 것이다. layers의 순서가
    // 그대로 남는다. 오류: 할당 실패 OutOfMemory(이 객체는 아무것도 체크하지 않은 것이 된다).
    Result<void> Read(const TerrainToolSettings& settings, Span<const TerrainFileLayer> layers,
                      bool isExporting) noexcept;
    // New 도구에서 가져올 것이다: 높이 파일과, 파일을 정한 칠 layer. 오류는 Read와 같다.
    Result<void> ReadNew(const TerrainToolSettings& settings,
                         Span<const TerrainNewLayer> rows) noexcept;
    // Copy/Paste 상자로 읽어들일 것이다: 늘 드는 높이 파일과, 체크한 칠 layer. 오류는 Read와 같다.
    Result<void> ReadRegion(const TerrainToolSettings& settings,
                            Span<const TerrainFileLayer> layers) noexcept;

    // 체크한 것의 수다.
    usize Count() const noexcept {
        return layers.Size() + (usesHeightmap ? 1u : 0u);
    }
    // 체크하고 파일도 정한 것의 수다.
    usize FileCount() const noexcept;
    // 체크한 것이 있고 모두 파일이 있는지다.
    bool HasEveryFile() const noexcept {
        return Count() > 0 && FileCount() == Count();
    }
    // 두 칠 layer가 같은 layer info를 쓰는지다. 그 weight는 하나라 두 파일을 함께 넣을 수 없다.
    // 목록의 조작은 막지만 Inspector에서 목록을 직접 고치면 그렇게 된다.
    bool HasSharedLayerInfo() const noexcept;
    // 처음 것의 파일이다. 체크한 것이 없으면 비어 있다.
    StringView FirstFile() const noexcept {
        return usesHeightmap      ? heightmapFile.View()
               : layers.IsEmpty() ? StringView()
                                  : layers[0].file.View();
    }

    friend bool operator==(const TerrainTransferSelection& left,
                           const TerrainTransferSelection& right) noexcept;

    bool usesHeightmap = false;
    bool flipY = false;
    // 내보낼 때 고른 edit layer만 읽는다.
    bool usesEditLayer = true;
    // 내보낼 때 region이 있는 지형도 파일 하나로 쓴다.
    bool exportsSingleFile = false;
    // usesHeightmap이 거짓이면 비어 있다.
    String heightmapFile{TerrainAllocator()};
    Array<Layer> layers{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
