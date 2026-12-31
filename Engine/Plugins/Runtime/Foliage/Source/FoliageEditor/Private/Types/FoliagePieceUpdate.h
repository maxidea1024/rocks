#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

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

// 액터 타입 source의 클래스에서 정적 메시를 다시 뽑아, 에셋에 적힌 것(FoliageTypeActor::pieces)과
// 다르면 적는다(Docs/Design/Foliage 11.10절). history는 에셋의 기록부이고 되돌리기 하나가 남는다.
// 적었으면 참이다. staticMeshOnly가 꺼졌거나 클래스가 비면 거짓이다. 뽑는 동안 world에 숨긴 Actor
// 하나를 만든다. 스레드: World의 게임 스레드 전용이다. 오류: 액터 타입이 아님 TypeMismatch,
// FoliageActorProbe와 StoreFoliageActorPieces와 EditRecorded의 오류. 에셋은 그대로다.
//
// 사용 예:
//   auto stored = UpdateFoliagePieces(world, session.Packages(), editing.History(), open);
Result<bool> UpdateFoliagePieces(World& world, EditorPackageSet& packages,
                                 editor::TransactionHistory& history,
                                 const FoliageOpenType& source) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
