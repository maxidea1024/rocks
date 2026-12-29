#pragma once

#include <Core/Math/WeightedAliasTable.h>
#include <Core/Result.h>
#include <Mesh/Common/MeshAliasTableData.h>

// 만든 가중 alias 표를 쿠킹 데이터로 옮기는 도우미다(정적·스킨 메시 표본 표 만들기가 함께 쓴다 —
// Docs/Design/Plume/09-DataPorts/09.20.8-Pu8g3SampleTables.ko.md). 이름 있는 namespace라 유니티
// 빌드에서 파일마다 겹치지 않는다.
namespace rocks::mesh_alias_table {

// table의 값을 out으로 옮긴다(out은 빈 표여야 한다). 오류: 할당 실패 OutOfMemory(out은 일부만
// 찬다 — 쓰는 쪽이 비운다).
inline Result<void> CopyTable(const math::WeightedAliasTable& table,
                              MeshAliasTableData& out) noexcept {
    if (auto copied = out.probabilities.TryAppend(table.Probabilities()); !copied) {
        return copied;
    }

    if (auto copied = out.aliases.TryAppend(table.Aliases()); !copied) {
        return copied;
    }

    out.totalWeight = table.TotalWeight();
    return Result<void>::Success();
}

// 빈 표로 되돌린다.
inline void ClearTable(MeshAliasTableData& table) noexcept {
    table.probabilities.Clear();
    table.aliases.Clear();
    table.totalWeight = 0.0f;
}

} // namespace rocks::mesh_alias_table
