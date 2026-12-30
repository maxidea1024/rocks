#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Tools/TerrainToolTarget.h"

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class TerrainCommandReport;
class TerrainEditorWorldService;
class World;

namespace editor {

class TransactionHistory;

} // namespace editor

// 명령이 고치거나 읽을 지형과 edit layer다(Docs/Design/Terrain 8.9.8절 명령줄).
//
// 사용 예:
//   TerrainCommandTarget target(world, service, history);
//   auto chosen = target.Choose(report, options.terrain, options.layer);
//   if (!chosen || chosen.Value() != TerrainCommandReport::Success) { return chosen; }
//
// 수명: TerrainToolTarget과 같다.
class TerrainCommandTarget final {
public:
    TerrainCommandTarget(World& world, TerrainEditorWorldService& service,
                         editor::TransactionHistory& history) noexcept
        : tool_(world, service, history) {
    }

    // terrain은 Outliner의 이름(대소문자를 가린다)이고, layer는 edit layer의 이름(가리지
    // 않는다)이다. 비어 있으면 하나뿐인 지형과 맨 아래 layer다. 고르지 못하면 후보와 까닭을 쓰고
    // 실패 코드를 돌려준다. 오류: 출력 실패, 할당 실패.
    Result<int32> Choose(const TerrainCommandReport& report, StringView terrain,
                         StringView layer) noexcept;

    // 고른 지형의 칠 layer name의 layer info를 out에 담는다. 이름은 대소문자를 가리지 않고, 구멍은
    // Visibility다. 없으면 후보와 까닭을, layer info가 없으면 까닭을 쓰고 실패 코드를 돌려준다.
    // Choose가 성공한 뒤에 부른다. 오류: 출력 실패, 할당 실패.
    //
    // 사용 예:
    //   AssetId grass;
    //   auto found = target.FindPaintLayer(report, "Grass", grass);
    //   if (!found || found.Value() != TerrainCommandReport::Success) { return found; }
    Result<int32> FindPaintLayer(const TerrainCommandReport& report, StringView name,
                                 AssetId& out) const noexcept;

    TerrainToolTarget& Tool() noexcept {
        return tool_;
    }

    // 고른 지형과 layer의 이름이다.
    StringView TerrainName() const noexcept {
        return terrainName_.View();
    }

    StringView LayerName() const noexcept {
        return layerName_.View();
    }

private:
    Result<int32> ChooseTerrain(const TerrainCommandReport& report, StringView name) noexcept;
    Result<int32> ChooseLayer(const TerrainCommandReport& report, StringView name) noexcept;

    TerrainToolTarget tool_;
    String terrainName_{TerrainAllocator()};
    String layerName_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
