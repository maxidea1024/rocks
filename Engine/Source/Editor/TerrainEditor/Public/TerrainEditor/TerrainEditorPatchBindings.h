#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Patch/TerrainPatchProblem.h>

namespace rocks {

class World;
struct TerrainSettings;

namespace editor {
class TransactionHistory;
} // namespace editor

// 편집 World 하나의 지형 패치를 지형에 붙이는 일이다(Docs/Design/Terrain 15.7절, 15.8절 — UE
// ULandscapePatchComponent의 OnComponentCreated와 CheckForErrors, 명령
// LandscapePatch.FixPatchBindings). 새로 놓은 패치를 붙이고, 잘못 붙은 패치를 알리고 고친다.
// TerrainEditorMerge가 쥐고 부른다.
//
// 사용 예:
//   TerrainEditorPatchBindings& patches = merge.PatchBindings();
//   if (patches.ProblemCount() > 0) { (void)patches.FixAll(); }
//
// 수명: World와 기록부를 빌리고 둘보다 먼저 부순다. 게임 스레드 전용이다.
class ROCKS_TERRAINEDITOR_API TerrainEditorPatchBindings {
public:
    // 고친 결과다.
    struct FixSummary {
        usize fixed = 0;
        // 고치지 못한 수다. 까닭은 로그에 있다.
        usize failed = 0;
    };

    TerrainEditorPatchBindings(World& world, editor::TransactionHistory& history) noexcept;

    TerrainEditorPatchBindings(const TerrainEditorPatchBindings&) = delete;
    TerrainEditorPatchBindings& operator=(const TerrainEditorPatchBindings&) = delete;

    // 열린 Transaction이 새로 만든 패치를 붙이고 우선순위와 처음 크기를 정한다
    // (TerrainPatchPlacement). 같은 Transaction에 기록되어 undo 한 번이 모두 되돌린다.
    // Transaction을 닫기 직전에만 부른다. 실패는 로그에 남고 그 패치는 붙지 않은 채로 남는다.
    void PlaceCreated() noexcept;

    // 문제가 있는 패치마다 Warning을 남긴다. 같은 패치의 같은 문제는 한 번만 알린다. 레벨을 연 뒤와
    // 저장하기 전에 부른다.
    void ReportProblems() noexcept;

    // 문제가 있는 패치의 수다(부를 때마다 센다).
    usize ProblemCount() noexcept;

    // 문제가 있는 패치를 모두 다시 붙인다(TerrainPatchBinding::Bind). Transaction 하나에 기록되어
    // undo 한 번이 되돌리고, 고친 수를 로그에 남긴다. 오류: 다른 Transaction이 열려 있거나 편집이
    // 진행 중이면 Busy이고 아무것도 하지 않는다.
    Result<FixSummary> FixAll() noexcept;

    // 로드되지 않은 레벨의 패치 기록을 모든 지형에서 지운다(ForgetMissingTerrainPatches). undo로
    // 되돌리지 않고 바뀐 패키지를 저장할 것으로 표시한다. 지운 수를 로그에 남긴다. 오류: 기록 없는
    // 구간을 열지 못하면 그 오류, 지형 하나의 실패는 나머지를 한 뒤 첫 오류다.
    Result<usize> ForgetMissing() noexcept;

    // 콘솔 명령 terrain.fix_patch_bindings와 terrain.forget_missing_patches가 불렸으면 한다. 프레임
    // 처리에서 부른다. 편집 중이면 다음 프레임에 다시 본다.
    void RunCommands() noexcept;

private:
    struct Problem {
        ObjectHandle patch{};
        TerrainPatchProblem problem = TerrainPatchProblem::None;
    };

    // 지금 문제가 있는 패치를 out에 담는다(먼저 비운다). 읽지 못한 패치는 Warning을 남기고 뺀다.
    Result<void> CollectProblems(Array<Problem>& out) noexcept;

    // 프로젝트 설정이다. 설정 문맥이 없으면 fallback이다.
    const TerrainSettings& Settings(const TerrainSettings& fallback) const noexcept;

    World& world_;
    editor::TransactionHistory& history_;
    // 이미 알린 문제다.
    Array<Problem> reported_{TerrainAllocator()};
    // 마지막으로 본 콘솔 명령의 횟수다.
    uint32 fixSerial_ = 0;
    uint32 forgetSerial_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
