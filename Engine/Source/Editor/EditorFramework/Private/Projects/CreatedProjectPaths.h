#pragma once

#include "UserListFile.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 만든 위치의 상한이다(43.4.3절 STD389).
inline constexpr usize MaxCreatedProjectPaths = 10;
inline constexpr int64 CreatedProjectPathsVersion = 1;
inline constexpr uint64 MaxCreatedProjectPathsFileBytes = 64 * 1024;
inline constexpr StringView CreatedProjectPathsFileName = "CreatedProjectPaths.json";
inline constexpr StringView CreatedProjectPathsRejectedFileName =
    "CreatedProjectPaths.rejected.json";

// 새 프로젝트를 만든 위치의 목록이다(Docs/Design/RocksStrata 43.4.3절 5 — UE
// UEditorSettings::CreatedProjectPaths). 새 프로젝트 창의 처음 위치를 정한다. 파일 형식은
// `{ "version": 1, "paths": ["D:/Games", ...] }`이고 최근 순이다. 읽기·쓰기 규칙은 최근 프로젝트
// 목록과 같다(UserListFile).
//
// 사용 예:
//   CreatedProjectPaths created(allocator);
//   (void)created.Load(directory);              // <UserData>/RocksStrata
//   if (created.Add("D:/Games")) { (void)created.Save(); }
//
// 수명: allocator는 이 객체보다 오래 산다. 스레드: UI 스레드에서만 쓴다.
class CreatedProjectPaths {
public:
    explicit CreatedProjectPaths(Allocator& allocator) noexcept;

    CreatedProjectPaths(const CreatedProjectPaths&) = delete;
    CreatedProjectPaths& operator=(const CreatedProjectPaths&) = delete;

    // directory의 파일을 읽어 목록을 바꾼다. 형식 오류와 읽기 실패는 로그와 함께 빈 목록으로
    // 성공한다. 상대 경로와 되풀이된 경로는 Warning과 함께 버린다. 오류: 빈 directory
    // InvalidArgument, 할당 실패.
    Result<UserListState> Load(StringView directory) noexcept;

    // path를 맨 앞에 넣는다(같은 것은 옮기고, 상한을 넘으면 맨 뒤를 버린다). 오류: 절대 경로가
    // 아니면 InvalidArgument, 할당 실패(목록은 그대로).
    Result<void> Add(StringView path) noexcept;

    // Load한 폴더에 쓴다. 오류: Load 전 NotReady, 읽지 못한 파일 Unsupported, 쓰기·할당 오류.
    Result<void> Save() noexcept;

    usize Count() const noexcept {
        return paths_.Size();
    }

    // index번째(0이 가장 최근) 위치다. index < Count()여야 한다.
    StringView At(usize index) const noexcept {
        return paths_[index].View();
    }

private:
    Result<void> Parse(StringView text, UserListState& state) noexcept;
    usize Find(StringView path) const noexcept;

    Allocator& allocator_;
    Array<String> paths_;
    UserListFile file_;
};

} // namespace rocks::editor
