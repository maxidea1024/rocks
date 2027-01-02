#pragma once

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/AssetVersionWatch.h>
#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/TypeKey.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <StaticLighting/LightBakeKey.h>
#include <StaticLighting/LightingPartPayload.h>
#include <StaticLighting/Lightmap/LightmapInstanceEntry.h>
#include <StaticLighting/Lights/LightBakeLightEntry.h>
#include <StaticLighting/Volume/VolumeLightmapEntry.h>
#include <StaticLightingWorld/Found/LightBakeLightFound.h>
#include <StaticLighting/Lightmap/LightingAtlasTextures.h>
#include <StaticLightingWorld/Found/LightmapInstanceFound.h>
#include <StaticLightingWorld/Found/VolumeLightmapFound.h>
#include <StaticLightingWorld/LevelLightingChange.h>
#include <StaticLightingWorld/LevelLightingRegistryStats.h>
#include <StaticLightingWorld/Preview/LightmapPreview.h>
#include <StaticLightingWorld/Preview/PublishedLevelLighting.h>
#include <StaticLightingWorld/Preview/PublishedLightingState.h>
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
// - 새 판: 자료를 다시 굽거나 텍스처를 다시 저장하면 AssetManager의 판 번호가 오른다. 화면이나
//   편집기가 프레임마다 RequestChangedData를 불러 새 판을 요청하고, 준비될 때까지 옛 자료를 그대로
//   올려 둔다. 다시 구운 자료면(publishId가 다르다) Unregistering·Registered를 알리며 바꾸고,
//   텍스처만 달라졌으면 lease만 바꾼다. LightingDataChanged는 자료 id가 바뀐 때만 본다(14.16.3절).
// - 쿠킹한 스트리밍 레벨: 로더가 읽어 둔 조명 몫을 Level이 가지고 온다(LightingPartPayload —
//   14.17절). 에셋을 요청하지 않고 Adopted에서 바로 올리며, 표는 복사하지 않고 몫을 그대로 쓴다.
// - 스트리밍 셀: 주 Level의 본문을 나눈 것이다. 자기 라이트맵과 볼륨의 고운 벽돌은 셀의 몫에 있고,
//   셀에 나뉘지 않은 항목과 광원과 거친 볼륨은 주 Level의 것이다. 알림은 자기 몫이 있어도 Level
//   인스턴스와 같이 한 번만 받고, 셀이 들고 나도 다른 Level에는 알리지 않는다.
// - Level 인스턴스: 라이트맵·광원 항목은 주 Level 자료에 있고(키가 인스턴스마다 다르다) 볼륨은
//   인스턴스 Guid로 찾는다(결정 IGD27). 자료를 올리고 내릴 때 편입된 인스턴스 Level 전부에 알린다.
// - 찾기는 올린 순서대로다. 컴포넌트로 찾으면(FindValidInstance) 그 Level의 자료, 주 Level의
//   자료, 셀이 아닌 나머지 순이다. 결과는 그 결과를 가진 자료의 Unregistering까지 유효하다.
//
// 호스트가 World Subsystem 목록에 넣는다(모듈은 World subsystem catalog에 올린다):
//   config.worldSubsystems.TryPushBack(LevelLightingRegistry::Type());
// 엔진 목록에 EngineAssetsSubsystem이 있으면 그 AssetManager에, 없으면 World 바깥 조회 창의
// SubsystemKeyOf<AssetManager>()에 묶인다(에디터 편집 World). 둘 다 없으면 BindManager로
// 묶는다(도구·시험).
//
// 사용 예(렌더러 — RS7e):
//   auto* registry = world.GetSubsystem<LevelLightingRegistry>();
//   (void)registry->AddChangeListener(&OnLighting, &scene);
//   LightmapInstanceFound found = registry->FindValidInstance(component, 0);
//
// 에디터에서는 구운 결과가 지금 편집 상태와 맞는지도 본다(FindValid… — 14.9.10절). 편집기가 보이는
// World마다 프레임에 한 번 UpdateValidity를 불러 답이 달라진 Level을 알린다. 다시 구운 파일보다 옛
// 자료가 올라 있는 동안은 그 자료를 지난 자료로 보고 FindValid…가 모두 빈 결과를 준다.
//
// 굽는 동안에는 아직 게시하지 않은 라이트맵을 미리보기로 쥔다(BeginPreview — 14.20.6절). 등록부는
// 자료만 갖고, 언제 켤지는 렌더 장면이 정한다.
//
// 스레드: AssetManager 소유 스레드(Game)이자 World의 게임 스레드 전용이다.
namespace rocks {

class LightingValidityProvider;
class LightingValidityTable;
struct LightBakeInstanceQuery;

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
    // 자료에서 그 인스턴스 Guid 항목). 스트리밍 셀은 자기 몫에 벽돌이 있으면 그것(isCell), 없으면
    // 주 Level의 것이고 둘 다 isBase는 거짓이다.
    VolumeLightmapFound FindVolume(ObjectHandle level) const noexcept;

    // key의 볼륨을 다시 찾는다. 그 사이에 내려갔거나 다시 구웠으면 IsFound()가 거짓이다.
    VolumeLightmapFound FindVolume(const VolumeLightmapKey& key) const noexcept;

    // World에 있는 Level마다 찾은 볼륨을 visitor(const VolumeLightmapFound&)로 넘긴다(올린 자료의
    // Level 먼저 올린 순서로, 다음 인스턴스 Level 편입 순서로). 주 Level의 바로 뒤에는
    // SetEmbeddedInstances가 알린 인스턴스의 볼륨이 온다. 자기 벽돌이 없는 스트리밍 셀은 주
    // Level과 같은 볼륨이라 넘기지 않는다. visitor 안에서 등록부를 바꾸지 않는다.
    template <class Visitor>
    void ForEachVolume(Visitor&& visitor) const noexcept {
        for (usize index = 0; index < data_.Size(); ++index) {
            const LevelData& data = *data_[index];
            const VolumeLightmapFound own = FindVolumeIn(data, Guid{});
            if (own.IsFound()) {
                visitor(own);
            }

            for (usize embedded = 0; IsMainData(data) && embedded < embeddedInstances_.Size();
                 ++embedded) {
                const VolumeLightmapFound found = FindVolumeIn(data, embeddedInstances_[embedded]);
                if (found.IsFound()) {
                    visitor(found);
                }
            }
        }

        for (usize index = 0; index < instanceLevels_.Size(); ++index) {
            if (instanceLevels_[index].isCell) {
                continue;
            }

            const VolumeLightmapFound found = FindVolume(instanceLevels_[index].level);
            if (found.IsFound()) {
                visitor(found);
            }
        }
    }

    // 본문을 주 Level에 합쳐 편입하는 레벨 인스턴스의 Guid(World::GetLevelInstanceGuid의 값)를
    // 알린다. 그런 인스턴스는 World에 자기 Level이 없으므로, 주 Level의 자료에 있는 그 볼륨을 주
    // Level의 조각으로 준다. 앞에 알린 것은 버린다. Tryout이 주 Level을 편입하기 전에 부른다.
    // 쿠킹한 레벨은 쿠킹이 그 벽돌을 셀에 옮겨 두므로 부르지 않는다. 오류: 할당 실패(앞의 것이
    // 그대로다).
    //
    // 사용 예:
    //   (void)registry->SetEmbeddedInstances(body.streaming.embeddedInstances.View());
    Result<void> SetEmbeddedInstances(Span<const Guid> instances) noexcept;

    Span<const Guid> EmbeddedInstances() const noexcept {
        return embeddedInstances_.View();
    }

    // component의 굽기 키(MakeLightBakeKey)로 찾고, 유효성 hook이 있으면(에디터 데이터 빌드) 그
    // 항목과 관련 Static 광원을 물어 하나라도 무효면 빈 결과를
    // 준다(Docs/Design/Ignis 11.3·14.9.10절). 판정 테이블이 아직 없거나 지문 정의 버전이 다르면
    // 판정하지 않고 찾은 결과를 준다. 키를 만들 수 없으면 빈 결과다.
    LightmapInstanceFound FindValidInstance(ObjectHandle component, uint32 lod) noexcept;

    // 인스턴스 여럿을 대신하는 항목을 FindValidInstance와 같은 규칙으로 찾는다
    // (Docs/Design/Ignis 14.8.12절). 그런 항목은 늘 LOD 0이고 라이트맵이 없다. 키를 만들 수
    // 없으면 빈 결과다.
    //
    // 사용 예(인스턴스 정적 메시):
    //   LightBakeInstanceQuery query;
    //   query.component = component;
    //   query.mesh = mesh;
    //   query.placedHash = instanced.BakedPlacementHash();   // 에디터 데이터 빌드
    //   const bool isBaked = registry->FindValidInstances(query).IsFound();
    LightmapInstanceFound FindValidInstances(const LightBakeInstanceQuery& query) noexcept;

    // lightComponent의 굽기 키로 찾고 hook이 있으면 그 광원의 답을 본다. 답은 관련 광원 판정과 같은
    // 기억한 값이라(14.9.10절 "광원 답 기억") 광원을 고친 뒤 다음 UpdateValidity까지 그대로다.
    LightBakeLightFound FindValidLight(ObjectHandle lightComponent) noexcept;

    // level 볼륨을 찾고 hook이 있으면 포함된 Static 광원 각각을 묻는다(메시·하늘이 바뀌어도 볼륨은
    // 유효하다 — UE와 같다).
    VolumeLightmapFound FindValidVolume(ObjectHandle level) noexcept;
    VolumeLightmapFound FindValidVolume(const VolumeLightmapKey& key) noexcept;

    // 새 판이 생긴 자료를 요청하고, 이미 상주한 새 판이면 바로 바꾼다. 프레임마다 부른다(화면을
    // 만드는 쪽과 편집기 — 바뀐 것이 없으면 자료마다 정수 비교 하나다). 올린 자료는 새 판이 준비될
    // 때까지 그대로이고, 읽지 못하면 옛 자료가 남는다. 알리는 중(listener 안)이면 아무것도 하지
    // 않는다. AssetManager에 묶이지 않았으면 할 일이 없다.
    //
    // 사용 예(프레임마다, UpdateValidity와 장면 준비 앞):
    //   registry->RequestChangedData();
    //   (void)registry->UpdateValidity();
    void RequestChangedData() noexcept;

    // 유효성 답이 달라졌는지 보고 달라졌을 수 있는 Level에 ValidityChanged를 알린다(14.9.10절).
    // hook의 갱신 뒤에 부른다. hook·hook의 Revision·편입된 Level·올린 자료가 바뀌었으면 올린 자료
    // 전부에, 아니면 답이 뒤집힌 광원의 항목을 가졌거나 그 광원을 쓰는 자료에만 알린다. 지난 자료도
    // 여기서만 정한다(판정 테이블과 publishId가 다르다). 쿠킹한 게임에서는 아무 일도 하지 않는다.
    // 오류: 알리는 중(listener 안)이면 Busy다.
    Result<void> UpdateValidity() noexcept;

    // 바뀜 listener를 더한다·지운다(LevelLightingChange). 더한 순서로 부른다. owner는 그동안 살아
    // 있어야 한다. 오류: listener가 null InvalidArgument, 같은 (listener, owner)가 있으면
    // AlreadyExists, 지울 것이 없으면 NotFound, 알리는 중(listener 안)이면 Busy, 할당 실패.
    Result<void> AddChangeListener(LevelLightingChangeListener listener, void* owner) noexcept;
    Result<void> RemoveChangeListener(LevelLightingChangeListener listener, void* owner) noexcept;

    // level 자료가 올라 있는지·기다리는지다(시험·진단).
    bool IsRegistered(ObjectHandle level) const noexcept;
    bool IsPending(ObjectHandle level) const noexcept;

    LevelLightingRegistryStats Stats() const noexcept;

    // 올린 번호가 serial(ForEachRegistered·찾기 결과)인 자료가 지난 자료인지다. 다시 구운 파일의
    // 새 판을 기다리는 동안 참이다. 참이면 FindValid…가 이 자료를 주지 않으므로, 자료가 올라
    // 있는지만 보고 정하는 쪽(sky light)도 쓰지 않는다. 답은 UpdateValidity에서만 바뀐다. 없는
    // 번호면 거짓이다.
    bool IsOutdated(uint64 serial) const noexcept;

    // 지난 자료를 기다리는 최대 UpdateValidity 수다(60 Hz에서 10초). 새 판을 읽는 동안은 세지 않고,
    // 그사이 또 구우면 처음부터 센다. 넘으면 Warning을 한 번 내고
    // LevelLightingRegistryStats::outdated에서 뺀다.
    static constexpr uint32 MaxOutdatedUpdates = 600;

    // 이미 있는 객체의 찾기 결과가 달라졌을 수 있을 때마다 커지는 번호다: 자료를 올리거나 내렸을
    // 때와 유효성 판정이 바뀌었을 때다. listener를 걸지 않고 프레임마다 비교하는 쪽이 쓴다.
    // 스트리밍 셀의 몫은 CellRevision이 센다. 자기 자료가 없는 인스턴스 Level이나 셀이 편입되거나
    // 빠질 때는 오르지 않는다(새 객체는 만들 때 묻는다).
    //
    // 사용 예(렌더 장면 — 게임 lane, 프레임마다):
    //   if (registry->ChangeRevision() != seen) { seen = registry->ChangeRevision(); Refresh(); }
    uint64 ChangeRevision() const noexcept {
        return changeRevision_;
    }

    // 스트리밍 셀의 몫을 올리거나 내릴 때마다 커지는 번호다. 셀의 몫은 그 셀의 객체만 쓰므로 다른
    // 객체의 찾기 결과는 그대로다.
    uint64 CellRevision() const noexcept {
        return cellRevision_;
    }

    // ForEachVolume과 FindValidVolume의 답이 달라졌을 수 있을 때마다 커지는 번호다:
    // ChangeRevision이 오를 때, Level 인스턴스가 편입되거나 빠질 때(인스턴스의 볼륨은 주 Level
    // 자료에 있다), 벽돌이 든 셀의 몫이 오르내릴 때, SetEmbeddedInstances를 부를 때다.
    uint64 VolumeRevision() const noexcept {
        return volumeRevision_;
    }

    // 자료가 올라 있는 Level마다 visitor(ObjectHandle level, uint64 serial,
    // Span<const LightingAtlasTextures> atlases, bool isCell)을 올린 순서대로 부른다. isCell은
    // 스트리밍 셀의 몫인지다. visitor 안에서 등록부를 바꾸지 않는다.
    template <class Visitor>
    void ForEachRegistered(Visitor&& visitor) const noexcept {
        for (usize index = 0; index < data_.Size(); ++index) {
            const LevelData& data = *data_[index];
            if (data.state == DataState::Registered) {
                visitor(data.level, data.registration, data.Atlases(), data.isCell);
            }
        }
    }

#if ROCKS_WITH_EDITOR_DATA
    // level에 올린 자료의 LevelLightingData::publishId다. 올린 자료가 없거나 레벨이 가지고 온
    // 몫이면 비어 있다. 편집기가 자료 옆의 파일(texel 상태 — Docs/Design/Ignis 14.19.6절)을 견주는
    // 데 쓴다.
    Guid RegisteredPublishId(ObjectHandle level) const noexcept;

    // key의 살아 있는 광원 컴포넌트다(없으면 null). 오류: 광원 키 테이블을 만들 수 없으면
    // OutOfMemory다.
    Result<ObjectHandle> FindLightComponent(const LightBakeKey& key) noexcept;

    // 굽는 중의 미리보기를 새로 시작한다(Docs/Design/Ignis 14.20.6절). 이 World의 렌더 장면이
    // 준비되는 대로 켠다. 앞의 미리보기가 있으면 놓는다. FindValid…의 답은 바뀌지 않는다. 오류:
    // LightmapPreview::Create의 오류, 등록부가 닫혔으면 ShuttingDown(앞의 것이 그대로다).
    // desc.cancel이 취소되면 다음 UpdateValidity가 놓는다.
    Result<LightmapPreview*> BeginPreview(LightmapPreviewDesc desc) noexcept;

    // 만들어 둔 미리보기를 시작한다. 굽는 동안 장면을 고쳐 다시 굽는 때에 쓴다(Docs/Design/Ignis
    // 14.20.9절). 화면이 앞의 것을 쓰고 있으면 그것을 두고 새것을 준비하며, 새것이 켤 수 있게 되면
    // 렌더 장면이 한 packet에서 바꾼다. 앞에 준비하던 것은 놓는다. 화면이 쓰고 있지 않거나, 게시한
    // 판을 기다리는 중이거나, 둘의 그림이 preview의 maximumBytes를 넘으면 앞의 것을 바로 놓는다.
    // 오류: preview가 비었으면 InvalidArgument, 등록부가 닫혔으면 ShuttingDown(앞의 것이 그대로다).
    //
    // 사용 예(굽기 세션):
    //   auto created = LightmapPreview::Create(allocator, Move(desc));   // 어느 스레드에서나
    //   auto begun = registry->BeginNextPreview(Move(created.Value()));
    //   ... registry->FindPreview(serial)->Write(...), CompleteInitial(...) ...
    //   registry->FinishPreview(published.View());   // 취소나 실패면 EndPreview()
    Result<LightmapPreview*> BeginNextPreview(UniquePtr<LightmapPreview> preview) noexcept;

    // 화면에 있거나 처음으로 켤 미리보기다(없으면 null).
    LightmapPreview* Preview() noexcept {
        return preview_.Get();
    }

    // Preview()가 화면에 있는 동안 준비하는 다음 것이다(없으면 null).
    LightmapPreview* NextPreview() noexcept {
        return nextPreview_.Get();
    }

    // 둘 가운데 LightmapPreview::Serial이 serial인 것이다(없으면 null).
    LightmapPreview* FindPreview(uint64 serial) noexcept;

    // 화면의 것을 놓고 준비하던 것을 그 자리에 둔다. 준비하던 것이 있을 때 렌더 장면이 부른다.
    void SwitchPreview() noexcept;

    // 굽기가 published를 게시하고 끝났다. 화면이 미리보기를 쓰고 있으면 그 판들의 텍스처와 볼륨이
    // 모두 준비되거나 오지 않는 것으로 정해질 때까지 두고, 그 뒤 렌더 장면이 EndPreview를 부른다.
    // 쓰고 있지 않으면 바로 놓는다. 그래서 굽지 않은 모습이 중간에 보이지 않는다. 아직 켜지지 않은
    // 다음 것은 놓는다. 미리보기가 없으면 할 일이 없다.
    void FinishPreview(Span<const PublishedLevelLighting> published) noexcept;

    // 미리보기를 둘 다 바로 놓는다. 화면은 다음 프레임에 게시된 조명으로 돌아간다.
    void EndPreview() noexcept;

    // FinishPreview를 받고 게시한 판을 기다리는 중인지다.
    bool IsPreviewFinishing() const noexcept {
        return isPreviewFinishing_;
    }

    // FinishPreview가 받은 판마다 visitor(PublishedLightingState state, uint64 serial)을 부른다.
    // serial은 Registered일 때만 있다(ForEachRegistered의 번호). 기다리는 수는 UpdateValidity가
    // 세고, MaxOutdatedUpdates를 넘으면 Missing이다(읽는 동안은 세지 않는다).
    template <class Visitor>
    void ForEachPreviewPublish(Visitor&& visitor) const noexcept {
        for (const PreviewPublish& publish : previewPublishes_) {
            uint64 serial = 0;
            const PublishedLightingState state = FindPublishState(publish, serial);
            visitor(state, serial);
        }
    }
#endif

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

#if ROCKS_WITH_EDITOR_DATA
    // 광원 항목의 기억한 유효성 답이다. 판정할 수 없으면 Unknown이고 유효로 본다.
    enum class LightAnswer : uint8 {
        Unknown,
        Valid,
        Invalid
    };
#endif

    // 에셋에서 옮긴 표다.
    struct LightingTables {
        explicit LightingTables(Allocator& allocator) noexcept
            : instances(allocator), lights(allocator), volumes(allocator), atlases(allocator)
#if ROCKS_WITH_EDITOR_DATA
              ,
              lightAnswers(allocator)
#endif
        {
        }

        // LevelLightingData::publishId다.
        Guid publishId;
        Array<LightmapInstanceEntry> instances;
        Array<LightBakeLightEntry> lights;
        Array<VolumeLightmapEntry> volumes;
        Array<LightingAtlasTextures> atlases;
#if ROCKS_WITH_EDITOR_DATA
        // LevelData::Lights()와 같은 순서다(쿠킹한 몫에도 있다).
        Array<LightAnswer> lightAnswers;
#endif
    };

    // Level 하나의 자료다. 주소가 고정되어(UniquePtr) 찾기 결과가 가리킨다.
    struct LevelData {
        explicit LevelData(Allocator& allocator) noexcept : tables(allocator) {
        }

        // 찾기는 이것으로만 표를 본다. 쿠킹한 몫이면 그 표를, 아니면 자료의 사본을 준다.
        Span<const LightmapInstanceEntry> Instances() const noexcept {
            return part != nullptr ? part->Part().instances.View() : tables.instances.View();
        }

        Span<const LightBakeLightEntry> Lights() const noexcept {
            return part != nullptr ? part->Part().lights.View() : tables.lights.View();
        }

        Span<const VolumeLightmapEntry> Volumes() const noexcept {
            return part != nullptr ? part->Part().volumes.View() : tables.volumes.View();
        }

        Span<const LightingAtlasTextures> Atlases() const noexcept {
            return part != nullptr ? part->Part().atlases.View() : tables.atlases.View();
        }

        // 깊이 맵과 볼륨 byte를 읽는 lease다.
        const AssetLease& Lease() const noexcept {
            return part != nullptr ? part->Package() : lease;
        }

        ObjectHandle level;
        // 스트리밍 셀의 몫이다. 알림은 instanceLevels_의 항목으로 받는다.
        bool isCell = false;
        // 로더가 읽어 둔 쿠킹한 몫이다. 있으면 아래 표(lightAnswers 제외)·lease·요청은 비어 있다.
        // part는 payload를 내려 본 것이다.
        SharedPtr<const LevelLightingPayload> payload;
        const LightingPartPayload* part = nullptr;
        // 조명 자료 id(쿠킹한 몫이면 비어 있다)와 레벨 패키지 id(진단)다.
        AssetId asset;
        AssetId levelAsset;
        DataState state = DataState::Unbound;
        // 첫 읽기의 요청이다(Requested인 동안만). serial 0은 없음이다.
        uint64 serial = 0;
        LoadTicket ticket;
        AssetLease lease;
        LightingTables tables;
        // 올릴 때마다 새로 매기는 번호다(찾기 결과의 serial).
        uint64 registration = 0;
        // 마지막으로 요청한 판이다.
        AssetVersionWatch watch;
        // 올렸거나 실패한 뒤 새 판을 읽는 요청이다. 끝날 때까지 state와 표는 그대로다.
        uint64 nextSerial = 0;
        LoadTicket nextTicket;
        // 마지막 새 판 요청이 실패했다. 어느 에셋이든 바뀌면 다시 요청한다.
        bool nextFailed = false;
        // 마지막으로 알린 오류다. 다시 시도해 같은 오류면 알리지 않는다.
        ErrorCode lastError = ErrorCode::None;
#if ROCKS_WITH_EDITOR_DATA
        // UpdateValidity가 이 자료에 알릴 차례다.
        bool validityChanged = false;
        // 판정 테이블이 다른 게시의 것이다(지난 자료 — 14.16.3절). UpdateValidity만 바꾼다.
        bool isOutdated = false;
        // 지난 자료로 본 이어진 UpdateValidity 수다(MaxOutdatedUpdates를 하나 넘으면 멈춘다). 새
        // 판을 읽는 동안은 오르지 않고, 기다리는 게시가 바뀌면 처음부터 센다.
        uint32 outdatedUpdates = 0;
        // 기다리는 새 판의 LevelLightingData::publishId다.
        Guid awaitedPublishId;
        // 지금까지 읽지 못한 수다.
        uint32 readFailures = 0;
#endif
    };

    // 다른 Level의 자료에서도 찾는 Level이다. 스트리밍 셀은 자기 몫이 data_에 따로 있을 수 있다.
    struct InstanceLevel {
        ObjectHandle level;
        // Level 인스턴스의 Guid다. 볼륨을 이것으로 찾는다. 스트리밍 셀이면 비어 있다.
        Guid guid;
        bool isCell = false;
    };

    struct ChangeListenerEntry {
        LevelLightingChangeListener listener = nullptr;
        void* owner = nullptr;
    };

#if ROCKS_WITH_EDITOR_DATA
    // FinishPreview가 받은 판 하나다.
    struct PreviewPublish {
        PublishedLevelLighting published;
        // 그 판이 한 번이라도 올라왔다. 다른 판으로 바뀌면 더 기다리지 않는다.
        bool hasArrived = false;
        // 읽지도 않으면서 기다린 UpdateValidity 수다.
        uint32 updates = 0;
        // FinishPreview를 받은 때의 LevelData::readFailures다. 앞 판의 실패는 이 판의 것이 아니다.
        uint32 readFailures = 0;
    };
#endif

    static void OnLevel(void* owner, World& world, ObjectHandle level, LevelChange change) noexcept;
    // 편입된 Level을 맡는다(Adopted·훑기).
    void Track(ObjectHandle level) noexcept;
    // 파괴 요청된 Level을 놓는다.
    void Untrack(ObjectHandle level) noexcept;
    // 자료의 id가 바뀌었으면 놓고 새 자료를 읽는다(LightingDataChanged). 같은 id의 새 판은
    // RequestChangedData가 본다.
    void Reload(ObjectHandle level) noexcept;
    // Level 인스턴스나 스트리밍 셀을 맡는다. part는 셀이 가지고 온 몫이다(없으면 null).
    void TrackInstance(const InstanceLevel& instance,
                       SharedPtr<const LevelLightingPayload> part) noexcept;
    // level의 자료를 새로 만든다. 자료가 없거나 만들지 못하면 null이다.
    LevelData* AddData(ObjectHandle level) noexcept;
    // level이 가지고 온 몫을 알리지 않고 올린다. 모르는 타입이나 할당 실패면 Warning 뒤
    // 거짓이다(그 Level은 미구움으로 그린다).
    bool AddPart(ObjectHandle level, SharedPtr<const LevelLightingPayload> payload,
                 bool isCell) noexcept;
    // 빈 자료를 배열 끝에 더하고 찾기 테이블에 올린다.
    Result<LevelData*> PushData(ObjectHandle level) noexcept;
    // data를 찾기 대상으로 만든다.
    void MarkRegistered(LevelData& data) noexcept;
    // data가 올라오거나 내려갔다. 그 몫을 세는 번호를 올린다.
    void RaiseRevision(const LevelData& data) noexcept;
    // 자료를 처음 얻는다(상주면 바로 올리고, 아니면 요청한다).
    void Start(LevelData& data) noexcept;
    // data의 자료를 요청하고 ticket과 serial에 적는다(먼저 있던 요청은 버린다). 실패하면 둘 다
    // 비어 있다. 오류: 요청·callback 등록 오류, 할당 실패.
    Result<void> Request(const LevelData& data, LoadTicket& ticket, uint64& serial) noexcept;
    // data가 요청한 뒤로 새 판이 생겼거나, 실패한 요청을 다시 할 때인지다. manager에 묶여 있어야
    // 한다.
    bool NeedsNewVersion(const LevelData& data) const noexcept;
    // 올렸거나 실패한 자료의 새 판을 얻는다. 지금 상태는 얻을 때까지 그대로다.
    void RequestNext(LevelData& data) noexcept;
    // lease의 새 판으로 바꾼다. 읽지 못하면 FailNext다.
    void Replace(LevelData& data, AssetLease lease) noexcept;
    // 새 판을 얻지 못했다. 앞서 알린 것과 다른 오류면 Warning을 낸다.
    void FailNext(LevelData& data, ErrorCode error) noexcept;
    // data가 기다리는 상태를 벗어난다. 기다리는 수를 고친다.
    void LeaveWaiting(const LevelData& data) noexcept;
    static bool IsWaiting(DataState state) noexcept;
    // lease의 자료를 읽어 처음 올린다(실패면 Warning, Failed).
    void Register(LevelData& data, AssetLease lease) noexcept;
    // lease의 자료를 표로 옮긴다. 실패하면 out은 채우다 만 것이다. 오류: 타입이 다르거나 자료가
    // 잘못됐거나(Validate) 할당 실패.
    Result<void> Read(const AssetLease& lease, LightingTables& out) const noexcept;
    // 읽은 표를 data에 넣어 찾기 대상으로 만들고 배열 끝으로 옮긴 뒤 Registered를 알린다.
    void Publish(LevelData& data, LightingTables tables, AssetLease lease) noexcept;
    // 준비 callback이다(inbox가 열려 있을 때 owner가 부른다).
    void OnReady(ObjectHandle level, uint64 serial, Result<AssetLease> lease) noexcept;
    // data_[index]를 놓는다(올렸으면 먼저 Unregistering을 알린다).
    void Release(usize index) noexcept;
    // 올리지 못한 자료를 Warning으로 알리고 Failed로 둔다.
    void Drop(LevelData& data, ErrorCode error) noexcept;
    static void WarnUnbuilt(const LevelData& data, ErrorCode error) noexcept;
    // 이미 올린 자료와 겹치는 키가 있으면 Warning을 한 번 낸다. 셀의 몫은 주 Level의 것만 본다(셀이
    // 들어올 때마다 모든 셀과 견주지 않는다. 셀끼리는 쿠킹이 나눴다).
    void WarnDuplicateKeys(const LevelData& data) noexcept;
    // 편입된 인스턴스 Level 전부에 change를 알린다.
    void NotifyInstanceLevels(LevelLightingChange change) noexcept;
    void Notify(ObjectHandle level, LevelLightingChange change) noexcept;
    bool HasRegistered() const noexcept;
#if ROCKS_WITH_EDITOR_DATA
    // 올린 자료마다 판정 테이블과 publishId를 견주어 지난 자료 표지를 정한다. 표지가 하나라도
    // 바뀌면 참이다. provider가 null이면 모두 지운다.
    bool UpdateOutdated(LightingValidityProvider* provider) noexcept;
    // data의 판정 테이블이다. 없거나 지문 정의 버전이 다르면 null이다(판정하지 않는다).
    const LightingValidityTable* FindUsableTable(LightingValidityProvider& provider,
                                                 const LevelData& data) const noexcept;
    // 광원 키 테이블을 World::LightRevision에 맞춘다. 할당에 실패하면 거짓이다.
    bool RefreshLightComponents() noexcept;
    // key의 살아 있는 광원 컴포넌트를 out에 준다(없으면 null). 테이블을 만들 수 없으면 거짓이다.
    bool FindLightComponent(const LightBakeKey& key, ObjectHandle& out) noexcept;
    // data.lights[light]의 답을 지금 값으로 만든다.
    LightAnswer JudgeLight(LightingValidityProvider& provider, const LevelData& data,
                           usize light) noexcept;
    // data.lights[light]가 무효가 아닌지다. 기억한 답을 쓰고, 모름이면 판정해 기억한다.
    bool IsLightEntryValid(LightingValidityProvider& provider, LevelData& data,
                           usize light) noexcept;
    // asking(물은 자료의 테이블)이 가리키는 Static 광원이 모두 유효한지다.
    bool AreLightsValid(LightingValidityProvider& provider, const LightingValidityTable& asking,
                        Span<const LightBakeKey> lights) noexcept;
    bool IsRelevantLightValid(LightingValidityProvider& provider,
                              const LightingValidityTable& asking,
                              const LightBakeKey& light) noexcept;
    // table을 구울 때 있던 Level이 모두 World에 있는지다.
    bool AreBakedLevelsPresent(const LightingValidityTable& table) noexcept;
    // World에 없는 광원이 내려간 스트리밍 셀의 것일 수 있는지다.
    bool CanLightBeUnloaded() const noexcept;
    // table을 구울 때 있던 Level 인스턴스가 모두 World에 있는지다.
    bool AreBakedInstancesPresent(const LightingValidityTable& table) const noexcept;
    // 기억한 광원 답을 다시 계산하고, 뒤집힌 광원의 항목을 가졌거나 쓰는 자료에 표시한다.
    void UpdateLightAnswers(LightingValidityProvider& provider) noexcept;
    // 표시한 자료의 Level과 편입된 인스턴스 Level에 알린다.
    void NotifyValidity() noexcept;
    PublishedLightingState FindPublishState(const PreviewPublish& publish,
                                            uint64& serial) const noexcept;
    // 취소된 굽기의 미리보기를 놓는다.
    void DropCancelledPreviews() noexcept;
    // 게시한 판을 기다린 수를 센다.
    void UpdatePreviewPublishes() noexcept;
#endif
    // data에서 (key, lod) 항목을 찾아 found를 채운다. 올리지 않은 자료나 null이면 거짓이다.
    static bool FindInstanceIn(const LevelData* data, const LightBakeKey& key, uint32 lod,
                               LightmapInstanceFound& found) noexcept;
    // data의 levelInstance 볼륨이다. 올리지 않은 자료면 찾지 못한다.
    VolumeLightmapFound FindVolumeIn(const LevelData& data,
                                     const Guid& levelInstance) const noexcept;
    bool IsMainData(const LevelData& data) const noexcept;
    // found의 광원이 무효면 빈 결과를 준다(FindValidVolume).
    VolumeLightmapFound JudgeVolume(const VolumeLightmapFound& found) noexcept;
    // component가 든 Level의 자료, 주 Level의 자료, 셀이 아닌 나머지 순으로 찾는다.
    // component의 항목을 key로 찾아 유효성까지 본다. query가 있으면 인스턴스들의 항목이다.
    LightmapInstanceFound FindValidEntry(ObjectHandle component, const LightBakeKey& key,
                                         uint32 lod, const LightBakeInstanceQuery* query) noexcept;
    LightmapInstanceFound FindInstanceFor(ObjectHandle component, const LightBakeKey& key,
                                          uint32 lod) const noexcept;
    LevelData* FindData(ObjectHandle level) noexcept;
    const LevelData* FindData(ObjectHandle level) const noexcept;
    usize FindDataIndex(ObjectHandle level) const noexcept;
    usize FindInstanceLevelIndex(ObjectHandle level) const noexcept;

    Allocator& allocator_;
    World* world_ = nullptr;
    AssetManager* manager_ = nullptr;
    SharedPtr<Inbox> inbox_;
    // 올린 순서다(기다리는 자료가 섞여 있다).
    Array<UniquePtr<LevelData>> data_;
    // data_를 Level로 찾는 테이블이다.
    HashMap<ObjectHandle, LevelData*> dataByLevel_;
    Array<InstanceLevel> instanceLevels_;
    // 주 Level에 합친 레벨 인스턴스다.
    Array<Guid> embeddedInstances_;
    Array<ChangeListenerEntry> listeners_;
    uint64 nextSerial_ = 1;
    uint64 changeRevision_ = 0;
    uint64 cellRevision_ = 0;
    uint64 volumeRevision_ = 0;
    uint64 nextRegistration_ = 1;
    LevelLightingRegistryStats stats_;
#if ROCKS_WITH_EDITOR_DATA
    // 굽기 키(Guid 꼴) → 광원 컴포넌트다. lightComponentsBuilt_일 때 lightRevision_의 것이다.
    HashMap<Guid, ObjectHandle> lightComponents_;
    uint64 lightRevision_ = 0;
    bool lightComponentsBuilt_ = false;
    // 마지막 UpdateValidity가 본 hook의 설치 번호와 Revision이다.
    uint64 validitySerial_ = 0;
    uint64 validityRevision_ = 0;
    // 그 뒤로 Level이나 올린 자료가 들고 났다.
    bool levelsChanged_ = false;
    UniquePtr<LightmapPreview> preview_;
    // preview_가 있을 때만 있다.
    UniquePtr<LightmapPreview> nextPreview_;
    Array<PreviewPublish> previewPublishes_;
    bool isPreviewFinishing_ = false;
#endif
    bool listening_ = false;
    bool notifying_ = false;
    bool closed_ = false;
};

} // namespace rocks

// 렌더러·Ignis가 GetSubsystem<LevelLightingRegistry>()로 찾으므로 모듈 사이에 같은 키를 export한다
// (World/Subsystem.h SubsystemKeyOf).
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::LevelLightingRegistry, ROCKS_STATICLIGHTINGWORLD_API)
