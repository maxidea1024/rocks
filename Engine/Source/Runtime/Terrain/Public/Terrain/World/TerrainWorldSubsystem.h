#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#if ROCKS_WITH_EDITOR_DATA
#include <Terrain/World/TerrainMergeBatch.h>
#include <Terrain/World/TerrainMergeKind.h>
#endif
#include <World/World.h>

namespace rocks {

class Terrain;
class TerrainComponent;
class TerrainProxy;
class TerrainRegion;

// 지형 World subsystem이다(Docs/Design/Terrain 2.7절 TN2c1 — UE ULandscapeSubsystem과
// ULandscapeInfoMap). GUID → TerrainInfo를 갖고 LOD 그룹 구성원(TND16)을 찾는다. Terrain 모듈
// 객체가 Startup에서 World subsystem catalog에 올리므로 모듈이 시작된 World(Game·Editor·Tryout)에
// 생긴다. 지형 Actor와 component가 등록·해제될 때 색인이 바뀐다(EngineRuntime 17.8절 Component 등록
// hook 짝 — 편집 World도).
//
// 사용 예:
//   if (auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>()) {
//       const TerrainInfo* info = subsystem->FindInfo(terrainGuid); // 없으면 nullptr
//   }
//
// 수명: World가 소유한다. 돌려준 TerrainInfo 포인터는 그 GUID의 마지막 proxy가 해제되거나 World가
// 끝날 때까지 유효하다(TerrainInfo 수명). 스레드: World의 게임 스레드 전용이다.
class ROCKS_TERRAIN_API TerrainWorldSubsystem final : public WorldSubsystem {
public:
    TerrainWorldSubsystem() noexcept;
    ~TerrainWorldSubsystem() override;

    // catalog·WorldDesc에 넣는 형 설명이다(이름 "Terrain", 생성 판정은 World 기본).
    static WorldSubsystemType Type() noexcept;

    Result<void> Initialize(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;

    // GUID의 색인이다. 없으면 nullptr이다.
    const TerrainInfo* FindInfo(const Guid& guid) const noexcept;

    // 색인 수와 GUID 순 index의 색인이다. index는 InfoCount()보다 작아야 한다(계약).
    usize InfoCount() const noexcept {
        return infos_.Size();
    }

    const TerrainInfo& InfoAt(usize index) const noexcept {
        return *infos_[index];
    }

    // LOD 그룹 키가 key인 지형의 GUID를 GUID 순으로 out에 담는다(먼저 비운다). key 0(그룹 없음)은
    // 언제나 빈 목록이다. 할당 실패는 OutOfMemory(out은 빈다).
    Result<void> LodGroupMembers(uint32 key, Array<Guid>& out) const noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 병합 예약 표다(2.7절 TN2c2a·5.4절 — 예약하는 쪽과 처리는 에디터 TN2d). 예약은 종류를 OR로
    // 더하고, 꺼내기가 비운다. component가 칸 표에서 빠지면 그 예약도 지운다.
    //
    // 사용 예(도구 적용 뒤):
    //   if (auto requested = subsystem->RequestMerge(guid, component, TerrainMergeKind::Heightmap);
    //       !requested) { Log::Error(...); }
    //   TerrainMergeBatch batch;
    //   if (subsystem->TakeMergeRequests(guid, batch)) { /* batch.full·batch.components 병합 */ }
    //
    // 오류: 지형이 색인에 없거나 component가 그 지형 칸 표에 없으면 NotFound(World API 밖 파괴로
    // 사라진 component도 — 그때 사라진 항목을 Warning과 함께 정리한다), kind가 None이거나 모르는
    // 표지면 InvalidArgument, 할당 실패는 OutOfMemory(예약은 그대로).
    Result<void> RequestMerge(const Guid& terrainGuid, ObjectHandle component,
                              TerrainMergeKind kind) noexcept;
    Result<void> RequestFullMerge(const Guid& terrainGuid, TerrainMergeKind kind) noexcept;

    // 지형의 예약을 out에 담고(먼저 비운다) 표를 비운다. component는 칸 키 행 우선(y 다음 x)
    // 순서다. 지형이 없으면 NotFound, 할당 실패면 OutOfMemory이고 표는 그대로다.
    Result<void> TakeMergeRequests(const Guid& terrainGuid, TerrainMergeBatch& out) noexcept;

    // 지형에 남은 예약이 있는지다(없는 지형은 거짓). 할당하지 않는다. 스레드: World의 게임
    // 스레드 전용이다(이 subsystem의 모든 함수와 같다).
    bool HasMergeRequests(const Guid& terrainGuid) const noexcept;
#endif

private:
    friend class TerrainProxy;
    friend class TerrainComponent;

    // proxy를 등록한다(TerrainProxy::OnFrameworkComponentsRegistered — proxy를 빌린 채). GUID
    // null은 등록하지 않는다. 크기가 다르면 Error 로그와 함께 등록하지 않는다. 에디터 데이터
    // 빌드에서는 주인과 region이 둘 다 등록되는 순간 region을 맞춘다(2.7절).
    void RegisterProxy(TerrainProxy& proxy) noexcept;
    void UnregisterProxy(TerrainProxy& proxy) noexcept;

    // component를 넣고 뺀다(TerrainComponent의 OnRegister 끝·OnUnregister 처음). proxy가 등록돼
    // 있지 않으면 아무것도 하지 않는다.
    void RegisterComponent(TerrainComponent& component) noexcept;
    void UnregisterComponent(TerrainComponent& component) noexcept;

    // 주인의 LOD 그룹 키와(에디터 데이터 빌드) 칠 layer 사용 표가 바뀌었을 수 있다(TerrainProxy의
    // 편집·undo 뒤). proxy가 그 색인의 주인일 때만 고친다.
    void RefreshOwnerSettings(TerrainProxy& proxy) noexcept;

    // 등록된 proxy의 색인 GUID와 칸 표에 넣은 그 proxy component 수다(component 등록이 주인을
    // 빌리지 않고 색인을 찾고, proxy 해제가 남은 칸을 알아챈다).
    struct ProxyEntry {
        Guid guid{};
        uint32 components = 0;
    };

    TerrainInfo* FindMutableInfo(const Guid& guid) noexcept;
    Result<TerrainInfo*> FindOrCreateInfo(const Guid& guid) noexcept;
    void RemoveInfo(const TerrainInfo& info) noexcept;
    // proxy와 그 칸을 info에서 뺀다(해제와 PurgeGone이 같이 쓴다 — info가 비어도 지우지 않는다).
    void DropProxy(TerrainInfo& info, ObjectHandle proxy) noexcept;
    // World API 밖에서 파괴돼 해제 hook 없이 사라진 proxy·component를 info에서 뺀다(Warning — 주인
    // 자리·칸이 막혔을 때 부른다). 하나라도 뺐으면 참이다.
    bool PurgeGone(TerrainInfo& info) noexcept;
    void AddComponent(TerrainInfo& info, ObjectHandle proxy, ObjectHandle component,
                      IntVec2 sectionBase) noexcept;
    void RemoveComponent(TerrainInfo& info, ObjectHandle component) noexcept;
#if ROCKS_WITH_EDITOR_DATA
    // 주인과 region 하나를 맞춘다(에디터 World만 — 2.7절). 둘 중 등록 hook 안에서 빌린 쪽은
    // 참조로, 나머지는 handle로 빌린다. 값이 바뀌면 region을 info의 재저장 목록에 넣는다.
    void SyncRegion(TerrainInfo& info, Terrain* borrowedOwner, ObjectHandle owner,
                    TerrainRegion* borrowedRegion, ObjectHandle region) noexcept;
    // 칠 layer 사용 표를 주인 targetLayers로 다시 만든다(owner가 null이면 비운다).
    void RebuildLayers(TerrainInfo& info, const TerrainProxy* owner) noexcept;
#endif

    World* world_ = nullptr;
    // GUID 순이다(GuidLess — 순회가 결정적).
    Array<UniquePtr<TerrainInfo>> infos_{TerrainAllocator()};
    HashMap<ObjectHandle, ProxyEntry> proxies_{TerrainAllocator()};
};

} // namespace rocks
