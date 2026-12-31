#pragma once

#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/PluginTypeOwners.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>

// 에디터 에셋 조작(이름 바꾸기·이동·삭제·복제 — Docs/Design/RocksStrata/22-AssetBrowser.ko.md
// 22.3절 STD48)의 결과 보고와 삭제 방식이다. 화면은 보고로 문구(오류 대화상자·삭제 확인)를 만든다.
//
// 사용 예:
//   AssetOperationReport report(allocator);
//   if (auto deleted = session.Delete("/Game/Rock", AssetDeleteMode::Normal, report); !deleted) {
//       if (report.unsavedEdits) { /* "저장하지 않은 편집을 버릴까요?" → DiscardChanges로 다시 */ }
//       else if (report.diagnostic.code == AssetDiagnosticCode::ReferencedBy) {
//           /* report.referencerPaths를 보이고 Force를 묻는다 */
//       }
//   }
namespace rocks::editor {

// 삭제 방식이다: 저장하지 않은 편집을 버릴지(DiscardChanges)와 디스크 참조자를 무시할지(Force)의
// 조합이다. Normal은 열린 패키지가 dirty면 Busy로 거부한다(report.unsavedEdits).
enum class AssetDeleteMode : uint8 {
    Normal,
    DiscardChanges,
    Force,
    ForceDiscardChanges
};

// mode가 저장하지 않은 편집을 버리는지다.
constexpr bool DiscardsChanges(AssetDeleteMode mode) noexcept {
    return mode == AssetDeleteMode::DiscardChanges || mode == AssetDeleteMode::ForceDiscardChanges;
}

// mode가 디스크 참조자를 무시하는지다.
constexpr bool ForcesDelete(AssetDeleteMode mode) noexcept {
    return mode == AssetDeleteMode::Force || mode == AssetDeleteMode::ForceDiscardChanges;
}

// AdvancedCopy가 만든 사본 하나다(Docs/Design/AssetSystem 7.1절 26 A2k).
struct AssetCopyResult {
    explicit AssetCopyResult(Allocator& allocator) noexcept : path(allocator) {
    }

    // 사본의 정규화한 논리 경로와 id다.
    String path;
    AssetId id{};
};

// 다시 가져올 에셋의 임포터가 이 실행에 없을 때 아는 것이다(Docs/Design/BuildTargets 3.15절 BD69).
struct MissingImporter {
    explicit MissingImporter(Allocator& allocator) noexcept
        : importer(allocator), plugin(allocator) {
    }

    MissingImporter(MissingImporter&&) noexcept = default;
    MissingImporter& operator=(MissingImporter&&) noexcept = default;

    void Clear() noexcept {
        isMissing = false;
        importer.Clear();
        plugin.Clear();
        state = PluginTypeState::Available;
    }

    // other를 복사한다. 오류: 할당 실패(이 값은 비워진다).
    Result<void> TryAssign(const MissingImporter& other) noexcept {
        Clear();
        if (auto copied = importer.TryAssign(other.importer.View()); !copied) {
            return copied;
        }

        if (auto copied = plugin.TryAssign(other.plugin.View()); !copied) {
            Clear();
            return copied;
        }

        state = other.state;
        isMissing = other.isMissing;
        return Result<void>::Success();
    }

    // 임포터가 없는지다. 거짓이면 다른 값은 뜻이 없다.
    bool isMissing = false;
    // 기록된 임포터 이름이다.
    String importer;
    // 임포터를 가진 플러그인의 보일 이름이다. 찾지 못했으면 비고 state는 뜻이 없다.
    String plugin;
    PluginTypeState state = PluginTypeState::Available;
};

// 조작 하나의 결과다. 조작마다 처음에 비운다(Clear). 실패해도 그때까지 안 것(진단·참조자)을 담는다.
struct AssetOperationReport {
    explicit AssetOperationReport(Allocator& allocator) noexcept
        : warnings(allocator), path(allocator), imported(allocator), copied(allocator),
          referencerPaths(allocator), moveConflicts(allocator), trashFile(allocator),
          missingImporter(allocator) {
    }

    AssetOperationReport(AssetOperationReport&&) noexcept = default;
    AssetOperationReport& operator=(AssetOperationReport&&) noexcept = default;

    void Clear() noexcept {
        diagnostic = AssetDiagnostic{};
        warnings.Clear();
        path.Clear();
        imported.Clear();
        companionCount = 0;
        copied.Clear();
        id = AssetId{};
        referencerPaths.Clear();
        moveConflicts.Clear();
        trashFile.Clear();
        missingImporter.Clear();
        closedPackage = false;
        discardedEdits = false;
        unsavedEdits = false;
        keptOpen = false;
        editInProgress = false;
        recorded = false;
        staleRecord = false;
        droppedStep = false;
        droppedRecord = false;
    }

    // 서비스·집합의 실패 진단이다(성공이면 code None).
    AssetDiagnostic diagnostic;
    // 서비스 경고다(별칭 지움·NotDurable 등).
    Array<EditorWarning> warnings;
    // 결과 경로다: 이름 바꾸기·이동은 새 경로, 복제는 사본 경로, 삭제는 지운 경로(정규화한 논리
    // 경로).
    String path;
    // 임포트·재임포트가 만든·고친 패키지 경로다(주 출력 먼저, 그다음 추가 출력, 끝에 독립 에셋 —
    // 23장 STD51).
    Array<String> imported;
    // imported의 끝에서 이만큼이 임포트 기록에 묶이지 않는 독립 에셋이다(Docs/Design/Font 14.3절).
    usize companionCount = 0;
    // AdvancedCopy가 만든 사본이다(항목 차례 — 실패하면 비어 있다).
    Array<AssetCopyResult> copied;
    // 대상 패키지 id다(이동한 것이 패키지면 그 id, 삭제·복제는 지운 것·사본, 임포트는 주 출력 —
    // 디렉터리 이동은 null).
    AssetId id{};
    // 삭제의 디스크 참조자 경로다(거부·force 모두 — 확인 대화상자 목록).
    Array<String> referencerPaths;
    // 마운트를 넘는 이동을 CrossMountReference로 거부했을 때 어긴 참조 모두다(AssetSystem 4.8절 7).
    Array<AssetMoveConflict> moveConflicts;
    // 삭제가 파일을 옮긴 휴지통 경로다(비면 되살릴 파일이 없다 — 저장하지 않은 새 패키지, 파일 없는
    // missing 패키지, 이미 디스크에 없던 파일).
    String trashFile;
    // 재임포트를 거부했거나(UnsupportedSourceFormat) 상태를 물은 에셋의 임포터가 없을 때 그
    // 까닭이다.
    MissingImporter missingImporter;
    // 삭제가 열린 대상 패키지를 닫았다(실패한 삭제에서도 참일 수 있다 — 닫은 뒤 서비스가
    // 실패하면, 예: `/Engine` 엔진 잠금 Busy. 화면은 닫힌 문서를 알린다).
    bool closedPackage = false;
    // 삭제가 열린 패키지의 저장하지 않은 편집을 버렸다.
    bool discardedEdits = false;
    // Normal·Force 삭제가 열린 dirty 패키지라 거부했다(Busy — 화면은 버리기를 묻는다).
    bool unsavedEdits = false;
    // 재임포트가 에셋을 닫지 않고 열린 객체를 고쳤다(다른 열린 패키지가 가리켜 닫을 수 없다). 고친
    // 것은 저장하지 않은 채 dirty이고 편집 기록(Transaction)으로 되돌린다.
    bool keptOpen = false;
    // 끌기나 열린 편집 때문에 열린 채 재임포트를 시작하지 못했다(Busy — 다른 프로세스의 프로젝트
    // 잠금과 가른다).
    bool editInProgress = false;
    // 성공한 조작의 단계를 되돌리기 기록부에 남겼다(22.5절 ST8a5a 2 — 휴지통 파일이 없는 삭제·기록
    // 할당 실패면 거짓, 되돌리기·다시 하기 자체는 늘 거짓. 묶음 안이면 대기 기록에 붙었다는
    // 뜻이다).
    bool recorded = false;
    // 되돌리기·다시 하기 단계가 영구히 실패했다: 손댈 경로의 에셋이 기록과 다름(StaleHandle — 그
    // 사이 다른 에셋이 그 자리를 차지했거나 비었다) 또는 되살릴 휴지통 파일이 없음(NotFound).
    bool staleRecord = false;
    // 영구 실패한 단계를 기록에서 뺐다(다른 단계는 남는다 — 22.5절 ST8a5a 4).
    bool droppedStep = false;
    // 되돌리기·다시 하기가 기록을 버렸다(다시 할 수 있는 단계가 남지 않음).
    bool droppedRecord = false;
};

} // namespace rocks::editor
