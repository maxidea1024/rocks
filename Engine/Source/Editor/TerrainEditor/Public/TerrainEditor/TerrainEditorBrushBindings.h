#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushPlace.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushProblem.h>

namespace rocks {

class World;

namespace editor {
class TransactionHistory;
} // namespace editor

// 편집 World 하나의 스크립트 brush를 지형의 edit layer에 붙이는 일이다(Docs/Design/Terrain 18.9절).
// 새로 놓은 brush를 붙이고, 잘못 붙은 brush를 알린다. TerrainEditorMerge가 쥐고 부른다.
//
// 사용 예(지형 모드가 고른 layer에 붙게 한다):
//   merge.BrushBindings().SetPlaceSource(Delegate<TerrainScriptBrushPlace()>::CreateLambda(
//       [this]() noexcept { return SelectedPlace(); }));
//
// 수명: World와 기록부를 빌리고 둘보다 먼저 부순다. 게임 스레드 전용이다.
class ROCKS_TERRAINEDITOR_API TerrainEditorBrushBindings {
public:
    TerrainEditorBrushBindings(World& world, editor::TransactionHistory& history) noexcept
        : world_(world), history_(history) {
    }

    TerrainEditorBrushBindings(const TerrainEditorBrushBindings&) = delete;
    TerrainEditorBrushBindings& operator=(const TerrainEditorBrushBindings&) = delete;

    // 새 brush를 붙일 곳을 주는 함수다. 비우면 brush의 자리에서 고른다. 함수가 쓰는 것이 사라지기
    // 전에 비운다.
    void SetPlaceSource(Delegate<TerrainScriptBrushPlace()>&& source) noexcept {
        source_ = Move(source);
    }

    // 열린 Transaction이 새로 만든 brush를 설정하고 붙인다(TerrainScriptBrushPlacement). 같은
    // Transaction에 기록되어 undo 한 번이 모두 되돌린다. Transaction을 닫기 직전에만 부른다. 실패는
    // 로그에 남고 그 brush는 붙지 않은 채로 남는다.
    void PlaceCreated() noexcept;

    // 문제가 있는 brush마다 Warning을 남긴다. 같은 brush의 같은 문제는 한 번만 알린다. 레벨을 연
    // 뒤와 저장하기 전에 부른다.
    void ReportProblems() noexcept;

    // 지형에 제대로 붙지 않은 brush의 수다(IsTerrainScriptBrushBindingProblem). 숨긴 채 붙지 않은
    // 것은 세지 않는다. brush나 지형의 edit layer가 바뀐 뒤에만 다시 센다. 지형 모드의 알림이 쓴다.
    usize UnassignedCount() noexcept;

private:
    struct Problem {
        ObjectHandle brush{};
        TerrainScriptBrushProblem problem = TerrainScriptBrushProblem::None;
    };

    // 지금 문제가 있는 brush를 out에 담는다. 읽지 못한 brush는 Warning을 남기고 뺀다.
    Result<void> CollectProblems(Array<Problem>& out) noexcept;

    World& world_;
    editor::TransactionHistory& history_;
    Delegate<TerrainScriptBrushPlace()> source_;
    // 마지막으로 센 때의 TerrainEditorBindingKey와 그 수다. 아직 세지 않았으면 비어 있다.
    Optional<uint64> countedKey_;
    usize unassigned_ = 0;
    // 이미 알린 문제다.
    Array<Problem> reported_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
