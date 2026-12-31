#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <Platform/File.h>

namespace rocks::bake_session {

// 굽기 한 번이 쓰는 중간 폴더와 Level의 잠금이다(Docs/Design/Ignis 14.16.4절).
//
//   <Intermediate>/Ignis/<Level id>/bake.lock
//   <Intermediate>/Ignis/<owner id>/<장면 revision>/scene.risc
//   <Intermediate>/Ignis/<owner id>/<장면 revision>/out/   worker의 결과
//
// 잠금은 소멸할 때 놓는다. 잠금 파일은 지우지 않는다.
class BakeSessionFolder {
public:
    BakeSessionFolder() noexcept;
    BakeSessionFolder(const BakeSessionFolder&) = delete;
    BakeSessionFolder& operator=(const BakeSessionFolder&) = delete;

    // levels를 모두 잠근다. 다른 프로세스나 세션이 이미 굽고 있는 Level이 있으면 아무것도 쥐지 않고
    // busyLevel에 그 id를 적는다(성공이다). owner는 중간 파일을 두는 Level이고 levels에 있어야
    // 한다. 실패: OutOfMemory, 폴더·잠금 파일의 IO 오류.
    Result<void> Lock(StringView intermediateDirectory, Span<const AssetId> levels, AssetId owner,
                      AssetId& busyLevel) noexcept;

    // 장면 revision의 폴더를 만들고 장면 파일을 쓴다. owner의 다른 revision 폴더는 지운다. 같은
    // revision의 결과는 남아 있으면 이어 쓴다. 실패: OutOfMemory, IO 오류.
    Result<void> Open(const ContentHash& revision, Span<const uint8> scene) noexcept;

    StringView ScenePath() const noexcept {
        return scenePath_.View();
    }

    StringView OutDirectory() const noexcept {
        return outDirectory_.View();
    }

    // 이번 revision의 폴더를 지운다. 지우지 못하면 로그만 남긴다.
    void Delete() noexcept;

    // worker가 쓴 미리보기 파일만 지운다. 이어 구울 때 쓰지 않는다.
    void DeletePreview() noexcept;

private:
    void DeleteFolder(StringView path) noexcept;
    Result<void> DeleteOtherRevisions(StringView keep) noexcept;

    Array<UniquePtr<platform::FileLock>> locks_;
    String ownerDirectory_;
    String directory_;
    String scenePath_;
    String outDirectory_;
};

} // namespace rocks::bake_session
