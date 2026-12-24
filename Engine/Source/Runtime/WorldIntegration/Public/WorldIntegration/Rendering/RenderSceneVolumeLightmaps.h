#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <RenderData/RenderIds.h>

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
    // 쓰는가다. 볼륨은 자기 자료를 쓰는 동안만 켠다. 조각은 바탕도 켜져 있어야 한다. 마지막 호출 뒤
    // 켜진 볼륨이 달라졌으면 참이다(켜진 볼륨을 뺀 것도 센다).
    template <class Fn>
    bool UpdateUsed(Fn&& isDataUsed) noexcept {
        const Volume* base = FindReadyBase();
        const bool isBaseUsed = base != nullptr && base->isValid && isDataUsed(base->serial);
        bool isChanged = droppedUsed_;
        droppedUsed_ = false;
        for (Volume& volume : volumes_) {
            const bool isUsed = isBaseUsed && volume.isValid &&
                                volume.state == VolumeState::Ready && isDataUsed(volume.serial);
            isChanged = isChanged || isUsed != volume.isUsed;
            volume.isUsed = isUsed;
        }

        return isChanged;
    }

    // 이번 packet에 싣을 볼륨 제거, 추가, 켜기를 채운다. 오류: arena 할당 실패.
    Result<void> BuildChanges(FrameArena& arena, render::SceneChangeList& out) noexcept;
    void Commit(bool accepted, RenderSceneConnection& connection) noexcept;

    // 모두 놓는다(연결을 떼기 전 — 장면 제거가 뒤따른다).
    void Clear(RenderSceneConnection& connection) noexcept;

    // 읽거나 올리는 중인 볼륨 수다.
    uint32 PendingVolumes() const noexcept;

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
        ObjectHandle level;
        // 로그에 적는다(인스턴스 Level은 같은 에셋이 여럿이다).
        AssetId levelAsset;
        uint64 serial = 0;
        bool isBase = false;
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
    // 읽은 것과 렌더러의 볼륨을 놓는다. 렌더러가 받은 볼륨은 다음 packet이 뺀다.
    void Drop(Volume& volume, RenderSceneConnection& connection) noexcept;
    const Volume* FindReadyBase() const noexcept;

    Allocator& allocator_;
    Array<Volume> volumes_;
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
