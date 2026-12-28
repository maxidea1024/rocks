#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../Layers/TerrainLayerAction.h"
#include "TerrainLayerTarget.h"

#include <AssetRuntime/DerivedAssetUse.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>
#include <UiCore/Element.h>
#include <UiCore/ElementAttribute.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Layout/Overlay.h>

namespace rocks {

namespace editor {

class AssetThumbnail;

} // namespace editor

class TerrainLayerCommands;
struct TerrainLayerEntry;

// Target Layers의 줄에 있는 그림이다(Docs/Design/Terrain 8.10.5절): 칠 layer의 썸네일, 대상의
// 종류나 layer의 표시 색, 아래쪽의 섞기 묶음 띠, 지금 도구가 하는 일의 표시. 두 번 누르면 layer
// info의 편집기를 연다. 한 번 누른 것은 처리하지 않아 줄이 받는다.
//
// 사용 예:
//   auto image = SharedPtr<TerrainLayerThumbnail>::TryMake(allocator, allocator, commands, target,
//                                                          layer);
//   (void)image.Value()->Sync(*entry);
//
// 보기 모드와 수식키는 프레임마다 다시 묻는다. UI 스레드 전용이다.
class TerrainLayerThumbnail final : public ui::Overlay {
    ROCKS_UI_ELEMENT(TerrainLayerThumbnail, ui::Overlay)

public:
    static constexpr float Size = 48.0f;

    // layer는 target이 Weight일 때의 이름이다. 나머지는 빈 이름이다.
    TerrainLayerThumbnail(Allocator& allocator, SharedPtr<TerrainLayerCommands> commands,
                          TerrainLayerTarget target, Name layer) noexcept;
    ~TerrainLayerThumbnail() noexcept override;

    // 칠 layer의 지금 값에 맞춘다. 썸네일을 준비하지 못하면 종류 그림을 보인다(Warning — layer마다
    // 같은 까닭은 한 번). 오류: 툴팁이나 그림 칸의 할당 실패.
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

    // 썸네일이 그리는 머티리얼이다. 없으면 null이다.
    AssetId Preview() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    Result<void> OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;

private:
    // 썸네일을 그리는 칸을 만든다(처음 한 번).
    Result<void> MakePicture() noexcept;
    // entry의 머티리얼을 얻어 썸네일을 건다.
    void ShowPreview(const TerrainLayerEntry& entry) noexcept;
    Result<void> PaintAt(ui::PaintList& list, int32 layer, const ui::StyleBrush& brush,
                         const Vec2& at, const Vec2& size) const noexcept;

    Allocator& allocator_;
    SharedPtr<TerrainLayerCommands> commands_;
    TerrainLayerTarget target_;
    Name layer_;
    AssetId layerInfo_{};
    bool isKnown_ = true;
    LinearColor usageColor_{1, 1, 1, 1};
    Optional<LinearColor> groupColor_;
    SharedPtr<editor::AssetThumbnail> picture_;
    // 썸네일이 그리는 파생 머티리얼과 그 원본이다.
    SharedPtr<DerivedAssetUse> preview_;
    AssetId previewSource_{};
    ui::ElementAttribute<TerrainLayerAction, ui::InvalidateReason::Paint> action_;
    ui::ElementAttribute<bool, ui::InvalidateReason::Paint> showsUsage_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
