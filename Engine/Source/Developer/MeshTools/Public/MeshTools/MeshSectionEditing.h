#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Mesh/Common/MeshSectionInfoEntry.h>

// 메시 섹션 정보·슬롯 대응 공용 함수다(Docs/Design/MeshEditor 8.5절). 쿠킹·빌드·천 편집·메시
// 편집기 Details가 같은 규칙을 쓴다(같은 규칙을 두 번 구현하지 않는다).
namespace rocks {

class MeshSource;
class SkeletalMesh;
class StaticMesh;
struct MeshSourceData;

// 섹션 하나의 유효 섹션 정보다(found면 표 항목, 아니면 기본값 — 슬롯은 대응으로 정한다).
struct MeshSectionChoice {
    bool found = false;
    MeshSectionInfo info;
};

// 섹션 유효 슬롯의 출처다(ResolveSectionSlots 순서와 같다).
enum class SectionSlotOrigin : uint8 {
    // 스킨 메시 원본 LOD의 lodMaterialMap 덮어쓰기다.
    Map,
    // 섹션 정보 항목의 materialIndex(0 이상)다.
    Entry,
    // 다각형 묶음 MaterialSlotName과 슬롯 importedSlotName의 첫 일치다.
    Name,
    // 맞는 이름이 없어 묶음 번호를 쓴 대체다(빌드 MaterialSlotFallback 경고).
    Group,
};

// 섹션 하나의 유효 슬롯이다.
struct SectionSlot {
    uint32 slot = 0;
    SectionSlotOrigin origin = SectionSlotOrigin::Group;
};

// table에서 원본 LOD lod의 섹션 section 정보를 고른다(그 LOD 항목 → LOD 0 항목 → 없음 — UE
// FMeshSectionInfoMap::Get). disabled·generateUpToLodIndex는 LOD마다라 LOD 0 항목을 대신 쓰면
// 거짓·-1이다(UE bDisabled·GenerateUpToLodIndex — MeshAnimationAssets 4.4절). 쿠킹 섹션 고르기·쿠킹
// 키·천 편집·Details가 같이 쓴다.
//
// 사용 예:
//   const MeshSectionChoice choice = ChooseSectionInfo(mesh.sectionInfo.View(), lod, section);
//   if (!choice.info.castShadow) { ... }
ROCKS_MESHTOOLS_API MeshSectionChoice ChooseSectionInfo(Span<const MeshSectionInfoEntry> table,
                                                        uint32 lod, uint32 section) noexcept;

// 원본 LOD lod의 섹션이 읽는 원본 자료다(쿠킹 입력 고르기와 같다 — 생성 LOD에 baked가 있으면
// bakedSource, 앞 LOD를 줄이는 LOD면 그 기준의 자료, 아니면 source). 쿠킹에서 빠지는
// LOD면 null이다. 섹션 수는 그 자료의 polygonGroupCount다. 반환 포인터는 mesh가 살아 있고 그 LOD가
// 바뀌지 않는 동안 유효하다.
//
// 사용 예:
//   if (const MeshSourceData* data = SectionSourceOf(mesh, lod)) {
//       source.Load(*data, package, names, &failure);
//   }
//
// 계약: lod < mesh.sourceLods.Size().
ROCKS_MESHTOOLS_API const MeshSourceData* SectionSourceOf(const StaticMesh& mesh,
                                                          uint32 lod) noexcept;
ROCKS_MESHTOOLS_API const MeshSourceData* SectionSourceOf(const SkeletalMesh& mesh,
                                                          uint32 lod) noexcept;

// source의 다각형 묶음마다 MaterialSlotName 값을 out 끝에 더한다(속성이 없으면 묶음마다 빈 글 =
// None). view는 source가 살아 있고 그 속성이 바뀌지 않는 동안 유효하다(오래 쥐려면 호출자가
// 복사한다). 오류: 할당 실패 OutOfMemory(out은 실패 전까지 더한 값이 남는다).
ROCKS_MESHTOOLS_API Result<void> ReadGroupSlotNames(const MeshSource& source,
                                                    Array<StringView>& out) noexcept;

// 묶음 슬롯 이름 groupSlotName과 맞는 첫 슬롯 번호다(slotNames는 슬롯 importedSlotName 원문 —
// Name 비교 규칙, UE GetMaterialIndexFromImportedMaterialSlotName). 없으면 MeshNoIndex다.
ROCKS_MESHTOOLS_API uint32 MatchMaterialSlot(StringView groupSlotName,
                                             Span<const StringView> slotNames) noexcept;

// 원본 LOD lod의 섹션(묶음)마다 유효 슬롯을 out에 채운다(out을 비우고 groupSlotNames 수만큼).
// 순서: lodMaterialMap[section](0 이상이고 slotNames 수보다 작을 때 — UE IsValidMaterialIndex) →
// table 항목의 materialIndex(ChooseSectionInfo가 찾았고 0 이상) → MatchMaterialSlot → 묶음 번호.
// 빌드·쿠킹이 섹션에 굽는 슬롯과 같다. 정적 메시는 lodMaterialMap이 빈 Span이다.
//
// 사용 예:
//   Array<SectionSlot> slots(allocator);
//   ResolveSectionSlots(groupNames.View(), slotNames.View(), mesh.sectionInfo.View(), lod,
//                       mesh.sourceLods[lod].lodMaterialMap.View(), slots);
//
// 오류: 할당 실패 OutOfMemory.
ROCKS_MESHTOOLS_API Result<void> ResolveSectionSlots(Span<const StringView> groupSlotNames,
                                                     Span<const StringView> slotNames,
                                                     Span<const MeshSectionInfoEntry> table,
                                                     uint32 lod, Span<const int32> lodMaterialMap,
                                                     Array<SectionSlot>& out) noexcept;

// 섹션 정보 편집의 시작 값이다: 그 LOD 항목이 있으면 그 값, 없으면 LOD 0 항목 사본(disabled
// 거짓, generateUpToLodIndex -1), 둘 다 없으면 기본값에 materialIndex -1이다(-1은 슬롯 대응 —
// 기본값 0을 그대로 넣으면 이름 대응이던 섹션이 슬롯 0으로 넘어간다). 값을 고쳐 SetSectionInfo로
// 쓴다.
ROCKS_MESHTOOLS_API MeshSectionInfo SectionInfoForEdit(Span<const MeshSectionInfoEntry> table,
                                                       uint32 lod, uint32 section) noexcept;

// table의 (lod, section) 정보를 value로 쓴다. 항목이 있으면 고치고, 없으면 (lod, section) 정렬
// 자리에 넣는다. value가 지금 유효 값(SectionInfoForEdit)과 같으면 아무것도 하지 않고 거짓이다
// (EditFields 쓰기 함수 계약 — 바꾸지 않았으면 문서를 건드리지 않는다). 넣기의 용량을 미리
// 잡았으면(Size() + 1) 실패하지 않는다.
//
// 사용 예(그림자 끄기):
//   MeshSectionInfo info = SectionInfoForEdit(mesh.sectionInfo.View(), lod, section);
//   info.castShadow = false;
//   auto changed = SetSectionInfo(mesh.sectionInfo, lod, section, info);
//
// 오류: 넣기 할당 실패 OutOfMemory(table 그대로).
ROCKS_MESHTOOLS_API Result<bool> SetSectionInfo(Array<MeshSectionInfoEntry>& table, uint32 lod,
                                                uint32 section,
                                                const MeshSectionInfo& value) noexcept;

// 원본 LOD lod의 섹션 값을 읽을 LOD 번호다(쿠킹과 같다). 앞 LOD를 줄여 만드는 LOD는 자기
// 섹션이 표에 모두 있을 때만 자기 값을 쓰고, 아니면 줄이는 기준 LOD의 값을 이어받는다. 다른 LOD는
// 늘 자기 번호다. ChooseSectionInfo·ResolveSectionSlots의 lod로 준다.
//
// 사용 예:
//   const uint32 from = StaticMeshSectionLod(mesh, lod);
//   const MeshSectionChoice choice = ChooseSectionInfo(mesh.sectionInfo.View(), from, section);
//
// 계약: lod < mesh.sourceLods.Size().
ROCKS_MESHTOOLS_API uint32 StaticMeshSectionLod(const StaticMesh& mesh, uint32 lod) noexcept;
ROCKS_MESHTOOLS_API uint32 SkeletalMeshSectionLod(const SkeletalMesh& mesh, uint32 lod) noexcept;

// 섹션 하나의 편집 시작 값이다(이어받는 LOD면 이어받은 값 — SectionInfoForEdit의 뜻).
// 계약: lod < mesh.sourceLods.Size().
ROCKS_MESHTOOLS_API MeshSectionInfo StaticMeshSectionInfoForEdit(const StaticMesh& mesh, uint32 lod,
                                                                 uint32 section) noexcept;
ROCKS_MESHTOOLS_API MeshSectionInfo SkeletalMeshSectionInfoForEdit(const SkeletalMesh& mesh,
                                                                   uint32 lod,
                                                                   uint32 section) noexcept;

// 메시의 섹션 정보를 value로 쓴다. 이어받던 LOD면 그 LOD의 모든 섹션을 이어받던 값으로 채운 뒤
// 이 섹션을 바꾼다 — 하나만 적으면 쿠킹이 쓰지 않는다. 지금 값과 같으면 아무것도 하지 않고
// 거짓이다.
//
// 사용 예:
//   MeshSectionInfo info = StaticMeshSectionInfoForEdit(mesh, lod, section);
//   info.castShadow = false;
//   auto changed = SetStaticMeshSectionInfo(mesh, lod, section, info);
//
// 넣을 자리를 미리 잡았으면(표의 Size() + 그 LOD의 섹션 수 + 1) 할당하지 않는다. 오류: 할당 실패
// OutOfMemory(표 그대로), 없는 LOD면 InvalidArgument.
ROCKS_MESHTOOLS_API Result<bool> SetStaticMeshSectionInfo(StaticMesh& mesh, uint32 lod,
                                                          uint32 section,
                                                          const MeshSectionInfo& value) noexcept;
ROCKS_MESHTOOLS_API Result<bool> SetSkeletalMeshSectionInfo(SkeletalMesh& mesh, uint32 lod,
                                                            uint32 section,
                                                            const MeshSectionInfo& value) noexcept;

// 머티리얼 슬롯 removed를 지운 뒤(슬롯 배열에서 지우는 것은 호출자 몫) 섹션이 지우기 전과 같은
// 슬롯을 쓰도록 번호를 고친다(UE PersonaMeshDetails OnDeleteButtonClicked의 번호 고침). resolved는
// 지우기 전 원본 LOD마다 ResolveSectionSlots 결과다(원본 없는 LOD는 빈 배열 — mesh.sourceLods
// 수만큼).
// - 명시 번호(항목 materialIndex·스킨 메시 lodMaterialMap)는 removed보다 크면 하나 줄이고, 같으면
//   -1(슬롯 대응으로 돌아감)로 둔다.
// - 출처가 Group이고 슬롯이 removed보다 큰 섹션은 줄인 번호를 명시로 써 넣는다(정적 메시는 항목
//   materialIndex, 스킨 메시는 lodMaterialMap[section] — 짧으면 -1로 늘린다).
// - 출처가 Name인 섹션은 이름으로 다시 맞으므로 그대로다.
// - 섹션 값을 이어받는 정적 메시 LOD(StaticMeshSectionLod)는 기준 LOD와 함께 맞으므로 그대로다.
// 바꾼 것이 있으면 참이다. 오류: 할당 실패 OutOfMemory(일부를 고친 뒤일 수 있다 — EditFields
// 안이면 undo가 돌린다), resolved 수가 LOD 수와 다르면 InvalidArgument(고치지 않음).
ROCKS_MESHTOOLS_API Result<bool>
ShiftSlotIndicesAfterRemove(StaticMesh& mesh, Span<const Array<SectionSlot>> resolved,
                            uint32 removed) noexcept;
ROCKS_MESHTOOLS_API Result<bool>
ShiftSlotIndicesAfterRemove(SkeletalMesh& mesh, Span<const Array<SectionSlot>> resolved,
                            uint32 removed) noexcept;

} // namespace rocks
