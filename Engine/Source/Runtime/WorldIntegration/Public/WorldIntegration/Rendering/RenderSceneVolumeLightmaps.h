#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <RenderData/RenderIds.h>
#include <StaticLightingWorld/Found/VolumeLightmapKey.h>

namespace rocks {

namespace render {
struct SceneChangeList;
}

class LevelLightingRegistry;
class RenderSceneConnection;
class World;
struct LightmapPreviewVolume;
struct RenderVolumeLightmapHold;
struct VolumeLightmapFound;

// 렌더 장면 하나의 볼륨 라이트맵이다(Docs/Design/Renderer 30.6.11절 RS7e4). 등록부의 볼륨마다 읽기,
// 렌더러에 보내기, 켜기를 맡는다. 주 Level의 볼륨이 바탕이고 나머지는 바탕에 합치는 조각이다.
//
// 무효인 볼륨도 올려 두고 끄기만 한다. 되돌렸을 때 광원과 인스턴스가 바뀌는 packet에서 바로 켜기
// 위해서다. 조각은 바탕이 준비된 뒤 읽고, 바탕이 사라지면 빼서 새 바탕을 기다린다.
//
// 스트리밍 셀의 볼륨도 조각이다(Docs/Design/Ignis 14.17.7절). 수백 개일 수 있어 한 번에
// MaximumCellLoads개까지만 읽고 올린다. 셀이 들고 나는 것은 capture를 다시 찍게 하지 않고, 셀의
// 라이트맵과 상관없이 바탕이 켜져 있으면 켠다.
//
// 굽는 중의 볼륨(미리보기 — Docs/Design/Ignis 14.20.6절)은 등록부의 볼륨과 따로 올려 둔다. 켜진
// 동안 렌더러는 그것 하나로 그리고, 등록부의 볼륨은 뒤에서 준비되고 켜지기만 한다.
//
// RenderSceneStaticLighting이 갖는다. 켜기는 주 Level의 광원과 인스턴스 변경과 한 packet이어야
// 하므로 그쪽이 UpdateUsed를 부른다.
//
// 스레드: 게임 lane 전용이다.
//
// 사용 예(RenderSceneStaticLighting::Prepare):
//   volumes.Prepare(world, registry, connection);
//   ... volumes.IsBaseSettled(serial)이 참이면 그 자료를 쓰기 시작한다 ...
//   if (volumes.UpdateUsed([this](uint64 serial) noexcept { return IsDataUsed(serial); })) {
//       ... capture를 다시 찍는다 ...
//   }
//   ... BuildFrame 안에서 volumes.BuildChanges(arena, out), 그 뒤 volumes.Commit(accepted, 연결)
class ROCKS_WORLDINTEGRATION_API RenderSceneVolumeLightmaps {
public:
    // 함께 읽거나 올리는 셀 조각 수의 상한이다. byte가 메모리와 렌더러의 사본에 겹쳐 쌓이지 않게
    // 한다.
    static constexpr uint32 MaximumCellLoads = 8;

    explicit RenderSceneVolumeLightmaps(Allocator& allocator) noexcept;
    ~RenderSceneVolumeLightmaps() noexcept;

    RenderSceneVolumeLightmaps(const RenderSceneVolumeLightmaps&) = delete;
    RenderSceneVolumeLightmaps& operator=(const RenderSceneVolumeLightmaps&) = delete;

    // 등록부의 지금 볼륨에 맞추고 읽기와 렌더러의 답을 본다. registry가 null이면 모두 뺀다. 실패한
    // 볼륨은 Warning을 한 번 내고 쓰지 않는다.
    void Prepare(World& world, LevelLightingRegistry* registry,
                 RenderSceneConnection& connection) noexcept;

    // 등록 번호가 serial인 자료의 바탕 볼륨이 정해졌는가다(준비됐거나 쓰지 않기로 했다). 바탕
    // 볼륨이 없는 자료는 늘 참이다.
    bool IsBaseSettled(uint64 serial) const noexcept;

    // serial 자료의 볼륨이 모두 정해졌는가다(준비됐거나, 쓰지 않기로 했거나, 올 수 없다). 바탕이
    // 오지 않아 기다리는 조각, 떠나는 Level의 조각과 셀의 조각은 정해진 것으로 본다.
    bool AreVolumesSettled(uint64 serial) const noexcept;

    // 켤 볼륨을 다시 고른다. isDataUsed(uint64 serial) -> bool은 그 등록 번호의 자료를 지금
    // 쓰는가다. 볼륨은 자기 자료를 쓰는 동안만 켠다. 조각은 바탕도 켜져 있어야 하고, 셀의 조각은
    // 그것으로 충분하다. 마지막 호출 뒤 켜진 볼륨이 달라졌으면 참이다(켜진 볼륨을 뺀 것도 센다.
    // 셀의 조각은 세지 않는다).
    template <class Fn>
    bool UpdateUsed(Fn&& isDataUsed) noexcept {
        const Volume* base = FindReadyBase();
        const bool isBaseUsed = base != nullptr && base->isValid && isDataUsed(base->key.serial);
        bool isChanged = droppedUsed_;
        droppedUsed_ = false;
        for (Volume& volume : volumes_) {
            const bool isUsed = isBaseUsed && volume.isValid &&
                                volume.state == VolumeState::Ready &&
                                (volume.isCell || isDataUsed(volume.key.serial));
            isChanged = isChanged || (!volume.isCell && isUsed != volume.isUsed);
            volume.isUsed = isUsed;
        }

        return isChanged;
    }

    // --- 굽는 중의 볼륨 ---
    // 미리보기마다 따로 올린다. owner는 그 미리보기의 LightmapPreview::Serial이고, 새 미리보기의
    // 것이 더 크다. 켜진 것은 하나뿐이다.
    //
    // 올리기와 렌더러의 답을 본다. 프레임마다 한 번, 아래 함수들보다 먼저 부른다. 거부된 볼륨은
    // Warning을 내고 뺀다. 더 옛 미리보기가 쓰는 자리 때문에 들지 않은 것은 HasFreedPlace로
    // 답하고 Warning을 내지 않는다.
    void PollPreviews(RenderSceneConnection& connection) noexcept;

    // owner의 볼륨을 volume으로 바꾸기 시작한다. 준비되고 켜질 때까지 owner의 앞의 것과 함께 있고,
    // 거부되면 앞의 것이 남는다. 더 옛 미리보기의 준비되지 않은 볼륨은 뺀다. volume이 null이거나
    // 벽돌이 없으면 owner의 것을 모두 뺀다.
    void AddPreview(uint64 owner, const SharedPtr<const LightmapPreviewVolume>& volume,
                    RenderSceneConnection& connection) noexcept;

    // owner의 볼륨을 모두 뺀다.
    void RemovePreviews(uint64 owner, RenderSceneConnection& connection) noexcept;

    // owner의 보일 수 있는 볼륨이 있거나 기다릴 것이 없는가다.
    bool IsPreviewSettled(uint64 owner) const noexcept;

    // owner의 마지막 볼륨을 AddPreview로 다시 올릴 때인가다. 더 옛 미리보기가 쓰는 자리 때문에
    // 거부되었거나 더 새 미리보기에 자리를 내준 볼륨이 있고, 그 미리보기의 볼륨이 이제 없다.
    bool HasFreedPlace(uint64 owner) const noexcept;

    // owner의 준비된 볼륨 가운데 가장 새것을 켜고 나머지는 끈다. owner가 0이면 모두 끈다.
    void UsePreview(uint64 owner) noexcept;

    // 미리보기 볼륨이 켜져 있는가다.
    bool UsesPreview() const noexcept;

    // 이번 packet에 싣을 볼륨 제거, 추가, 켜기를 채운다. 오류: arena 할당 실패.
    Result<void> BuildChanges(FrameArena& arena, render::SceneChangeList& out) noexcept;
    void Commit(bool accepted, RenderSceneConnection& connection) noexcept;

    // 모두 놓는다(연결을 떼기 전 — 장면 제거가 뒤따른다).
    void Clear(RenderSceneConnection& connection) noexcept;

    // 읽거나 올리는 중인 볼륨 수다. 셀의 조각은 세지 않는다.
    uint32 PendingVolumes() const noexcept;

    // 읽거나 올리는 중이거나 그 차례를 기다리는 셀 조각 수다. 떠나는 Level의 것은 세지 않는다.
    uint32 PendingCellVolumes() const noexcept;

    // 켜져 있는 등록부의 볼륨 수다.
    uint32 UsedVolumes() const noexcept;

private:
    enum class VolumeState : uint8 {
        // 쓰지 않는다(배치가 맞지 않는다).
        Refused,
        // 조각이면 바탕의 준비를, 바탕이면 앞 바탕이 사라지기를 기다린다.
        Waiting,
        Loading,
        // 다음 packet에 추가를 싣는다.
        Loaded,
        // 렌더러가 올리는 중이다.
        Uploading,
        Ready,
        Failed
    };

    struct Volume {
        VolumeLightmapKey key;
        // 로그에 적는다(인스턴스 Level은 같은 에셋이 여럿이다).
        AssetId levelAsset;
        bool isCell = false;
        // Level이 파괴를 기다린다. 올린 볼륨은 Level이 사라질 때까지 쓴다.
        bool isLeaving = false;
        bool isValid = false;
        // 이번 훑기에서 등록부에 있었다.
        bool isSeen = false;
        bool isUsed = false;
        // 렌더러가 아는 isUsed다.
        bool usedSent = false;
        bool useInFlight = false;
        bool addInFlight = false;
        // 렌더러가 추가를 받았다.
        bool addSent = false;
        VolumeState state = VolumeState::Waiting;
        // hold가 있을 때만 있다.
        render::RenderVolumeLightmapId id;
        UniquePtr<RenderVolumeLightmapHold> hold;
    };

    // 굽는 중의 볼륨 하나다. 상태는 Loaded부터다.
    struct PreviewVolume {
        VolumeState state = VolumeState::Loaded;
        bool isUsed = false;
        bool usedSent = false;
        bool useInFlight = false;
        bool addInFlight = false;
        bool addSent = false;
        // 이 볼륨을 구운 미리보기다(LightmapPreview::Serial).
        uint64 owner = 0;
        render::RenderVolumeLightmapId id;
        UniquePtr<RenderVolumeLightmapHold> hold;
    };

    // 미리보기 하나가 함께 올려 두는 볼륨 수다. 쓰는 것과, 그 자리를 이을 것이다.
    static constexpr usize MaximumPreviewsPerOwner = 2;

    // 렌더러에서 뺄 볼륨이다.
    struct Removal {
        render::RenderVolumeLightmapId id;
        UniquePtr<RenderVolumeLightmapHold> hold;
    };

    void Synchronize(World& world, LevelLightingRegistry* registry,
                     RenderSceneConnection& connection) noexcept;
    void Record(const World& world, const VolumeLightmapFound& found) noexcept;
    void PollBases(LevelLightingRegistry* registry, RenderSceneConnection& connection) noexcept;
    void PollParts(LevelLightingRegistry* registry, RenderSceneConnection& connection) noexcept;
    // 읽기와 렌더러의 답을 본다.
    void Poll(Volume& volume, RenderSceneConnection& connection) noexcept;
    void StartLoad(Volume& volume, LevelLightingRegistry* registry,
                   RenderSceneConnection& connection) noexcept;
    void Fail(Volume& volume, ErrorCode error, const char* step,
              RenderSceneConnection& connection) noexcept;
    // 떠나는 Level의 조각이면, 아직 보내지 않은 것은 놓는다.
    void Leave(Volume& volume, RenderSceneConnection& connection) noexcept;
    // 읽거나 올리는 중인가다.
    static bool IsInFlight(const Volume& volume) noexcept;
    // volumes_의 자리를 다시 적는다. 용량은 Record가 잡아 두었다.
    void IndexVolumes() noexcept;
    // 읽은 것과 렌더러의 볼륨을 놓는다. 렌더러가 받은 볼륨은 다음 packet이 뺀다.
    void Drop(Volume& volume, RenderSceneConnection& connection) noexcept;
    const Volume* FindReadyBase() const noexcept;
    // 앞으로 놓을 볼륨이 removals_에 모두 들어가게 자리를 잡는다. more는 곧 더할 볼륨 수다.
    Result<void> ReserveRemovals(usize more) noexcept;
    // 렌더러가 받은 볼륨이면 다음 packet이 빼고, 아니면 바로 놓는다.
    void ReleaseHold(render::RenderVolumeLightmapId id, UniquePtr<RenderVolumeLightmapHold> hold,
                     bool wasSent, RenderSceneConnection& connection) noexcept;
    Result<void> UploadPreview(uint64 owner, const SharedPtr<const LightmapPreviewVolume>& volume,
                               RenderSceneConnection& connection) noexcept;
    void RemovePreview(usize index, RenderSceneConnection& connection) noexcept;
    // 렌더러가 거부한 것을 뺀다.
    void RejectPreview(usize index, RenderSceneConnection& connection) noexcept;
    // owner의 볼륨을 새로 정했다. 되찾을 것이 없다.
    void ForgetLostPlace(uint64 owner) noexcept;
    // owner의 새 볼륨이 들어올 자리를 비운다.
    void MakeRoomForPreview(uint64 owner, RenderSceneConnection& connection) noexcept;

    Allocator& allocator_;
    // 등록부에 나타난 차례다.
    Array<Volume> volumes_;
    HashMap<VolumeLightmapKey, uint32> numbers_;
    // 올린 차례다. 마지막 것이 가장 새것이다.
    Array<PreviewVolume> previews_;
    // 더 옛 미리보기의 볼륨 때문에 자리가 없어 거부된 미리보기다(없으면 0).
    uint64 crowdedOwner_ = 0;
    // 준비되지 않은 볼륨을 더 새 미리보기에 내준 미리보기다(없으면 0).
    uint64 yieldedOwner_ = 0;
    // 용량은 늘 volumes_와 previews_의 수를 더 담는다(놓기가 실패하지 않는다).
    Array<Removal> removals_;
    usize removalsInFlight_ = 0;
    uint64 revision_ = 0;
    // 파괴 대기 Level의 볼륨을 쥐고 있다(사라졌는지 프레임마다 본다).
    bool hasLeaving_ = false;
    // 마지막 UpdateUsed 뒤 켜진 볼륨을 놓았다.
    bool droppedUsed_ = false;
};

} // namespace rocks
