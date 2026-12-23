#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../Layers/TerrainLayerAction.h"
#include "TerrainLayerTarget.h"

#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>
#include <UiCore/Element.h>
#include <UiCore/ElementAttribute.h>
#include <UiCore/VectorImageKey.h>

namespace rocks {

class TerrainLayerCommands;
struct TerrainLayerEntry;

// Target Layers의 줄에 있는 그림이다(Docs/Design/Terrain 8.10.5절): 대상의 종류나 layer의 표시 색,
// 아래쪽의 섞기 묶음 띠, 지금 도구가 하는 일의 표시. 두 번 누르면 layer info의 편집기를 연다. 한 번
// 누른 것은 처리하지 않아 줄이 받는다.
//
// 사용 예:
//   auto image = SharedPtr<TerrainLayerThumbnail>::TryMake(allocator, allocator, commands, target,
//                                                          layer);
//   (void)image.Value()->Sync(*entry);
//
// 보기 모드와 수식키는 프레임마다 다시 묻는다. UI 스레드 전용이다.
class TerrainLayerThumbnail final : public ui::Element {
    ROCKS_UI_ELEMENT(TerrainLayerThumbnail, ui::Element)

public:
    static constexpr float Size = 48.0f;

    // layer는 target이 Weight일 때의 이름이다. 나머지는 빈 이름이다.
    TerrainLayerThumbnail(Allocator& allocator, SharedPtr<TerrainLayerCommands> commands,
                          TerrainLayerTarget target, Name layer) noexcept;
    ~TerrainLayerThumbnail() noexcept override;

    // 칠 layer의 지금 값에 맞춘다. 오류: 툴팁의 할당 실패.
    Result<void> Sync(const TerrainLayerEntry& entry) noexcept;

    ui::VectorImageKey Icon() const noexcept;
    TerrainLayerAction Action() const noexcept {
        return action_.Get();
    }
    bool ShowsUsage() const noexcept {
        return showsUsage_.Get();
    }
    const Optional<LinearColor>& GroupColor() const noexcept {
        return groupColor_;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<TerrainLayerCommands> commands_;
    TerrainLayerTarget target_;
    Name layer_;
    AssetId layerInfo_{};
    bool isKnown_ = true;
    LinearColor usageColor_{1, 1, 1, 1};
    Optional<LinearColor> groupColor_;
    ui::ElementAttribute<TerrainLayerAction, ui::InvalidateReason::Paint> action_;
    ui::ElementAttribute<bool, ui::InvalidateReason::Paint> showsUsage_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
