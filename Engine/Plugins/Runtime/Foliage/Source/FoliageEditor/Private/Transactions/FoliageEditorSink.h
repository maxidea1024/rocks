#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <FoliageTools/Stroke/FoliageChangeSink.h>

namespace rocks {

namespace editor {

class TransactionHistory;

} // namespace editor

// 식생의 변경을 편집기의 Transaction에 기록하는 sink다(Docs/Design/Foliage 11.3절). 획이나 명령
// 하나가 Transaction 하나다. 그동안 다른 곳이 그 Transaction을 끝내거나 취소하지 못하게 붙잡는다.
//
// 사용 예(붓):
//   sink.SetLevelEditable(isLevelEditable);
//   if (auto begun = sink.Begin("Foliage Editing"); !begun) { return; }
//   auto stroke = FoliageStroke::Begin(world, sink, search, Move(settings), seed);
//   ... 칠한다 ...
//   auto finished = stroke.Value().Finish();
//   sink.End(finished && finished.Value()); // 거짓이면 만든 칸까지 되돌린다
//
// End는 획이 끝난(Finish했거나 취소한) 뒤에 부른다. 획이 고친 식생은 획이 되돌리고, 기록된 칸과
// Actor는 Transaction의 취소가 되돌리기 때문이다.
//
// 수명: history와 world를 빌리고 둘보다 먼저 없앤다. 열린 채 없애면 되돌린다. 스레드: 게임 스레드
// 전용이다.
class FoliageEditorSink final : public FoliageChangeSink {
public:
    FoliageEditorSink(editor::TransactionHistory& history, World& world) noexcept;
    ~FoliageEditorSink() override;

    FoliageEditorSink(const FoliageEditorSink&) = delete;
    FoliageEditorSink& operator=(const FoliageEditorSink&) = delete;

    // 편집기가 연 레벨을 고칠 수 있는지 알린다. 획이나 명령 앞에서 부른다. Transaction을 열지 않고
    // 묻는 것(PlanFoliageCleanup)도 이 답을 듣는다. 처음은 거짓이다.
    void SetLevelEditable(bool isLevelEditable) noexcept {
        isLevelEditable_ = isLevelEditable;
    }

    // title의 Transaction을 연다. 오류: 이미 열린 Transaction이 있음 Busy(그 안에서는 취소가 남의
    // 것까지 되돌린다), TransactionHistory::Begin의 오류.
    Result<void> Begin(StringView title) noexcept;

    // 지금 열린 남의 Transaction에 기록한다. End는 그것을 닫지도 취소하지도 않는다. 획이나 명령이
    // 실패해 Discard를 부르면 기록한 Actor를 같은 Transaction에서 지운다. 바위를 옮긴 Transaction에
    // 식생의 변경을 함께 넣을 때 쓴다(12.6절). 오류: 이미 열었음 Busy, 열린 Transaction이 없음
    // NotFound.
    Result<void> Join() noexcept;

    bool IsOpen() const noexcept {
        return id_ != 0;
    }

    // isKept면 Transaction을 닫아 남기고, 아니면 취소해 기록한 것을 모두 되돌린다. 기록이
    // 실패했으면(Discard) isKept여도 취소한다. Join했으면 기록하기를 그만두기만 한다. 열지
    // 않았으면 아무것도 하지 않는다.
    void End(bool isKept) noexcept;

    Result<void> CheckRecording() noexcept override;
    // 편집기가 여는 레벨은 하나다(FoliageDefaultLevel). 다른 Level은 늘 거절한다.
    bool CanEdit(World& world, ObjectHandle level) noexcept override;
    Result<ObjectHandle> SpawnCell(World& world, const FoliageCellKey& key) noexcept override;
    // actors를 지우지 않는다. 만들 때 기록했으므로 End의 취소가 지운다. Join했으면 취소가 없으므로
    // 여기서 지우고 그것도 기록한다.
    void Discard(World& world, Span<const ObjectHandle> actors) noexcept override;
    Result<void> Prepare(World& world, Array<FoliageBlockChange>&& changes,
                         FoliageRowChanges&& rows) noexcept override;
    Result<void> SpawnActors(World& world, Span<const FoliageActorSpawn> spawns) noexcept override;
    Result<void> DestroyActors(World& world, Span<const ObjectHandle> actors) noexcept override;
    void Record(World& world) noexcept override;

private:
    // Prepare한 단계와 잡아 둔 자리를 버린다.
    void DropPrepared() noexcept;

    editor::TransactionHistory& history_;
    World& world_;
    // 연 Transaction이다. 열지 않았으면 0이다.
    uint64 id_ = 0;
    // Prepare가 만들고 Record가 넘긴다. 있는 동안 기록부에 자리 하나를 잡아 두었다.
    UniquePtr<editor::StructuralStep> prepared_;
    bool isLevelEditable_ = false;
    bool isDiscarded_ = false;
    bool isJoined_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
