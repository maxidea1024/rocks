#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Text/LabelAttribute.h>

namespace rocks {

class Allocator;

namespace ui {

class TextShaper;

} // namespace ui

// 지금 값을 굵은 글로 보이는 칸이다(Docs/Design/Terrain 9.8.5절 — UE FLandscapeProxyUIDetails의
// "Information" 값). 보이는 동안 프레임마다 글을 물어 바뀌었을 때만 다시 묶는다.
//
// 사용 예:
//   auto label = SharedPtr<TerrainInformationLabel>::TryMake(allocator, allocator);
//   (void)label.Value()->Initialize(shaper, fontSize, Move(source));
class TerrainInformationLabel final : public ui::Frame {
    ROCKS_UI_ELEMENT(TerrainInformationLabel, ui::Frame)

public:
    explicit TerrainInformationLabel(Allocator& allocator) noexcept;
    ~TerrainInformationLabel() noexcept override;

    // 글을 source에 묶는다. 한 번만 부른다. source가 빈 글을 돌려주는 동안은 앞의 글이 남는다.
    // 오류: 셰이퍼 없음과 처음 글이 빈 것은 InvalidArgument, 셰이핑과 할당의 것.
    Result<void> Initialize(const SharedPtr<ui::TextShaper>& shaper, float fontSize,
                            Delegate<Text()>&& source) noexcept;

private:
    Allocator& allocator_;
    ui::LabelAttribute text_{*this};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
