#pragma once

#include "RecentProject.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 최근 프로젝트 상한이다(STD125).
inline constexpr usize MaxRecentProjects = 20;
// 최근 프로젝트 파일 형식 버전이다.
inline constexpr int64 RecentProjectsVersion = 1;
// 최근 프로젝트 파일을 읽는 최대 크기다(상한 20 항목의 수십 배 — 넘으면 읽지 못한 파일이다).
inline constexpr uint64 MaxRecentProjectsFileBytes = 256 * 1024;
// 파일 이름과 거부 원본 이름이다(배치 파일과 같은 규칙 — 20.2절 STD34).
inline constexpr StringView RecentProjectsFileName = "RecentProjects.json";
inline constexpr StringView RecentProjectsRejectedFileName = "RecentProjects.rejected.json";

// Load가 파일을 어떻게 읽었는지다.
enum class RecentProjectsLoadState : uint8 {
    // 파일이 없다(빈 목록).
    Missing,
    // 읽었다(틀린 항목은 Warning과 함께 버렸을 수 있다).
    Loaded,
    // 형식이 틀려 빈 목록으로 시작한다. 원본은 다음 Save가 거부 원본 이름으로 남긴다.
    Rejected,
    // 읽지 못했다(크기 초과·권한·공유 위반). 빈 목록이고 Save는 그 파일을 덮어쓰지 않는다.
    Unreadable,
};

// 최근 프로젝트 목록 저장소다(Docs/Design/RocksStrata 30장 STD125·30.4절 8 ST7c1 — UE
// UEditorSettings::RecentlyOpenedProjectFiles). UI가 없는 순수 데이터다. 파일 형식은
// `{ "version": 1, "projects": [{ "path": "...", "openedUtc": "<ISO 8601 UTC>" }] }`이고 최근
// 순이다. 경로가 실제로 있는지는 보지 않는다(화면이 그릴 때 본다 — 없는 항목을 조용히 지우지
// 않는다).
//
// 사용 예(셸 — 사용자 폴더 `<UserData>/RocksStrata`):
//   RecentProjects recent(allocator);
//   if (auto loaded = recent.Load(directory); !loaded) { /* 할당 실패 */ }
//   (void)recent.Add("D:/Games/Scene/Scene.rocksproject", DateTime::UtcNow());
//   if (auto saved = recent.Save(); !saved) { /* Warning */ }
//
// 수명: allocator는 이 객체보다 오래 산다. 스레드: 한 스레드(UI 스레드)에서만 쓴다.
class RecentProjects {
public:
    explicit RecentProjects(Allocator& allocator) noexcept;

    RecentProjects(const RecentProjects&) = delete;
    RecentProjects& operator=(const RecentProjects&) = delete;

    // directory의 RecentProjects.json을 읽어 목록을 바꾼다(앞 목록은 버린다). 형식 오류·읽기 실패는
    // Warning·Error 로그와 함께 빈 목록으로 성공한다(상태로 구분). 모르는 키는 Warning 한 줄과 함께
    // 버리고, 틀린 항목(경로가 비거나 상대, 시각 형식 오류, 같은 경로가 앞에 있음)은 그 항목만
    // Warning과 함께 버린다. 상한을 넘는 뒤 항목도 Warning과 함께 버린다. 이 뒤 Save는 같은 폴더에
    // 쓴다. 오류: 빈 directory는 InvalidArgument, 할당 실패.
    Result<RecentProjectsLoadState> Load(StringView directory) noexcept;

    // path를 맨 앞에 넣는다(같은 경로가 있으면 빼고 넣는다). 상한을 넘으면 맨 뒤를 버린다. 오류:
    // 빈 경로·상대 경로는 InvalidArgument(목록은 그대로), 할당 실패.
    Result<void> Add(StringView path, DateTime openedUtc) noexcept;

    // path 항목을 뺀다. 있었으면 참이다.
    bool Remove(StringView path) noexcept;

    // 목록을 Load한 폴더에 원자적으로 쓴다. 거부 원본이 있으면 먼저 거부 원본 이름으로 남긴다.
    // 오류: Load 전이면 NotReady, 읽지 못한 파일을 덮어쓰지 않으면 Unsupported(처음 한 번 Error
    // 로그), 쓰기 오류(Error 로그), 할당 실패.
    Result<void> Save() noexcept;

    usize Count() const noexcept {
        return entries_.Size();
    }

    // index번째(0이 가장 최근) 항목이다. index < Count()여야 한다.
    const RecentProject& At(usize index) const noexcept {
        return entries_[index];
    }

    // path 항목의 자리다(없으면 Count()).
    usize Find(StringView path) const noexcept;

    // 목록이 바뀔 때마다 오른다(화면이 다시 그릴지 본다).
    uint64 Generation() const noexcept {
        return generation_;
    }

    // 두 경로가 같은 기술자인가(byte 비교 — Windows 드라이브 문자만 대소문자 무시).
    static bool IsSamePath(StringView left, StringView right) noexcept;

    // 저장할 수 있는 경로인가(비지 않은 절대 경로, NUL 없음).
    static bool IsStorablePath(StringView path) noexcept;

    // 기술자 경로의 프로젝트 이름(마지막 칸에서 `.rocksproject`를 뺀 것 — path를 빌린다)이다. 예:
    // "D:/Games/Scene/Scene.rocksproject" → "Scene".
    static StringView NameOf(StringView path) noexcept;

private:
    Result<void> Parse(StringView text, RecentProjectsLoadState& state) noexcept;

    Allocator& allocator_;
    Array<RecentProject> entries_;
    String directory_;
    Array<uint8> rejected_;
    uint64 generation_ = 0;
    bool loaded_ = false;
    bool hasRejected_ = false;
    bool unreadable_ = false;
    bool unreadableReported_ = false;
};

} // namespace rocks::editor
