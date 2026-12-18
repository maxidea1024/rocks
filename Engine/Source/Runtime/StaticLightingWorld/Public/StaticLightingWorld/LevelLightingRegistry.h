#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/TypeKey.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <StaticLighting/LightBakeKey.h>
#include <StaticLighting/Lightmap/LightmapInstanceEntry.h>
#include <StaticLighting/Lights/LightBakeLightEntry.h>
#include <StaticLighting/Volume/VolumeLightmapEntry.h>
#include <StaticLightingWorld/Found/LightBakeLightFound.h>
#include <StaticLightingWorld/Found/LightingAtlasTextures.h>
#include <StaticLightingWorld/Found/LightmapInstanceFound.h>
#include <StaticLightingWorld/Found/VolumeLightmapFound.h>
#include <StaticLightingWorld/LevelLightingChange.h>
#include <StaticLightingWorld/LevelLightingRegistryStats.h>
#include <World/World.h>

// World별 정적 조명 자료 등록부다(Docs/Design/Ignis 11.2·14.6.8절 — UE ULevel::MapBuildData와
// UMapBuildDataRegistry 조회 자리). 편입된 Level의 LevelLightingData를 올려(lease·테이블 사본·atlas
// 텍스처 id) 렌더러가 굽기 키로 찾게 하고, 대상 Level마다 바뀜을 알린다.
//
// - 올리기: 레벨 listener Adopted(또는 Initialize 훑기)에서 Level 인스턴스가 아니고 조명 자료 id가
//   있는 Level의 자료를 상주면 바로, 아니면 요청해 준비 callback(다음 Pump)에서 올린다. 형이
//   다르거나 로드·Validate가 실패하면 Warning 뒤 올리지 않는다(그 Level은 미구움으로 그린다).
// - 내리기: Removing에서 Unregistering을 알린 뒤 사본·lease·요청을 놓는다. Deinitialize는 알리지
//   않고 모두 놓는다.
// - Level 인스턴스: 라이트맵·광원 항목은 주 Level 자료에 있고(키가 인스턴스마다 다르다) 볼륨은
//   인스턴스 Guid로 찾는다(결정 IGD27). 자료를 올리고 내릴 때 편입된 인스턴스 Level 전부에 알린다.
// - 찾기는 올린 순서대로다. 결과는 그 결과를 가진 자료의 Unregistering까지 유효하다.
//
// 호스트가 World Subsystem 목록에 넣는다(모듈은 World subsystem catalog에 올린다):
//   config.worldSubsystems.TryPushBack(LevelLightingRegistry::Type());
// 엔진 목록에 EngineAssetsSubsystem이 있으면 그 AssetManager에 묶인다. 없으면 BindManager로
// 묶는다(도구·시험).
//
// 사용 예(렌더러 — RS7e):
//   auto* registry = world.GetSubsystem<LevelLightingRegistry>();
//   (void)registry->AddChangeListener(&OnLighting, &scene);
//   LightmapInstanceFound found = registry->FindValidInstance(component, 0);
//
// 스레드: AssetManager 소유 스레드(Game)이자 World의 게임 스레드 전용이다.
namespace rocks {

class ROCKS_STATICLIGHTINGWORLD_API LevelLightingRegistry final : public WorldSubsystem {
public:
    explicit LevelLightingRegistry(Allocator& allocator) noexcept;
    ~LevelLightingRegistry() override;

    LevelLightingRegistry(const LevelLightingRegistry&) = delete;
    LevelLightingRegistry& operator=(const LevelLightingRegistry&) = delete;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "LevelLightingRegistry", 모든 World 종류).
    static WorldSubsystemType Type() noexcept;

    // 엔진 AssetManager에 묶고(없어도 성공) 레벨 listener를 건 뒤 이미 편입된 Level을 훑는다(파괴
    // 대기 Level은 건너뛴다). 오류: 레벨 listener 등록 오류, 할당 실패.
    Result<void> Initialize(World& world) noexcept override;
    // listener를 풀고 알림 없이 모두 놓는다(뒤에 온 callback은 lease를 놓기만 한다).
    void Deinitialize(World& world) noexcept override;

    // EngineAssets 없는 호스트가 manager를 묶는다. 묶이기를 기다리던 Level의 자료를 이때 요청한다.
    // manager는 이 World보다 오래 산다. 오류: 이미 다른 manager에 묶였으면 AlreadyExists(같은
    // manager는 성공).
    Result<void> BindManager(AssetManager& manager) noexcept;

    // 묶인 manager다(없으면 nullptr).
    AssetManager* Manager() const noexcept {
        return manager_;
    }

    // (key, lod) 인스턴스 결과다(올린 순서로 첫 것). 없으면 IsFound()가 거짓이다.
    LightmapInstanceFound FindInstance(const LightBakeKey& key, uint32 lod) const noexcept;

    // key 광원 결과다.
    LightBakeLightFound FindLight(const LightBakeKey& key) const noexcept;

    // level 몫 볼륨 라이트맵이다(단독 Level은 자기 자료의 빈 Guid 항목, 인스턴스 Level은 올린
    // 자료에서 그 인스턴스 Guid 항목).
    VolumeLightmapFound FindVolume(ObjectHandle level) const noexcept;

    // World에 있는 Level마다 찾은 볼륨을 visitor(const VolumeLightmapFound&)로 넘긴다(올린 자료의
    // Level 먼저 올린 순서로, 다음 인스턴스 Level 편입 순서로). visitor 안에서 등록부를 바꾸지
    // 않는다.
    template <class Visitor>
    void ForEachVolume(Visitor&& visitor) const noexcept {
        for (usize index = 0; index < data_.Size(); ++index) {
            if (data_[index]->state != DataState::Registered) {
                continue;
            }

            const VolumeLightmapFound found = FindVolume(data_[index]->level);
            if (found.IsFound()) {
                visitor(found);
            }
        }

        for (usize index = 0; index < instanceLevels_.Size(); ++index) {
            const VolumeLightmapFound found = FindVolume(instanceLevels_[index].level);
            if (found.IsFound()) {
                visitor(found);
            }
        }
    }

    // component의 굽기 키(MakeLightBakeKey)로 찾고, 유효성 hook이 있으면(에디터 데이터 빌드) 그
    // 항목과 관련 Static 광원 각각을 물어 하나라도 무효면 빈 결과를 준다(광원 테이블에 없는 관련
    // 광원은 무효 — Docs/Design/Ignis 11.3절). 키를 만들 수 없으면 빈 결과다.
    LightmapInstanceFound FindValidInstance(ObjectHandle component, uint32 lod) noexcept;

    // lightComponent의 굽기 키로 찾고 hook이 있으면 그 광원을 묻는다.
    LightBakeLightFound FindValidLight(ObjectHandle lightComponent) noexcept;

    // level 볼륨을 찾고 hook이 있으면 볼륨과 포함된 Static 광원 각각을 묻는다.
    VolumeLightmapFound FindValidVolume(ObjectHandle level) noexcept;

    // 바뀜 listener를 더한다·지운다(LevelLightingChange). 더한 순서로 부른다. owner는 그동안 살아
    // 있어야 한다. 오류: listener가 null InvalidArgument, 같은 (listener, owner)가 있으면
    // AlreadyExists, 지울 것이 없으면 NotFound, 알리는 중(listener 안)이면 Busy, 할당 실패.
    Result<void> AddChangeListener(LevelLightingChangeListener listener, void* owner) noexcept;
    Result<void> RemoveChangeListener(LevelLightingChangeListener listener, void* owner) noexcept;

    // level 자료가 올라 있는지·기다리는지다(시험·진단).
    bool IsRegistered(ObjectHandle level) const noexcept;
    bool IsPending(ObjectHandle level) const noexcept;

    LevelLightingRegistryStats Stats() const noexcept;

    // 준비 callback이 잡는 공유 통지 창이다(구현 세부 — 등록부가 사라진 뒤 온 callback이 확인한다).
    struct Inbox {
        LevelLightingRegistry* owner = nullptr;
    };

private:
    enum class DataState : uint8 {
        // manager가 묶이기를 기다린다.
        Unbound,
        // 요청해 준비 callback을 기다린다.
        Requested,
        // 올렸다(찾기 대상).
        Registered,
        // 올리지 못했다(Warning을 냈다 — Removing까지 남는다).
        Failed
    };

    // 단독 Level 하나의 자료다. 주소가 고정되어(UniquePtr) 찾기 결과가 가리킨다.
    struct LevelData {
        explicit LevelData(Allocator& allocator) noexcept
            : instances(allocator), lights(allocator), volumes(allocator), atlases(allocator) {
        }

        ObjectHandle level;
        // 조명 자료 id와 레벨 패키지 id(진단)다.
        AssetId asset;
        AssetId levelAsset;
        DataState state = DataState::Unbound;
        uint64 serial = 0;
        LoadTicket ticket;
        AssetLease lease;
        Array<LightmapInstanceEntry> instances;
        Array<LightBakeLightEntry> lights;
        Array<VolumeLightmapEntry> volumes;
        Array<LightingAtlasTextures> atlases;
    };

    // 편입된 Level 인스턴스 Level이다(볼륨은 이 Guid로 찾는다).
    struct InstanceLevel {
        ObjectHandle level;
        Guid guid;
    };

    struct ChangeListenerEntry {
        LevelLightingChangeListener listener = nullptr;
        void* owner = nullptr;
    };

    static void OnLevel(void* owner, World& world, ObjectHandle level, LevelChange change) noexcept;
    // 편입된 Level을 맡는다(Adopted·훑기).
    void Track(ObjectHandle level) noexcept;
    // 파괴 요청된 Level을 놓는다.
    void Untrack(ObjectHandle level) noexcept;
    // 자료를 얻기 시작한다(상주면 바로 올리고, 아니면 요청).
    void Start(LevelData& data) noexcept;
    // lease의 자료를 읽어 올린다(실패면 Warning, Failed).
    void Register(LevelData& data, AssetLease lease) noexcept;
    // 준비 callback이다(inbox가 열려 있을 때 owner가 부른다).
    void OnReady(ObjectHandle level, uint64 serial, Result<AssetLease> lease) noexcept;
    // data_[index]를 놓는다(올렸으면 먼저 Unregistering을 알린다).
    void Release(usize index) noexcept;
    // 올리지 못한 자료를 Warning으로 알리고 Failed로 둔다.
    void Drop(LevelData& data, ErrorCode error) noexcept;
    // 이미 올린 자료와 겹치는 키가 있으면 Warning을 한 번 낸다.
    void WarnDuplicateKeys(const LevelData& data) noexcept;
    // 편입된 인스턴스 Level 전부에 change를 알린다.
    void NotifyInstanceLevels(LevelLightingChange change) noexcept;
    void Notify(ObjectHandle level, LevelLightingChange change) noexcept;
    bool HasRegistered() const noexcept;
    LevelData* FindData(ObjectHandle level) noexcept;
    const LevelData* FindData(ObjectHandle level) const noexcept;
    usize FindDataIndex(ObjectHandle level) const noexcept;
    usize FindInstanceLevelIndex(ObjectHandle level) const noexcept;

    Allocator& allocator_;
    World* world_ = nullptr;
    AssetManager* manager_ = nullptr;
    SharedPtr<Inbox> inbox_;
    Array<UniquePtr<LevelData>> data_;
    Array<InstanceLevel> instanceLevels_;
    Array<ChangeListenerEntry> listeners_;
    uint64 nextSerial_ = 1;
    LevelLightingRegistryStats stats_;
    bool listening_ = false;
    bool notifying_ = false;
    bool closed_ = false;
};

} // namespace rocks

// 렌더러·Ignis가 GetSubsystem<LevelLightingRegistry>()로 찾으므로 모듈 사이에 같은 키를 export한다
// (World/Subsystem.h SubsystemKeyOf).
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::LevelLightingRegistry, ROCKS_STATICLIGHTINGWORLD_API)
