#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

// CollisionQueryPort의 이름·판·성분
// 수다(Docs/Design/Plume/09-DataPorts/09.22-Pu8g5CollisionQueryPort.ko.md 9.22.2·9.22.3절 — UE
// NiagaraDataInterfaceCollisionQuery.cpp의 이름 그대로). 서술 테이블과 실행 객체가 같이 쓴다.
namespace rocks::collision_query_port {

inline constexpr StringView Type = "CollisionQueryPort";
inline constexpr StringView MemberPin = "CollisionQuery";
// 채널 enum이다(UE ECollisionChannel — 값은 Rocks CollisionChannel 0–63).
inline constexpr StringView ChannelTypeName = "PlumeCollisionChannel";

inline constexpr StringView SyncTrace = "PerformCollisionQuerySyncCPU";
inline constexpr StringView AsyncTrace = "PerformCollisionQueryAsyncCPU";

// 함수 판이다(UE FNiagaraCollisionDIFunctionVersion::LatestVersion = AddedTraceComplex).
inline constexpr uint32 FunctionVersion = 6;

// 펼친 입력 성분 수다(position 3 둘, 채널·SkipTrace·TraceComplex 1). 비동기는 앞에
// PreviousFrameQueryID 1이 붙는다.
inline constexpr uint32 SyncInputs = 3 + 3 + 1 + 1 + 1;
inline constexpr uint32 AsyncInputs = 1 + SyncInputs;
// 펼친 출력 성분 수다(CollisionValid·IsTraceInsideMesh 1, 위치·법선 3, 마찰·반발·재질 번호 1).
// 비동기는 앞에 NextFrameQueryID 1이 붙는다.
inline constexpr uint32 SyncOutputs = 1 + 1 + 3 + 3 + 1 + 1 + 1;
inline constexpr uint32 AsyncOutputs = 1 + SyncOutputs;

// 질의 태그다(UE FNiagaraDICollisionQueryBatch TraceTagName·CollisionTagName).
inline constexpr StringView TraceTag = "PlumeCollision";
inline constexpr StringView OwnerTag = "Plume";

} // namespace rocks::collision_query_port
