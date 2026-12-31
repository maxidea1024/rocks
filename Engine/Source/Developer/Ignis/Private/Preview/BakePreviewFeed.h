#pragma once

#include "BakePreviewLayout.h"
#include "BakePreviewReceiver.h"
#include "PreviewTileWriter.h"

#include <Core/CancelToken.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Text/StringView.h>
#include <Ignis/BakePublishLevelResult.h>
#include <Ignis/LightBakePreviewStatus.h>
#include <Progress/ChildControlSender.h>

namespace rocks {

struct BakeExtractResult;
struct BakeWorkerRunDesc;
class LightmapPreview;
struct LightBakeKey;
class World;

} // namespace rocks

namespace rocks::bake_preview {

// 굽는 중의 라이트맵을 worker에서 World의 등록부로 옮긴다(Docs/Design/Ignis 14.20.7절). 굽기 세션
// 하나가 하나를 갖는다. 미리보기가 실패해도 굽기는 계속한다.
//
// 스레드: 게임 스레드에서만 부른다. worker의 사건은 Connect가 이은 receiver_가 받는다.
//
// 예(굽기 세션):
//   feed.Begin(world, extracted, revision, outDirectory, cancel);
//   feed.Connect(workerDesc);              // worker를 띄우기 전에
//   ... 프레임마다: feed.Update(world);
//   ... 게시한 뒤: feed.Finish(world, publisher.Levels());   // 아니면 End
class ROCKS_IGNIS_API BakePreviewFeed {
public:
    BakePreviewFeed() noexcept;
    BakePreviewFeed(const BakePreviewFeed&) = delete;
    BakePreviewFeed& operator=(const BakePreviewFeed&) = delete;

    // world에 미리보기를 시작한다. 실패하면 Status가 Stopped이고 까닭을 로그에 남긴다. extracted는
    // worker가 끝날 때까지 산다. cancel이 취소되면 등록부가 미리보기를 놓는다.
    void Begin(World& world, const BakeExtractResult& extracted, const ContentHash& sceneRevision,
               StringView outDirectory, const CancelToken& cancel) noexcept;

    // 시작했으면 worker가 미리보기를 내고 이 객체가 받게 desc를 채운다. 이 객체가 worker보다 오래
    // 산다.
    void Connect(BakeWorkerRunDesc& desc) noexcept;

    // 받은 것을 world의 미리보기에 옮긴다. world는 null이거나 시작한 것이 아닐 수 있다. 그러면
    // 미리보기를 끝낸다.
    void Update(World* world) noexcept;

    // 게시를 마쳤다. 화면은 published의 새 판이 준비되면 바뀐다(LevelLightingRegistry::
    // FinishPreview). 게시하지 못한 Level은 건너뛴다.
    void Finish(World* world, Span<const BakePublishLevelResult> published) noexcept;

    // 미리보기를 바로 놓는다. 여러 번 불러도 되고, Finish한 뒤에는 하는 일이 없다.
    void End(World* world, ErrorCode error = ErrorCode::None) noexcept;

    void SetHidden(bool isHidden) noexcept {
        isHidden_ = isHidden;
    }

    void SetBars(bool areShown) noexcept {
        areBarsShown_ = areShown;
    }

    // 먼저 구울 물체를 worker에 알린다(중요한 것부터). 라이트맵을 굽지 않는 것은 건너뛰고,
    // MaximumPriorityAllocations까지만 보낸다.
    //
    // 실패: OutOfMemory.
    Result<void> SetPriority(Span<const LightBakeKey> objects) noexcept;

    // 굽는 물체다(LightBakeSession::PreviewObjects). 미리보기가 없으면 비어 있다.
    Span<const LightBakePreviewObject> Objects() const noexcept {
        return IsActive() ? layout_.objects.View() : Span<const LightBakePreviewObject>();
    }

    const LightBakePreviewStatus& Status() const noexcept {
        return status_;
    }

private:
    // 명령 한 줄(MaxChildControlLineBytes)에 늘 들어간다.
    static constexpr usize MaximumPriorityAllocations = 256;
    // Update 하나가 옮기는 texel 수다. 렌더 장면도 한 프레임에 이만큼 올린다
    // (render.lightmap_preview.upload_kib의 기본값). 마지막 tile은 넘을 수 있다.
    static constexpr usize MaximumTexelsPerUpdate = 256 * 1024;

    bool IsActive() const noexcept {
        return status_.state == LightBakePreviewState::Preparing ||
               status_.state == LightBakePreviewState::Ready;
    }

    Result<void> Start(World& world, const ContentHash& sceneRevision, StringView outDirectory,
                       const CancelToken& cancel) noexcept;
    // 굽는 Level을 preview에 알린다.
    Result<void> SetLevels(World& world, LightmapPreview& preview) const noexcept;
    // world에 있는 이 굽기의 미리보기다. 없으면 null이다.
    LightmapPreview* Find(World* world) const noexcept;
    // batch_를 preview에 옮긴다. MaximumTexelsPerUpdate에서 멈추면 다음에 이어 간다.
    Result<void> Apply(LightmapPreview& preview) noexcept;
    Result<void> ApplyTiles(LightmapPreview& preview) noexcept;

    const BakeExtractResult* extracted_ = nullptr;
    // worker를 기다리는 스레드가 layout_을 읽는다.
    BakePreviewLayout layout_;
    BakePreviewReceiver receiver_;
    ChildControlSender control_;
    PreviewTileWriter writer_;
    // 세션의 취소에 이어진다. 시작한 World를 볼 수 없어도 그 등록부가 이것을 보고 미리보기를
    // 놓는다.
    CancelSource cancel_;
    LightBakePreviewStatus status_;
    // LightmapPreview::Serial이다.
    uint64 serial_ = 0;
    // 단위마다 한 번이라도 받았는가와 그 수다.
    Array<bool> isReceived_;
    usize receivedCount_ = 0;
    // 옮기는 중인 것과 다음에 옮길 tile이다. 다 옮긴 뒤에 새로 가져온다. 그래서 같은 단위의 새
    // 그림이 늘 나중에 쓰인다.
    BakePreviewBatch batch_;
    usize nextTile_ = 0;
    // 초벌이 다 오기 전에 온 볼륨이다.
    SharedPtr<const LightmapPreviewVolume> volume_;
    uint32 targetSamples_ = 0;
    bool isHidden_ = false;
    bool areBarsShown_ = false;
};

} // namespace rocks::bake_preview
