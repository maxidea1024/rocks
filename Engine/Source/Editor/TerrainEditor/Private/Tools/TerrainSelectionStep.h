#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class World;

namespace editor {

class TransactionHistory;

} // namespace editor

// 고른 지형 component(TerrainSelection)의 undo 기록 단계다(Docs/Design/Terrain 7.9.4절). 앞과 뒤의
// 목록을 갖고 적용 방향의 목록으로 선택을 바꾼다. 레벨 내용이 아니므로 문서 revision을 올리지 않고
// 패키지를 dirty로 두지 않는다. 적용할 때 지형 색인에 없는 component는 건너뛰고, 지형이 없으면
// 아무것도 하지 않는다.
//
// component를 지우는 Transaction에서는 지우기 전에 기록한다. undo는 뒤 단계부터 되돌리므로
// component가 먼저 되살아나고 그다음 선택이 돌아온다.
//
// 사용 예(열린 Transaction 안):
//   auto recorded = TerrainSelectionStep::Record(history, world, terrainGuid, before, after);
//
// 수명: Transaction이 소유한다. world는 빌리고 기록부보다 오래 산다. 게임 스레드 전용이다.
class TerrainSelectionStep final : public editor::StructuralStep {
public:
    TerrainSelectionStep(World& world, const Guid& terrainGuid) noexcept;

    // 열린 Transaction에 before → after를 기록한다. 선택은 바꾸지 않는다. 오류(Error 로그, 기록하지
    // 않는다): 열린 Transaction이 없음 NotFound, 적용 중 Busy, 할당 실패 OutOfMemory.
    static Result<void> Record(editor::TransactionHistory& history, World& world,
                               const Guid& terrainGuid, Span<const ObjectHandle> before,
                               Span<const ObjectHandle> after) noexcept;

    // 앞과 뒤 목록을 둔다. 오류: 할당 실패 OutOfMemory.
    Result<void> Init(Span<const ObjectHandle> before, Span<const ObjectHandle> after) noexcept;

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

    // 두 목록의 handle을 바꾸고 끝난 것을 뺀다. 할당하지 않는다.
    Result<bool> RemapObjects(const editor::ObjectRemapTable& table) noexcept override;

    usize BoxCount() const noexcept override {
        return 1;
    }

    usize SnapshotBytes() const noexcept override;

private:
    World* world_;
    Guid terrainGuid_;
    Array<ObjectHandle> before_{TerrainAllocator()};
    Array<ObjectHandle> after_{TerrainAllocator()};
    // 지금 앞 목록 쪽인지다(undo를 적용하면 참 — 기록 직후는 거짓).
    bool redoSide_ = false;
    // 마지막 Apply가 선택을 바꿨는지다.
    bool changed_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
