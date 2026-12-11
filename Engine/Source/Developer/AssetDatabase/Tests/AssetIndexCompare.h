#pragma once

#include <AssetDatabase/AssetIndex.h>

// 색인 비교다(Docs/Design/AssetSystem 7.1절 16 — 캐시·감시 시험이 캐시 없는 검색과 같은지
// 단언한다): 항목과 진단의 모든 칸.
namespace rocks::asset_database_test {

inline bool SameEntry(const AssetIndexEntry& left, const AssetIndexEntry& right) noexcept {
    if (!(left.id == right.id) || !(left.type == right.type) ||
        !(left.fingerprint == right.fingerprint) || left.fileBytes != right.fileBytes ||
        left.modifiedTicks != right.modifiedTicks || left.readOnly != right.readOnly ||
        left.hasContentHash != right.hasContentHash || !(left.contentHash == right.contentHash) ||
        left.contentHashBytes != right.contentHashBytes ||
        left.contentHashTicks != right.contentHashTicks || left.path.View() != right.path.View() ||
        left.key.View() != right.key.View() || left.fileName.View() != right.fileName.View() ||
        left.mount != right.mount || left.duplicateId != right.duplicateId ||
        left.duplicatePath != right.duplicatePath ||
        left.dependencies.Size() != right.dependencies.Size() ||
        left.exportTypes.Size() != right.exportTypes.Size() ||
        left.tags.Size() != right.tags.Size() ||
        left.importRecord.present != right.importRecord.present ||
        !(left.importRecord.owner == right.importRecord.owner) ||
        !(left.importRecord.importerId == right.importRecord.importerId) ||
        left.importRecord.importerName.View() != right.importRecord.importerName.View() ||
        left.importRecord.importerVersion != right.importRecord.importerVersion ||
        left.importRecord.outputs.Size() != right.importRecord.outputs.Size()) {
        return false;
    }

    for (usize index = 0; index < left.importRecord.outputs.Size(); ++index) {
        if (!(left.importRecord.outputs[index] == right.importRecord.outputs[index])) {
            return false;
        }
    }

    for (usize index = 0; index < left.exportTypes.Size(); ++index) {
        if (!(left.exportTypes[index] == right.exportTypes[index])) {
            return false;
        }
    }

    for (usize index = 0; index < left.dependencies.Size(); ++index) {
        const PackageDependencyEntry& a = left.dependencies[index];
        const PackageDependencyEntry& b = right.dependencies[index];
        if (!(a.asset == b.asset) || a.kind != b.kind || !(a.expectedType == b.expectedType) ||
            a.required != b.required) {
            return false;
        }
    }

    for (usize index = 0; index < left.tags.Size(); ++index) {
        if (left.tags[index].key.View() != right.tags[index].key.View() ||
            left.tags[index].value.View() != right.tags[index].value.View()) {
            return false;
        }
    }

    return true;
}

inline bool SameIndex(const AssetIndex& left, const AssetIndex& right) noexcept {
    if (left.Count() != right.Count() || left.Diagnostics().Size() != right.Diagnostics().Size()) {
        return false;
    }

    for (usize index = 0; index < left.Count(); ++index) {
        if (!SameEntry(left.At(index), right.At(index))) {
            return false;
        }
    }

    for (usize index = 0; index < left.Diagnostics().Size(); ++index) {
        const AssetIndexDiagnostic& a = left.Diagnostics()[index];
        const AssetIndexDiagnostic& b = right.Diagnostics()[index];
        if (a.code != b.code || a.error != b.error || a.fileName.View() != b.fileName.View() ||
            a.mount != b.mount || a.relatedMount != b.relatedMount || !(a.asset == b.asset) ||
            a.pathError != b.pathError || a.section != b.section || a.detail != b.detail ||
            a.related.View() != b.related.View() || !(a.relatedAsset == b.relatedAsset)) {
            return false;
        }
    }

    return true;
}

// 폴더 표(7.1절 25 A2j)가 같은지다. 서비스 쓰기(이동·삭제·복제·임포트)가 만들거나 지운
// 디렉터리는 감시 갱신이 맞추므로 SameIndex에 넣지 않는다 — 색인 갱신·감시 시험만 함께 본다.
inline bool SameFolders(const AssetIndex& left, const AssetIndex& right) noexcept {
    if (left.FolderCount() != right.FolderCount()) {
        return false;
    }

    for (usize index = 0; index < left.FolderCount(); ++index) {
        const AssetIndexFolder& a = left.FolderAt(index);
        const AssetIndexFolder& b = right.FolderAt(index);
        if (a.mount != b.mount || a.path.View() != b.path.View() || a.key.View() != b.key.View() ||
            a.relative.View() != b.relative.View()) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::asset_database_test
