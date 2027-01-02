#pragma once

#include "../Outliner/OutlinerActions.h"
#include "LevelViewportSceneSnap.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorViewport/EditorViewportCamera.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <RenderData/EditorPicking.h>
#include <UiCore/DragOperation.h>

namespace rocks::editor {

class AssetDragOperation;
class AssetKindRegistry;
class ShellTryoutState;

// 끌어 놓기가 쓰는 셸 재료다. 포인터는 쓰는 쪽보다 오래 산다.
struct LevelViewportAssetDropArgs {
    // 놓을 Actor를 정하는 에셋 종류 등록부다(null이면 어떤 에셋도 놓을 수 없다).
    const AssetKindRegistry* kinds = nullptr;
    // 셸 Tryout 상태다(null이면 Tryout이 없는 것으로 본다).
    const ShellTryoutState* tryout = nullptr;
    // 지금 편집 레벨의 배치 대상을 준다. 열린 레벨이 없으면 IsValid가 거짓인 값이다. 놓을 때마다
    // 부른다(현재 레벨은 놓기를 기다리는 사이에도 바뀐다).
    Delegate<OutlinerEditTarget()> target{};
    // 끌어 놓은 에셋이 모두 놓인 뒤 놓은 순서로 부른다(최근 배치에 넣는다 — 36.3절 25). 없어도
    // 된다.
    Delegate<void(Span<const AssetId>)> placed{};
    // 놓는 자리와 회전에 적용할 스냅이다(42.11절 10 — null이면 맞추지 않는다).
    const EditorViewportSnapping* snapping = nullptr;
};

// 레벨 viewport에 에셋을 끌어 놓는 몫이다(Docs/Design/RocksStrata 42.10절 3–5 — UE
// SLevelViewport::OnDrop·FLevelEditorViewportClient::DropObjectsAtCoordinates). 놓을 수 있는지
// 판정하고, 놓으면 그 픽셀의 점 picking을 다음 장면 프레임에 싣고, 결과가 오면 닿은 자리에 Actor를
// 만든다(OutlinerActions::PlaceAssetActors — 기록 하나).
//
// - 요청 번호는 FirstRequest부터라 LevelViewportPicking의 번호와 겹치지 않는다. 결과는 이쪽에 먼저
//   주고, 이쪽 것이 아니면(ApplyResult가 거짓) 클릭 쪽에 준다.
// - 자리는 요청을 실은 프레임의 카메라와 크기로 푼다. 결과가 오기 전에 카메라가 움직여도 놓은 것이
//   어긋나지 않는다.
// - 결과를 잃으면 한 번 더 묻고, 또 잃었거나 렌더러가 거부하면 닿은 것이 없는 자리에 놓는다(놓은
//   것을 버리지 않는다).
//
// 사용 예(패널):
//   return assetDrop_.Judge(*drag);                                   // OnDragOver
//   (void)assetDrop_.Drop(*drag, pixel);                              // OnDrop
//   (void)assetDrop_.Collect(camera, viewport.PixelSize(), out);      // CollectEditorPicks
//   assetDrop_.NoteDrawn();                                           // OnSceneViewDrawn
//   if (!assetDrop_.ApplyResult(result)) { picking_.ApplyResult(result); }
//
// 셸 UI 스레드 전용이다.
class LevelViewportAssetDrop {
public:
    // 첫 요청 번호다(맨 위 bit — 클릭 picking 번호는 1부터 하나씩 늘어 여기에 닿지 않는다).
    static constexpr uint64 FirstRequest = 1ull << 63;

    LevelViewportAssetDrop(Allocator& allocator, LevelViewportAssetDropArgs&& args) noexcept;

    LevelViewportAssetDrop(const LevelViewportAssetDrop&) = delete;
    LevelViewportAssetDrop& operator=(const LevelViewportAssetDrop&) = delete;

    // drag를 지금 레벨에 놓을 수 있는지다. 판정을 끌기 장식에 보인다(거부면 까닭 글). 에셋을 열지
    // 않는다. 항목 하나라도 놓을 수 없으면 거부다(일부만 놓지 않는다).
    ui::DragOverReply Judge(AssetDragOperation& drag) const noexcept;

    // drag를 출력 픽셀 pixel에 놓는다. 다시 판정하고, 놓을 수 있으면 기다리는 놓기로 넣는다(다음
    // Collect가 싣는다). 받았으면 참이다. 할당 실패는 Warning 뒤 거짓이다.
    bool Drop(AssetDragOperation& drag, IntVec2 pixel) noexcept;

    // 기다리는 놓기를 picking 없이 바로 놓는다(장면을 그릴 수 없는 viewport — 닿은 것이 없는 자리).
    void PlaceWithoutScene(const EditorViewportCamera& camera, IntVec2 viewSize) noexcept;

    // 실을 요청을 out 끝에 더하고 camera와 viewSize(이 프레임의 것)를 기억한다. 오류: 할당
    // 실패(더한 것은 out에서 뺀다 — 다음 프레임에 다시 싣는다).
    Result<void> Collect(const EditorViewportCamera& camera, IntVec2 viewSize,
                         Array<render::EditorPickRequest>& out) noexcept;

    // Collect가 더한 요청이 그 프레임에서 빠졌다(LevelViewportPicking::ReleaseLoaded와 같다).
    void ReleaseLoaded() noexcept;

    // 실은 프레임이 받아들여졌다.
    void NoteDrawn() noexcept;

    // 이쪽 요청의 결과면 놓고 참이다. 번호 구간이 다르면 거짓이다(클릭 picking의 결과).
    bool ApplyResult(const render::EditorPickResult& result) noexcept;

    // picking 결과 하나를 잃었다(누구 것인지 모른다). 보낸 요청을 다시 싣고, 이미 다시 실은 것은
    // 닿은 것이 없는 자리에 놓는다.
    void OnResultLost() noexcept;

    // 기다리는 놓기를 버린다(레벨이 바뀌었거나 viewport가 닫힌다). 있었으면 Warning이다.
    void Clear() noexcept;

    // 기다리는 놓기가 있는지다(패널이 다시 그리기를 청한다).
    bool HasPending() const noexcept {
        return !entries_.IsEmpty();
    }

    // 지금까지 놓은 횟수다(실패한 배치 포함 — 시험·self-test가 끝남을 본다).
    uint64 FinishedDrops() const noexcept {
        return finishedDrops_;
    }

private:
    enum class State : uint8 {
        // 아직 장면 프레임에 실리지 않았다.
        Waiting,
        // Collect가 넘겼다(프레임이 받아들여지기를 기다린다).
        Loaded,
        // 실은 프레임이 받아들여졌다(결과를 기다린다).
        Sent
    };

    // 놓을 에셋 하나다. 만들 Actor는 놓는 순간의 등록부에서 찾는다(기다리는 사이 종류를 등록한
    // 모듈이 내려갈 수 있다).
    struct Item {
        AssetId asset{};
        TypeId type{};
        // 에셋 이름이다(label 바탕).
        String name;
    };

    // 놓기 하나다(끌기 하나의 모든 에셋).
    struct Entry {
        uint64 request = 0;
        IntVec2 pixel{};
        Array<Item> items;
        // 요청을 실은 프레임의 카메라와 크기다.
        EditorViewportCamera camera{};
        IntVec2 viewSize{};
        State state = State::Waiting;
        // 결과를 잃어 다시 실었는지다.
        bool retried = false;
    };

    // 놓지 못하는 까닭이다(놓을 수 있으면 비어 있다).
    Optional<Text> RejectReason(const AssetDragOperation& drag) const noexcept;
    bool IsTryoutRunning() const noexcept;
    Result<void> Push(const AssetDragOperation& drag, IntVec2 pixel) noexcept;
    // index번 놓기를 대기열에서 빼고 depth(닿은 깊이, 없으면 닿은 것 없음)의 자리에 놓는다.
    void Finish(usize index, const Optional<float>& depth) noexcept;
    // 실패는 Warning이다.
    void Place(const Entry& entry, const Vec3d& location) noexcept;

    Allocator& allocator_;
    LevelViewportAssetDropArgs args_;
    // 표면을 찾는 광선이다.
    LevelViewportSceneSnap sceneSnap_;
    Array<Entry> entries_;
    uint64 nextRequest_ = FirstRequest;
    uint64 finishedDrops_ = 0;
};

} // namespace rocks::editor
