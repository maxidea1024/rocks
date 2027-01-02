#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <MaterialSchema/MaterialParameterType.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <World/Materials/SceneMaterialRef.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Materials/RuntimeMaterialStore.h>
#include <WorldIntegration/Materials/SlotHandleHash.h>
#include <WorldIntegration/Materials/RuntimeMaterialValue.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>

namespace rocks::material {

struct MaterialParameterInfo;

} // namespace rocks::material

namespace rocks {

class NamePool;
class RenderSceneResources;
struct RenderResourceSwap;

// 런타임 머티리얼의 렌더 쪽 사본이다(Docs/Design/Terrain 14.4.1절 TNR1c1 — UE
// FMaterialInstanceResource). 장면 연결마다 하나이고, 연결이 MaterialRenderCache와 같은 방식
// (Acquire·Release·Find)으로 쓴다.
//
// - 부모 에셋을 자원(RenderSceneResources)으로 잡고, 부모 파라미터 테이블에 저장소의 값을 덮은 값
//   사본을 만든다. 렌더 lane이 packet을 적용하며 사본을 읽으므로 사본은 만든 뒤 바뀌지 않는다. 값이
//   바뀌면 새 사본을 만들고, 받아들여진 옛 사본은 새 것이 받아들여진 뒤의 lane 마커가 도달하면
//   놓는다(렌더러에 간 텍스처도 그때까지 잡는다).
// - 부모의 텍스처 파라미터마다 런타임 텍스처 칸 하나를 부모 텍스처 테이블 뒤에 붙인다(부모
//   테이블의 한 칸을 여러 파라미터가 함께 쓸 수 있어 그 칸을 바꾸지 않는다). 값이 없는 칸은
//   null이고 아무도 가리키지 않는다. 가상 텍스처 파라미터도 같은 식으로 칸을 붙인다. 에셋의 id라
//   읽기를 기다리지 않는다.
// - 처음에는 정한 텍스처가 모두 읽힐 때까지 WaitingTextures다. 그 뒤에 바꾼 텍스처는 읽힐 때까지
//   그 칸만 앞 텍스처를 쓰고 다른 값은 기다리지 않는다. 읽기 실패(Warning)·셰이더와 다른
//   차원(Error)이면 앞 텍스처를 그대로 쓴다. 앞 텍스처가 삽입 텍스처면 부모 텍스처를 쓴다(주인이
//   값을 바꾸고 바로 놓을 수 있다).
// - 부모가 준비될 때 없는 이름·다른 종류의 값은 값마다 Warning 한 번을 남기고 뺀다.
// - 부모가 Failed면 Failed다.
// - 부모나 텍스처를 고쳐 저장해 새 판이 오면(NoteRefreshed) 새 판으로 사본을 다시 만든다. 렌더러에
//   없는 사본은 그때 바로 버린다. 렌더러에 있는 앞 사본은 옛 판의 artifact와 텍스처를 빌리므로,
//   렌더러가 새 사본을 받을 때까지 HasPendingRefresh가 참이고 연결이 옛 판을 놓지 않는다. 연결이 새
//   판의 교체를 미루는 동안(SVT 준비) 바뀐 값은 렌더러에 있는 옛 판의 배치로 만들어
//   준다(PrepareHeldValues).
//
// 사용 예(장면 연결):
//   cache.AttachStore(world.RuntimeMaterials(), names);
//   (void)cache.Acquire(id);
//   cache.Update();                         // 프레임마다, packet을 만들기 전
//   if (cache.HasUnsentValues(id)) { ... Find(id, info)의 desc로 materialUpdates를 채운다 ... }
//   cache.MarkSent(id);                     // packet이 받아들여졌다
//   if (cache.HasUnmarkedRetired()) { cache.MarkRetired(lane.PostMarker().Value()); }
//   cache.ReleaseReached(lane);
//
// 스레드: 게임 lane 전용이다. 수명: resources는 이 객체보다 오래 산다. 저장소는 DetachStore까지
// 산다.
class ROCKS_WORLDINTEGRATION_API RuntimeMaterialRenderCache {
public:
    RuntimeMaterialRenderCache(Allocator& allocator, RenderSceneResources& resources) noexcept;
    // 남은 항목의 부모·텍스처 사용자를 놓는다(렌더 lane이 멈춘 뒤다).
    ~RuntimeMaterialRenderCache() noexcept;

    RuntimeMaterialRenderCache(const RuntimeMaterialRenderCache&) = delete;
    RuntimeMaterialRenderCache& operator=(const RuntimeMaterialRenderCache&) = delete;

    // 값 저장소를 잇고 뗀다. names는 로그에 파라미터 이름을 적을 때만 쓴다(null 가능). 뗀 저장소의
    // 항목은 놓일 때까지 마지막 값으로 남는다. 오류: 할당 실패.
    Result<void> AttachStore(const RuntimeMaterialStore& store, NamePool* names) noexcept;
    void DetachStore(const RuntimeMaterialStore& store) noexcept;

    // 사용자를 하나 더한다. 첫 사용자면 부모를 요청하고 이미 준비됐으면 바로 사본을 만든다. 오류:
    // 이은 저장소에 없는 번호 NotFound, 부모 요청 오류, 할당 실패. kind는
    // MaterialRenderCache::Acquire와 같다. Unmeasured인 사용자가 있는 동안 부모도 그 종류로 하나 더
    // 잡고, 이 머티리얼이 바꾼 텍스처의 모든 mip을 요구한다.
    Result<void> Acquire(RuntimeMaterialId id,
                         MaterialUserKind kind = MaterialUserKind::Unmeasured) noexcept;
    // 사용자를 하나 뺀다. 0이면 사본·텍스처·부모를 모두 놓는다. 그 머티리얼을 렌더러에서 지운
    // packet 뒤의 lane 마커가 도달한 다음에 부른다(보낸 적이 없으면 바로). 모르는 번호는
    // 무동작이다. kind는 Acquire에 준 것이다. 그 종류의 사용자가 없으면 Error 로그를 남기고 빼지
    // 않는다. 다른 사용자가 남아 있으면 바로 불러도 된다.
    void Release(RuntimeMaterialId id,
                 MaterialUserKind kind = MaterialUserKind::Unmeasured) noexcept;
    // 마지막 ClearTextureChanges 뒤에 쓰는 텍스처(MaterialRenderInfo::textureAssets)나 읽는
    // 배율(textureScales)이 바뀐 머티리얼이 있는지와, id가 그런지다. 처음 준비된 것도 바뀐 것이다.
    // 장면이 텍스처의 사용 기록을 고치는 데 쓴다(Docs/Design/TextureStreaming 5.7.4절).
    bool HasTextureChanges() const noexcept {
        return hasTextureChanges_;
    }
    bool HaveTexturesChanged(RuntimeMaterialId id) const noexcept;
    void ClearTextureChanges() noexcept;

    // 부모·텍스처 준비와 저장소의 새 값을 반영한다. packet을 만드는 중에는 부르지 않는다(desc가
    // 바뀐다).
    void Update() noexcept;
    bool Find(RuntimeMaterialId id, MaterialRenderInfo& out) const noexcept;
    // Find가 주는 사본의 번호다. 새 사본을 만들 때마다 오르고 캐시 안에서 겹치지 않는다. 사본이
    // 없거나 모르는 번호면 0이다. MarkSent를 부르지 않는 쪽(UI 에셋 브러시)이 값이 바뀐 것을 안다.
    uint64 ValuesRevision(RuntimeMaterialId id) const noexcept;
    // 부모 에셋이다(모르는 번호면 null id — 로그용).
    AssetId ParentOf(RuntimeMaterialId id) const noexcept;
    // 이 머티리얼을 쓰다 만난 problem을 처음 알리는가다(RuntimeMaterialStore::NoteReported). 그릴
    // 때마다 새로 만드는 값의 사본도 원본의 것으로 센다. 부르는 쪽의 번호는 ExternalProblemBit를
    // 켜고 1 << 63을 끈다(이 캐시가 적는 번호와 겹치지 않는다). 저장소가 떨어졌으면 참이다.
    bool NoteReported(RuntimeMaterialId id, uint64 problem) const noexcept;
    static constexpr uint64 ExternalProblemBit = 1ull << 62;
    // parameter를 type 값으로 바꿀 수 있는지다. 장면이 아직 쓰지 않는 머티리얼은 부모 에셋에
    // 묻는다. 부모가 준비되기 전이면 알 수 없어 성공이다. 오류: 없는 파라미터 NotFound, 종류가
    // 다르면 TypeMismatch, 이름이 둘 이상이면 InvalidArgument, 다른 pool의 이름 WrongContext.
    Result<void> Check(RuntimeMaterialId id, const RuntimeMaterialParameter& parameter,
                       material::MaterialParameterType type) const noexcept;
    // 부모의 그 파라미터다(바꾸지 않은 값을 읽을 때). 다음 Update·Release까지 유효하다. 오류:
    // 부모가 준비되기 전이거나 아무도 부모를 요청하지 않았음, 모르는 번호 NotReady, 나머지는
    // Check와 같다.
    Result<const material::MaterialParameterInfo*>
    ParentParameter(RuntimeMaterialId id, const RuntimeMaterialParameter& parameter,
                    material::MaterialParameterType type) const noexcept;
    // 부모의 그 텍스처 파라미터가 가리키는 에셋이다(텍스처 없음이면 null). 오류: ParentParameter와
    // 같다.
    Result<AssetId> ParentTextureAsset(RuntimeMaterialId id,
                                       const RuntimeMaterialParameter& parameter) const noexcept;
    // 부모의 그 가상 텍스처 파라미터가 가리키는 에셋이다(없으면 null). 오류: ParentParameter와
    // 같다.
    Result<AssetId> ParentVirtualTexture(RuntimeMaterialId id,
                                         const RuntimeMaterialParameter& parameter) const noexcept;
    // 그 파라미터에 그려지는 저장소 값이다(바꾼 값이 없으면 null). 이름으로 적은 값과 키로 적은 값
    // 가운데 마지막에 적은 쪽이고, 종류가 달라 그리지 않는 값은 뺀다. 글꼴 파라미터에 그런 값이
    // 없으면 글꼴 페이지다(RuntimeMaterialStore::SetFontPage). 수명은
    // RuntimeMaterialStore::Find와 같다. 오류: ParentParameter와 같다.
    Result<const RuntimeMaterialValue*>
    AppliedValue(RuntimeMaterialId id, const RuntimeMaterialParameter& parameter,
                 material::MaterialParameterType type) const noexcept;

    // 지금 사본을 렌더러가 아직 받지 않았는가다.
    bool HasUnsentValues(RuntimeMaterialId id) const noexcept;
    // 지금 사본을 실은 packet(추가나 값 교체)이 받아들여졌다.
    void MarkSent(RuntimeMaterialId id) noexcept;
    // 렌더러가 그 머티리얼을 지웠고 지운 packet의 lane 마커도 도달했다. 다른 사용자(UI)가 남아
    // 사본을 계속 쓸 때, 렌더러가 빌리던 사본을 놓고 옛 판을 더 붙잡지 않게 한다. 모르는 번호는
    // 무동작이다.
    void MarkRemoved(RuntimeMaterialId id) noexcept;
    // 통째 교체를 기다리는 동안 보낼 값이다: 렌더러에 있는 판의 배치에 저장소의 지금 값을 넣는다.
    // 보낼 것이 없으면 null이다. 다음 PrepareHeldValues·Update·MarkSent·Release까지 유효하다.
    // 할당에 실패하면 Error를 한 번 남기고 null이며 다음에 다시 만든다.
    //
    // 사용 예(장면 연결 — 교체를 이번 packet에 싣지 못했을 때):
    //   if (const render::RenderMaterialDesc* desc = cache.PrepareHeldValues(id)) {
    //       ... desc의 parameters·textures로 materialUpdates를 채운다 ...
    //   }
    //   cache.MarkHeldValuesSent(id);        // 받아들여졌다
    const render::RenderMaterialDesc* PrepareHeldValues(RuntimeMaterialId id) noexcept;
    // 마지막 PrepareHeldValues가 준 값이다. 새로 만들지 않으므로, 준비가 성공한 뒤 packet을 채울
    // 때는 할당에 실패하지 않는다. 보낼 것이 없으면 null이고 수명은 PrepareHeldValues와 같다.
    const render::RenderMaterialDesc* HeldValues(RuntimeMaterialId id) const noexcept;
    void MarkHeldValuesSent(RuntimeMaterialId id) noexcept;
    // 마커를 달아야 할 옛 사본이 있는가다.
    bool HasUnmarkedRetired() const noexcept {
        return unmarkedRetired_ != 0;
    }

    void MarkRetired(render::LaneMarker marker) noexcept;
    // lane이 멈췄다 — 마커 없는 옛 사본을 바로 놓는다.
    void DropUnmarkedRetired() noexcept;
    // 마커가 도달한 옛 사본을 놓는다.
    void ReleaseReached(const render::RenderLane& lane) noexcept;

    // texture를 가리키는 칸이나 아직 놓지 않은 사본이 있는가다. 삽입 텍스처를 회수하기 전에 묻는다.
    // 저장소에 적혔지만 아직 반영하지 않은 값은 RuntimeMaterialStore::UsesLaneTexture가 본다.
    bool UsesLaneTexture(render::RenderHandle texture) const noexcept {
        return laneUsers_.Find(texture.slot) != nullptr;
    }

    // 삽입 텍스처의 내용이 바뀌었다(지형 weightmap에 칠함). 다음 Update가 그 텍스처를 보이는
    // 머티리얼만 새 사본으로 다시 보내, 렌더러가 캐시한 그림자와 voxel을 다시 만들게 한다. 아무도
    // 쓰지 않는 텍스처면 무동작이다. 할당하지 않는다.
    void NoteLaneTextureContent(render::RenderHandle texture) noexcept;

    // 에셋의 새 판이 보이게 됐다(RenderSceneResources::PublishNext 바로 뒤, Update 전). 바뀐
    // 부모·텍스처를 쓰는 머티리얼을 다음 Update가 다시 만든다. 실패했던 부모가 살아났으면 다시
    // 연다. 할당하지 않는다.
    void NoteRefreshed(const RenderResourceSwap& swap) noexcept;
    // 새 판으로 사본을 다시 만들어야 하는데 아직 만들지 못했는가다(할당 실패 — 렌더러에 보내지
    // 않는다).
    bool IsRebuildPending(RuntimeMaterialId id) const noexcept;
    // Find가 주는 사본이 저장소의 지금 값인가다. 화면은 텍스처를 읽는 동안 앞 텍스처를 계속 쓰므로,
    // 지금 값으로 그린 것만 받는 쪽(지형 grass map)이 묻는다. 오류: 텍스처를 읽는 중이거나 사본을
    // 아직 만들지 못했으면 NotReady, 정한 텍스처를 쓸 수 없어 앞 텍스처가 남았으면
    // DependencyFailed, 모르는 번호는 NotFound.
    Result<void> CheckLatest(RuntimeMaterialId id) const noexcept;
    // 렌더러가 옛 판을 빌린 사본을 아직 쓰는 머티리얼이 있는가다. 그동안 옛 판을 놓으면 안 된다.
    bool HasPendingRefresh() const noexcept;

    uint32 Count() const noexcept {
        return static_cast<uint32>(entries_.Count());
    }

private:
    struct Snapshot;
    struct Cell;
    struct Layout;
    struct Entry;

    struct AttachedStore {
        const RuntimeMaterialStore* store = nullptr;
        NamePool* names = nullptr;
    };

    // 삽입 텍스처 하나의 사용이다.
    struct LaneTexture {
        // 칸과 사본의 사용 수다.
        uint32 users = 0;
        // 지난 Update 뒤에 내용이 바뀌었다.
        bool contentChanged = false;
    };

    const AttachedStore* StoreOf(RuntimeMaterialId id) const noexcept;
    Entry* FindEntry(RuntimeMaterialId id) noexcept;
    const Entry* FindEntry(RuntimeMaterialId id) const noexcept;
    void UpdateEntry(Entry& entry) noexcept;
    // 내용이 바뀐 삽입 텍스처를 보이는 항목의 번호를 올린다.
    void ApplyLaneContentChanges() noexcept;
    // 부모가 준비됐다: 부모 테이블 사본과 텍스처 칸을 만든다.
    Result<void> Open(Entry& entry, const MaterialRenderInfo& parent) noexcept;
    void Fail(Entry& entry, ErrorCode error) noexcept;
    // 다시 할 실패를 한 번 알린다.
    void ReportRetry(Entry& entry, ErrorCode error) noexcept;
    // 앞 부모 판의 칸이 보이던 텍스처를 같은 파라미터의 새 칸으로 옮긴다. copies면 앞 칸도 그대로
    // 두고 사용자를 하나 더 잡는다. 오류: 텍스처 사용자를 잡지 못함.
    Result<void> CarryCells(Entry& entry, const MaterialRenderInfo& parent, Array<Cell>& cells,
                            bool copies) noexcept;
    void DropCells(Array<Cell>& cells) noexcept;
    // 렌더러에 있던 옛 배치와 그것으로 만든 보내지 않은 사본을 놓는다.
    void DropKept(Entry& entry) noexcept;
    // 보이는 텍스처가 새 판으로 바뀐 칸이다. 셰이더와 다른 차원이면 칸을 비운다(부모 텍스처). 이
    // 칸을 그려 둔 가상 텍스처의 페이지를 다시 그려야 하면 참이다.
    bool RefreshShown(const Entry& entry, const Layout& layout, Cell& cell) noexcept;
    // 준비된 부모의 정보다(열린 항목의 것, 없으면 부모 에셋의 것). 아직 모르면 거짓이다.
    bool FindParent(RuntimeMaterialId id, MaterialRenderInfo& out) const noexcept;
    // 저장소의 새 값과 텍스처의 준비를 배치에 반영한다(record가 null이면 준비만).
    void SyncLayout(Entry& entry, Layout& layout,
                    const RuntimeMaterialStore::Record* record) noexcept;
    // 저장소의 텍스처 값을 칸에 옮긴다.
    void SyncCells(Layout& layout, const RuntimeMaterialStore::Record& record) noexcept;
    // 칸이 바라는 텍스처를 보이게 할 수 있으면 바꾼다. 아직 읽는 중이면 참이다.
    bool ResolveCell(Entry& entry, Layout& layout, Cell& cell) noexcept;
    // layout에 저장소의 값을 넣은 사본을 만든다.
    Result<UniquePtr<Snapshot>> MakeSnapshot(Entry& entry, const Layout& layout,
                                             const RuntimeMaterialStore::Record& record) noexcept;
    // 지금 배치의 새 사본으로 current를 바꾼다.
    Result<void> BuildCurrent(Entry& entry, const RuntimeMaterialStore::Record& record) noexcept;
    // 렌더러가 새 사본을 받았다 — 앞 사본을 놓을 목록에 넣는다.
    void RetireAccepted(Entry& entry) noexcept;
    // 쓸 수 없는 cell.wanted를 로그로 알려야 하는가다(같은 문제를 이미 알렸으면 거짓).
    bool ReportsTexture(const Entry& entry, const Layout& layout, const Cell& cell) const noexcept;
    void ReportIgnored(Entry& entry, const RuntimeMaterialValue& value, ErrorCode error) noexcept;
    Result<void> Hold(const RuntimeMaterialTexture& texture, TextureUserKind user) noexcept;
    void Drop(const RuntimeMaterialTexture& texture, TextureUserKind user) noexcept;
    // 그릴 수 있는 텍스처를 찾는다. 모든 mip이 필요한 텍스처의 큰 mip을 읽지 못했으면 지금 있는
    // mip이다.
    bool FindTexture(const RenderTargetRef& texture, TextureUserKind user,
                     TextureRenderInfo& out) const noexcept;
    void DropSnapshot(UniquePtr<Snapshot>& snapshot) noexcept;
    // 렌더러가 빌리지 않는 지금 사본을 버린다. 다음 Update가 다시 만들 때까지 Find는 Loading이다.
    void DropCurrent(Entry& entry) noexcept;
    void ReleaseEntry(Entry& entry) noexcept;
    // 재지 않는 사용자가 있는지에 맞춰 부모의 사용자와 자기 텍스처의 재지 않는 사용자를 맞춘다.
    // 메모리가 모자라면 다음 Update에서 다시 한다.
    void SyncUnmeasured(Entry& entry) noexcept;
    Result<void> CountUnmeasured(Entry& entry) noexcept;
    // entry가 쓰는 텍스처나 읽는 배율이 바뀌었다고 적는다.
    void NoteTextureChange(Entry& entry) noexcept;

    Allocator& allocator_;
    RenderSceneResources& resources_;
    Array<AttachedStore> stores_;
    HashMap<RuntimeMaterialId, UniquePtr<Entry>> entries_;
    HashMap<SlotHandle, LaneTexture, SlotHandleHash> laneUsers_;
    bool laneContentChanged_ = false;
    // Entry::textureChangeSerial이 이 값인 머티리얼의 텍스처가 바뀌었다.
    uint64 textureChangeSerial_ = 1;
    // 마지막으로 만든 사본의 번호다.
    uint64 valuesRevision_ = 0;
    bool hasTextureChanges_ = false;
    uint32 unmarkedRetired_ = 0;
    // 놓을 목록에 있는 사본 수다.
    uint32 retiredCount_ = 0;
};

} // namespace rocks
