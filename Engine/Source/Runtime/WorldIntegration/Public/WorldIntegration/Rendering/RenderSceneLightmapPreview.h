#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderIds.h>
#include <StaticLighting/LightBakeKey.h>
#include <StaticLightingWorld/Preview/LightmapPreview.h>
#include <WorldIntegration/Rendering/RenderSceneInstanceLighting.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

class RenderSceneConnection;
class RenderSceneVolumeLightmaps;

// 렌더 장면이 텍스처로 옮기는 굽는 중의 조명 하나다(Docs/Design/Ignis 14.20.6절·14.20.9절,
// Renderer 30.7.15절). 등록부가 쥔 LightmapPreview의 그림을 텍스처에 올리고, 모두 준비되면 World
// 전체를 한 packet에서 바꾼다. RenderSceneStaticLighting이 둘을 갖는다. 화면의 것과, 그 자리를
// 이을 것이다.
//
// 켜는 조건은 모든 라이트맵의 초벌이 왔고, 그때까지의 그림을 모두 올렸고, atlas와 볼륨이
// 준비되었고, 숨기지 않은 것이다. 볼륨은 그림을 다 올린 뒤에 올리고, 켤 때만 기다린다. 켜진 뒤에
// 처음 온 볼륨은 준비될 때까지 게시된 볼륨을 쓴다. 숨긴 동안에도 텍스처를 쥐고 계속 올리므로 다시
// 보이면 바로 켜진다.
//
// 텍스처를 만들지 못하면 그 미리보기는 켜지 않는다(LightmapPreviewDisplay::error).
//
// 사용 예(RenderSceneStaticLighting::PreparePreview):
//   shown.Follow(registry->Preview(), connection, volumes);
//   shown.Prepare(registry->Preview(), connection, volumes, uploadBytes, canCreate);
//   shown.Show(registry->Preview(), volumes);
//   if (shown.IsShown() != wasShown) { ... 모든 인스턴스와 광원에 다시 묻는다 ... }
//   shown.UpdateBlocked(registry->Preview(), [&](const LightBakeKey& light) noexcept {
//       return IsLightBaked(light);
//   });
//
// 스레드: 게임 lane 전용이다.
class ROCKS_WORLDINTEGRATION_API RenderSceneLightmapPreview {
public:
    // RenderSceneInstanceLighting::serial에서 미리보기의 답을 가르는 bit다. 등록부의 번호에는 없다.
    static constexpr uint64 InstanceSerialBit = uint64{1} << 63;

    explicit RenderSceneLightmapPreview(Allocator& allocator) noexcept;
    ~RenderSceneLightmapPreview() noexcept;

    RenderSceneLightmapPreview(const RenderSceneLightmapPreview&) = delete;
    RenderSceneLightmapPreview& operator=(const RenderSceneLightmapPreview&) = delete;

    // 맡은 미리보기를 source로 바꾼다. 다른 것이거나 null이면 앞의 것을 모두 놓는다. 프레임마다
    // Prepare 앞에 부른다.
    void Follow(const LightmapPreview* source, RenderSceneConnection& connection,
                RenderSceneVolumeLightmaps& volumes) noexcept;

    // source의 텍스처와 볼륨을 만들고 올린다(null이면 할 일이 없다). uploadBytes는 이번 프레임에 더
    // 올려도 되는 byte이고, 올린 만큼 준다. canCreate가 거짓이면 텍스처를 만들지 않고 기다린다.
    void Prepare(LightmapPreview* source, RenderSceneConnection& connection,
                 RenderSceneVolumeLightmaps& volumes, uint64& uploadBytes, bool canCreate) noexcept;

    // 화면의 것으로 켤지 정하고 source에 적는다. Prepare 뒤에, 화면의 것에만 부른다. 텍스처를
    // 만들지 못했으면 Warning을 한 번 낸다.
    void Show(LightmapPreview* source, RenderSceneVolumeLightmaps& volumes) noexcept;

    // 텍스처와 볼륨이 모두 준비되어 바로 켤 수 있는가다.
    bool IsReady(const RenderSceneVolumeLightmaps& volumes) const noexcept;

    // 텍스처를 만들지 못했는가다.
    bool HasFailed() const noexcept {
        return error_ != ErrorCode::None;
    }

    // 다음 Prepare가 처음부터 다시 만든다.
    void Restart(RenderSceneConnection& connection, RenderSceneVolumeLightmaps& volumes) noexcept;

    // 다른 미리보기 때문에 거부되었거나 뺀 볼륨을, 그 미리보기의 볼륨이 없어졌으면 다시 올린다.
    // Show 뒤에 부른다. 켜진 것은 볼륨을 기다리지 않으므로 화면이 꺼지지 않는다.
    void RetryVolume(RenderSceneConnection& connection,
                     RenderSceneVolumeLightmaps& volumes) noexcept;

    // 놓은 텍스처 가운데 아직 회수되지 않은 것이 있는가다. 회수되기 전에 새 텍스처를 만들면
    // 상한보다 많은 메모리를 쓴다.
    bool HasLeavingTextures(const RenderSceneConnection& connection) noexcept;

    // 켜져 있으면 쓰지 않을 항목을 다시 정한다. 항목에 닿는 Static 광원 하나라도 동적으로 그리고
    // 있으면 두 번 비추므로 쓰지 않는다. isLightBaked(const LightBakeKey&) -> bool은 광원이 지금
    // 동적으로 그려지지 않는가다(없는 광원이면 참). 광원마다 한 번 묻는다. Prepare 뒤, 켜졌거나
    // 답이 바뀌었을 때 부른다.
    template <class Fn>
    void UpdateBlocked(LightmapPreview* source, Fn&& isLightBaked) noexcept {
        if (!isShown_ || source == nullptr) {
            return;
        }

        const Span<const LightmapPreviewEntry> entries = source->Desc().entries.View();
        lightAnswers_.Clear();
        blockedEntries_ = 0;
        for (usize index = 0; index < entries.Size(); ++index) {
            bool isBlocked = false;
            for (const LightBakeKey& light : entries[index].staticLights) {
                const LightAnswer* known = FindAnswer(light);
                const bool isBaked = known != nullptr ? known->isBaked : isLightBaked(light);
                if (known == nullptr) {
                    KeepAnswer(light, isBaked);
                }

                isBlocked = isBlocked || !isBaked;
            }

            blocked_[index] = isBlocked;
            blockedEntries_ += isBlocked ? 1u : 0u;
        }

        NoteDisplay(*source);
    }

    // 항목에 닿는 광원 가운데 답이 달라진 것이 있는가다(UpdateBlocked를 다시 부른다). 광원을
    // 지우거나 되살리거나 Mobility를 바꾼 것은 등록부의 번호에 나타나지 않으므로 프레임마다 묻는다.
    // isLightBaked는 UpdateBlocked의 것이다.
    template <class Fn>
    bool HasChangedLight(Fn&& isLightBaked) const noexcept {
        for (const LightAnswer& answer : lightAnswers_) {
            if (isShown_ && isLightBaked(answer.light) != answer.isBaked) {
                return true;
            }
        }

        return false;
    }

    // source의 바뀐 메시 목록(LightmapPreview::SetChangedMeshes)이 지난번에 부른 뒤로 달라졌는가다.
    bool TakeChangedMeshes(const LightmapPreview* source) noexcept {
        const uint32 revision = source != nullptr ? source->ChangedMeshesRevision() : 0;
        const bool isChanged = revision != changedMeshesRevision_;
        changedMeshesRevision_ = revision;
        return isChanged;
    }

    // 모두 놓는다(연결을 떼기 전). source는 지금 미리보기다(없으면 null).
    void Clear(LightmapPreview* source, RenderSceneConnection& connection) noexcept;

    bool IsShown() const noexcept {
        return isShown_;
    }

    // 지난번에 부른 뒤로 켜져 있는 그림의 일부를 새로 올렸는가다. 부르면 지운다.
    bool TakeNewTexels() noexcept {
        const bool hasNewTexels = hasNewTexels_;
        hasNewTexels_ = false;
        return hasNewTexels;
    }

    // source의 텍스처를 갖는가다.
    bool Holds(const LightmapPreview* source) const noexcept {
        return source != nullptr && source->Serial() == serial_;
    }

    // 지금 미리보기의 LightmapPreview::Serial이다(없으면 0).
    uint64 Serial() const noexcept {
        return serial_;
    }

    // source의 그림을 보이고 있는가다.
    bool IsShowing(const LightmapPreview* source) const noexcept {
        return isShown_ && Holds(source);
    }

    // 켜져 있고 level을 굽는 중인가다. 그 Level의 게시된 라이트맵은 화면에 없다.
    bool HidesLevel(ObjectHandle level) const noexcept {
        return isShown_ && levels_.Contains(level);
    }

    // (key, lod)의 답을 out에 쓴다. mesh와 texCoordIndex는 컴포넌트가 지금 쓰는 메시와 라이트맵 UV
    // 채널이다. 항목이 없으면 거짓이고, 쓰지 않을 항목(동적으로 그리는 광원이 닿거나, 구운 메시나
    // 그 UV가 아니다)이면 참이고 out은 빈 값이다. IsShowing이 참일 때만 부른다.
    bool Find(const LightmapPreview& source, const LightBakeKey& key, uint32 lod,
              const AssetId& mesh, uint32 texCoordIndex,
              RenderSceneInstanceLighting& out) const noexcept;

private:
    struct Atlas {
        render::RenderHandle coefficients;
        // 하늘 가림을 굽지 않으면 null이다.
        render::RenderHandle skyOcclusion;
        // 텍스처가 모두 준비된 뒤에 받는다. 그때부터 텍스처는 연결의 것이다.
        render::RenderLightmapAtlasId id;
    };

    struct LightAnswer {
        LightBakeKey light;
        bool isBaked = false;
    };

    Result<void> CreateNextAtlas(const LightmapPreview& source,
                                 RenderSceneConnection& connection) noexcept;
    // 준비된 텍스처로 atlas를 만든다. 모두 만들었으면 참이다.
    Result<bool> FinishAtlases(const LightmapPreview& source,
                               RenderSceneConnection& connection) noexcept;
    // 바뀐 자리를 uploadBytes만큼 올린다. 올리지 못한 자리는 다음 프레임에 다시 올린다.
    void Upload(LightmapPreview& source, RenderSceneConnection& connection,
                uint64& uploadBytes) noexcept;
    Result<void> UploadRegion(const LightmapPreview& source, const LightmapPreviewRegion& region,
                              RenderSceneConnection& connection) noexcept;
    // 텍스처를 준비한다. 켤 수 있으면 참이다. 오류면 이 미리보기를 켤 수 없다.
    Result<bool> PrepareImages(LightmapPreview& source, RenderSceneConnection& connection,
                               uint64& uploadBytes, bool canCreate) noexcept;
    // LightmapPreview::Levels를 옮겨 적는다.
    Result<void> CopyLevels(const LightmapPreview& source) noexcept;
    void ReleaseAtlases(RenderSceneConnection& connection) noexcept;
    void NoteDisplay(LightmapPreview& source) const noexcept;
    const LightAnswer* FindAnswer(const LightBakeKey& light) const noexcept;
    // 적지 못하면 다음에 다시 묻는다.
    void KeepAnswer(const LightBakeKey& light, bool isBaked) noexcept;

    // LightmapPreviewDesc::atlases 순이다.
    Array<Atlas> atlases_;
    // 놓은 atlas의 텍스처다(회수되지 않은 것이 남아 있을 수 있다).
    Array<Atlas> leaving_;
    // LightmapPreview::Levels다.
    Array<ObjectHandle> levels_;
    // LightmapPreviewDesc::entries 순이다.
    Array<bool> blocked_;
    // UpdateBlocked가 받은 답이다(light 오름차순).
    Array<LightAnswer> lightAnswers_;
    Array<uint8> scratch_;
    // 마지막으로 올리기 시작한 볼륨이다. 거부된 것을 프레임마다 다시 올리지 않게 쥔다.
    SharedPtr<const LightmapPreviewVolume> volume_;
    // 지금 미리보기의 LightmapPreview::Serial이다(없으면 0).
    uint64 serial_ = 0;
    // 초벌이 다 온 것을 본 때(또는 그 뒤 올리지 못한 때)의 LightmapPreview::PassedBlocks다.
    uint64 uploadStart_ = 0;
    uint32 blockedEntries_ = 0;
    uint32 changedMeshesRevision_ = 0;
    ErrorCode error_ = ErrorCode::None;
    bool isInitialSeen_ = false;
    // 초벌이 모두 텍스처에 있다.
    bool isUploaded_ = false;
    // 초벌이 모두 텍스처에 있고 atlas를 모두 만들었다.
    bool areImagesReady_ = false;
    bool isFailureReported_ = false;
    bool hasNewTexels_ = false;
    bool isShown_ = false;
};

} // namespace rocks

#endif
