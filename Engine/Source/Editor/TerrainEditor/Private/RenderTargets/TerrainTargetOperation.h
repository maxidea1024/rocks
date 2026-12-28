#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 지형과 render target 사이에서 하는 일이다(Docs/Design/Terrain 17.6절).
enum class TerrainTargetOperation : uint8 {
    ExportHeights,
    ImportHeights,
    ExportWeights,
    ImportWeights
};

// render target의 값을 지형에 넣는지다. 거짓이면 지형의 값을 render target에 쓴다.
constexpr bool IsTerrainTargetImport(TerrainTargetOperation operation) noexcept {
    return operation == TerrainTargetOperation::ImportHeights ||
           operation == TerrainTargetOperation::ImportWeights;
}

// 칠 layer의 weight인지다. 거짓이면 높이다.
constexpr bool IsTerrainTargetWeights(TerrainTargetOperation operation) noexcept {
    return operation == TerrainTargetOperation::ExportWeights ||
           operation == TerrainTargetOperation::ImportWeights;
}

// 콘솔 명령의 이름이다. 로그의 줄도 이 이름으로 시작한다.
constexpr StringView TerrainTargetCommandName(TerrainTargetOperation operation) noexcept {
    switch (operation) {
    case TerrainTargetOperation::ExportHeights:
        return "terrain.render_target.export_heights";
    case TerrainTargetOperation::ImportHeights:
        return "terrain.render_target.import_heights";
    case TerrainTargetOperation::ExportWeights:
        return "terrain.render_target.export_weights";
    case TerrainTargetOperation::ImportWeights:
        break;
    }

    return "terrain.render_target.import_weights";
}

} // namespace rocks
