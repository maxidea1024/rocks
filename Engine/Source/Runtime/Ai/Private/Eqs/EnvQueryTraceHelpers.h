#pragma once

#include <Ai/Eqs/EnvTraceData.h>
#include <Base/Guid.h>
#include <Collision/CollisionTypes.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>
#include <World/Navigation/NavAgentProperties.h>
#include <World/Navigation/NavLocation.h>
#include <World/Navigation/NavQueryFilter.h>
#include <World/Physics/QueryFilter.h>

// EQS trace 도우미다(UE FEQSHelpers — Docs/Design/AiRuntime 12.3·12.4절).
namespace rocks {

class EnvQueryBuildContext;
class EnvQueryInstance;
class World;

namespace eqs_trace {

// 점을 남길지 뺄지다(UE ETraceMode).
enum class EqsTraceMode : uint8 {
    Keep,
    Discard
};

// 실행 노드가 쥐는 trace 설정 사본이다(12.2절 — 에셋 EnvTraceData를 만들 때 옮긴다).
struct EnvTraceRuntime {
    explicit EnvTraceRuntime(Allocator& allocator) noexcept
        : filter(allocator), profile(allocator) {
    }

    // data를 옮긴다(filter 복사, profile 이름은 template Name pool에서 문자열로). 오류: 할당 실패,
    // profile 이름을 풀지 못함(InvalidArgument — Error 로그).
    Result<void> CopyFrom(const EnvTraceData& data, EnvQueryBuildContext& context) noexcept;

    // 질의 filter다(쓰지 않으면 null — navmesh 기본).
    const NavQueryFilter* Filter() const noexcept {
        return useFilter ? &filter : nullptr;
    }

    NavQueryFilter filter;
    String profile;
    float projectDown = EnvTraceData::DefaultProjectDistance;
    float projectUp = EnvTraceData::DefaultProjectDistance;
    float extentX = EnvTraceData::DefaultExtent;
    float extentY = EnvTraceData::DefaultExtent;
    float extentZ = EnvTraceData::DefaultExtent;
    float postProjectionVerticalOffset = 0.0f;
    CollisionChannel channel = CollisionChannel::Visibility;
    EnvTraceShape shape = EnvTraceShape::Line;
    EnvQueryTrace mode = EnvQueryTrace::None;
    bool useFilter = false;
    bool traceComplex = false;
};

// Pawn·Controller의 nav agent 값이다(UE INavAgentInterface — 12.3절 EqsNavAgentOf). Controller는 그
// Pawn으로 바꾸고, Pawn은 첫 이동 컴포넌트가 NavMovementComponent면 경로용 agent 값이다.
Optional<NavAgentProperties> EqsNavAgentOf(World& world, ObjectHandle actor) noexcept;

// 질의에 쓸 navmesh agent 값이다(UE FindNavigationDataForQuery — 12.3절). navigation system이
// 없으면 비었다.
Optional<NavAgentProperties> FindEqsNavAgent(EnvQueryInstance& query,
                                             const Guid& overrideContext) noexcept;

// source에서 점마다 navmesh raycast를 한다(UE RunNavRaycasts — 12.4절).
void RunNavRaycasts(EnvQueryInstance& query, const NavAgentProperties& agent,
                    const EnvTraceRuntime& trace, const Vec3d& source, Array<NavLocation>& points,
                    EqsTraceMode mode = EqsTraceMode::Keep) noexcept;

// navmesh 질의 실패를 알린다(12.11절 개정 51): 할당 실패는 FailStorage, 그 밖(잘못된 범위·filter
// 같은 에셋 값)은 Warning `Query [{Query}]: navmesh {Step} failed ({Error})`다. 성공이면 참이다.
bool ReportEqsNavQuery(EnvQueryInstance& query, const char* step,
                       const Result<void>& result) noexcept;

// GeometryByProfile의 profile이 World 표에 있는지 본다. 없으면 Error 뒤 거짓이다(12.4절 — 도우미는
// 모든 점을 hit 없음으로 다룬다). 다른 모드는 참이다.
bool CheckEqsTraceProfile(EnvQueryInstance& query, const EnvTraceRuntime& trace) noexcept;

// 물리 trace 하나다(모양 shape, 크기 extent — Box 회전은 (end − start) 방향, UE). 막는 hit면 참이고
// hit에 hit.location을 쓴다.
bool RunEqsShapeTrace(World& world, const QueryFilter& filter, EnvTraceShape shape,
                      const Vec3d& extent, bool traceComplex, const Vec3d& start, const Vec3d& end,
                      Span<const ObjectHandle> ignoredActors, Vec3d& hit) noexcept;

// start → end 물리 trace 하나다(UE FBatchTrace::Run*Trace — 채널 또는 profile, 모양 trace.shape).
// hit면 참이고 hit에 hit.location을 쓴다.
bool RunEqsPhysTrace(World& world, const EnvTraceRuntime& trace, const Vec3d& start,
                     const Vec3d& end, Span<const ObjectHandle> ignoredActors, Vec3d& hit) noexcept;

// source에서 점마다 물리 trace를 한다(UE RunPhysRaycasts — 12.4절).
void RunPhysRaycasts(EnvQueryInstance& query, const EnvTraceRuntime& trace, const Vec3d& source,
                     Array<NavLocation>& points, Span<const ObjectHandle> ignoredActors,
                     EqsTraceMode mode = EqsTraceMode::Keep) noexcept;

// 점마다 위에서 아래로 물리 trace해 바닥에 놓는다(UE RunPhysProjection — 12.4절). hits가 null이
// 아니면 점마다 hit 여부(1·0)를 쓰고 점을 빼지 않는다(UE hit 표 판 — Keep).
void RunPhysProjection(EnvQueryInstance& query, const EnvTraceRuntime& trace,
                       Array<NavLocation>& points, EqsTraceMode mode = EqsTraceMode::Discard,
                       Array<uint8>* hits = nullptr) noexcept;

// nav raycast가 막힌 점만 막힌 자리에서 물리 trace로 다시 본다(UE RunRaycastsOnNavHitOnlyWalls —
// 12.4절). 결과는 nav 통과 점 뒤에 후보 점 차례다.
void RunRaycastsOnNavHitOnlyWalls(EnvQueryInstance& query, const NavAgentProperties& agent,
                                  const EnvTraceRuntime& trace, const Vec3d& source,
                                  Array<NavLocation>& points,
                                  Span<const ObjectHandle> ignoredActors,
                                  EqsTraceMode mode = EqsTraceMode::Keep) noexcept;

// 점을 navmesh에 투영한다(UE RunNavProjection — 12.4절).
void RunNavProjection(EnvQueryInstance& query, const NavAgentProperties& agent,
                      const EnvTraceRuntime& trace, Array<NavLocation>& points,
                      EqsTraceMode mode = EqsTraceMode::Discard) noexcept;

} // namespace eqs_trace

} // namespace rocks
