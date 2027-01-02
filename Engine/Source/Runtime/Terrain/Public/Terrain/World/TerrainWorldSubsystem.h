#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Grass/TerrainGrassSystem.h>
#include <Terrain/Polyte/TerrainPolyteSystem.h>
#include <Terrain/Query/TerrainHeightfieldSource.h>
#include <Terrain/Query/TerrainRayHoles.h>
#include <Terrain/Render/TerrainLodConsoleValues.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainLodGroups.h>
#include <Terrain/World/TerrainTargetArea.h>
#if ROCKS_WITH_EDITOR_DATA
#include <Terrain/World/TerrainHeightsChange.h>
#include <Terrain/World/TerrainMergeBatch.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainRenderRequests.h>
#include <Terrain/World/TerrainReplacement.h>
#include <Terrain/World/TerrainWorldRayHit.h>
#endif
#include <World/Terrain/TerrainHeightChannels.h>
#include <World/Textures/RenderTargetRef.h>
#include <World/World.h>

namespace rocks {

class Terrain;
class TerrainCollisionComponent;
class TerrainComponent;
class TerrainProxy;
class TerrainRegion;
struct TerrainMaterialParameterValue;
struct SceneTerrainTarget;
#if ROCKS_WITH_EDITOR_DATA
class TerrainBrush;
class TerrainPatchComponent;
class TerrainPatchImageSource;
class TerrainSplineMeshesActor;
#endif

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

    // LOD 콘솔 변수와 품질 수준(TerrainLodConsoleValues)이 바뀌었으면 모든 지형의 렌더 값을 다시
    // 보내고(UE OnCVarNeedingRenderStateInvalidationChanged), grass를 마지막으로 그린 카메라에
    // 맞춘다(Docs/Design/Terrain 6.8.4절). 멈춘 World와 편집 World에서도 본다. 렌더 연결이 없으면
    // 아무것도 하지 않고 콘솔 변수도 읽지 않는다(보일 지형이 없다 — 설정 문맥이 없는 World도 있다).
    bool IsTickable() const noexcept override {
        return true;
    }

    bool TickWhenPaused() const noexcept override {
        return true;
    }

    bool TickInEditor() const noexcept override {
        return true;
    }

    // 놓을 grass나 견줄 Polyte 묶음이 남았으면 화면이 가만히 있어도 편집 World의 프레임을 이어
    // 간다.
    bool WantsEditorFrame() const noexcept override {
        return grass_.HasPendingWork() || HasGrassMapsPending() || HasBrushesPending() ||
               (world_ != nullptr && polyte_.HasPendingWork(*world_, renderInputSerial_));
    }

    void OnTick(World& world, const TickContext& context) noexcept override;

    // 이 World의 지형 grass다. 예:
    //   terrains->Grass().SetPrioritized(true);   // 로딩 화면 동안 빨리 채운다
    TerrainGrassSystem& Grass() noexcept {
        return grass_;
    }

    const TerrainGrassSystem& Grass() const noexcept {
        return grass_;
    }

    // 이 World의 지형 Polyte 메시다(Docs/Design/Terrain 16.7절).
    const TerrainPolyteSystem& Polyte() const noexcept {
        return polyte_;
    }

    // 지형 Actor의 polyteGroups를 고쳤다(저장 전 처리). 다음 Tick에 묶음을 다시 본다.
    void PolyteGroupsChanged() noexcept {
        ++renderInputSerial_;
    }

    // GUID의 색인이다. 없으면 nullptr이다.
    const TerrainInfo* FindInfo(const Guid& guid) const noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // GUID 지형의 편집 선택이다(7.8.2절). 없으면 nullptr이다. 포인터는 FindInfo의 것과 같은 동안
    // 유효하다.
    TerrainSelection* FindSelection(const Guid& guid) noexcept;
#endif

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

    // World API 밖 파괴(해제 hook을 받지 못함)로 사라진 Actor·component를 지형 색인(주인
    // 자리·region 목록·칸 테이블·병합 예약)에서 Warning과 함께 뺀다. 칸 테이블의 component를 빌리기
    // 전에 부른다(사라진 handle을 빌리면 실패한다). 하나라도 뺐으면 참이고, 없는 지형이나 뺄 것이
    // 없으면 거짓이다. 할당하지 않는다.
    //
    // 사용 예:
    //   (void)subsystem->PruneGone(guid);
    //   const TerrainInfo* info = subsystem->FindInfo(guid);
    bool PruneGone(const Guid& terrainGuid) noexcept;

    // 충돌 데이터 질의다(4.6절 6 — UE ALandscapeProxy::GetHeightAtLocation·
    // GetPhysicalMaterialAtLocation, 모든 빌드). TerrainProxy의 같은 이름 함수가 자기 terrainGuid로
    // 부른다. world 점을 지형 frame(TerrainToWorld와 같은 값)으로 역변환해 칸 키(floor(x / CSQ),
    // floor(y / CSQ))의 충돌 component를 찾는다. 지형·frame·component·데이터·고른 형상이 없으면
    // 비움이다(오류 아님). frame이 0 scale이라 역변환이 안 되면 Warning과 비움이다.
    //
    // 사용 예:
    //   if (auto z = subsystem->CollisionHeightAtLocation(guid, location,
    //                                                    TerrainHeightfieldSource::Complex)) {
    //       foot.z = *z;   // world Z(cm)
    //   }
    //
    // 높이: component 로컬 (x, y)를 형상 격자 좌표(÷ 샘플 간격 CSQ / 형상 칸 수)로 바꿔 격자 안으로
    // clamp하고, 칸 삼각형 보간한 로컬 높이(cm)를 지형 frame으로 world 점 (x, y, h)로 돌린 Z다.
    // 대각선·식은 TerrainHeightQuery::SampleHeightAt과 같고 구멍 칸도 값을 준다. mip 0 복잡 형상은
    // 에디터 HeightAtLocation과 같은 값이다(UE는 mip > 0이면 격자가 어긋난다 — 4.6절 6).
    Optional<double> CollisionHeightAtLocation(const Guid& terrainGuid, const Vec3d& worldLocation,
                                               TerrainHeightfieldSource source) noexcept;

    // 물리 재질: 같은 칸(clamp)의 칸 재질 번호가 가리키는 재질 테이블 항목의 물리 재질 에셋 id다.
    // 빈 id는 엔진 기본 재질이다(UE GEngine->DefaultPhysMaterial). 구멍 칸·테이블 밖 번호는
    // 비움이다.
    Optional<AssetId> CollisionPhysicalMaterialAtLocation(const Guid& terrainGuid,
                                                          const Vec3d& worldLocation,
                                                          TerrainHeightfieldSource source) noexcept;

    // 지형의 높이나 칠 layer의 weight를 render target에 그린다(Docs/Design/Terrain 17.9절 — UE
    // ALandscape::RenderHeightmap·RenderWeightmap·RenderWeightmaps, 모든 빌드). 부른 때의 지형을 한
    // 번 그린다. 지형이 바뀌면 다시 부른다. 에디터에서는 화면에 보이는 병합 결과다. 로드된
    // component만 그리고, 숨긴 것도 그린다. 부르는 쪽이 대상의 사용자여야 한다.
    //
    // 높이는 channels대로 담는다. 0–65535 값이고 TerrainHeightCodec으로 푼다. weight는 0–1이다.
    // layer를 채널 순서로 놓고 채널이 차면 다음 층으로 간다. 지형 밖과 칠하지 않은 곳은 0이다.
    // mip은 대상의 설정대로 다시 만든다. BuildFrame과 Commit 사이에 부르면 Fatal이다.
    //
    // 사용 예:
    //   RenderTargetScene& targets = world.GetSubsystem<RenderSceneSubsystem>()->RenderTargets();
    //   auto target = targets.Create(desc);    // 505 x 505, RGBA8
    //   (void)terrains->RenderHeightmap(guid, target.Value());
    //   const Name layers[] = {grass, rock};
    //   (void)terrains->RenderWeightmaps(guid, weights.Value(), Span<const Name>(layers), area);
    //
    // 오류(대상은 그대로다): 지형이나 대상이 없음, 범위를 비웠는데 로드된 component가 없음,
    // targetLayers에도 로드된 component에도 없는 layer(Error 로그) NotFound. 렌더 연결이 없음
    // Unsupported. 범위에 닿는 component나 대상의 텍스처가 아직 없음 NotReady(다음 프레임에 다시
    // 부른다). 넓이가 없거나 유한하지 않은 범위, 담을 수 없는 형식이나 차원, 모자란 채널, 빈 layer
    // 목록 InvalidArgument. 할당·lane 오류. mip을 다시 만드는 작업을 올리지 못한 오류만 그린 뒤에
    // 난다. 성공은 렌더 lane에 올렸다는 뜻이고, 그 뒤의 셰이더나 장치 실패는 lane이 Error를 남긴다.
    Result<void>
    RenderHeightmap(const Guid& terrainGuid, const RenderTargetRef& target,
                    const TerrainTargetArea& area = {},
                    TerrainHeightChannels channels = TerrainHeightChannels::RedGreen) noexcept;
    Result<void> RenderWeightmap(const Guid& terrainGuid, const RenderTargetRef& target, Name layer,
                                 const TerrainTargetArea& area = {}) noexcept;
    Result<void> RenderWeightmaps(const Guid& terrainGuid, const RenderTargetRef& target,
                                  Span<const Name> layers,
                                  const TerrainTargetArea& area = {}) noexcept;

    // 위 함수가 범위를 비웠을 때 그리는 범위다: 로드된 component를 감싸는 정점의 상자를 사방으로 반
    // 칸 넓힌 것이다. 지형이나 로드된 component가 없으면 비움이다. 그린 것을 다른 화면에서 같은
    // 자리에 맞출 때 쓴다.
    Optional<TerrainTargetArea> LoadedTargetArea(const Guid& terrainGuid) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 병합 예약 테이블이다(2.7절 TN2c2a·5.4절 — 예약하는 쪽과 처리는 에디터 TN2d). 예약은 종류를
    // OR로 더하고, 꺼내기가 비운다. component가 칸 테이블에서 빠지면 그 예약도 지운다.
    //
    // 사용 예(도구 적용 뒤):
    //   if (auto requested = subsystem->RequestMerge(guid, component, TerrainMergeKind::Heightmap);
    //       !requested) { Log::Error(...); }
    //   TerrainMergeBatch batch;
    //   if (subsystem->TakeMergeRequests(guid, batch)) { /* batch.full·batch.components 병합 */ }
    //
    // 오류: 지형이 색인에 없거나 component가 그 지형 칸 테이블에 없으면 NotFound(World API 밖
    // 파괴로 사라진 component도 — 그때 사라진 항목을 Warning과 함께 정리한다), kind가 None이거나
    // 모르는 마커면 InvalidArgument, 할당 실패는 OutOfMemory(예약은 그대로).
    Result<void> RequestMerge(const Guid& terrainGuid, ObjectHandle component,
                              TerrainMergeKind kind) noexcept;
    Result<void> RequestFullMerge(const Guid& terrainGuid, TerrainMergeKind kind) noexcept;

    // 지형의 예약을 out에 담고(먼저 비운다) 테이블을 비운다. component는 칸 키 행 우선(y 다음 x)
    // 순서다. 지형이 없으면 NotFound, 할당 실패면 OutOfMemory이고 테이블은 그대로다.
    Result<void> TakeMergeRequests(const Guid& terrainGuid, TerrainMergeBatch& out) noexcept;

    // 지형에 남은 예약이 있는지다(없는 지형은 거짓). 할당하지 않는다. 스레드: World의 게임
    // 스레드 전용이다(이 subsystem의 모든 함수와 같다).
    bool HasMergeRequests(const Guid& terrainGuid) const noexcept;

    // 위와 같지만 kinds에 든 종류의 예약만 본다. 병합 결과를 읽는 쪽은 Collision 예약을 기다리지
    // 않는다: 충돌은 병합 결과를 바꾸지 않는다.
    //
    // 예: subsystem->HasMergeRequests(guid, TerrainMergeKind::Heightmap |
    // TerrainMergeKind::Weightmap)
    bool HasMergeRequests(const Guid& terrainGuid, TerrainMergeKind kinds) const noexcept;

    // component에 남은 병합 예약이다(지형 전체 예약을 합친다). 색인에 없으면 None이다. 저장
    // hook이 byte에 적고(5.4절 "남은 병합의 저장"), 거듭 예약하지 않으려는 쪽이 본다.
    TerrainMergeKind PendingMergeOf(const TerrainComponent& component) const noexcept;

    // 지형의 재저장 목록(TerrainInfo::ModifiedProxyCount)을 비운다(5.7절 TN2d5 — UE
    // ULandscapeInfo::MarkModifiedPackagesAsDirty의 비우기). 에디터 병합 처리기가 목록 proxy의
    // 패키지를 dirty로 둔 뒤 부른다. 지형이 없으면 NotFound다. 그 지형의 TerrainInfo::
    // ModifiedProxies() span은 여기서 무효가 된다. 스레드: 게임 스레드 전용이다.
    //
    // 예: history.MarkPackages(info.ModifiedProxies());
    //     (void)subsystem->ClearModifiedProxies(info.TerrainGuid());
    Result<void> ClearModifiedProxies(const Guid& terrainGuid) noexcept;

    // proxy를 재저장 목록(TerrainInfo::ModifiedProxies)에 넣는다. 이미 있으면 그대로다. 편집 기록
    // 없이 component의 편집 소스를 바꾼 쪽이 부른다(spline layer의 갱신 — 8.12.3절). 오류: 지형이
    // 없거나 proxy가 그 지형에 등록돼 있지 않음 NotFound, 할당 실패 OutOfMemory.
    Result<void> NoteProxyModified(const Guid& terrainGuid, ObjectHandle proxy) noexcept;

    // 편집 소스에 저장돼 있던 남은 병합을 예약으로 되살릴 때마다 커지는 번호다(처음 0 — 5.4절
    // "남은 병합의 저장"). 레벨을 연 뒤에 등록된 지형도 에디터가 알아채고 병합하도록, 프레임 처리
    // 지점이 마지막에 본 번호와 비교한다. 그 component의 proxy는 재저장 목록에도 들어간다.
    uint64 RestoredMergeSerial() const noexcept {
        return restoredMergeSerial_;
    }

    // 지형의 spline layer를 다시 만들라는 요청이다(8.12.3절 — UE RequestSplineLayerUpdate). 병합
    // 예약처럼 여기 두어 처리기가 World에서 떨어졌다 붙어도 남는다. 처리는 TerrainTools
    // TerrainSplineLayerUpdate::Process다.
    //
    // 사용 예:
    //   (void)subsystem->RequestSplineUpdate(guid);
    //   if (subsystem->SplineRequest(guid) != 0) {
    //       if (TerrainSplineLayerUpdate::Process(...)) { subsystem->FinishSplineUpdate(guid); }
    //   }
    //
    // 만든 메시도 낡으므로 아래의 메시 요청을 함께 한다.
    //
    // 오류: 지형이 색인에 없으면 NotFound다. 할당하지 않는다.
    Result<void> RequestSplineUpdate(const Guid& terrainGuid) noexcept;

    // 모든 지형에 요청한다.
    void RequestAllSplineUpdates() noexcept;

    // 남은 요청의 번호다. 없으면(없는 지형도) 0이다. 요청할 때마다 다른 번호라, 실패해 남은 요청과
    // 그 뒤의 새 요청을 구별한다.
    uint64 SplineRequest(const Guid& terrainGuid) const noexcept;

    // 요청을 지운다. 없는 지형이면 아무것도 하지 않는다.
    void FinishSplineUpdate(const Guid& terrainGuid) noexcept;

    // spline의 점과 segment가 만드는 메시를 다시 맞추라는 요청이다(8.13.6절). 규칙은 위와 같고
    // 처리는 TerrainTools TerrainSplineMeshUpdate다. spline은 그대로이고 메시만 낡았을 때(메시
    // 에셋, 지형의 자리, region의 격자) 이것만 요청한다.
    //
    // 사용 예:
    //   (void)subsystem->RequestSplineMeshUpdate(guid);
    Result<void> RequestSplineMeshUpdate(const Guid& terrainGuid) noexcept;
    void RequestAllSplineMeshUpdates() noexcept;
    uint64 SplineMeshRequest(const Guid& terrainGuid) const noexcept;
    void FinishSplineMeshUpdate(const Guid& terrainGuid) noexcept;

    // World에 등록된 TerrainSplineMeshesActor 모두다(등록 순). 지형이 먼저 사라졌으면 주인 없는
    // 것도 들어 있다. 등록과 해제가 무효로 한다.
    Span<const ObjectHandle> SplineMeshActors() const noexcept {
        return splineMeshActors_.View();
    }

    // World에 등록된 패치 모두다(15.4절 — 등록 순). 붙지 않았거나 꺼진 것도 들어 있다. 저장하지
    // 않는 Actor의 패치는 없다. 등록과 해제가 무효로 한다.
    Span<const ObjectHandle> Patches() const noexcept {
        return patches_.View();
    }

    // 패치가 들고 나거나 옮겨지거나 값이 바뀔 때마다 오르는 번호다. 앞서 본 번호와 같으면 다시 볼
    // 것이 없다.
    uint64 PatchSerial() const noexcept {
        return patchSerial_;
    }

    // 사람이 지형을 바꿨는데 그 지형에 패치 layer가 없어 붙지 못한 패치다(15.11절). 에디터가
    // Transaction을 닫기 직전에 layer를 만들어 붙이고 비운다. 취소하면 비우기만 한다.
    Span<const ObjectHandle> PatchesWantingLayer() const noexcept {
        return patchesWantingLayer_.View();
    }

    void ClearPatchesWantingLayer() noexcept {
        patchesWantingLayer_.Clear();
    }

    // World에 등록된 스크립트 brush 모두다(18.4절 — 등록 순). 붙지 않았거나 숨긴 것도 들어 있다.
    // 저장하지 않는 Actor는 없다. 등록과 해제가 무효로 한다.
    Span<const ObjectHandle> Brushes() const noexcept {
        return brushes_.View();
    }

    // brush가 들고 나거나 붙은 곳, 순서, 바꾸는 종류가 바뀔 때마다 오르는 번호다. 자리와 Sparks
    // 필드는 여기에 들지 않는다.
    uint64 BrushSerial() const noexcept {
        return brushSerial_;
    }

    // 텍스처 패치에 텍스처의 값을 주는 곳이다(15.5절). null이면 텍스처를 읽는 패치를 병합하지
    // 못한다. images는 빌리기만 한다: 없애기 전에 null로 바꾼다.
    //
    // 사용 예(지형 편집 World 서비스):
    //   subsystem->SetPatchImages(&patchImages);
    void SetPatchImages(TerrainPatchImageSource* images) noexcept {
        patchImages_ = images;
    }

    TerrainPatchImageSource* PatchImages() const noexcept {
        return patchImages_;
    }

    // 렌더 자료 예약이다(3.10.3절 TN4c — 병합 예약과 따로 둔다). 처리는 TerrainTools
    // TerrainWorldRenderData::Process다. subsystem이 스스로 예약하는 곳: component가 칸 테이블에
    // 들고 나거나 편집 소스가 바뀌면 그 proxy 전체, NotifyMergedDataChanged면 그 component의
    // heightmap이나 weight다. proxy나 component가 색인에서 빠지면 그 예약도 지운다.
    //
    // 사용 예(병합 바로 뒤):
    //   if (subsystem->HasRenderRequests(guid)) {
    //       auto built = TerrainWorldRenderData::Process(world, guid);
    //   }

    // proxy의 heightmap과 weightmap을 모두 다시 만들게 예약한다. 오류(예약은 그대로다): 지형이
    // 없거나 proxy가 그 지형에 등록돼 있지 않음 NotFound, 할당 실패 OutOfMemory.
    Result<void> RequestRenderData(const Guid& terrainGuid, ObjectHandle proxy) noexcept;

    // component의 heightmap 영역만 갱신하게 예약한다. 오류(예약은 그대로다): 지형이 없거나
    // component가 칸 테이블에 없음 NotFound, 할당 실패 OutOfMemory.
    Result<void> RequestRenderHeightmap(const Guid& terrainGuid, ObjectHandle component) noexcept;

    // component의 weight를 다시 올리게 예약한다(14.7.2절). 배치가 그대로면 내용만 올리고,
    // 바뀌었으면 그 proxy의 weightmap을 다시 만든다. 오류는 RequestRenderHeightmap과 같다.
    Result<void> RequestRenderWeightmap(const Guid& terrainGuid, ObjectHandle component) noexcept;

    // 지형의 렌더 예약을 out에 담고(먼저 비운다) 비운다. proxy 전체 예약이 있으면 그 proxy의
    // component 예약은 버린다. 오류: 지형이 없으면 NotFound, 할당 실패 OutOfMemory(예약은
    // 그대로다).
    Result<void> TakeRenderRequests(const Guid& terrainGuid, TerrainRenderRequests& out) noexcept;

    // 처리하지 못한 예약을 되돌린다. RenderRequestSerial은 올리지 않는다(프레임마다 다시 하지
    // 않고 다음 처리 지점이 한다). 그새 색인에서 빠진 항목은 건너뛴다. 오류: 지형이 없으면
    // NotFound, 할당 실패는 나머지를 되돌린 뒤 OutOfMemory.
    Result<void> RestoreRenderRequests(const Guid& terrainGuid,
                                       const TerrainRenderRequests& requests) noexcept;

    // 지형에 남은 렌더 예약이 있는지다(없는 지형은 거짓). 할당하지 않는다.
    bool HasRenderRequests(const Guid& terrainGuid) const noexcept;

    // 새 렌더 예약이 생길 때마다 커지는 번호다(처음 0). 프레임 처리 지점이 마지막에 처리한 번호와
    // 비교해 새 예약이 있을 때만 처리한다.
    uint64 RenderRequestSerial() const noexcept {
        return renderRequestSerial_;
    }

    // grass map의 입력이 바뀔 때마다 커지는 번호다(처음 0 — 6.8.2절 "에디터에서 만들기").
    // component가 들고 날 때, 병합 결과나 편집 소스가 바뀔 때, component의 렌더 값(머티리얼,
    // 자리)을 다시 보낼 때다. 지형 속성의 편집도 렌더 값을 다시 보낸다. 바뀌지 않았으면 에디터는
    // component를 훑지 않는다.
    //
    // 사용 예:
    //   if (subsystem->GrassInputSerial() != seen_) {
    //       seen_ = subsystem->GrassInputSerial();
    //       ... 모든 component의 생성 키를 견준다 ...
    //   }
    uint64 GrassInputSerial() const noexcept {
        return grassInputSerial_;
    }

    // grass map을 만들 일이 남았음을 알린다(에디터의 TerrainGrassBuilder). 참인 동안
    // WantsEditorFrame이 참이라 화면이 가만히 있어도 프레임이 이어진다.
    void SetGrassMapsPending(bool isPending) noexcept {
        grassMapsPending_ = isPending;
    }

    // 그릴 스크립트 brush나 기다리는 결과가 남았음을 알린다(에디터의 TerrainEditorBrushes).
    // 프레임은 위와 같다.
    void SetBrushesPending(bool isPending) noexcept {
        brushesPending_ = isPending;
    }

    // World 질의다(2.7절 TN2c2b·4.4절 — UE ULandscapeInfo·ALandscapeProxy 질의). 지금 높이 소스는
    // component 편집 소스의 병합 높이라 에디터 데이터 빌드에만 있다(쿠킹 소스와 게임 빌드는 TN3).
    // "지형 정점 공간"은 x·y가 지형 정점 좌표(quad 단위), z가 로컬 높이(cm, Actor scale 전)다
    // (4.4절 TN1f). world와는 TerrainToWorld로 바꾼다.
    //
    // 높이 질의 묶음(component 병합 높이 사본·구멍 칸 — 칸 왼쪽 위 정점의 구멍 layer weight >
    // TerrainHoleWeightThreshold)은 지형마다 첫 질의 때 만들고, 칸 테이블이나 component 편집 소스
    // (SetEditData·ResetEditData)이 바뀌면 버린다. 병합 결과를 고쳤으면 NotifyMergedDataChanged로
    // 알린다(안 하면 옛 사본 값으로 답한다). 묶음에서 빠진 component(편집 소스 없음·평면 길이
    // 틀림·빌릴 수 없음)는 묶음을 만들 때 Warning으로 알린다. 묶음을 만들 때 component를 빌리므로
    // 질의 함수는 const가 아니다(Borrow는 겹칠 수 있어 terrain component의 With 안에서 불러도
    // 된다).
    //
    // 사용 예:
    //   if (auto z = subsystem->HeightAtLocation(guid, Vec3d(1200.0, 350.0, 0.0))) {
    //       actor.SetHeight(*z);   // world Z(cm)
    //   }
    //   if (auto hit = subsystem->RayCast(guid, eye, forward, 100000.0)) {
    //       brush.Move(hit->position);
    //   }
    //
    // 지형이 없거나 점을 가진 component가 없으면 비움이다(오류 아님). 계약 위반(assert)은
    // TerrainHeightQuery와 같다(비유한 좌표, 0·비유한 방향, 음수·NaN maxDistance).

    // 지형 정점 공간 → world 변환이다(UE LandscapeActorToWorld): 주인(없으면 region 목록 첫
    // 항목) root의 world 변환에서 이동만 TransformVector((−sectionBase.x, −sectionBase.y, 0))만큼
    // 옮긴다. 지형이 없으면 비움, root를 읽지 못하면 Warning과 비움.
    // 예: const Vec3d world = subsystem->TerrainToWorld(guid)->TransformPoint(Vec3d(x, y, h));
    Optional<Transform> TerrainToWorld(const Guid& terrainGuid) noexcept;

    // 정수 정점의 로컬 높이(cm)다.
    Optional<float> SampleHeight(const Guid& terrainGuid, IntVec2 vertex) noexcept;

    // 칸 삼각형 보간 로컬 높이(cm)다(대각선 (x, y)–(x + 1, y + 1), 구멍 칸도 값을 준다).
    Optional<double> SampleHeightAt(const Guid& terrainGuid, double x, double y) noexcept;

    // 같은 삼각형의 world 단위 법선이다(frame scale을 적용한 법선을 frame 회전으로 돌린다).
    Optional<Vec3d> SampleNormalAt(const Guid& terrainGuid, double x, double y) noexcept;

    // world 점을 frame 역변환한 로컬 (x, y)의 표면 점(로컬 z = 보간 높이)의 world Z(cm)다(UE
    // GetHeightAtLocation — 지형 로컬 위쪽 축을 따른 투영이라 기울인 지형에서는 world 수직선 위의
    // 점이 아니고 UE와도 값이 다르다, 2.7절). frame 역변환이 안 되면(0 scale) Warning과 비움.
    Optional<double> HeightAtLocation(const Guid& terrainGuid, const Vec3d& worldLocation) noexcept;

    // world ray worldOrigin + t · worldDirection(t ∈ [0, maxDistance])과 가장 가까운 지형
    // 삼각형의 교차다. 양면이고 구멍 칸은 holes대로 지나가거나 막힌다. maxDistance는 +Inf일 수
    // 있다. frame 역변환이 안 되면 Warning과 비움.
    Optional<TerrainWorldRayHit>
    RayCast(const Guid& terrainGuid, const Vec3d& worldOrigin, const Vec3d& worldDirection,
            double maxDistance, TerrainRayHoles holes = TerrainRayHoles::PassThrough) noexcept;

    // 점(지형 정점 공간)의 칠 weight(0–1)다: 칸 네 정점 weight의 쌍선형 보간(UE
    // GetLayerWeightAtLocation). 그 component에 그 layer가 없으면 0, 점을 가진 component가 없으면
    // 비움, 그 component의 weight 평면을 읽지 못하면 Warning과 비움. null layerInfo는 계약
    // 위반(assert)이다.
    // 예: const float grass = subsystem->GetLayerWeightAt(guid,
    // grassLayerId, 10.5, 3.0).ValueOr(0.0f);
    Optional<float> GetLayerWeightAt(const Guid& terrainGuid, const AssetId& layerInfo, double x,
                                     double y) noexcept;

    // component의 병합 결과를 고쳤다는 알림이다(TN2d 병합·도구가 부른다). Heightmap이면 높이
    // 사본을 다시 복사하고 높이 범위를 다시 구하며, Weightmap이면 구멍 칸을 다시 구한다. 그
    // component를 더는 읽을 수 없거나 묶음에서 빠졌던 component면 묶음을 버린다(다음 질의가 다시
    // 만든다). 묶음이 없으면 할 일이 없다. 그 component의 With 안에서 불러도 된다.
    //
    // 예(도구가 병합 높이를 고친 뒤 — 그 component를 빌린 채):
    //   (void)world.With<TerrainComponent>(handle, [&](TerrainComponent& component) noexcept {
    //       component.EditData()->merged.heights[vertex] = height;
    //       return subsystem->NotifyMergedDataChanged(guid, handle, TerrainMergeKind::Heightmap);
    //   });
    //
    // 오류: 지형이 없거나 component가 그 지형 칸 테이블에 없으면 NotFound(World API 밖 파괴로
    // 사라진 component도 — 정리한다), kind가 None이거나 모르는 마커이거나 Collision이 들어 있으면
    // InvalidArgument(충돌은 질의 묶음이 읽지 않는다 — 4.6절 5), component를 빌리지
    // 못하면 그 오류(묶음은 버린다), 사본 임시 배열 할당 실패는 OutOfMemory(묶음은 버린다).
    Result<void> NotifyMergedDataChanged(const Guid& terrainGuid, ObjectHandle component,
                                         TerrainMergeKind kind) noexcept;

    // 지형의 바닥(높이나 구멍)이 바뀌었다는 알림이다(6.7절). 땅 위에 놓은 것을 다시 붙이는 쪽이
    // 받는다. 에디터의 병합 처리기가 획의 끝, undo, redo, 그 밖의 병합 뒤에 지형마다 한 번
    // 부른다. 획을 끄는 동안에는 부르지 않는다. 받을 때 병합이 끝나 있어 질의는 새 높이를 준다.
    //
    // 지형을 옮긴 것과 지형 전체를 지운 것은 알리지 않는다: 바닥 Actor의 이동과 파괴로 다룬다.
    // 받는 쪽은 알림 안에서 지형을 고치지 않는다.
    //
    // 사용 예:
    //   auto added = subsystem->OnHeightsChanged().TryAddRaw(this, &Snapper::OnGroundChanged);
    //   if (!added) { return added.Error(); }
    //   handle_ = added.Value();
    //   void Snapper::OnGroundChanged(const TerrainHeightsChange& change) noexcept {
    //       if (change.kind == TerrainHeightsChangeKind::Restored) { return; }
    //       for (const TerrainHeightsArea& area : change.areas) { SnapIn(change.terrainGuid, area);
    //       }
    //   }
    //
    // 수명: 받는 쪽은 사라지기 전에 OnHeightsChanged().Remove(handle_)로 뺀다. 게임 스레드
    // 전용이다.
    MulticastDelegate<void(const TerrainHeightsChange&)>& OnHeightsChanged() noexcept {
        return heightsChanged_;
    }

    // 크기 바꾸기(ResizeTerrain)가 지형을 새 GUID의 지형으로 바꿨다는 알림이다(8.9.8절). 땅 위에
    // 놓은 것을 옛 지형에 묶어 둔 쪽이 새 지형에 잇는다. 이것이 없으면 옛 지형이 지워진 것으로만
    // 보인다.
    //
    // 새 지형을 놓고 전체 병합을 요청한 뒤에 한 번 부른다. 병합은 아직이라 높이는 묻지 않는다.
    // 병합이 끝나면 OnHeightsChanged가 새 GUID로 온다. undo와 redo에서는 부르지 않는다: 받는 쪽이
    // 고친 것은 그 Transaction의 단계로 함께 돌아온다. 부른 쪽이 나중에 Transaction을 취소할 수
    // 있으므로, 받는 쪽은 모아 두었다가 닫을 때 쓴다.
    //
    // 사용 예:
    //   auto added = subsystem->OnTerrainReplaced().TryAddRaw(this, &Snapper::OnReplaced);
    //   void Snapper::OnReplaced(const TerrainReplacement& change) noexcept {
    //       (void)replaced_.TryPushBack(change);
    //   }
    //
    // 수명과 스레드: OnHeightsChanged와 같다.
    MulticastDelegate<void(const TerrainReplacement&)>& OnTerrainReplaced() noexcept {
        return terrainReplaced_;
    }
#endif

private:
    friend class TerrainProxy;
    friend class TerrainCollisionComponent;
    friend class TerrainComponent;
    friend class TerrainGrassSystem;
    friend class TerrainPolyteSystem;
#if ROCKS_WITH_EDITOR_DATA
    friend class TerrainBrush;
    friend class TerrainPatchComponent;
    friend class TerrainSplineMeshesActor;

    // spline 메시의 Actor를 넣고 뺀다. 자리를 못 잡으면 Error 로그를 남기고 넣지 않는다.
    void RegisterSplineMeshes(const TerrainSplineMeshesActor& actor) noexcept;
    void UnregisterSplineMeshes(const TerrainSplineMeshesActor& actor) noexcept;

    // 패치를 넣고 뺀다. 자리를 못 잡으면 Error 로그를 남기고 넣지 않는다.
    void RegisterPatch(const TerrainPatchComponent& patch) noexcept;
    void UnregisterPatch(const TerrainPatchComponent& patch) noexcept;
    void NotePatchWantsLayer(const TerrainPatchComponent& patch) noexcept;

    void NotePatchChanged() noexcept {
        ++patchSerial_;
    }

    // brush를 넣고 뺀다. 자리를 못 잡으면 Error 로그를 남기고 넣지 않는다.
    void RegisterBrush(const TerrainBrush& brush) noexcept;
    void UnregisterBrush(const TerrainBrush& brush) noexcept;

    void NoteBrushChanged() noexcept {
        ++brushSerial_;
    }
#endif

    // proxy를 등록한다(TerrainProxy::OnFrameworkComponentsRegistered — proxy를 빌린 채). GUID
    // null은 등록하지 않는다. 크기가 다르면 Error 로그와 함께 등록하지 않는다. 에디터 데이터
    // 빌드에서는 주인과 region이 둘 다 등록되는 순간 region을 맞춘다(2.7절).
    void RegisterProxy(TerrainProxy& proxy) noexcept;
    void UnregisterProxy(TerrainProxy& proxy) noexcept;

    // component를 넣고 뺀다(TerrainComponent의 OnRegister 끝·OnUnregister 처음). proxy가 등록돼
    // 있지 않으면 아무것도 하지 않는다.
    void RegisterComponent(TerrainComponent& component) noexcept;
    void UnregisterComponent(TerrainComponent& component) noexcept;

    // component의 grass map이나 grass 종류 테이블이 바뀌었다(TerrainComponent가 부른다). 색인에
    // 없으면 할 일이 없다: 등록할 때 읽는다.
    void ComponentGrassChanged(const TerrainComponent& component) noexcept;

    // component가 렌더 값을 다시 보낸다(머티리얼이나 자리가 바뀌었을 수 있다). TerrainComponent가
    // 부른다.
    void ComponentRenderValuesChanged(const TerrainComponent& component) noexcept {
#if ROCKS_WITH_EDITOR_DATA
        ++grassInputSerial_;
#endif
        ComponentRenderStateChanged(component);
    }

    // component의 Render 상태가 생기거나 사라졌다(보이기, 그림자 같은 그리기 설정). grass의 입력은
    // 아니다. 색인에 없으면 할 일이 없다: 들어올 때 새 번호를 준다.
    void ComponentRenderStateChanged(const TerrainComponent& component) noexcept;

    // Polyte 메시에 이어진 component의 custom primitive data가 바뀌었다. 다음 Tick에 메시에 옮긴다.
    void ComponentCustomPrimitiveDataChanged(const TerrainComponent& component) noexcept;

    // proxy의 머티리얼 값 하나가 바뀌었다(TerrainProxy가 부른다). canApply면 메시의 머티리얼에 바로
    // 넣고, 아니면 새로 만들게 한다.
    void ProxyMaterialParameterChanged(ObjectHandle proxy,
                                       const TerrainMaterialParameterValue& value, bool canApply,
                                       uint64 previousRevision, uint64 revision) noexcept;

    bool HasBrushesPending() const noexcept {
#if ROCKS_WITH_EDITOR_DATA
        return brushesPending_;
#else
        return false;
#endif
    }

    bool HasGrassMapsPending() const noexcept {
#if ROCKS_WITH_EDITOR_DATA
        return grassMapsPending_;
#else
        return false;
#endif
    }

    // LOD 콘솔 변수가 바뀌었으면 모든 지형의 렌더 값을 다시 보낸다.
    void RefreshLodConsole(World& world) noexcept;

    // 충돌 component를 충돌 칸 테이블에 넣고 뺀다(TerrainCollisionComponent의 OnRegister 끝·
    // OnUnregister 처음 — 4.6절 1). proxy가 등록돼 있지 않으면 아무것도 하지 않는다.
    void RegisterCollisionComponent(TerrainCollisionComponent& component) noexcept;
    void UnregisterCollisionComponent(TerrainCollisionComponent& component) noexcept;

    // 주인의 LOD 그룹 키와(에디터 데이터 빌드) 칠 layer 사용 테이블이 바뀌었을 수
    // 있다(TerrainProxy의 편집·undo 뒤). proxy가 그 색인의 주인일 때만 고친다.
    void RefreshOwnerSettings(TerrainProxy& proxy) noexcept;

    // 등록된 proxy의 색인 GUID와 칸 테이블에 넣은 그 proxy component 수다(component 등록이 주인을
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
    // 충돌 칸 테이블의 넣기·빼기다(같은 칸 두 번·배수 아닌 sectionBase는 Error 로그와 함께 넣지
    // 않는다).
    void AddCollisionComponent(TerrainInfo& info, ObjectHandle proxy, ObjectHandle component,
                               IntVec2 sectionBase) noexcept;
    void RemoveCollisionComponent(TerrainInfo& info, ObjectHandle component) noexcept;
    // 지형 정점 공간 → world 변환이다(TerrainToWorld와 충돌 질의가 쓴다 — 사라진 proxy는 정리하고
    // 한 번 더 찾는다, 빌리기·root 읽기 실패는 Warning과 비움).
    Optional<Transform> FrameOf(TerrainInfo& info) noexcept;
    // 충돌 질의의 공통 앞부분이다: frame·지형 로컬 점·칸 키의 충돌 component를 찾는다(없으면 거짓).
    struct CollisionQueryTarget {
        Transform frame;
        Vec3d local;
        IntVec2 key{};
        ObjectHandle component{};
        int32 componentSizeQuads = 0;
    };
    bool FindCollisionQueryTarget(const Guid& terrainGuid, const Vec3d& worldLocation,
                                  CollisionQueryTarget& out) noexcept;
    // RenderHeightmap과 RenderWeightmaps의 공통 몸이다. layers가 비면 높이다. wanted의 대상과 높이
    // 채널은 부르는 쪽이 채운다.
    Result<void> RenderToTarget(const Guid& terrainGuid, SceneTerrainTarget& wanted,
                                Span<const Name> layers, const TerrainTargetArea& area) noexcept;
    // 구멍 layer이거나 주인의 targetLayers에 있는 이름인지다.
    bool IsKnownTargetLayer(TerrainInfo& info, Name layer) noexcept;
#if ROCKS_WITH_EDITOR_DATA
    // 주인과 region 하나를 맞춘다(에디터 World만 — 2.7절). 둘 중 등록 hook 안에서 빌린 쪽은
    // 참조로, 나머지는 handle로 빌린다. 값이 바뀌면 region을 info의 재저장 목록에 넣는다.
    void SyncRegion(TerrainInfo& info, Terrain* borrowedOwner, ObjectHandle owner,
                    TerrainRegion* borrowedRegion, ObjectHandle region) noexcept;
    // proxy 전체 예약을 넣는다(있으면 무동작). 번호는 올리지 않는다.
    static Result<void> AddRenderProxy(TerrainInfo& info, ObjectHandle proxy) noexcept;
    // component가 칸 테이블에 있으면 requests에 넣고 번호를 올린다. requests는 그 info의 component
    // 예약 집합(renderComponents_·renderWeights_)이다.
    Result<void> RequestRenderComponent(const Guid& terrainGuid, ObjectHandle component,
                                        HashSet<ObjectHandle> TerrainInfo::* requests) noexcept;
    // subsystem 안에서 거는 예약이다(번호를 올린다). 할당에 실패하면 Error다.
    void ReserveRenderData(TerrainInfo& info, ObjectHandle proxy) noexcept;
    // component의 병합 결과가 바뀌었다(새 MergedRevision을 준다).
    void NoteMerged(TerrainInfo& info, ObjectHandle component) noexcept;
    void ReserveRenderComponent(TerrainInfo& info, HashSet<ObjectHandle>& requests,
                                ObjectHandle component) noexcept;
    void FinishRenderReserve(const TerrainInfo& info, const Result<void>& added) noexcept;
    // 칠 layer 사용 테이블을 주인 targetLayers로 다시 만든다(owner가 null이면 비운다).
    void RebuildLayers(TerrainInfo& info, const TerrainProxy* owner) noexcept;
    // 비운 테이블을 owner의 targetLayers로 채운다.
    void FillLayers(TerrainInfo& info, const TerrainProxy& owner) noexcept;

    // 편집 소스에 읽힌 남은 병합을 예약으로 옮긴다. component가 색인에 없으면 그대로 둔다.
    void TakeSavedPendingMerge(TerrainInfo& info, TerrainComponent& component) noexcept;
    // 색인에서 뺄 component의 예약을 편집 소스에 되돌린다.
    void KeepPendingMerge(const TerrainInfo& info, TerrainComponent& component) noexcept;

    // component의 편집 소스가 바뀌었다(TerrainComponent::SetEditData·ResetEditData — 그
    // component가 든 지형의 질의 묶음을 버린다).
    void ComponentEditDataReplaced(TerrainComponent& component) noexcept;
    // 질의 함수가 쓰는 지형의 높이 질의 묶음이다(없으면 만든다). 지형이 없거나 만들기가 실패하면
    // (Error 로그) nullptr이다. info 포인터는 정리로 바뀌지 않는다.
    const TerrainHeightQuery* EnsureHeightQuery(TerrainInfo& info) noexcept;
    // 묶음을 한 번 만들어 본다. World API 밖 파괴로 사라진 component를 만나면 거짓(부르는 쪽이
    // 정리하고 다시 부른다).
    bool BuildHeightQuery(TerrainInfo& info) noexcept;
    // 묶음의 component 사본을 다시 복사한다(알림이 묶음이 있을 때 부른다). 묶음에 없었거나 읽을 수
    // 없게 됐으면 묶음을 버린다.
    Result<void> RefreshQueryCopy(TerrainInfo& info, const TerrainComponent& component,
                                  TerrainMergeKind kind) noexcept;
#endif

    World* world_ = nullptr;
    // 마지막으로 본 LOD 콘솔 변수 값이다.
    TerrainLodConsoleValues lodConsole_;
    // LOD 그룹의 공동 격자다. 지형 색인과 따로 둔다: component Render 상태는 proxy 등록보다 먼저
    // 생기고 proxy 해제보다 늦게 사라진다(3.10.2절).
    TerrainLodGroups lodGroups_;
    TerrainGrassSystem grass_;
    TerrainPolyteSystem polyte_;
    // 지형이 어떻게 그려지는지에 드는 값이 바뀔 때마다 오른다: proxy와 component의 들고 남, 병합
    // 결과, 렌더 값, polyteGroups. component마다의 마지막 번호가 TerrainInfo::RenderRevision이다.
    uint64 renderInputSerial_ = 0;
#if ROCKS_WITH_EDITOR_DATA
    uint64 renderRequestSerial_ = 0;
    // spline layer와 spline 메시의 요청이 함께 쓴다.
    uint64 splineRequestSerial_ = 0;
    Array<ObjectHandle> splineMeshActors_{TerrainAllocator()};
    Array<ObjectHandle> patches_{TerrainAllocator()};
    Array<ObjectHandle> patchesWantingLayer_{TerrainAllocator()};
    uint64 patchSerial_ = 0;
    TerrainPatchImageSource* patchImages_ = nullptr;
    Array<ObjectHandle> brushes_{TerrainAllocator()};
    uint64 brushSerial_ = 0;
    uint64 restoredMergeSerial_ = 0;
    uint64 grassInputSerial_ = 0;
    // 마지막으로 준 병합 번호다(TerrainInfo::MergedRevision).
    uint64 mergedRevision_ = 0;
    bool grassMapsPending_ = false;
    bool brushesPending_ = false;
#endif
    // GUID 순이다(GuidLess — 순회가 결정적).
    Array<UniquePtr<TerrainInfo>> infos_{TerrainAllocator()};
    HashMap<ObjectHandle, ProxyEntry> proxies_{TerrainAllocator()};
#if ROCKS_WITH_EDITOR_DATA
    // 마지막으로 만든 색인의 번호다(TerrainInfo::Serial).
    uint64 lastInfoSerial_ = 0;
    MulticastDelegate<void(const TerrainHeightsChange&)> heightsChanged_{TerrainAllocator()};
    MulticastDelegate<void(const TerrainReplacement&)> terrainReplaced_{TerrainAllocator()};
#endif
};

} // namespace rocks

// TerrainTools와 TerrainEditor가 GetSubsystem<TerrainWorldSubsystem>()으로 찾으므로 모듈 사이에
// 같은 키를 export한다(World/Subsystem.h SubsystemKeyOf).
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::TerrainWorldSubsystem, ROCKS_TERRAIN_API)
