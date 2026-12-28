#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>

namespace rocks {

class World;

// 지형의 edit layer에 붙는 것(패치, 스크립트 brush)을 다시 살펴야 하는지 보는 값이다. serial은 붙는
// 쪽의 번호다(TerrainWorldSubsystem::PatchSerial, BrushSerial). serial과 World의 지형들과 그 edit
// layer들이 같으면 같은 값이다. 지형 subsystem이 없으면 0이다.
//
// 사용 예:
//   const uint64 key = TerrainEditorBindingKey(world, subsystem->BrushSerial());
//   if (countedKey_ != Optional<uint64>(key)) { ... 다시 센다 ... }
uint64 TerrainEditorBindingKey(World& world, uint64 serial) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
