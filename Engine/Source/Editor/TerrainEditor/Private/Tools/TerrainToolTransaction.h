#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

class TerrainChangeSink;
class TerrainToolTarget;

namespace editor {

class TransactionScope;

} // namespace editor

// 도구 누름 하나의 Transaction이다(Docs/Design/Terrain 7.9.4절). 도구가 처음 바꿀 때 열려서, 바꾼
// 것이 없는 누름은 undo에 남지 않는다.
//
// 사용 예:
//   TerrainToolTransaction transaction(target, "Terrain Editing: Add");
//   auto added = transaction.Run(TerrainToolTransaction::Edit::CreateLambda(
//       [&](TerrainChangeSink& sink) noexcept {
//           return AddTerrainComponents(world, guid, keys, sink, added);
//       }));
//   if (added) { transaction.Close(); } else { transaction.Cancel(); }
//
// 수명: target을 빌린다. 부서질 때 열려 있으면 닫는다. 게임 스레드 전용이다.
class TerrainToolTransaction final {
public:
    using Edit = Delegate<Result<void>(TerrainChangeSink&)>;

    // title은 undo 메뉴에 보이는 이름이고 이 객체보다 오래 산다.
    TerrainToolTransaction(TerrainToolTarget& target, StringView title) noexcept;
    ~TerrainToolTransaction();

    TerrainToolTransaction(const TerrainToolTransaction&) = delete;
    TerrainToolTransaction& operator=(const TerrainToolTransaction&) = delete;

    bool IsOpen() const noexcept {
        return scope_ != nullptr;
    }

    // 연다. 이미 열었으면 아무 일도 없다. 오류: 다른 편집이 Transaction을 열어 두었거나 기록부가
    // 바쁘면 Busy(Warning), 할당 실패 OutOfMemory.
    Result<void> Open() noexcept;

    // 필요하면 열고, 기록하는 sink로 edit를 한 번 실행한 뒤 병합까지 끝낸다. 오류는 Open과 edit의
    // 오류다. 실패하면 부르는 쪽이 Cancel을 부른다.
    Result<void> Run(const Edit& edit) noexcept;

    // 확정한다. 열지 않았으면 아무 일도 없다.
    void Close() noexcept;
    // 이 누름이 바꾼 것을 모두 되돌린다. 열지 않았으면 아무 일도 없다.
    void Cancel() noexcept;

    // 다른 쪽이 끝낸 id가 이 누름의 Transaction인지다(대상 기록부의 Canceled와 Finalized 알림에서
    // 묻는다). 스스로 끝내는 동안은 거짓이다.
    bool IsTakenBy(uint64 endedId) const noexcept;
    // 다른 쪽이 이미 끝낸 Transaction을 놓는다.
    void Abandon() noexcept;

private:
    // 남은 병합 예약을 처리한다(실패는 병합 처리기가 알리고 예약이 남는다).
    void ProcessMerge() noexcept;

    TerrainToolTarget& target_;
    StringView title_;
    UniquePtr<editor::TransactionScope> scope_;
    // 스스로 확정하거나 취소하는 중이다.
    bool isEnding_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
