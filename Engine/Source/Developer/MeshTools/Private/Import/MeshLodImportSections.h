#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Mesh/Common/MeshMaterialSlot.h>
#include <Mesh/Common/MeshSectionInfoEntry.h>
#include <Object/StructRefArray.h>

// LOD 임포트가 슬롯과 섹션 정보를 새 원본에 맞추는 규칙이다(Docs/Design/MeshEditor 10.14절 2).
// 정적·스킨 메시가 함께 쓴다.
namespace rocks {

struct MeshLodImportContext;

namespace mesh_import {

// 새 LOD의 화면 크기는 앞 LOD의 이 배율이다(UE USkeletalMesh::AddLODInfo). 정적 메시도 화면 크기를
// 손으로 정하면 같다.
inline constexpr float AddedLodScreenSizeScale = 0.5f;

// groups마다 importedSlotName이 같은 첫 슬롯 번호를 out에 채운다. 없는 이름은 머티리얼이 빈 슬롯을
// 끝에 더한다. 슬롯 수가 maxSlots를 넘으면 아무것도 더하지 않고 CapacityExceeded다.
Result<void> EnsureGroupSlots(const MeshLodImportContext& context,
                              StructRefArray<MeshMaterialSlot>& target,
                              Span<const StringView> groups, usize maxSlots,
                              Array<int32>& out) noexcept;

// groups마다 이름이 같은(같은 이름이 여럿이면 같은 차례의) 옛 묶음 번호를 out에 채운다. 없으면
// MeshNoIndex다. 옛 묶음 하나는 새 묶음 하나와만 맺는다.
Result<void> MatchPreviousGroups(Span<const StringView> previous, Span<const StringView> groups,
                                 Array<uint32>& out) noexcept;

// table에서 lod의 항목만 새 묶음에 맞춘 테이블을 out에 만든다. 옛 묶음(previousOf —
// MatchPreviousGroups)이 있는 섹션은 그 유효 값을 잇고, 없는 섹션은 slots의 슬롯을 쓰는 기본값이다.
// 유효 값은 valueLod에서 읽는다: 앞 LOD를 줄이던 정적 메시 LOD면 이어받던
// LOD(StaticMeshSectionLod), 그 밖은 lod다.
Result<void> RebuildLodSections(Span<const MeshSectionInfoEntry> table, uint32 lod, uint32 valueLod,
                                Span<const uint32> previousOf, Span<const int32> slots,
                                Array<MeshSectionInfoEntry>& out) noexcept;

// table의 LOD 0 항목이 바뀌어도 LOD lod의 섹션 [0, sections)이 옛 테이블 old에서 쓰던 값을 지키게
// 한다. 자기 항목이 없어 LOD 0을 물려받던 섹션은 값이 달라졌을 때만 항목이 생긴다. LOD 0의 묶음을
// 바꾼 뒤 자기 원본을 가진 다른 LOD마다 부른다(그 LOD의 묶음은 바뀌지 않았다).
Result<void> KeepInheritedSections(Span<const MeshSectionInfoEntry> old, uint32 lod,
                                   uint32 sections, Array<MeshSectionInfoEntry>& table) noexcept;

} // namespace mesh_import
} // namespace rocks
