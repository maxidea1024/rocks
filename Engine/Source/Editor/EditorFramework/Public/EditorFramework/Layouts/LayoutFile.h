#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class DockManager;

} // namespace rocks::ui

namespace rocks::editor {

// 배치 파일 한 개의 최대 크기(byte)다. 넘으면 읽지 못한 파일로 다룬다(Unreadable).
inline constexpr uint64 MaxLayoutFileBytes = 1024 * 1024;
// 배치 이름의 최대 길이(byte)다.
inline constexpr usize MaxLayoutNameBytes = 64;

// LayoutFile::Restore가 저장 배치를 어떻게 다뤘는지다. Restored 밖은 독 영역을 바꾸지 않는다(부른
// 쪽이 미리 연 기본 배치가 남는다).
enum class LayoutRestoreState : uint8 {
    // 저장 배치를 적용했다.
    Restored,
    // 저장 파일이 없다(첫 실행).
    Missing,
    // 저장 배치의 판·형식이 다르다(Info — 다음 저장이 덮어쓴다).
    VersionChanged,
    // 손상이거나 모르는 패널 ID라 거부했다(Warning — 다음 저장 전에 원본을 <name>.rejected.json으로
    // 남긴다). 저장 배치가 여는 패널을 만들지 못한 실패도 거부다.
    Rejected,
    // 있던 파일을 읽지 못했다(Error — 이 객체는 그 파일을 덮어쓰지 않는다).
    Unreadable
};

// 독 배치 하나의 사용자 파일이다(Docs/Design/RocksStrata 20.3절 — UE FLayoutSaveRestore 대응).
// `<directory>/<name>.json`에 독 영역의 배치 JSON(DockManager::SaveLayout)을 원자적으로 쓰고
// 읽는다. 판(version)은 파일 안에 적고, 판이 다르면 기본 배치로 시작한다(옮기기 규칙 없음 — STD32).
// 손상·모르는 패널은 원본을 남기고, 읽지 못한 파일은 덮어쓰지 않는다(STD34). 실패 원인은 이 객체가
// 로그로 남긴다(부른 쪽은 결과로 흐름만 정한다). 소유 스레드에서만 쓴다.
//
// 수명: directory·name은 복사하지 않는다 — 이 객체보다 오래 산다.
//
// 사용 예:
//   LayoutFile layout(allocator, layoutsDirectory, "StrataShell", ShellLayoutVersion);
//   auto restored = layout.Restore(*area);      // 없거나 거부면 기본 배치가 남는다
//   ...
//   if (auto saved = layout.Save(*area); !saved) { /* 원인은 로그에 있다 */ }
class ROCKS_EDITORFRAMEWORK_API LayoutFile {
public:
    // directory는 배치 폴더(절대 또는 현재 폴더 기준 — 없으면 Save가 만든다), name은 파일 이름
    // (IsValidName), version은 부른 쪽이 정한 배치 판이다.
    LayoutFile(Allocator& allocator, StringView directory, StringView name,
               uint32 version) noexcept;

    LayoutFile(const LayoutFile&) = delete;
    LayoutFile& operator=(const LayoutFile&) = delete;

    // 배치 이름 규칙이다: 1–MaxLayoutNameBytes byte의 ASCII 영문자·숫자·'_'·'-'.
    static bool IsValidName(StringView name) noexcept;

    // 저장 배치를 읽어 area에 적용한다(먼저 area에 패널을 등록하고 기본 배치를 연다). 결과 상태는
    // LayoutRestoreState다(그 밖의 복원 실패는 모두 Rejected — 저장 파일이 시작을 막지 않는다). 두
    // 번 부르면 앞의 판정(거부 원본·읽기 실패)을 버리고 다시 판정한다. 오류: 빈 directory·이름 규칙
    // 위반 InvalidArgument(계약 위반 — Error), 독 영역이 탭을 만드는 중이면 Busy, 할당 실패
    // OutOfMemory.
    Result<LayoutRestoreState> Restore(ui::DockManager& area) noexcept;

    // area의 배치를 원자적으로 쓴다. 거부한 원본이 있으면 먼저 <name>.rejected.json으로 남긴다(거부
    // 원본은 하나만 둔다 — 앞서 남긴 것을 덮는다).
    // 오류: 빈 directory·이름 규칙 위반 InvalidArgument, 읽지 못한 파일이면 Unsupported(처음 한 번
    // Error), 거부 원본을 남기지 못하면 그 오류(저장하지 않는다), 배치 직렬화·쓰기 오류는 그 오류.
    Result<void> Save(const ui::DockManager& area) noexcept;

    // 있던 파일을 읽지 못해 저장이 막혔는지다(Restore가 Unreadable — 종료 저장은 건너뛰고 메뉴는
    // 끈다, Docs/Design/RocksStrata 20.4절).
    bool IsSaveBlocked() const noexcept {
        return unreadable_;
    }

    StringView Name() const noexcept {
        return name_;
    }

    uint32 Version() const noexcept {
        return version_;
    }

private:
    // directory·name을 검사한다(위반은 Error 로그).
    Result<void> CheckArguments() const noexcept;

    Allocator& allocator_;
    StringView directory_;
    StringView name_;
    uint32 version_;
    // 거부한 저장 원본이다(다음 Save가 먼저 남긴다).
    Array<uint8> rejected_;
    bool hasRejected_ = false;
    // 있던 파일을 읽지 못했다(덮어쓰지 않는다)·그 까닭을 Save에서 한 번 남겼다.
    bool unreadable_ = false;
    bool unreadableReported_ = false;
};

} // namespace rocks::editor
