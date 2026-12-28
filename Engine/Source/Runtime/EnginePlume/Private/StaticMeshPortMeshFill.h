#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks {

class NamePool;
class StaticMesh;
struct StaticMeshPortInstanceData;
struct StaticMeshPortSocketText;
struct StaticMeshRenderLod;

// StaticMesh 포트가 연 메시에서 인스턴스 칸을 채우는 함수다(Docs/Design/Plume/09-DataPorts/
// 09.20-Pu8g3StaticMeshPort.ko.md 9.20.5절 초기화 4–7). 초기화(OpenMesh)가 부르고 시험이 메시
// 값을 손으로 만든 상태에 직접 부른다. state는 빈 목록에서 시작한다(다시 부르면 뒤에 더한다).

// 섹션 필터 목록(걸러진 섹션 → 나머지, 삼각형 0 섹션 제외)·섹션 정보·무리마다 섹션 alias 표다
// (면적 가중 표가 LOD에 있고 섹션 수와 맞을 때만 면적 가중). allowedSlots가 비면 모든 슬롯이
// 걸러진 쪽이다. allocator는 표 만들기의 임시 배열이다. 오류: 할당 실패, 표 만들기 오류.
ROCKS_ENGINEPLUME_API Result<void> StaticMeshPortFillSections(StaticMeshPortInstanceData& state,
                                                              const StaticMeshRenderLod& lod,
                                                              Span<const int32> allowedSlots,
                                                              Allocator& allocator) noexcept;

// 소켓 값(위치·회전·크기)과 필터 목록이다. filters가 비면 목록은 모든 소켓(걸러진 수 0)이고,
// 아니면 이름(meshNames 이름표, ASCII 대소문자 무시)이 맞는 소켓 → 나머지 차례다. 없는 이름은
// Warning 뒤 건너뛴다(text는 경고 글). 오류: 소켓 65535개 초과 CapacityExceeded(Warning), 할당
// 실패.
ROCKS_ENGINEPLUME_API Result<void>
StaticMeshPortFillSockets(StaticMeshPortInstanceData& state, const StaticMesh& mesh,
                          NamePool* meshNames, Span<const String> filters,
                          const StaticMeshPortSocketText& text) noexcept;

// 메시 확장 bounds(렌더 box ± bounds 확장)의 중심·반 크기다.
ROCKS_ENGINEPLUME_API void StaticMeshPortFillBounds(StaticMeshPortInstanceData& state,
                                                    const StaticMesh& mesh) noexcept;

} // namespace rocks
