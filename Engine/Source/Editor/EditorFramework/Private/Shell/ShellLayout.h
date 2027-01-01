#pragma once

#include <EditorFramework/Layouts/LayoutFile.h>

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>

namespace rocks::ui {

class DockManager;

} // namespace rocks::ui

namespace rocks::editor {

// 셸 배치의 이름과 판이다(Docs/Design/RocksStrata 20.2절 STD32 — 기본 패널 집합이나 기본 배치를
// 바꾸면 판을 올린다).
inline constexpr StringView ShellLayoutName = "StrataShell";
// 2: Output Log를 아래 따로(21장). 3: Asset Browser를 Output Log 탭 묶음에(22장 ST8a3). 4:
// Outliner를 주 영역 오른쪽에(24장 STD63). 5: Inspector를 Outliner 아래에(29장 STD107). 6: UE 기본
// 배치(20.9절 STD157 — 가운데 레벨 뷰포트 자리, 오른쪽 가장자리 기둥, Tool Parts 닫힘). 7: 아래
// Output Log·Asset Browser 묶음을 없앰(상태 표시줄 서랍으로 연다 — 20.10절 STD163). 8: 떠 있던
// 패널이 주 창에 붙어 저장된 배치를 버림(20.12절 STD169). 9: Inspector 몫을 UE와 같게(20.9절).
inline constexpr uint32 ShellLayoutVersion = 9;

// 셸 배치 폴더(UserDataDirectory + /RocksStrata/Config/Layouts — 20.2절 STD33)를 out에 쓴다(셸
// 배치·에셋 편집기 배치 — MaterialEditor 5.7절 ME1b3 세부 11). 오류: 사용자 폴더를 찾지 못한
// 오류(NotFound 등), 할당 실패.
Result<void> UserLayoutsDirectory(String& out) noexcept;

// 셸 주 독 영역의 배치 저장·복원·되돌리기다(20.4절). 기본 배치 사본(CaptureDefault)을 쥐어 Reset이
// 되돌리고, 저장이 켜져 있으면(사람 있는 실행 — STD36) 사용자 파일을 읽고 쓴다. 소유 스레드에서만
// 쓴다.
//
// 수명: area는 이 객체보다 오래 산다.
class ShellLayout {
public:
    ShellLayout(Allocator& allocator, ui::DockManager& area) noexcept;

    ShellLayout(const ShellLayout&) = delete;
    ShellLayout& operator=(const ShellLayout&) = delete;

    // 사용자 폴더(UserDataDirectory + /RocksStrata/Config/Layouts)로 저장을 켠다. 뿌리를 얻지
    // 못하면 Error를 남기고 꺼진 채 둔다(창은 기본 배치로 연다). 오류: 할당 실패.
    Result<void> EnableUserFile() noexcept;
    // 저장을 directory(시험용)로 켠다. 한 번만 부른다(이미 켰으면 InvalidArgument — 쥔 파일이 폴더
    // 문자열을 가리킨다). 오류: 할당 실패.
    Result<void> EnableFile(StringView directory) noexcept;

    bool IsPersistent() const noexcept {
        return file_ != nullptr;
    }

    // 저장할 수 있는지다(켜져 있고 읽지 못한 파일로 막히지 않음 — Save Layout 메뉴·종료 저장).
    bool CanSave() const noexcept {
        return file_ != nullptr && !file_->IsSaveBlocked();
    }

    // 지금 배치를 기본 배치 사본으로 떠 둔다(기본 패널을 연 뒤 — Reset이 쓴다). 오류: 직렬화 오류.
    Result<void> CaptureDefault() noexcept;

    bool HasDefault() const noexcept {
        return !defaultLayout_.IsEmpty();
    }

    // 저장이 켜져 있으면 저장 배치를 적용한다(꺼져 있으면 Missing). 오류는 LayoutFile::Restore.
    Result<LayoutRestoreState> RestoreSaved() noexcept;
    // 저장이 켜져 있으면 지금 배치를 저장한다(꺼져 있으면 Unsupported). 오류는 LayoutFile::Save.
    Result<void> Save() noexcept;
    // 기본 배치 사본으로 되돌리고 그 영역이 든 메이저 탭을 앞으로 부른다(43.4.4절 5 — 에셋 창의
    // Window 메뉴에서도 부른다). 사본이 없으면 NotReady, 그 밖은 DockManager::RestoreLayout 오류.
    Result<void> Reset() noexcept;

    // 이 배치의 영역이 든 탭을 앞으로 내는 동작이다(빈 값이면 부르지 않는다).
    void SetAreaRevealer(Delegate<void()>&& revealer) noexcept {
        areaRevealer_ = Move(revealer);
    }

private:
    Allocator& allocator_;
    ui::DockManager& area_;
    String directory_;
    UniquePtr<LayoutFile> file_;
    Array<uint8> defaultLayout_;
    Delegate<void()> areaRevealer_;
};

} // namespace rocks::editor
