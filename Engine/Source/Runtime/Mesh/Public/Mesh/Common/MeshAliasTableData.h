#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

// 쿠킹한 가중 alias 표의 값이다(Docs/Design/Plume/09-DataPorts/09.20.8-Pu8g3SampleTables.ko.md —
// Core math::WeightedAliasTable의 Probabilities·Aliases·TotalWeight). 정적·스킨 메시의 면적 가중
// 표본 표가 같이 쓴다.
namespace rocks {

// 칸 i는 확률 probabilities[i]로 원소 i를, 아니면 원소 aliases[i]를 고른다(UE
// FWeightedRandomSampler). 읽는 쪽은 math::PickWeightedAlias로 뽑거나 math::WeightedAliasTable::
// Assign으로 옮긴다. 로드 검증(IsValidMeshAliasTable)을 통과한 값만 쓴다.
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct MeshAliasTableData {
    ROCKS_GENERATED_BODY()

    explicit MeshAliasTableData(Allocator& allocator) noexcept
        : probabilities(allocator), aliases(allocator) {
    }

    // 칸마다 그 칸의 원소를 고를 확률이다([0, 1]).
    ROCKS_PROPERTY() Array<float> probabilities;
    // 칸마다 확률 밖에서 고르는 원소 번호다([0, 원소 수)).
    ROCKS_PROPERTY() Array<int32> aliases;
    // 가중치 합이다(유한, 0 이상 — 빈 표는 0).
    ROCKS_PROPERTY() float totalWeight = 0.0f;
};

// table이 원소 count개의 온전한 표인지다: 두 배열 길이가 count, 확률이 [0, 1](NaN 아님), alias가
// [0, count), 합이 유한하고 0 이상이다. 빈 표(count 0)는 합도 0이어야 한다.
//
// 사용 예(로드 검증):
//   if (!IsValidMeshAliasTable(sampling.sections, lod.sections.Size())) { return Corrupt(...); }
//
// 스레드: 읽기만 한다.
ROCKS_MESH_API bool IsValidMeshAliasTable(const MeshAliasTableData& table, usize count) noexcept;

} // namespace rocks
