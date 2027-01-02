#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <FoliageTools/Edit/FoliageEditDelta.h>
#include <FoliageTools/Edit/FoliageKeyChange.h>
#include <FoliageTools/Edit/FoliageSnapOutcome.h>
#include <FoliageTools/Search/FoliageInstanceKey.h>

namespace rocks {

class FoliageChangeSink;
struct FoliageEditState;
class FoliagePaintType;
class World;

// 고른 식생을 한 번 고치는 일이다(Docs/Design/Foliage 11.5절). 기즈모를 잡을 때부터 놓을 때까지,
// 또는 명령 하나다. 식생은 바로 바뀌고 다음 World Tick에 보인다. 되돌리기 기록은 Finish가 한 번에
// 한다. 끝내지 않고 없애면 취소다.
//
// 사용 예:
//   auto edit = FoliageInstanceEdit::Begin(world, sink, selected);
//   if (!edit) { return Result<void>::Failure(edit.Error()); }
//   if (altPressed && !edit.Value().Duplicate()) { return ...; } // 없앨 때 취소된다
//   while (dragging) { auto moved = edit.Value().Move(deltaFromStart); }
//   Array<FoliageKeyChange> keys(FoliageAllocator());
//   auto finished = edit.Value().Finish(keys); // keys대로 고른 것을 바꾼다
//
// 모든 함수의 오류: 이미 끝난 것 WrongContext, sink의 CheckRecording 오류(고친 것을 되돌리고
// 끝난다), 고치는 동안 칸이나 식생이 없어짐, 할당 실패. 오류를 준 함수는 일부만 했을 수 있다. 한
// 것은 Cancel이 되돌린다.
//
// 수명: world와 sink를 빌린다. 스레드: World의 게임 스레드 전용이다.
class ROCKS_FOLIAGETOOLS_API FoliageInstanceEdit {
public:
    // keys의 식생을 잡는다. 겹친 것과 지금 없는 것은 뺀다. 고칠 수 없는 레벨의 것도 빼고 수를
    // RefusedByLevel에 적는다. 남은 것이 없어도 성공이다.
    static Result<FoliageInstanceEdit> Begin(World& world, FoliageChangeSink& sink,
                                             Span<const FoliageInstanceKey> keys) noexcept;

    FoliageInstanceEdit(FoliageInstanceEdit&& other) noexcept;
    FoliageInstanceEdit& operator=(FoliageInstanceEdit&&) = delete;
    FoliageInstanceEdit(const FoliageInstanceEdit&) = delete;
    FoliageInstanceEdit& operator=(const FoliageInstanceEdit&) = delete;
    ~FoliageInstanceEdit() noexcept;

    // 고치는 식생의 수다. 끝났으면 0이다.
    usize Count() const noexcept;
    // 고칠 수 없는 레벨에 있어 뺀 수다. 끝났으면 0이다.
    usize RefusedByLevel() const noexcept;

    // 처음 값에서 delta만큼 바꾼다. 여러 번 불러도 쌓이지 않는다. 식생을 띄운 높이(zOffset)는 0이
    // 되고 바닥은 그대로다. 법선에 맞춘 식생이 맞추기 전의 회전도 같은 만큼 돈다. 오류(아무것도
    // 바꾸지 않는다): 유한하지 않은 값, 0에 가까운 배율이나 회전 InvalidArgument.
    Result<void> Move(const FoliageEditDelta& delta) noexcept;

    // 처음 값의 사본을 만들고, 그 뒤의 함수는 사본을 고친다. 처음 식생은 처음 값으로 돌아간다.
    // Actor를 놓는 종류면 같은 클래스의 Actor를 끝날 때 만든다. 사본을 움직이지 않고 끝내면 아무
    // 일도 하지 않은 것이다. 오류: 이미 복사함 InvalidArgument, 미리보기 Actor를 만들지 못함.
    Result<void> Duplicate() noexcept;

    // 모두 지운다. 그 뒤에는 고칠 것이 없다.
    Result<void> Remove() noexcept;

    // 식생마다 자기 자리에서 아래로 100 m 안의 첫 면에 붙인다. 고친 식생끼리는 보지 않고, 다른
    // Level의 면은 지나간다. 바닥을 새로 적고 띄운 높이는 0이 된다. 법선에 맞춘 식생은 다시 맞춘다.
    // types는 식생의 종류다. 여기 없는 종류의 식생은 그대로 둔다. 기울기와 높이의 규칙은 보지
    // 않는다.
    Result<FoliageSnapOutcome> SnapToGround(Span<const FoliagePaintType* const> types) noexcept;

    // 자리에 맞는 칸으로 옮기고 기록한 뒤 끝낸다. 손으로 옮긴 칸(FoliageCellActor::IsInPlace가
    // 거짓)의 식생은 칸을 바꾸지 않는다. 번호가 바뀐 식생을 keys에 담는다(먼저 비운다). 바뀐 것이
    // 있으면 참이고, 없으면 기록하지 않는다. 오류(모두 되돌리고 끝난다): 칸을 만들지 못함, sink의
    // Prepare, SpawnActors, DestroyActors 오류.
    Result<bool> Finish(Array<FoliageKeyChange>& keys) noexcept;

    // 모두 되돌리고 끝낸다. 이미 끝났으면 아무것도 하지 않는다.
    void Cancel() noexcept;

private:
    explicit FoliageInstanceEdit(UniquePtr<FoliageEditState>&& state) noexcept;

    // 고치기 전마다 부른다. 기록할 수 없게 되었으면 취소한다.
    Result<void> CheckOpen() noexcept;

    // 끝났으면 비어 있다.
    UniquePtr<FoliageEditState> state_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
