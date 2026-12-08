#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 자동 저장 참여자다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.7절 — AutosaveService가
// 묻는다). 편집 기반마다 하나다: AssetEditing(에셋 기록부·문서 끌기), World 문서(World 기록부·끌기,
// 레벨 패키지를 SaveLevel 사본 모드로 쓴다 — ST4e5). AutosaveService::AddParticipant로 건다. 소유
// 스레드에서 불린다.
//
// 수명: RemoveParticipant까지 살아야 한다.
//
// 사용 예:
//   class LevelDocument final : public AutosaveParticipant {
//       bool AutosaveBlocked() noexcept override { return !history.CheckIdle(); }
//       bool OwnsLevel(AssetId id) const noexcept override { return id == level; }
//       Result<void> WriteLevelCopy(AssetId id, StringView path,
//                                   AssetDiagnostic* failure) noexcept override { ... }
//   };
class AutosaveParticipant {
public:
    // 지금 자동 저장하면 안 되는지다(열린 Transaction·끝나지 않은 끌기·기록부 적용·통지 중 — UE
    // CanAutoSave). 참이면 그 Tick은 미룬다.
    virtual bool AutosaveBlocked() noexcept = 0;

    // id 패키지의 사본을 이 참여자가 쓰는지다(레벨 패키지 — 설정 levels). 기본은 아니다.
    virtual bool OwnsLevel(AssetId id) const noexcept {
        (void)id;
        return false;
    }

    // OwnsLevel이 참인 id 패키지의 같은 id 사본을 path(절대 경로)에 쓴다(EditorPackageSet::
    // WriteCopy와 같은 계약 — 그 패키지의 집합 정보를 바꾸지 않는다). 의존 패키지를 여는 것은 된다
    // (SaveLevel과 같은 부수 효과), 패키지를 닫으면 계약 위반이라 AutosaveService가 Fatal로 멈춘다.
    // 오류는 그 쓰기의 오류(failure 진단)다. 기본은 Unsupported다.
    virtual Result<void> WriteLevelCopy(AssetId id, StringView path,
                                        AssetDiagnostic* failure) noexcept {
        (void)id;
        (void)path;
        (void)failure;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

protected:
    ~AutosaveParticipant() = default;
};

} // namespace rocks::editor
