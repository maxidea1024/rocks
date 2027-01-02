#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <FoliageTools/Search/FoliageInstanceKey.h>
#include <Object/AssetId.h>

namespace rocks {

class World;

// 놓인 식생을 타입으로 찾는 함수들이다(Docs/Design/Foliage 11.9절). 스레드: World의 게임 스레드
// 전용이다.

// world에 열린 칸에서 types의 식생을 모두 out 뒤에 붙인다. types가 비면 모든 타입이다. 오류: 할당
// 실패.
//
// 사용 예:
//   Array<FoliageInstanceKey> keys(FoliageAllocator());
//   auto listed = AppendPlacedFoliage(world, Span<const AssetId>(&oak, 1), keys);
Result<void> AppendPlacedFoliage(World& world, Span<const AssetId> types,
                                 Array<FoliageInstanceKey>& out) noexcept;

// keys의 식생이 쓰는 타입을 out 뒤에 붙인다. out에 이미 있는 것은 붙이지 않는다. 없는 칸은
// 지나간다. 오류: 할당 실패.
Result<void> AppendFoliageTypesOf(World& world, Span<const FoliageInstanceKey> keys,
                                  Array<AssetId>& out) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
