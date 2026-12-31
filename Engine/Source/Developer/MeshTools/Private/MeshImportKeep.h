#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/Name.h>
#include <Mesh/Common/MeshSectionInfoEntry.h>

// 재임포트가 메시에 남길 LOD·슬롯·섹션 정보를 고르는 도우미다(Docs/Design/MeshEditor 10장 MXD19).
// 정적·스킨 메시 임포트가 함께 쓴다. 파일이 준 LOD 뒤에 있던, 따로 넣은 LOD와 생성 LOD는 차례를
// 지키며 파일 LOD 바로 뒤로 당긴다.
namespace rocks::mesh_import {

// 새 메시에 없는 LOD·슬롯이다.
inline constexpr int32 NotKept = -1;

// 남길 옛 LOD들이다.
struct KeptLods {
    explicit KeptLods(Allocator& allocator) noexcept : lods(allocator) {
    }

    // 옛 LOD 번호의 새 번호다(파일이 준 LOD는 그대로, 남기지 않으면 NotKept).
    int32 NewLodOf(int32 lod) const noexcept {
        if (lod < 0) {
            return NotKept;
        }

        if (static_cast<usize>(lod) < importedCount) {
            return lod;
        }

        for (usize index = 0; index < lods.Size(); ++index) {
            if (lods[index] == static_cast<uint32>(lod)) {
                return static_cast<int32>(importedCount + index);
            }
        }

        return NotKept;
    }

    // 축소 기준 LOD의 새 번호다(없어진 LOD면 LOD 0).
    int32 NewBaseLodOf(int32 lod) const noexcept {
        return math::Max(NewLodOf(lod), 0);
    }

    // 옛 LOD 번호다(오름차순 — 새 번호는 importedCount부터 차례다).
    Array<uint32> lods;
    // 이번 파일이 준 LOD 수다.
    usize importedCount = 0;
    // 원본을 가진 LOD를 남기는지다(그 원본은 슬롯을 이름으로 찾으므로 옛 슬롯을 모두 남겨야 한다).
    bool anySource = false;
};

// 옛 LOD에서 남길 것을 고른다. 번호가 겹쳐 파일 것으로 바뀌는, 따로 넣은 LOD마다
// ImportedLodReplaced 경고를 남긴다(LOD 0은 늘 기본 메시라 묻지 않는다).
template <class SourceLod>
Result<void> ChooseKeptLods(AssetImportContext& context, const Array<SourceLod>& old,
                            usize importedCount, KeptLods& out) noexcept {
    out.importedCount = importedCount;
    out.lods.Clear();
    out.anySource = false;
    for (usize index = 1; index < old.Size(); ++index) {
        if (old[index].importedWithBase) {
            continue;
        }

        if (index < importedCount) {
            if (auto warned = context.Warn(AssetDiagnosticCode::ImportedLodReplaced, index);
                !warned) {
                return warned;
            }
        } else if (auto pushed = out.lods.TryPushBack(static_cast<uint32>(index)); !pushed) {
            return pushed;
        } else {
            out.anySource = out.anySource || old[index].hasSource || old[index].hasBakedSource;
        }
    }

    return Result<void>::Success();
}

// 옛 LOD의 축소 설정을 파일 LOD가 이어받는지다. 원본 없이 다른 LOD에서 만들던 LOD를 파일 것이
// 대신하면 그 설정은 버린다 — 이어받으면 파일이 준 원본을 두고 다시 축소로 만든다.
template <class SourceLod>
bool KeepsReduction(const SourceLod& old, usize index) noexcept {
    return index == 0 || old.importedWithBase || old.hasSource || old.hasBakedSource;
}

// 옛 슬롯과 새 슬롯의 대응이다. 새 슬롯은 명세 순서이고, 명세에 없지만 남는 LOD나 섹션 정보가
// 쓰는 옛 슬롯을 그 뒤에 붙인다.
struct KeptSlots {
    explicit KeptSlots(Allocator& allocator) noexcept : newSlots(allocator), appended(allocator) {
    }

    // importedSlotName이 같은 첫 옛 슬롯을 명세 슬롯과 맺는다(WriteSlots의 규칙과 같다).
    Result<void> Match(Span<const Name> old, Span<const Name> imported) noexcept {
        importedCount = imported.Size();
        appended.Clear();
        newSlots.Clear();
        for (usize index = 0; index < old.Size(); ++index) {
            bool first = true;
            for (usize previous = 0; previous < index; ++previous) {
                first = first && old[previous] != old[index];
            }

            int32 found = NotKept;
            for (usize slot = 0; first && found == NotKept && slot < imported.Size(); ++slot) {
                found = imported[slot] == old[index] ? static_cast<int32>(slot) : NotKept;
            }

            if (auto pushed = newSlots.TryPushBack(found); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 옛 슬롯 하나를 남기고 새 번호를 돌려준다. 음수와 범위 밖 번호는 그대로다("덮어쓰지 않음"
    // 표지와 이미 어긋나 있던 값은 이 함수가 정하지 않는다).
    Result<int32> Keep(int32 slot) noexcept {
        if (slot < 0 || static_cast<usize>(slot) >= newSlots.Size()) {
            return Result<int32>::Success(slot);
        }

        int32& target = newSlots[static_cast<usize>(slot)];
        if (target == NotKept) {
            if (auto pushed = appended.TryPushBack(static_cast<uint32>(slot)); !pushed) {
                return Result<int32>::Failure(pushed.Error());
            }

            target = static_cast<int32>(importedCount + appended.Size() - 1);
        }

        return Result<int32>::Success(target);
    }

    // 옛 슬롯을 모두 남긴다. 남는 LOD의 원본은 슬롯을 이름으로 찾으므로 어느 것을 쓰는지 원본을
    // 읽지 않고는 모른다.
    Result<void> KeepAll() noexcept {
        for (usize index = 0; index < newSlots.Size(); ++index) {
            if (auto kept = Keep(static_cast<int32>(index)); !kept) {
                return Result<void>::Failure(kept.Error());
            }
        }

        return Result<void>::Success();
    }

    // 옛 슬롯 번호 → 새 번호(NotKept면 사라진다)다.
    Array<int32> newSlots;
    // 명세 슬롯 뒤에 붙일 옛 슬롯 번호다(붙이는 차례).
    Array<uint32> appended;
    usize importedCount = 0;
};

// 새 섹션 정보 테이블을 만든다: 명세 항목이 있으면 그것, 없으면 파일이 준 LOD의 옛 항목이고, 그
// 뒤에 남는 LOD의 옛 항목이다. 옛 항목은 LOD·슬롯 번호를 새 번호로 고친다. (lod, section) 차례는
// 그대로 지켜진다.
inline Result<void> KeepSectionInfo(Span<const MeshSectionInfoEntry> old,
                                    Span<const MeshSectionInfoEntry> spec, const KeptLods& lods,
                                    KeptSlots& slots, Array<MeshSectionInfoEntry>& out) noexcept {
    out.Clear();
    if (auto appended = out.TryAppend(spec); !appended) {
        return appended;
    }

    for (const MeshSectionInfoEntry& entry : old) {
        const int32 lod = lods.NewLodOf(entry.lod);
        const bool imported = lod != NotKept && static_cast<usize>(lod) < lods.importedCount;
        if (lod == NotKept || (imported && !spec.IsEmpty())) {
            continue;
        }

        auto slot = slots.Keep(entry.info.materialIndex);
        if (!slot) {
            return Result<void>::Failure(slot.Error());
        }

        MeshSectionInfoEntry kept = entry;
        kept.lod = lod;
        kept.info.materialIndex = slot.Value();
        if (auto pushed = out.TryPushBack(kept); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::mesh_import
