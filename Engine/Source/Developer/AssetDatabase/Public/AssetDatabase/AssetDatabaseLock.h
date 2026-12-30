#pragma once

#include <AssetDatabase/ProjectLayout.h>
#include <Core/Hash/ContentHash.h>
#include <Platform/File.h>

// 프로젝트 쓰기 잠금이다(Docs/Design/AssetSystem 8절, 7.1절 4 — A2a). 이 잠금을 쥔 프로세스만
// 에셋·별칭 표·색인 캐시·쿠킹 출력을 바꾼다. 쓰기 API는 잠금 객체를 인자로 받아 잠금 없는 쓰기를
// 타입으로 막는다. 잠금 파일은 `<Intermediate>/AssetDatabase.lock`이고 Intermediate가 없으면
// 만든다. PlatformBase FileLock(Windows LockFileEx + 삭제 공유 없는 열기, POSIX flock + 잠근 뒤
// dev/ino 재확인) 위에 있다 — 프로세스 사이의 권고 잠금이다.
//
// 사용 예:
//   AssetDatabaseLock lock;
//   if (auto held = lock.Acquire(layout, waitMilliseconds); !held) {
//       // Busy: 다른 프로세스가 쓰는 중(13절 --wait로 기다릴 수 있다)
//   }
//   SaveSomething(lock, ...);   // 소멸자가 놓는다
//
// 스레드: 한 객체를 여러 스레드가 동시에 쓰지 않는다.
namespace rocks {

// 엔진 쓰기 잠금 대기다(Docs/Design/AssetSystem 4.7절 5 "EC1b 구현 세부" 1 — 다른 프로젝트의 짧은
// `/Engine` 쓰기를 기다린다).
inline constexpr uint32 EngineWriteLockWaitMilliseconds = 5000;

// 잠금 파일 이름이다(Intermediate 아래).
inline constexpr StringView AssetDatabaseLockFileName = "AssetDatabase.lock";

class ROCKS_ASSETDATABASE_API AssetDatabaseLock final {
public:
    AssetDatabaseLock() noexcept = default;
    ~AssetDatabaseLock() noexcept = default;

    AssetDatabaseLock(const AssetDatabaseLock&) = delete;
    AssetDatabaseLock& operator=(const AssetDatabaseLock&) = delete;

    // layout의 잠금을 잡는다. 다른 쪽이 잡고 있으면 waitMilliseconds까지 다시 시도한다(0이면 한
    // 번). 오류: 못 잡으면 Busy, 이 객체가 이미 잡고 있으면 AlreadyExists, Intermediate를 만들 수
    // 없거나 잠금 파일 오류는 그 파일 오류(FileErrorCode), 경로가 너무 길면 CapacityExceeded,
    // Initialize 전 배치는 InvalidArgument.
    Result<void> Acquire(const ProjectLayout& layout, uint32 waitMilliseconds) noexcept;

    // layout의 엔진 쓰기 잠금(`<엔진 디렉터리>/Intermediate/AssetDatabase.lock` — Docs/Design/
    // AssetSystem 4.7절 5)을 잡는다. 엔진 전용 배치에서는 Acquire와 같은 파일이다(그때는 Acquire로
    // 잡은 주 잠금을 쓴다 — 같은 프로세스에서 두 번 잡지 않는다). 프로젝트 잠금을 먼저 쥔 뒤에만
    // 부른다(순서: 프로젝트 → 엔진). 오류는 Acquire와 같고, 엔진 디렉터리가 없는 배치는
    // InvalidArgument다.
    Result<void> AcquireEngine(const ProjectLayout& layout, uint32 waitMilliseconds) noexcept;

    // 잠금을 푼다. 잡고 있지 않으면 아무것도 하지 않는다.
    void Release() noexcept {
        lock_.Release();
    }

    bool IsHeld() const noexcept {
        return lock_.IsHeld();
    }

    // layout(같은 루트 철자)의 잠금을 잡고 있는지다(저장 같은 쓰기 API가 다른 프로젝트의 잠금을
    // 받지 않게 — 7.1절 15 A2c2b). 잡을 때의 루트를 SHA-256으로 기억한다(할당 없이).
    bool IsHeldFor(const ProjectLayout& layout) const noexcept;

    // layout의 엔진 디렉터리 잠금(AcquireEngine, 엔진 전용 배치면 Acquire)을 잡고 있는지다.
    bool IsHeldForEngine(const ProjectLayout& layout) const noexcept;

private:
    // root(대조 철자)·directory(잠금 파일을 둘 Intermediate)로 잡는다.
    Result<void> AcquireIn(const ProjectLayout& layout, StringView root, StringView directory,
                           uint32 waitMilliseconds) noexcept;

private:
    platform::FileLock lock_;
    // 잡은 프로젝트 루트의 SHA-256이다.
    ContentHash root_{};
};

} // namespace rocks
