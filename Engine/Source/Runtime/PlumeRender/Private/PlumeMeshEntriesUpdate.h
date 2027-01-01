#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <PlumeRender/PlumeRendererState.h>

// Mesh 렌더러의 메시 목록 다시 풀기다(Docs/Design/Plume/10-Renderers/
// 10.21-Pu7eRenderConnection.ko.md 10.21.5절 "tick 직후"). 장면 표현이 렌더러 값을 읽은 뒤
// 부른다.
namespace rocks {

class PlumeMeshRenderInfoLookup;
class PlumeMeshWarnedSet;
class PlumeSystemInstance;
struct PlumeSystemRuntimeData;

// states(data로 만든 장면 표현의 렌더러 상태) 가운데 Mesh마다, 다음 가운데 하나면
// PlumeResolveMeshEntries로 entries를 다시 푼다 — 아직 풀지 않음, User 번호가 바뀜, 읽은 메시·
// 머티리얼 User 객체 값이 바뀜, 앞 풀이에서 빠진 원소가 있었음, 앞 풀이의 메시가 더 살아 있지
// 않음(lookup.IsLiveMesh). 풀이에 쓴 User 번호·값을 적는다. warned는 실행 설정마다의 경고
// 목록이다(null이면 부를 때마다 경고). 경고 이름은 "<시스템>.<이미터>"다.
// 다시 푼 렌더러는 entriesUnsent를 세운다.
// 오류: OutOfMemory, lookup 오류(그 렌더러는 목록을 비우고 resolved를 거짓으로 둬 다음 tick에 다시
// 푼다 — 남은 렌더러도 다음 tick에 푼다).
Result<void> PlumeUpdateMeshEntries(const PlumeSystemRuntimeData& data,
                                    const PlumeSystemInstance& instance,
                                    const PlumeMeshRenderInfoLookup& lookup,
                                    PlumeMeshWarnedSet* warned,
                                    Span<PlumeRendererState> states) noexcept;

// source를 out에 깊게 복사한다(앞 내용을 지운다 — 원소의 배열은 out의 allocator에서 빌린다).
// 오류: OutOfMemory(out은 빈다).
Result<void> PlumeCopyMeshEntries(const Array<PlumeMeshEntry>& source,
                                  Array<PlumeMeshEntry>& out) noexcept;

} // namespace rocks
