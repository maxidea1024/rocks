#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

class EditorPackageSet;
struct FoliageOpenType;
class World;

namespace editor {

class TransactionHistory;

} // namespace editor

// 되돌리기 이름이다.
inline constexpr StringView FoliagePieceUpdateTitle = "Update Foliage Meshes";

// 액터 타입 source의 클래스에서 뽑은 정적 메시가 에셋에 적힌 것(FoliageTypeActor::pieces)과
// 다른지다. staticMeshOnly가 꺼졌거나 클래스가 비면 거짓이다. 뽑는 동안 world에 숨긴 Actor 하나를
// 만든다. 스레드: World의 게임 스레드 전용이다. 오류: 액터 타입이 아님 TypeMismatch,
// FoliageActorProbe와 HasFoliageActorPieces의 오류.
Result<bool> AreFoliagePiecesStale(World& world, EditorPackageSet& packages,
                                   const FoliageOpenType& source) noexcept;

// sources 가운데 AreFoliagePiecesStale인 것의 메시를 다시 뽑아 적는다(Docs/Design/Foliage 11.10절).
// history는 에셋의 기록부이고, 모두 되돌리기 하나다. 고친 수를 준다. 0이면 기록하지 않는다. 오류:
// AreFoliagePiecesStale과 StoreFoliageActorPieces와 EditRecorded의 오류. 하나라도 실패하면 모두
// 그대로다.
//
// 사용 예:
//   auto stored = UpdateFoliagePieces(world, session.Packages(), editing.History(),
//                                     Span<const FoliageOpenType>(&open, 1));
Result<usize> UpdateFoliagePieces(World& world, EditorPackageSet& packages,
                                  editor::TransactionHistory& history,
                                  Span<const FoliageOpenType> sources) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
