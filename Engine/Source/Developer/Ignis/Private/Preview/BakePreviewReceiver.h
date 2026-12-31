#pragma once

#include "BakePreviewBatch.h"

#include <Core/CancelToken.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <IgnisCore/Preview/BakePreviewEvent.h>
#include <Platform/Sync.h>

namespace rocks {

struct BakeScene;

} // namespace rocks

namespace rocks::bake_preview {

struct BakePreviewLayout;

// worker의 미리보기 사건을 받아 파일을 읽고 게임 스레드가 가져갈 때까지 모은다(Docs/Design/Ignis
// 14.20.7절). 깨진 파일은 Warning 한 번 뒤 버린다. 굽기는 멈추지 않는다.
//
// 스레드: HandleEvent는 worker를 기다리는 스레드가, Open·Take·Close는 게임 스레드가 부른다. 파일은
// 잠금 밖에서 읽는다.
class BakePreviewReceiver {
public:
    BakePreviewReceiver() noexcept;
    BakePreviewReceiver(const BakePreviewReceiver&) = delete;
    BakePreviewReceiver& operator=(const BakePreviewReceiver&) = delete;

    // worker를 띄우기 전에 한 번 부른다. scene과 layout은 worker가 끝날 때까지 산다. cancel이
    // 취소된 뒤에 온 사건의 파일은 읽지 않고 지운다.
    //
    // 실패: OutOfMemory.
    Result<void> Open(const BakeScene& scene, const ContentHash& sceneRevision,
                      const BakePreviewLayout& layout, StringView outDirectory,
                      const CancelToken& cancel) noexcept;

    // ProgressExtensionHandler다. context는 BakePreviewReceiver다.
    static void HandleEvent(void* context, StringView name, StringView data) noexcept;

    // 모은 것을 out으로 옮긴다(out의 원래 내용은 버린다).
    void Take(BakePreviewBatch& out) noexcept;

    // 모은 것을 버린다. 뒤에 온 사건의 파일은 읽지 않고 지운다.
    void Close() noexcept;

private:
    void Handle(const ignis::BakePreviewEvent& event) noexcept;
    Result<void> ReceiveTiles(StringView path) noexcept;
    Result<void> ReceiveVolume(StringView path) noexcept;
    // tile을 모은 것에 넣는다. 같은 단위의 것이 있으면 바꾼다. 잠금을 쥐고 부른다.
    Result<void> Keep(uint32 unit, ignis::BakePreviewTile&& tile) noexcept;
    void Stop(ErrorCode error) noexcept;
    bool IsClosed() noexcept;

    const BakeScene* scene_ = nullptr;
    const BakePreviewLayout* layout_ = nullptr;
    ContentHash sceneRevision_;
    String directory_;
    CancelToken cancel_;
    // 받는 스레드만 쓴다.
    bool hasWarned_ = false;

    // 아래를 지킨다.
    platform::Mutex mutex_;
    BakePreviewBatch batch_;
    // 단위마다 batch_.tiles의 자리다. 없으면 BakeNoIndex다.
    Array<uint32> slots_;
    bool isClosed_ = false;
};

} // namespace rocks::bake_preview
