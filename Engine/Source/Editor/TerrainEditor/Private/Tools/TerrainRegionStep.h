#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class TerrainRegionRecord;
class TerrainToolTarget;
class World;

namespace editor {

class TransactionHistory;

} // namespace editor

// 선택 영역(TerrainSelection의 mask)의 undo 기록 단계다(Docs/Design/Terrain 8.9.6절). 레벨 내용이
// 아니므로 문서 revision을 올리지 않고 패키지를 dirty로 두지 않는다. 지형이 없으면 아무것도 하지
// 않는다.
//
// 사용 예(열린 Transaction 안):
//   auto record = TerrainRegionStep::Record(history, world, terrainGuid);
//   if (record) {
//       (void)record.Value()->CaptureRect(selection, min, last);
//       (void)selection.WriteRegion(min, last, values);
//   }
//
// 수명: Transaction이 소유한다. world는 빌리고 기록부보다 오래 산다. 게임 스레드 전용이다.
class TerrainRegionStep final : public editor::StructuralStep {
public:
    TerrainRegionStep(World& world, const Guid& terrainGuid,
                      const SharedPtr<TerrainRegionRecord>& record) noexcept;
    ~TerrainRegionStep() override;

    // 열린 Transaction에 빈 단계를 기록하고 앞 값을 담을 곳을 준다. 부르는 쪽은 Transaction이 열려
    // 있는 동안, 칸을 바꾸기 전에 그 칸을 담는다. 오류(Error 로그, 기록하지 않는다): 지형 없음,
    // 열린 Transaction 없음 NotFound, 적용 중 Busy, 할당 실패 OutOfMemory.
    static Result<SharedPtr<TerrainRegionRecord>>
    Record(editor::TransactionHistory& history, World& world, const Guid& terrainGuid) noexcept;

    // 열린 Transaction 안에서 칸 keys의 영역을 기록하고 비운다. 영역이 없는 지형이면 기록하지
    // 않는다. 실패하면 부르는 쪽이 Transaction을 취소한다. 오류는 Record와 같다.
    static Result<void> ClearTiles(TerrainToolTarget& target, Span<const IntVec2> keys) noexcept;

    // 대상 지형의 영역을 모두 비운다(레벨의 undo 하나). 영역이 없으면 기록하지 않는다. 오류: 다른
    // 편집이 진행 중 Busy(Warning), 할당 실패 OutOfMemory. 실패하면 영역은 그대로다.
    static Result<void> Clear(TerrainToolTarget& target) noexcept;

    Result<void> CheckApply() const noexcept override;
    Result<void> Apply(bool toRedoSide) noexcept override;
    usize AppendChanged(Array<ObjectHandle>& revived,
                        Array<ObjectHandle>& removed) const noexcept override;
    bool Covers(ObjectHandle handle) const noexcept override;

    bool ChangesContent() const noexcept override {
        return false;
    }

    bool TouchesObjects() const noexcept override {
        return false;
    }

    // 쥔 handle이 없다.
    Result<bool> RemapObjects(const editor::ObjectRemapTable& table) noexcept override;

    usize BoxCount() const noexcept override {
        return 1;
    }

    usize SnapshotBytes() const noexcept override;

private:
    World* world_;
    Guid terrainGuid_;
    SharedPtr<TerrainRegionRecord> record_;
    // 마지막 Apply가 옮긴 칸의 수다.
    usize changed_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
