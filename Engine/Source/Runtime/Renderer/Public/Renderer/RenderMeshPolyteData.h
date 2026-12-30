#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <RenderData/RenderMeshPolyte.h>

// 렌더 메시의 Polyte 기술과 page byte의 검사다(Docs/Design/Polyte 4.1절).
namespace rocks::render {

// PolytePageStreaming의 행이 없다는 마커다.
inline constexpr uint32 NoPolyteMesh = NumericLimits<uint32>::Max();

// 기술의 크기와 형식을 본다. 표의 내용은 PolyteTablesView::Open이 본다. 오류: 크기가 맞지 않음,
// 형식이 한도를 벗어남, 섹션 수가 sectionCount와 다름, 루트가 아닌 page가 있는데 소스가 없음이면
// InvalidArgument다.
ROCKS_RENDERER_API Result<void> ValidateRenderMeshPolyte(const RenderMeshPolyteDesc& desc,
                                                         usize sectionCount) noexcept;

// page의 머리를 표와 견준다. 내용은 쿠킹이 검사했고 전송 손상은 bulk의 해시가 잡으므로 배치 버전과
// cluster 수만 본다.
ROCKS_RENDERER_API bool IsPolytePageHeaderValid(Span<const uint8> bytes,
                                                uint32 clusterCount) noexcept;

} // namespace rocks::render
