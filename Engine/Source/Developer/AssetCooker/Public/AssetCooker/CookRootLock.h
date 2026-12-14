#pragma once

#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>

// 쿠킹 루트 쓰기 잠금이다(Docs/Design/AssetSystem 10.3절 7항, 10.3.1절 A4f4 1번, 22.4절 4). 같은
// 쿠킹 루트(`<Saved>/<종류 폴더>/<Profile>`)를 두 쿠커가 동시에 쓰지 못하게 한다 — 프로젝트 쿠킹과
// 엔진 전용 쿠킹, 에디터 원천이 모두 쥔다. 잠금 파일은 쿠킹 루트 밖의
// `<Saved>/Locks/<종류 폴더>-<Profile>.lock`이고 Locks가 없으면 만든다. 에셋 DB 잠금과 같은
// PlatformBase FileLock(프로세스 사이 권고 잠금) 위에 있다. 잠금 순서는 에셋 DB 잠금 → 쿠킹 루트
// 잠금이다.
//
// 사용 예:
//   CookRootLock cookLock;
//   if (auto held = cookLock.Acquire(allocator, layout.SavedDirectory(), CookRootKind::Game,
//                                    "Windows", waitMs);
//       !held) {
//       // Busy: 같은 쿠킹 루트를 다른 쿠커가 쓰는 중
//   }
//
// 스레드: 한 객체를 여러 스레드가 동시에 쓰지 않는다.
namespace rocks {

// 쿠킹 루트의 종류다(22.4절 4 — 게임 쿠킹 결과와 에디터 원천의 쿠킹 결과는 다른 폴더·잠금이다).
// 받는 자리는 기본값이 없다 — 구조체 칸의 기본값은 Unset이고 받는 함수가 InvalidArgument로
// 거부한다(종류를 잊고 게임 루트를 쓰지 않게).
enum class CookRootKind : uint8 {
    // 정하지 않음 — 어떤 함수도 받지 않는다.
    Unset,
    // `<Saved>/Cooked/<Profile>` — 게임 쿠킹(프로젝트·엔진 전용).
    Game,
    // `<Saved>/EditorCooked/<Profile>` — 에디터 원천(EditorAssetSource).
    EditorSource
};

// Saved 아래 쿠킹 루트 종류 폴더 이름이다.
inline constexpr StringView GameCookedDirectoryName = "Cooked";
inline constexpr StringView EditorSourceCookedDirectoryName = "EditorCooked";

// kind가 Game·EditorSource 가운데 하나인지다.
constexpr bool IsValidCookRootKind(CookRootKind kind) noexcept {
    return kind == CookRootKind::Game || kind == CookRootKind::EditorSource;
}

// kind의 Saved 아래 폴더 이름이다(잠금 파일 이름 앞부분도 이것이다). Unset·모르는 값은 빈
// 문자열이다(받는 함수가 먼저 IsValidCookRootKind로 거부한다).
constexpr StringView CookRootDirectoryName(CookRootKind kind) noexcept {
    if (kind == CookRootKind::Game) {
        return GameCookedDirectoryName;
    }

    if (kind == CookRootKind::EditorSource) {
        return EditorSourceCookedDirectoryName;
    }

    return {};
}

// Saved 아래 잠금 디렉터리와 잠금 파일 이름의 구분자·끝이다(`<종류 폴더>-<Profile>.lock`).
inline constexpr StringView CookLockDirectoryName = "Locks";
inline constexpr StringView CookLockFileSeparator = "-";
inline constexpr StringView CookLockFileSuffix = ".lock";

class ROCKS_ASSETCOOKER_API CookRootLock final {
public:
    CookRootLock() noexcept = default;
    ~CookRootLock() noexcept = default;

    CookRootLock(const CookRootLock&) = delete;
    CookRootLock& operator=(const CookRootLock&) = delete;

    // `<savedDirectory>/<CookRootDirectoryName(kind)>/<profileId>`의 잠금을 잡는다. 다른 쪽이 잡고
    // 있으면 waitMilliseconds까지 다시 시도한다(0이면 한 번 — `--wait`와 같은 뜻). 같은 프로필의
    // 다른 종류 잠금과는 서로 막지 않는다. 오류: 못 잡으면 Busy, 이 객체가 이미 잡고 있으면
    // AlreadyExists, 빈 인자·Unset·모르는 kind InvalidArgument, 경로가 너무 길면
    // CapacityExceeded, Locks를 만들 수 없거나 잠금 파일 오류는 그 파일 오류(FileErrorCode), 경로
    // 조립의 할당 실패. allocator는 경로 조립에만 쓴다(반환 전에 돌려준다).
    Result<void> Acquire(Allocator& allocator, StringView savedDirectory, CookRootKind kind,
                         StringView profileId, uint32 waitMilliseconds) noexcept;

    // 잠금을 푼다. 잡고 있지 않으면 아무것도 하지 않는다.
    void Release() noexcept {
        lock_.Release();
    }

    bool IsHeld() const noexcept {
        return lock_.IsHeld();
    }

    // 그 쿠킹 루트(같은 철자·종류)의 잠금을 잡고 있는지다(게시기가 다른 루트·종류의 잠금을 받지
    // 않게). 잡을 때의 쿠킹 루트를 SHA-256으로 기억한다(할당 없이).
    bool IsHeldFor(StringView savedDirectory, CookRootKind kind,
                   StringView profileId) const noexcept;

private:
    platform::FileLock lock_;
    ContentHash root_{};
};

} // namespace rocks
