#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <FoliageTools/Actors/FoliageActorTraits.h>

namespace rocks {

struct FoliageOpenType;

// 편집하는 에셋에서 값을 읽는다. 에셋의 접근 범위는 돌아오기 전에 닫으므로 이어서 World를 고칠 수
// 있다. 오류: 액터 타입이 아님 TypeMismatch, 그사이 닫힌 에셋(Registry의 오류).
//
// 사용 예:
//   auto traits = ReadFoliageActorTraits(source);
//   auto renewed = RespawnFoliageActors(world, bushRef, traits.Value(), sink);
Result<FoliageActorTraits> ReadFoliageActorTraits(const FoliageOpenType& source) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
