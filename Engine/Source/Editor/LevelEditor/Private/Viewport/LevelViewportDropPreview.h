#pragma once

#include "LevelViewportAssetDrop.h"

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <EditorViewport/EditorViewportCamera.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <RenderData/EditorPicking.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

// 에셋을 끄는 동안 놓일 모습을 보이는 몫이다(Docs/Design/RocksStrata 42.10절 6 — UE
// FLevelEditorViewportClient::UpdateDropPreviewActors). 놓을 Actor를 편집 World에
// 미리보기(SpawnParams::editorPreview)로 만들어 커서 아래 닿은 자리로 옮긴다.
//
// - 기록·선택·label·폴더를 건드리지 않는다. 문서는 그대로다.
// - 커서 아래 픽셀을 picking으로 묻는다. 물음은 한 번에 하나이고, 답을 기다리는 동안 커서가 더
//   움직이면 마지막 자리만 기억했다가 묻는다. 첫 답이 오기 전에는 아무것도 보이지 않는다.
// - 놓은 뒤에는 그 자리에 세워 둔다(Hold). 놓기가 끝나면 부르는 쪽이 End로 지운다.
// - 만들지 못하면 Warning 한 번이고 끌기가 viewport를 나갈 때까지 다시 만들지 않는다. 놓기는
//   이것과 상관없이 된다.
//
// 사용 예(패널):
//   preview_.Follow(*drag, pixel);                                    // OnDragOver가 받아들였다
//   (void)preview_.Collect(camera, viewport.PixelSize(), out);        // CollectEditorPicks
//   preview_.NoteDrawn();                                             // OnSceneViewDrawn
//   if (preview_.ApplyResult(result)) { viewport.RequestRedraw(); }   // OnEditorPickResult
//   preview_.End();                                                   // OnDragLeave
//
// 셸 UI 스레드 전용이다. 소멸자는 Actor를 지우지 않는다 — World가 살아 있을 때 End를 먼저 부른다.
class LevelViewportDropPreview {
public:
    // 첫 요청 번호다(클릭 picking보다 크고 LevelViewportAssetDrop::FirstRequest보다 작은 구간).
    static constexpr uint64 FirstRequest = 1ull << 62;

    LevelViewportDropPreview(Allocator& allocator, LevelViewportAssetDropArgs&& args) noexcept;

    LevelViewportDropPreview(const LevelViewportDropPreview&) = delete;
    LevelViewportDropPreview& operator=(const LevelViewportDropPreview&) = delete;

    // drag를 출력 픽셀 pixel에 놓으면 어떻게 될지 보인다. 끄는 동안 움직일 때마다 부른다. 놓은 뒤
    // 세워 둔 것이 있거나 끄는 항목이 앞과 다르면 지우고 새로 시작한다.
    void Follow(const AssetDragOperation& drag, IntVec2 pixel) noexcept;

    // 놓았다. 지금 자리에 세워 두고 더 따라가지 않는다. 보이는 것이 없으면 아무 일도 없다.
    void Hold() noexcept;

    // 미리보기를 지우고 처음으로 돌아간다.
    void End() noexcept;

    // World가 이미 닫혔다. Actor를 건드리지 않고 잊는다.
    void Forget() noexcept;

    // 물을 것이 있으면 요청 하나를 out 끝에 더하고 camera와 viewSize(이 프레임의 것)를 기억한다.
    // 오류: 할당 실패(다음 프레임에 다시 싣는다).
    Result<void> Collect(const EditorViewportCamera& camera, IntVec2 viewSize,
                         Array<render::EditorPickRequest>& out) noexcept;

    // Collect가 더한 요청이 그 프레임에서 빠졌다.
    void ReleaseLoaded() noexcept;

    // 실은 프레임이 받아들여졌다.
    void NoteDrawn() noexcept;

    // 이쪽 요청의 결과면 미리보기를 만들거나 옮기고 참이다. 번호 구간이 다르면 거짓이다.
    bool ApplyResult(const render::EditorPickResult& result) noexcept;

    // picking 결과 하나를 잃었다(누구 것인지 모른다). 보낸 요청이 있으면 다시 묻는다.
    void OnResultLost() noexcept;

    // 물을 것이나 기다리는 답이 있는지다(패널이 다시 그리기를 청한다).
    bool HasPending() const noexcept {
        return Follows() && (state_ != State::Idle || !answered_ || asked_.pixel != wanted_);
    }

    // 놓기가 끝나기를 기다리며 세워 두었는지다.
    bool IsHeld() const noexcept {
        return held_;
    }

    // 보이는 미리보기 Actor의 Entity ID다(항목 순서 — 시험·self-test).
    Span<const Guid> Entities() const noexcept {
        return entities_.View();
    }

private:
    enum class State : uint8 {
        // 물은 것이 없다.
        Idle,
        // Collect가 넘겼다(프레임이 받아들여지기를 기다린다).
        Loaded,
        // 실은 프레임이 받아들여졌다(답을 기다린다).
        Sent
    };

    struct Item {
        AssetId asset{};
        TypeId type{};
    };

    // 마지막으로 물은 자리다.
    struct Question {
        uint64 request = 0;
        IntVec2 pixel{};
        IntVec2 viewSize{};
        EditorViewportCamera camera{};
    };

    bool Follows() const noexcept {
        return active_ && !held_ && !failed_;
    }

    // 지금 따라가는 항목이 drag의 것과 같은지다.
    bool IsSameDrag(const AssetDragOperation& drag) const noexcept;
    // 미리보기를 location을 스냅한 자리에 둔다(없으면 만든다). 실패는 Warning이고 만든 것을 모두
    // 지운다.
    void Place(const Vec3d& location) noexcept;
    Result<void> Create(const OutlinerEditTarget& target, const LevelDropPlace& place) noexcept;
    // item의 Actor 하나를 만들어 entities_에 더한다.
    Result<void> CreateOne(const OutlinerEditTarget& target, const Item& item,
                           const LevelDropPlace& place) noexcept;
    Result<void> MoveActors(World& world, const LevelDropPlace& place) noexcept;
    void Destroy() noexcept;

    Allocator& allocator_;
    LevelViewportAssetDropArgs args_;
    LevelViewportSceneSnap sceneSnap_;
    Array<Item> items_;
    // 만든 Actor다. hot reload가 Actor를 다시 만들면 handle은 바뀌고 Entity ID는 남는다.
    Array<Guid> entities_;
    IntVec2 wanted_{};
    Question asked_{};
    uint64 nextRequest_ = FirstRequest;
    State state_ = State::Idle;
    // asked_의 답을 받았는지다.
    bool answered_ = false;
    bool active_ = false;
    bool held_ = false;
    bool failed_ = false;
};

} // namespace rocks::editor
