#pragma once

#include <Ai/Eqs/EnvTraceData.h>
#include <Base/Guid.h>
#include <Collision/CollisionTypes.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>
#include <World/Navigation/NavAgentProperties.h>
#include <World/Navigation/NavLocation.h>
#include <World/Navigation/NavQueryFilter.h>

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

// 점을 navmesh에 투영한다(UE RunNavProjection — 12.4절).
void RunNavProjection(EnvQueryInstance& query, const NavAgentProperties& agent,
                      const EnvTraceRuntime& trace, Array<NavLocation>& points,
                      EqsTraceMode mode = EqsTraceMode::Discard) noexcept;

} // namespace eqs_trace

} // namespace rocks
