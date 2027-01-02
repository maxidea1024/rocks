#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <FoliageTools/Edit/FoliageBaseCopy.h>
#include <FoliageTools/Edit/FoliageBaseMove.h>
#include <FoliageTools/Edit/FoliageBaseRebind.h>
#include <FoliageTools/Edit/FoliageKeyChange.h>
#include <FoliageTools/Search/FoliageRowKey.h>

namespace rocks {

class FoliageChangeSink;
struct FoliageEditState;
struct FoliageTerrainSnap;
class World;

// 바닥이 바뀐 것을 그 위의 식생이 따라가게 하는 일이다(Docs/Design/Foliage 12장). 바닥을 가리키는
// 칸의 표도 함께 고친다. 여러 바닥을 한 번에 넘겨야 한다: 칸을 넘은 식생이 다음 칸의 같은 바닥에
// 들어가 두 번 움직이지 않는다. 지운 볼륨이 심은 식생도 여기서 지운다. 되돌리기 기록은 Finish가 한
// 번에 한다. 끝내지 않고 없애면 취소다.
//
// 사용 예(바위 하나가 움직였다):
//   auto edit = FoliageBaseEdit::Begin(world, sink);
//   if (!edit) { return Result<void>::Failure(edit.Error()); }
//   const FoliageBaseMove move{.row = {cell, 0}, .after = rock};
//   if (auto moved = edit.Value().Move(Span<const FoliageBaseMove>(&move, 1)); !moved) {
//       return moved; // 없앨 때 취소된다
//   }
//   Array<FoliageKeyChange> keys(FoliageAllocator());
//   auto finished = edit.Value().Finish(keys); // keys대로 고른 것을 바꾼다
//
// 모든 함수에서 없는 칸, 고칠 수 없는 레벨의 칸, 표 밖이거나 비운 줄은 지나간다. 모든 함수의 오류:
// 이미 끝난 것 WrongContext, sink의 CheckRecording 오류, 할당 실패, FoliageInstanceEdit의 오류.
// 오류를 준 함수는 일부만 했을 수 있다. 한 것은 Cancel이 되돌린다.
//
// 수명: world와 sink를 빌린다. 스레드: World의 게임 스레드 전용이다.
class ROCKS_FOLIAGETOOLS_API FoliageBaseEdit {
public:
    static Result<FoliageBaseEdit> Begin(World& world, FoliageChangeSink& sink) noexcept;

    FoliageBaseEdit(FoliageBaseEdit&& other) noexcept;
    FoliageBaseEdit& operator=(FoliageBaseEdit&&) = delete;
    FoliageBaseEdit(const FoliageBaseEdit&) = delete;
    FoliageBaseEdit& operator=(const FoliageBaseEdit&) = delete;
    ~FoliageBaseEdit() noexcept;

    // 바닥마다 저장된 변환에서 지금 변환까지 식생을 옮기고 저장된 변환을 고친다. 밑동이 바닥의 같은
    // 점에 남고 식생의 크기는 그대로다. 저장된 변환이나 지금 변환의 배율이 0에 가까운 바닥은 식생도
    // 줄도 그대로 둔다. 배율이 돌아오면 처음부터의 차이로 맞는다.
    Result<void> Move(Span<const FoliageBaseMove> moves) noexcept;

    // 바닥을 복제했다. 원본 위의 식생을 두 바닥의 차이만큼 옮겨 복사하고 사본을 바닥으로 적는다.
    // 원본의 식생과 줄은 그대로다. 크기와 띄운 높이는 같고 액터 식생은 새 액터를 받는다. 사본이
    // 이미 없거나 어느 쪽의 배율이 0에 가까우면 지나간다. 원본의 식생이 있는 동안, 곧 Remove 앞에
    // 부른다. 사본은 Finish의 keys에 나오지 않는다.
    //
    // 사용 예(바위를 복제했다):
    //   const FoliageBaseCopy copy{.row = {cell, 0}, .component = newRock};
    //   auto copied = edit.Value().Copy(Span<const FoliageBaseCopy>(&copy, 1));
    Result<void> Copy(Span<const FoliageBaseCopy> copies) noexcept;

    // 바닥이 지워졌다. 위의 식생을 지우고 줄을 비운다. 식생의 Actor도 지운다.
    Result<void> Remove(Span<const FoliageRowKey> rows) noexcept;

    // 볼륨이 지워졌다. 그것이 심은 식생을 지우고 볼륨 표의 줄을 비운다(13.9절). 식생의 Actor도
    // 지운다. 지운 식생이 바닥을 따라 움직이거나 복사되지 않게, 다른 것보다 먼저 부른다.
    //
    // 사용 예(볼륨의 줄은 CollectFoliageVolumeRows와 같은 줄이다):
    //   const FoliageRowKey row{cell, 0};
    //   auto removed = edit.Value().RemoveVolumes(Span<const FoliageRowKey>(&row, 1));
    Result<void> RemoveVolumes(Span<const FoliageRowKey> rows) noexcept;

    // 없어진 지형 컴포넌트 위의 식생을 그 자리의 새 컴포넌트에 잇고 옛 줄을 비운다. 식생은 움직이지
    // 않는다. 지형이나 그 자리의 컴포넌트가 없으면 식생을 지운다. 지형의 크기나 region의 격자를
    // 바꾼 뒤에 쓴다.
    //
    // 사용 예:
    //   const FoliageBaseRebind rebind{.row = {cell, 0}, .terrain = newTerrain};
    //   auto rebound = edit.Value().Rebind(Span<const FoliageBaseRebind>(&rebind, 1));
    Result<void> Rebind(Span<const FoliageBaseRebind> rebinds) noexcept;

    // 바뀐 땅에 식생을 다시 붙인다(12.6절). 지형의 위쪽 축을 따라 옮기고, 바닥을 그 자리의
    // 컴포넌트로 바꾸고, 법선에 맞춘 식생은 새 기울기에 다시 맞춘다. 크기와 띄운 높이는 그대로다.
    // 이미 땅에 닿아 있는 식생은 바꾸지 않는다. 지형의 높이를 읽지 못한 곳의 식생도 그대로다.
    // 지형이 없으면 아무것도 하지 않는다. Move와 Rebind 뒤에 부르면 옮긴 자리에서 붙인다.
    Result<void> SnapToTerrain(const FoliageTerrainSnap& snap) noexcept;

    // Finish가 식생을 다른 칸으로 보내지 않게 한다. 기록 없이 고칠 때 쓴다: 앞선 기록이 그 칸에서
    // 그 번호를 찾아야 한다.
    void KeepInCells() noexcept;

    // 자리에 맞는 칸으로 옮기고 기록한 뒤 끝낸다. FoliageInstanceEdit::Finish와 같다.
    Result<bool> Finish(Array<FoliageKeyChange>& keys) noexcept;

    // 모두 되돌리고 끝낸다. 이미 끝났으면 아무것도 하지 않는다.
    void Cancel() noexcept;

private:
    explicit FoliageBaseEdit(UniquePtr<FoliageEditState>&& state) noexcept;

    // 고치기 전마다 부른다. 기록할 수 없게 되었으면 취소한다.
    Result<void> CheckOpen() noexcept;

    // 끝났으면 비어 있다.
    UniquePtr<FoliageEditState> state_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
