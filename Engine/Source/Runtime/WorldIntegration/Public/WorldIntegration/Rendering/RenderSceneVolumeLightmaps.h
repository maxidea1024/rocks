#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/FrameArena.h>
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

    // 이번 packet에 싣을 볼륨 제거, 추가, 켜기를 채운다. 오류: arena 할당 실패.
    Result<void> BuildChanges(FrameArena& arena, render::SceneChangeList& out) noexcept;
    void Commit(bool accepted, RenderSceneConnection& connection) noexcept;

    // 모두 놓는다(연결을 떼기 전 — 장면 제거가 뒤따른다).
    void Clear(RenderSceneConnection& connection) noexcept;

    // 읽거나 올리는 중인 볼륨 수다. 셀의 조각은 세지 않는다.
    uint32 PendingVolumes() const noexcept;

    // 읽거나 올리는 중이거나 그 차례를 기다리는 셀 조각 수다. 떠나는 Level의 것은 세지 않는다.
    uint32 PendingCellVolumes() const noexcept;

    // 켜져 있는 볼륨 수다.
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

    Allocator& allocator_;
    // 등록부에 나타난 차례다.
    Array<Volume> volumes_;
    HashMap<VolumeLightmapKey, uint32> numbers_;
    // 용량은 늘 volumes_의 수를 더 담는다(Drop이 실패하지 않는다).
    Array<Removal> removals_;
    usize removalsInFlight_ = 0;
    uint64 revision_ = 0;
    // 파괴 대기 Level의 볼륨을 쥐고 있다(사라졌는지 프레임마다 본다).
    bool hasLeaving_ = false;
    // 마지막 UpdateUsed 뒤 켜진 볼륨을 놓았다.
    bool droppedUsed_ = false;
};

} // namespace rocks
