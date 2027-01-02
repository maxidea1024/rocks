#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <HlodBuild/HlodJobChoice.h>
#include <HlodBuild/HlodStandInResult.h>
#include <Platform/File.h>

namespace rocks {

// HlodJobFolder::Open이 한 일이다.
enum class HlodJobStart : uint8 {
    // 새 일을 시작했다.
    New,
    // 같은 선택으로 하던 일을 잇는다.
    Resumed,
    // 다른 선택으로 하던 일에 끝난 대신이 있다. 시작하지 않았다(HlodJobPending).
    Pending
};

// 게시하지 못한 굽기 하나(일)를 담는 폴더다(Docs/Design/Hlod 3.6절). 레벨마다 많아야 하나다. 새로
// 구운 대신마다 결과 파일을 하나 두므로, 멈춘 뒤 같은 선택으로 다시 구우면 끝난 것은 이어 쓴다.
// 에셋은 건드리지 않는다.
//
// 사용 예:
//   HlodJobFolder job(allocator, files);
//   auto start = job.Open(root, data.publishId, choice, discard);
//   if (start && start.Value() == HlodJobStart::Pending) { ... job.PendingChoice() ... }
//   ... 대신을 구울 때마다 job.Save(result) ...
//   ... LevelHlodData를 job.PublishId()로 저장한다 ...
//   (void)job.Finish();
//
// 스레드: 한 스레드에서만 쓴다. 같은 레벨의 굽기 둘을 막는 것은 부르는 쪽의 잠금이다.
class ROCKS_HLODBUILD_API HlodJobFolder {
public:
    HlodJobFolder(Allocator& allocator, platform::FileSystem& files) noexcept;

    HlodJobFolder(const HlodJobFolder&) = delete;
    HlodJobFolder& operator=(const HlodJobFolder&) = delete;

    // root(`<Intermediate>/Hlod/<레벨 id>`)에서 이번 굽기가 쓸 일을 정한다. published는 지금 자료의
    // publishId다. discard면 하던 일을 버리고 새로 시작한다. 쓸 수 없는 일의 폴더는 지운다.
    //
    // 오류: 폴더를 읽거나 지우거나 만들지 못했다(파일 오류), 할당 실패.
    Result<HlodJobStart> Open(StringView root, const Guid& published, const HlodJobChoice& choice,
                              bool discard) noexcept;

    // 이번에 확정할 번호다.
    const Guid& PublishId() const noexcept {
        return publishId_;
    }

    // 게시된 결과를 재사용하지 않을지다. 같은 선택의 --force 굽기가 확정까지 하고 멈췄으면 그
    // 결과는 방금 구운 것이므로 choice.force여도 거짓이다.
    bool IsForced() const noexcept {
        return isForced_;
    }

    // Pending일 때 하던 일의 선택이다.
    const HlodJobChoice& PendingChoice() const noexcept {
        return pending_;
    }

    // 대신 하나가 끝났다고 적는다. result의 에셋을 모두 저장한 뒤에 부른다. 오류: 파일 오류,
    // CapacityExceeded(파일이 너무 크다), 할당 실패.
    Result<void> Save(const HlodStandInResult& result) noexcept;

    // 적어 둔 결과를 모두 읽어 out에 붙인다. 읽을 수 없는 파일은 지운다. 차례는 (셀, 층)으로
    // 정해진다. 오류: 파일 오류, 할당 실패.
    Result<void> Load(Array<HlodStandInResult>& out) noexcept;

    // 이어 쓸 수 없는 결과(key가 달라졌거나 에셋이 없다)를 지운다. 없으면 아무것도 하지 않는다.
    Result<void> Remove(const Guid& sourceCell, const AssetId& layer) noexcept;

    // 확정한 뒤 일의 폴더를 지운다.
    Result<void> Finish() noexcept;

private:
    Result<HlodJobStart> Examine(StringView folder, const Guid& published,
                                 const HlodJobChoice& choice, bool discard) noexcept;
    Result<void> Start(StringView root, const Guid& published,
                       const HlodJobChoice& choice) noexcept;
    Result<String> ResultPath(const Guid& sourceCell, const AssetId& layer) const noexcept;

    Allocator& allocator_;
    platform::FileSystem& files_;
    String folder_;
    Guid publishId_;
    HlodJobChoice pending_;
    bool isForced_ = false;
};

} // namespace rocks
