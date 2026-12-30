#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Spline/TerrainSplineLayerIssue.h>

namespace rocks {

class TerrainSplineModulationSource;
class TerrainWorldSubsystem;
class World;
struct TerrainSplineUpdateOutcome;

// 편집 World 하나의 spline layer 갱신 요청을 처리한다(Docs/Design/Terrain 8.12.3절). 요청은 지형
// 색인에 있고(TerrainWorldSubsystem::RequestSplineUpdate), 병합 처리기(TerrainEditorMerge)가
// 병합보다 먼저 부른다: 갱신이 바꾼 component의 병합은 그 병합이 한다.
//
// 실패했거나 변조 텍스처를 읽지 못한 지형은 요청이 남는다. 같은 요청은 Retry를 부를 때까지 다시
// 하지 않는다. 그 지형의 새 요청은 바로 한다.
//
// 사용 예(병합 처리기):
//   if (splines.Check()) { newRequests = true; }   // 처리 지점마다, 할 일이 있는지 보기 전
//   auto updated = splines.ProcessAll();           // 병합할 지형을 모으기 전
//
// 수명: world와 modulation을 빌린다. 게임 스레드 전용이다.
class ROCKS_TERRAINEDITOR_API TerrainEditorSplineUpdate final {
public:
    TerrainEditorSplineUpdate(World& world, TerrainSplineModulationSource& modulation) noexcept
        : world_(world), modulation_(modulation) {
    }

    TerrainEditorSplineUpdate(const TerrainEditorSplineUpdate&) = delete;
    TerrainEditorSplineUpdate& operator=(const TerrainEditorSplineUpdate&) = delete;

    // ProcessAll이 할 일이 있는지다. 주인이나 spline layer가 없는 지형은 할 일이 없으므로 그 요청을
    // 지운다: 둘 중 하나가 생기면 다시 요청된다.
    bool Check() noexcept;

    // 남은 요청을 처리한다. 결과의 문제(TerrainSplineLayerIssue)는 앞의 갱신에 없던 것만 로그에
    // 남긴다. 오류: 갱신의 첫 오류(Error 로그가 있다)나 할당 실패다. 한 지형이 실패해도 나머지를
    // 한다. 변조 텍스처를 읽지 못한 것은 오류가 아니다.
    Result<void> ProcessAll() noexcept;

    // 실패해 남은 요청도 다음 ProcessAll이 다시 하게 한다(저장 전, Collapse 전).
    void Retry() noexcept;

    // 지형의 마지막 갱신에서 나온 문제다. 다음 ProcessAll까지 유효하다.
    Span<const TerrainSplineLayerIssue> Issues(const Guid& terrainGuid) const noexcept;

    // 지형의 마지막 갱신이 실패해 지형이 spline과 다른지다. 변조 텍스처를 읽지 못한 것은 실패가
    // 아니라 Issues에 있다.
    bool HasFailed(const Guid& terrainGuid) const noexcept {
        const State* state = FindState(terrainGuid);
        return state != nullptr && state->hasFailed;
    }

    // 기억을 모두 버린다. 요청은 지형 색인에 그대로 있다.
    void Clear() noexcept {
        states_.Clear();
    }

private:
    // 지형 하나의 마지막 갱신이다.
    struct State {
        Guid terrainGuid;
        // 다시 하지 않을 요청 번호다. 0이면 없다.
        uint64 attempted = 0;
        bool hasFailed = false;
        Array<TerrainSplineLayerIssue> issues{TerrainAllocator()};
    };

    const State* FindState(const Guid& terrainGuid) const noexcept;
    Result<State*> FindOrAddState(const Guid& terrainGuid) noexcept;

    // 아직 하지 않은 요청이 있는지다.
    bool IsDue(const TerrainWorldSubsystem& subsystem, const Guid& terrainGuid) const noexcept;

    Result<void> Update(TerrainWorldSubsystem& subsystem, const Guid& terrainGuid) noexcept;

    // 새로 생긴 문제를 로그에 남기고 기억한다.
    void Report(State& state, TerrainSplineUpdateOutcome& outcome) noexcept;

    World& world_;
    TerrainSplineModulationSource& modulation_;
    Array<State> states_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
