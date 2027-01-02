#pragma once

#include "BakeRevisionFolder.h"

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <LevelAssetsEditor/LevelBakeLock.h>
#include <Object/AssetId.h>

namespace rocks::bake_session {

// 굽기 한 번이 쓰는 중간 폴더와 Level의 잠금이다(Docs/Design/Ignis 14.16.4절). 장면마다 폴더가
// 하나라, 굽는 동안 장면을 고쳐도 도는 worker의 폴더와 새 장면의 폴더가 겹치지 않는다.
//
//   <Intermediate>/Ignis/<Level id>/bake.lock   LevelBakeLock
//   <Intermediate>/Ignis/<owner id>/<장면 revision>/scene.risc
//   <Intermediate>/Ignis/<owner id>/<장면 revision>/out/   worker의 결과
//
// 잠금은 소멸할 때 놓는다. 잠금 파일은 지우지 않는다.
//
// 스레드: Lock과 LockMore는 게임 스레드에서 부른다. Open은 Lock 뒤에 다른 스레드에서 불러도 되고,
// 그동안 LockMore를 불러도 된다. Open과 Delete*는 함께 부르지 않는다.
class ROCKS_IGNIS_API BakeSessionFolder {
public:
    BakeSessionFolder() noexcept;
    BakeSessionFolder(const BakeSessionFolder&) = delete;
    BakeSessionFolder& operator=(const BakeSessionFolder&) = delete;

    // levels를 모두 잠근다. 다른 프로세스나 세션이 이미 굽고 있는 Level이 있으면 아무것도 쥐지 않고
    // busyLevel에 그 id를 적는다(성공이다). owner는 중간 파일을 두는 Level이고 levels에 있어야
    // 한다. 한 번 부른다. 실패: OutOfMemory, 폴더·잠금 파일의 IO 오류.
    Result<void> Lock(StringView intermediateDirectory, Span<const AssetId> levels, AssetId owner,
                      AssetId& busyLevel) noexcept;

    // levels 가운데 아직 쥐지 않은 것을 더 잠근다. 다른 곳에서 쥔 것이 있거나 실패하면 이번에 잡은
    // 것만 놓고, 전에 쥔 것은 그대로 쥔다. busyLevel과 실패는 Lock과 같다.
    Result<void> LockMore(Span<const AssetId> levels, AssetId& busyLevel) noexcept;

    // Lock이 성공했고 모든 Level을 쥐었다.
    bool IsLocked() const noexcept {
        return !locks_.IsEmpty();
    }

    // 장면 revision의 폴더를 만들고 장면 파일을 쓴다. 경로를 out에 적는다. keep에 없는 다른
    // revision 폴더는 지운다. 같은 revision의 결과는 남아 있으면 이어 쓴다. revision이 keep에 있고
    // 장면 파일도 있으면 다시 쓰지 않는다. 물러나는 worker가 아직 읽고 있을 수 있다. 실패:
    // OutOfMemory, IO 오류.
    Result<void> Open(const ContentHash& revision, Span<const uint8> scene,
                      Span<const ContentHash> keep, BakeRevisionFolder& out) const noexcept;

    // 모든 revision의 폴더를 지운다. 지우지 못하면 로그만 남긴다.
    void DeleteRevisions() const noexcept;

    // worker가 쓴 미리보기 파일만 지운다. 이어 구울 때 쓰지 않는다.
    static void DeletePreview(const BakeRevisionFolder& folder) noexcept;

private:
    static void DeleteFolder(StringView path) noexcept;
    Result<void> DeleteOtherRevisions(Span<const ContentHash> keep) const noexcept;

    bool Holds(const AssetId& level) const noexcept;
    // level을 잠가 locks_의 끝에 더한다. 다른 곳에서 쥐고 있으면 거짓이다.
    Result<bool> LockLevel(const AssetId& level) noexcept;

    Array<UniquePtr<LevelBakeLock>> locks_;
    String intermediateDirectory_;
    String ownerDirectory_;
};

} // namespace rocks::bake_session
