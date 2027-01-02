#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Foliage/FoliageType.h>
#include <FoliageTools/Edit/FoliageTypeEditOutcome.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class FoliageChangeSink;
class FoliagePaintType;
class World;

// 놓인 식생의 종류를 한꺼번에 고치는 명령이다(Docs/Design/Foliage 11.6절). 대상은 World에 열린 레벨
// 전체다. 하나라도 바뀌면 sink에 한 번 기록한다. 고칠 수 없는 레벨의 것은 그대로 두고 수를 알린다.
//
// 공통 오류(아무것도 바꾸지 않는다): sink의 CheckRecording, Prepare, SpawnActors, DestroyActors
// 오류, World에 식생이 없음 DependencyFailed, 할당 실패. 스레드: World의 게임 스레드 전용이다.

// from의 식생을 모두 to로 바꾼다. 자리와 회전과 크기는 그대로다. 난수 색은 종류에서 나오므로
// 달라진다. Actor를 놓는 종류면 Actor를 만들고, 놓던 종류면 지운다. 클래스가 같으면 Actor를 그대로
// 쓴다. to가 바닥을 기억하지 않으면 바닥을 뺀다. 오류: 같은 종류거나 빈 from InvalidArgument.
//
// 사용 예:
//   auto replaced = ReplaceFoliageType(world, oldGrass, newGrass, sink);
ROCKS_FOLIAGETOOLS_API Result<FoliageTypeEditOutcome>
ReplaceFoliageType(World& world, const SoftObjectRef<FoliageType>& from, const FoliagePaintType& to,
                   FoliageChangeSink& sink) noexcept;

// type의 식생을 모두 지운다. Actor도 지운다. 오류: 빈 type InvalidArgument.
ROCKS_FOLIAGETOOLS_API Result<FoliageTypeEditOutcome>
RemoveFoliageType(World& world, const SoftObjectRef<FoliageType>& type,
                  FoliageChangeSink& sink) noexcept;

// type으로 놓은 식생의 수다. 고칠 수 없는 레벨의 것도 센다. 지우기 전에 묻는 창이 쓴다. World에
// 식생이 없거나 할당에 실패하면 오류다.
ROCKS_FOLIAGETOOLS_API Result<usize>
CountFoliageOfType(World& world, const SoftObjectRef<FoliageType>& type) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
