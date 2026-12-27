#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {

class TerrainWorldEdit;

// edit의 component에 적힌 패치 가운데 로드되지 않은 레벨의 것이 있으면 그 레벨을 levels에
// 담는다(Docs/Design/Terrain 15.7절). 실패는 패치 읽기와 할당의 오류다.
Result<void> ListUnloadedPatchLevels(const TerrainWorldEdit& edit, Array<AssetId>& levels) noexcept;

// edit layer나 지형을 새로 만든 조작이 levels의 패치를 옮기지 못했다고 레벨마다 Warning을 남긴다.
// operation은 조작의 이름이다(예: "resized").
void WarnUnloadedPatchLevels(const Guid& terrainGuid, StringView operation,
                             Span<const AssetId> levels) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
