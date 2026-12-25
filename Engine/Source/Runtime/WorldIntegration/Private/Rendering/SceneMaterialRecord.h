#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <MaterialRuntime/DynamicMaterialInstance.h>
#include <Object/AssetId.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderMaterialDesc.h>
#include <WorldIntegration/Materials/SceneMaterialInstance.h>

#include "SceneMaterialParent.h"

namespace rocks {

struct MaterialRenderInfo;
class RenderSceneConnection;

// 장면 연결이 SceneMaterialInstance 하나마다 갖는 렌더 쪽 상태다(Docs/Design/UiToolkit 53.11.7절
// UH6e1). 부모의 파라미터 표에서 값의 자리를 찾고, 텍스처 사용자를 잡고, 렌더러에 줄 표를 쓴다.
//
// - 렌더러는 파라미터 표를 빌려 쓴다. 보낸 표는 고치지 않고, 바뀌면 다른 표에 쓴다. 앞 표는 그것을
//   바꾼 packet 뒤의 lane 마커가 도달하면 다시 쓴다.
// - 렌더러의 갱신은 텍스처 칸 수를 바꿀 수 없다. 그래서 Texture 파라미터마다 런타임 칸 하나를 부모
//   칸 뒤에 처음부터 잡아 둔다.
//
// - 부모의 새 판이 SVT나 profile을 기다리면 렌더러는 옛 판을 쓴다. 그동안 바꾼 값은 옛 판의 배치로
//   보낸다(렌더 텍스처의 주인이 옛 handle을 놓을 수 있어 미룰 수 없다).
//
// 사용 순서(연결의 한 프레임): 부모의 지금 판을 보낼 수 있으면 AdoptParent → Sync → 보낼 것이
// 있으면 WriteTable·FillDesc·KeepParent → Commit(받아들여졌는가) → 바꾼 표가 있으면 마커를
// AttachMarker로 단다.
class SceneMaterialRecord {
public:
    SceneMaterialRecord(Allocator& allocator, SharedPtr<SceneMaterialInstance> instance,
                        SlotHandle slot) noexcept;
    ~SceneMaterialRecord() noexcept = default;
    SceneMaterialRecord(const SceneMaterialRecord&) = delete;
    SceneMaterialRecord& operator=(const SceneMaterialRecord&) = delete;

    const SceneMaterialInstance& Instance() const noexcept {
        return *instance_;
    }

    SlotHandle Slot() const noexcept {
        return slot_;
    }

    // --- 연결이 세는 상태 ---
    uint32 users = 0;
    // 렌더러에 추가가 갔다(받아들여짐).
    bool added = false;
    // 렌더러가 부모나 텍스처의 옛 판을 쓴다 — 기술 전체를 다시 보낸다. 보낼 때까지 연결은 옛 판을
    // 놓지 않는다(HasPendingReplaces).
    bool replaceNeeded = false;
    // 이번 BuildFrame에 추가·교체·갱신을 실었다.
    bool addInFlight = false;
    bool replaceInFlight = false;
    bool updateInFlight = false;
    // 이번에 실을 갱신은 부모의 옛 판 것이다(새 판이 아직 기다린다).
    bool sendsOldParent = false;

    // 부모의 지금 판을 쓰기 시작한다: 새 파라미터 표에서 값의 자리를 다시 찾는다. 이미 쓰고 있으면
    // 무동작이다. parent는 Ready인 부모다. 오류: 부모 표가 손상됐으면 CorruptData, 할당 실패(다음
    // 프레임에 다시 한다).
    Result<void> AdoptParent(const MaterialRenderInfo& parent) noexcept;
    // 렌더러에 있는 판의 배치로 갱신을 보낼 수 있는가다. 새 판을 실은 packet이 거절된 뒤 부모가
    // 다시 기다리면 거짓이다(그때는 새 판과 함께 간다).
    bool CanSendOldParent() const noexcept;
    // 바뀐 값의 자리를 찾고, 기다리던 텍스처를 보고, 쓰지 않는 텍스처를 놓는다. AdoptParent 뒤에
    // 부른다. 오류: 할당 실패(다음 프레임에 다시 한다).
    Result<void> Sync(RenderSceneConnection& connection, const MaterialRenderInfo& parent) noexcept;
    // 부모의 새 판이 보이는 판이 됐다(다시 저장한 에셋 — Docs/Design/RocksStrata 49.4절). 다음
    // AdoptParent까지는 옛 판을 쓴다. 넣은 값은 그대로 둔다.
    void NoteParentChanged() noexcept;
    // 텍스처들의 새 판이 보이는 판이 됐다. 이 인스턴스가 그리는 것이면 새 handle로 바꾼다.
    void NoteTexturesChanged(const RenderSceneConnection& connection,
                             Span<const AssetId> changed) noexcept;
    // 마지막으로 보낸 뒤 보일 값이 바뀌었는가다.
    bool IsDirty() const noexcept {
        return dirty_;
    }

    // 지금 값을 새 표에 쓴다(이번 packet의 표). 오류: 할당 실패.
    Result<void> WriteTable(const render::RenderLane& lane) noexcept;
    // desc의 parameters·textures·textureExtents·referencedTextureCount를 이번 표로 바꾼다(텍스처
    // 배열은 arena). 오류: arena 할당 실패.
    Result<void> FillDesc(FrameArena& arena, render::RenderMaterialDesc& desc) const noexcept;
    // 이번 packet에 실은 desc의 부모 값을 적는다. 받아들여지면 OldParent가 그것을 준다. 오류: 할당
    // 실패.
    Result<void> KeepParent(const render::RenderMaterialDesc& desc) noexcept;
    // 렌더러가 쓰는 판의 부모 값이다(profile·SVT id, 후처리 속성).
    const SceneMaterialParent& OldParent() const noexcept {
        return sentParent_;
    }

    // 이번 packet이 받아들여졌는지다. 받아들여졌으면 앞 표를 마커 대기로 바꾼다. 마커를 달아야 하는
    // 표가 있으면 참이다(앞에서 마커를 달지 못한 표도 든다).
    bool Commit(RenderSceneConnection& connection, bool accepted) noexcept;
    // 마커 대기 표에 마커를 단다. lane이 멈췄으면(marker가 null) 바로 다시 쓸 수 있다.
    void AttachMarker(const render::LaneMarker* marker) noexcept;

    // 잡은 텍스처 사용자를 모두 놓는다(마지막 사용자가 놓을 때).
    void ReleaseTextures(RenderSceneConnection& connection) noexcept;

    // 표 준비 실패를 알렸다(성공하면 지운다 — 실패가 이어져도 한 번만 알린다).
    bool failureReported = false;

private:
    static constexpr uint32 NoSlot = NumericLimits<uint32>::Max();
    static constexpr usize NoTable = NumericLimits<usize>::Max();

    enum class TableState : uint8 {
        Free,
        // 이번 packet에 실었다.
        InFlight,
        // 렌더러가 쓴다.
        Current,
        // 렌더러가 다른 표로 바꾸는 packet이 받아들여졌다 — 마커를 기다린다.
        Retiring
    };

    struct Table {
        explicit Table(material::DynamicMaterialInstance&& instance) noexcept
            : values(Move(instance)) {
        }

        material::DynamicMaterialInstance values;
        // 이 표를 만든 부모 판이다(parentVersion_). 다른 판의 표는 다시 쓰지 않는다.
        uint32 parentVersion = 0;
        TableState state = TableState::Free;
        render::LaneMarker marker;
        bool markerSet = false;
    };

    // SceneMaterialInstance::Parameters와 같은 번호의 상태다.
    struct Value {
        // 부모 표의 자리다. 찾지 못했거나 종류가 다르면 NoSlot이다.
        uint32 slot = NoSlot;
        bool resolved = false;
        // 반영한 Parameter::revision이다(준비를 기다리는 텍스처도 반영한 것이다).
        uint64 seen = 0;
        // 그리는 값의 Parameter::revision이다(0이면 부모 값을 그린다). 텍스처를 기다리는 동안에는
        // 앞 값의 것이라 seen보다 작다.
        uint64 drawn = 0;
        // 텍스처 요청 실패를 알린 Parameter::revision이다(같은 값의 재시도는 다시 알리지 않는다).
        uint64 reported = 0;
        // --- Texture만 ---
        // 준비를 기다리는 텍스처 에셋이다.
        AssetId waiting;
        // 그리는 텍스처의 에셋이다(렌더 텍스처면 null이고 usesRenderTexture가 참이다).
        AssetId drawing;
        bool usesRenderTexture = false;
        // 마지막으로 받아들여진 packet의 에셋이다.
        AssetId sent;
        render::RenderTextureRef texture;
        render::RenderTextureExtent extent;
    };

    // 부모 표로 지금 판의 첫 표를 만들고 런타임 칸을 정한다(처음과 부모가 바뀐 뒤).
    Result<void> Resolve(const MaterialRenderInfo& parent) noexcept;
    // 지금 부모 판의 표를 하나 더한다.
    Result<void> AddTable(material::DynamicMaterialInstance&& values) noexcept;
    void ResolveValue(const MaterialRenderInfo& parent, usize index) noexcept;
    // 값마다 새 부모 표에서 자리를 다시 찾는다.
    void ResolveAgain(const MaterialRenderInfo& parent) noexcept;
    // 렌더러가 더 읽지 않는 옛 판의 표를 지운다.
    void TrimTables(const render::RenderLane& lane) noexcept;
    // 지금 부모 판의 표 하나다(자리를 찾는 데 쓴다 — 자리와 종류는 어느 표나 같다).
    const material::DynamicMaterialInstance& Layout() const noexcept;
    // 새 텍스처 값을 반영한다. 거짓이면 에셋을 요청하지 못했다(다음 프레임에 다시 한다).
    bool BindTexture(RenderSceneConnection& connection, usize index) noexcept;
    // 새 값으로 바뀐 렌더 텍스처를 그리지 않게 한다. 주인이 이 프레임에 놓을 수 있으므로 새 에셋이
    // 준비될 때까지 기다리지 않는다.
    void DropReplacedRenderTextures() noexcept;
    void PollTexture(RenderSceneConnection& connection, Value& value) noexcept;
    // 텍스처 에셋의 지금 handle과 크기를 value에 읽는다(Ready가 아니면 null).
    static void ReadTexture(const RenderSceneConnection& connection, AssetId texture,
                            Value& value) noexcept;
    // 값이 쓰는 텍스처의 사용자를 잡는다(이미 잡았으면 무동작). 오류: 자원 요청 오류, 할당 실패.
    Result<void> HoldTexture(RenderSceneConnection& connection, AssetId texture) noexcept;
    void TrimTextures(RenderSceneConnection& connection) noexcept;
    // 이 값을 그리는가다. 자리가 있고, 그릴 값이 정해졌고, 같은 자리에 더 나중 값을 그리는 것이
    // 없어야 한다(이름과 키로 모두 넣은 파라미터).
    bool IsDrawn(usize index) const noexcept;
    void Apply(material::DynamicMaterialInstance& table) const noexcept;
    // 파라미터 자리의 런타임 텍스처 칸 번호다(Texture 파라미터 순).
    uint32 RuntimeTexture(uint32 slot) const noexcept;

    Allocator& allocator_;
    SharedPtr<SceneMaterialInstance> instance_;
    SlotHandle slot_;
    Array<Table> tables_;
    Array<Value> values_;
    // 부모의 텍스처 칸이다(부모 desc가 Ready인 동안 바뀌지 않지만, 표와 함께 복사해 둔다).
    Array<render::RenderTextureRef> parentTextures_;
    Array<render::RenderTextureExtent> parentExtents_;
    // 사용자를 잡은 텍스처 에셋이다(에셋마다 하나).
    Array<AssetId> held_;
    // 이번 packet에 실은 것과 마지막으로 받아들여진 것의 부모 값이다.
    SceneMaterialParent filledParent_;
    SceneMaterialParent sentParent_;
    uint32 textureCount_ = 0;
    uint32 parentVersion_ = 0;
    uint64 seenRevision_ = 0;
    usize inFlightTable_ = NoTable;
    // 쓰는 부모 판의 표를 만들었다.
    bool prepared_ = false;
    // 부모에 아직 쓰지 않은 새 판이 있다.
    bool parentChanged_ = false;
    bool dirty_ = true;
};

} // namespace rocks
