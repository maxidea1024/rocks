#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <RenderData/RenderIds.h>
#include <WorldIntegration/Rendering/RenderLightmapAtlasKey.h>
#include <WorldIntegration/Rendering/RenderSceneInstanceLighting.h>
#include <WorldIntegration/Rendering/RenderSceneLightLighting.h>
#include <WorldIntegration/Rendering/RenderSceneLightmapPreview.h>
#include <WorldIntegration/Rendering/RenderSceneVolumeLightmaps.h>

namespace rocks {

namespace render {
struct SceneChangeList;
}

class LevelLightingRegistry;
class RenderSceneConnection;
class World;
struct LightBakeInstanceQuery;
struct LightBakeKey;
struct LightingAtlasTextures;

// RenderSceneStaticLighting::Prepare가 알리는 바뀜이다.
struct RenderSceneLightingChange {
    // 인스턴스나 광원이 받을 답이 달라졌을 수 있다(다시 묻는다).
    bool answers = false;
    // 구운 결과나 볼륨 라이트맵을 쓰기 시작했거나 놓았다(반사 capture를 다시 찍는다). 스트리밍 셀의
    // 몫은 들고 날 때마다 다시 찍을 수 없어 세지 않는다.
    bool usedLevels = false;
    // 스트리밍 셀의 몫을 쓰기 시작했다(그 셀의 인스턴스만 다시 묻는다 — IsReadyCell).
    bool cells = false;
    // HasUsedLevels나 UsesLowQualityLightmaps의 답이 달라졌다(sky light 값을 다시 보낸다).
    bool sky = false;
};

// 렌더 장면 하나가 쓰는 구운 조명이다(Docs/Design/Renderer 30.6.11절 RS7e1). World의
// LevelLightingRegistry가 올린 자료마다 라이트맵 atlas를 장면 연결의 사용자로 잡고, 그 자료의
// atlas가 모두 준비된 뒤에 한꺼번에 쓰게 한다. 그 전까지 그 Level의 인스턴스와 광원은 굽지 않은
// 것으로 답한다. 유효한 Static 광원만 먼저 빠지면 불러오는 동안 장면이 검기 때문이다.
//
// 스트리밍 셀의 몫은 주 Level의 자료까지 준비되어야 쓴다. 광원 항목은 주 Level에만 있어, 셀만 먼저
// 쓰면 Static 광원이 라이트맵과 동적 조명으로 두 번 비춘다. 파괴 대기인 Level의 atlas는 그 Level이
// 사라질 때까지 쥔다. 인스턴스가 그때까지 atlas를 가리키기 때문이다.
//
// 주 Level의 자료는 볼륨 라이트맵의 바탕이 정해진 뒤에 쓴다(RS7e4). 볼륨이 켜지는 packet과 Static
// 광원이 빠지는 packet이 같아야 이동 물체의 간접광이 비거나 겹치지 않는다.
//
// 굽는 중의 미리보기(LevelLightingRegistry::BeginPreview — Docs/Design/Ignis 14.20.6절)가 켜지면
// World 전체가 한 packet에서 그것으로 바뀐다. 굽는 장면의 Static 광원은 라이트맵에만 있는 것으로
// 답하고, Stationary 광원은 모두 동적 그림자로 답한다(미리보기에는 구운 그림자가 없다). 게시된
// 자료는 그동안 뒤에서 준비된다. 고품질 라이트맵을 읽지 않는 연결은 미리보기를 보이지 않는다.
//
// RenderSceneSubsystem이 하나씩 갖는다. 등록부가 없는 World는 늘 굽지 않은 것으로 답한다.
//
// 사용 예(서브시스템 Prepare — BuildFrame 창 밖, 프레임마다):
//   const RenderSceneLightingChange change = lighting.Prepare(world, connection);
//   if (change.answers) {
//       // 인스턴스마다 FindInstance를 다시 묻고, IsSame이 아니면 다시 만든다.
//   }
//
// 스레드: 게임 lane 전용이다.
class ROCKS_WORLDINTEGRATION_API RenderSceneStaticLighting {
public:
    explicit RenderSceneStaticLighting(Allocator& allocator) noexcept;

    RenderSceneStaticLighting(const RenderSceneStaticLighting&) = delete;
    RenderSceneStaticLighting& operator=(const RenderSceneStaticLighting&) = delete;

    // 등록부의 지금 자료에 맞게 atlas를 잡고 놓고, 기다리던 자료의 준비를 본다. atlas 텍스처 하나가
    // 실패하면 Warning을 한 번 내고 그 자료는 굽지 않은 것으로 남는다.
    RenderSceneLightingChange Prepare(World& world, RenderSceneConnection& connection) noexcept;

    // 이번 packet에 실을 볼륨 라이트맵 변경이다. 오류: arena 할당 실패.
    Result<void> BuildChanges(FrameArena& arena, render::SceneChangeList& out) noexcept {
        return volumes_.BuildChanges(arena, out);
    }

    // 마지막 BuildChanges의 packet이 받아들여졌는지다.
    void Commit(bool accepted, RenderSceneConnection& connection) noexcept {
        volumes_.Commit(accepted, connection);
    }

    // 모두 놓는다(연결을 떼기 전). world는 Prepare에 준 것이고, 이미 없으면 null이다. 끝난 굽기의
    // 미리보기를 보이던 중이면 그것도 끝낸다.
    void Clear(World* world, RenderSceneConnection& connection) noexcept;

    // 마지막 Prepare가 몫을 쓰기 시작한 스트리밍 셀인가다.
    bool IsReadyCell(ObjectHandle level) const noexcept;

    // component의 구운 조명이다. 유효한 결과가 없거나 준비 전이면 빈 값이다. 라이트맵 없이 빛을
    // 가리기만 한 물체는 isBaked만 참이고 atlas가 null이다. lod는 읽을 라이트맵의 LOD
    // 번호(MeshRenderInfo::lightmapLod)이고, texCoordIndex는 메시의 라이트맵 UV 채널이다. mesh는
    // component가 지금 그리는 메시다.
    RenderSceneInstanceLighting FindInstance(World& world, ObjectHandle component, uint32 lod,
                                             uint32 texCoordIndex,
                                             const AssetId& mesh) const noexcept;

    // 인스턴스 여럿을 대신하는 항목의 구운 조명이다(Ignis 14.8.12절). 라이트맵은 없고 isBaked와
    // serial만 쓴다. 굽는 중의 미리보기에서는 찾지 않는다.
    RenderSceneInstanceLighting FindInstances(World& world,
                                              const LightBakeInstanceQuery& query) const noexcept;

    // 광원 component의 구운 결과다. 유효한 항목이 없거나 준비 전이면 isValid가 거짓이다.
    RenderSceneLightLighting FindLight(World& world, ObjectHandle component) const noexcept;

    // 쓰는 구운 결과가 있는가다. sky light는 결과에 자기 항목이 없어 이것으로 판정한다(UE도 sky
    // light의 유효성을 따로 보지 않는다).
    bool HasUsedLevels() const noexcept;

    // 쓰는 구운 결과 가운데 저품질 라이트맵으로 읽는 것이 있는가다. 저품질 라이트맵은 Stationary
    // sky light도 담는다.
    bool UsesLowQualityLightmaps() const noexcept;

    // lighting이 굽는 중의 미리보기에서 나왔는가다. 그 atlas는 미리보기를 끄면 바로 사라지므로,
    // 파괴 대기 Level의 물체도 다시 물어야 한다.
    static bool IsPreviewed(const RenderSceneInstanceLighting& lighting) noexcept;

    // 지난번에 부른 뒤로 화면에 있는 미리보기의 텍스처를 고쳤는가다. 부르면 지운다.
    bool TakePreviewUploaded() noexcept {
#if ROCKS_WITH_EDITOR_DATA
        return ShownPreview().TakeNewTexels();
#else
        return false;
#endif
    }

    // 준비를 기다리는 atlas 수다.
    uint32 PendingAtlases() const noexcept;

    // 켜져 있는 볼륨 라이트맵 수다.
    uint32 UsedVolumes() const noexcept {
        return volumes_.UsedVolumes();
    }

    // 기다리는 것 전부다: 등록부가 아직 올리지 못한 자료, 준비 중인 atlas와 볼륨(반사·sky light
    // capture가 기다리게 한다 — SceneChangeList::pendingLoads). 마지막 Prepare가 본 값이다. 셀의
    // 볼륨은 capture가 기다리지 않으므로 따로 센다.
    uint32 PendingLoads() const noexcept;

    // 올라오기를 기다리는 셀의 볼륨 라이트맵 수다.
    uint32 PendingCellVolumes() const noexcept {
        return volumes_.PendingCellVolumes();
    }

private:
    enum class DataState : uint8 {
        Waiting,
        Ready,
        // atlas를 잡지 못했거나(atlases가 비어 있다) 텍스처가 실패했다. 텍스처의 실패는 atlas를 쥔
        // 채 계속 보고, 텍스처가 회복하면 Ready가 된다.
        Failed
    };

    struct Atlas {
        RenderLightmapAtlasKey key;
        render::RenderLightmapAtlasId id;
    };

    // 등록부가 올린 자료 하나다.
    struct Data {
        explicit Data(Allocator& allocator) noexcept : atlases(allocator) {
        }

        ObjectHandle level;
        uint64 serial = 0;
        DataState state = DataState::Waiting;
        // 스트리밍 셀의 몫이다.
        bool isCell = false;
        // 다시 구운 파일의 새 판을 기다리는 지난 자료다(LevelLightingRegistry::IsOutdated).
        // 등록부가 인스턴스와 광원에 빈 답을 주므로 sky light와 볼륨도 쓰지 않는다.
        bool isOutdated = false;
        // 자료의 atlas가 모두 같은 품질이다.
        bool highQuality = true;
        // LevelLightingData::atlases 순이다. 놓았거나 잡지 못했으면 비어 있다.
        Array<Atlas> atlases;
        // 이번 훑기에서 등록부에 있었다.
        bool isSeen = false;
    };

    // 등록부에서 사라진 자료를 놓고 새 자료를 잡는다. 쓰던 자료(셀의 몫 제외)를 놓았거나, 지난
    // 자료가 되어 쓰지 않게 됐거나 다시 쓰게 됐으면 참이다.
    bool Synchronize(const World& world, const LevelLightingRegistry* registry,
                     RenderSceneConnection& connection) noexcept;
    void Acquire(ObjectHandle level, uint64 serial, Span<const LightingAtlasTextures> atlases,
                 bool isCell, bool isOutdated, RenderSceneConnection& connection) noexcept;
    // 기다리는 자료의 상태를 다시 보고, 쓰기 시작한 자료를 change에 적는다.
    void Poll(const RenderSceneConnection& connection, RenderSceneLightingChange& change) noexcept;
    static void Release(Data& data, RenderSceneConnection& connection) noexcept;
    // 지금 쓰는 자료인가다. 준비되었고, 지난 자료가 아니고, 셀의 몫이면 주 Level의 자료도
    // 준비되었다.
    bool IsUsed(const Data& data) const noexcept;
    // 굽는 중인 Level의 자료라 화면에는 미리보기가 대신 있는가다.
    bool IsHiddenByPreview(const Data& data) const noexcept;
    const Data* FindUsed(uint64 serial) const noexcept;
#if ROCKS_WITH_EDITOR_DATA
    // 미리보기를 켜고 끄고 change에 적는다. 게시한 판이 모두 정해진 미리보기는 끝낸다. 켜지거나
    // 꺼졌으면 참이다.
    // 화면을 굽는 중이던 앞의 미리보기에서 다음 것으로 바꾸는 것도 여기서 한다.
    bool PreparePreview(World& world, LevelLightingRegistry* registry,
                        RenderSceneConnection& connection,
                        RenderSceneLightingChange& change) noexcept;
    // 준비하던 것이 켤 수 있게 되었거나, 만들지 못해 화면의 것이 자리를 비워야 하면 화면의 것으로
    // 바꾸고 참을 돌려준다.
    bool SwitchPreview(LevelLightingRegistry& registry, RenderSceneConnection& connection) noexcept;

    RenderSceneLightmapPreview& ShownPreview() noexcept {
        return previews_[shownPreview_];
    }

    const RenderSceneLightmapPreview& ShownPreview() const noexcept {
        return previews_[shownPreview_];
    }

    RenderSceneLightmapPreview& NextPreview() noexcept {
        return previews_[1 - shownPreview_];
    }

    // 미리보기를 끝내며 게시한 판의 텍스처와 볼륨이 모두 정해졌는가다.
    bool IsPublishSettled(const LevelLightingRegistry& registry) const noexcept;
    // source의 항목에 닿는 광원 light가 지금 동적으로 그려지지 않는가다(FindLight와 같은 규칙).
    bool IsLightBaked(World& world, LevelLightingRegistry& registry, const LightmapPreview& source,
                      const LightBakeKey& light) const noexcept;
#endif
    // data_의 자리를 다시 적는다. 용량은 Acquire가 잡아 두었다.
    void IndexData() noexcept;

    Allocator& allocator_;
    Array<Data> data_;
    // 등록 번호로 data_의 자리를 찾는다.
    HashMap<uint64, uint32> dataNumbers_;
    RenderSceneVolumeLightmaps volumes_;
#if ROCKS_WITH_EDITOR_DATA
    // 화면의 것(또는 처음으로 켤 것)과, 그 자리를 이을 것이다.
    RenderSceneLightmapPreview previews_[2];
    uint32 shownPreview_ = 0;
#endif
    // 마지막 Prepare가 쓰기 시작한 셀이다.
    Array<ObjectHandle> readyCells_;
    uint64 revision_ = 0;
    uint64 cellRevision_ = 0;
    // 파괴 대기 Level의 자료를 쥐고 있다(사라졌는지 프레임마다 본다).
    bool hasLeaving_ = false;
    // 주 Level의 자료가 올라왔지만 쓸 수 없다(준비 전이거나 실패).
    bool isMainUnready_ = false;
    // 등록부가 기다리는 자료 수다(LevelLightingRegistryStats의 pending과 outdated).
    uint32 pendingData_ = 0;
};

} // namespace rocks
