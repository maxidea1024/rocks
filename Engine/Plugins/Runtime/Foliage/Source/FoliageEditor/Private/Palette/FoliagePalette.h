#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Foliage/FoliageType.h>
#include <Object/AssetId.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class World;

namespace editor {

class TransactionHistory;

} // namespace editor

// 레벨에 저장한 팔레트(FoliagePaletteActor)를 읽고 고친다(Docs/Design/Foliage 11.9절). 스레드:
// World의 게임 스레드 전용이다.

// 고칠 것이다. 둘에 다 있는 타입은 뺀 뒤 끝에 더한다.
struct FoliagePaletteChange {
    // 이미 있으면 그대로 둔다.
    Span<const SoftObjectRef<FoliageType>> added{};
    // 없으면 지나간다.
    Span<const AssetId> removed{};
};

// 팔레트의 타입을 더한 차례로 out 뒤에 붙인다. 팔레트 Actor가 둘이면 합친 것이다. out에 이미 있는
// 것은 붙이지 않는다. 오류: 할당 실패.
Result<void> AppendFoliagePalette(World& world, Array<SoftObjectRef<FoliageType>>& out) noexcept;

// 열린 Transaction에 팔레트의 변경을 기록하며 고친다. 첫 타입이면 Actor를 만들고, 비면 지우고,
// 둘이면 하나로 줄인다. 바뀐 것이 없으면 거짓이고 아무것도 기록하지 않는다. 실패하면 일부만 고쳤을
// 수 있으므로 Transaction을 취소한다. 오류: 빈 참조 InvalidArgument, SpawnActorRecorded,
// DestroyActorsRecorded, EditObjects의 오류, 할당 실패.
//
// 사용 예:
//   TransactionScope scope(history, "Add Foliage Type");
//   const FoliagePaletteChange change{.added = Span<const SoftObjectRef<FoliageType>>(&oak, 1)};
//   auto edited = EditFoliagePalette(world, history, change);
//   if (!edited || !edited.Value()) { scope.Cancel(); }
Result<bool> EditFoliagePalette(World& world, editor::TransactionHistory& history,
                                const FoliagePaletteChange& change) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
