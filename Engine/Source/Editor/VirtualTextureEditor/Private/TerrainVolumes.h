#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Localization/Text.h>
#include <Object/ObjectHandle.h>

#include "TerrainVolumeOutcome.h"

namespace rocks {

class EditorPackageSet;
class World;

} // namespace rocks

namespace rocks::editor {

class TransactionHistory;

// 지형이 그리는 가상 텍스처마다 볼륨을 만든다(Docs/Design/VirtualTexture 9.1.4절, UE
// CreateRuntimeVirtualTextureVolume). 볼륨이 이미 있는 가상 텍스처와 되풀이된 것은 건너뛴다.
//
// 사용 예:
//   const ObjectHandle terrain = TerrainVolumes::FindTerrain(world, selected);
//   if (TerrainVolumes::CanCreate(world, terrain)) {
//       const auto outcome = TerrainVolumes::Create(world, history, packages, terrain);
//       ShowVirtualTextureNotice(notifications, TerrainVolumes::Message(outcome), false);
//   }
//
// 스레드: 편집 World의 게임 스레드 전용이다.
struct TerrainVolumes {
    // proxy(주 Actor나 region)가 속한 지형의 주 Actor다. 지형이 아니거나 주 Actor가 없으면
    // null이다.
    static ObjectHandle FindTerrain(World& world, ObjectHandle proxy) noexcept;

    // terrain의 목록에 볼륨이 없는 가상 텍스처가 있는지다. 레벨의 볼륨 수만큼만 돌므로 프레임마다
    // 물어도 된다.
    static bool CanCreate(World& world, ObjectHandle terrain) noexcept;

    // 볼륨을 terrain의 레벨에 만들고 terrain에 맞춘다. 실행 취소는 한 단계다. 높이나 변위를 담는
    // 가상 텍스처는 texel을 정점에 맞출 수 있으면 맞춘다. 하나라도 실패하면 모두 되돌린다. World
    // 객체를 빌리지 않은 UI 콜백에서 부른다.
    static TerrainVolumeOutcome Create(World& world, TransactionHistory& history,
                                       EditorPackageSet& packages, ObjectHandle terrain) noexcept;

    // 사용자에게 알릴 글이다. 모두 했고 알릴 것이 없으면 무효 Text다.
    static Text Message(const TerrainVolumeOutcome& outcome) noexcept;

    // 버튼의 글과 툴팁이다.
    static Text Name() noexcept;
    static Text ToolTip() noexcept;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
