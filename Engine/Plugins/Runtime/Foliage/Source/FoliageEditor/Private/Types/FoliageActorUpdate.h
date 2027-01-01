#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Foliage/FoliageType.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class FoliageEditorSink;
struct FoliageOpenType;
class World;

// 되돌리기 이름이다.
inline constexpr StringView FoliageActorUpdateTitle = "Update Foliage Actors";

// 놓인 액터 식생을 source(FoliageTypeActor)의 지금 값에 맞춘다(Docs/Design/Foliage 11.10절).
// 되돌리기 하나다. 맞출 것이 없으면 기록하지 않고 0이다. 고칠 수 있는 레벨인지는 sink에 먼저
// 알린다. 스레드: World의 게임 스레드 전용이다. 오류: 액터 타입이 아님 TypeMismatch, 열린
// Transaction이 있음 Busy, RespawnFoliageActors의 오류(아무것도 바뀌지 않는다).
//
// 사용 예:
//   sink.SetLevelEditable(true);
//   auto renewed = UpdateFoliageActors(world, sink, bushRef, open);
Result<usize> UpdateFoliageActors(World& world, FoliageEditorSink& sink,
                                  const SoftObjectRef<FoliageType>& type,
                                  const FoliageOpenType& source) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
