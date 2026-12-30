#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <UiCore/PaintList.h>
#include <UiCore/Rendering/UiRenderer.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks::editor {

class MaterialFlatPixels;

// 이보다 큰 칸(픽셀)은 상자로 그리고 작은 칸은 여러 개를 담은 텍스처로 그린다.
inline constexpr int32 MaterialCheckerBoxCell = 128;
// 그 텍스처의 가장 짧은 변(픽셀)이다. 칸이 1픽셀이어도 상자 수가 이 크기로 정해진다.
inline constexpr int32 MaterialCheckerTileSize = 256;

struct MaterialCheckerColors {
    Color one{};
    Color two{};

    bool operator==(const MaterialCheckerColors&) const noexcept = default;
};

// 평면 그림 뒤의 바둑판이다(Docs/Design/MaterialEditor 12.5c절). 왼쪽 위 칸이 첫 색이고, 화면에
// 보이는 칸만 그린다.
//
// 사용 예:
//   checker.Set({one, two}, cellPixels);                       // 값이 바뀔 때(그리기 밖)
//   (void)checker.Paint(list, layer, pixels, origin, size);    // 그림의 자리
//
// 수명: renderer는 이 객체보다 오래 산다. 스레드: UI 스레드 전용이다.
class MaterialFlatChecker final {
public:
    MaterialFlatChecker(Allocator& allocator, ui::UiRenderer& renderer) noexcept;
    ~MaterialFlatChecker() noexcept;

    MaterialFlatChecker(const MaterialFlatChecker&) = delete;
    MaterialFlatChecker& operator=(const MaterialFlatChecker&) = delete;

    // 색과 칸 한 변(픽셀, 1 이상)이다. 바뀌었으면 참이다. 텍스처를 만들지 못하면 까닭을 남기고
    // 아무것도 그리지 않는다.
    bool Set(const MaterialCheckerColors& colors, int32 cell) noexcept;
    // 텍스처를 놓는다. 다음 Set이 다시 만든다.
    void Release() noexcept;

    Result<void> Paint(ui::PaintList& list, int32 layer, const MaterialFlatPixels& pixels,
                       IntVec2 origin, IntVec2 size) const noexcept;

private:
    Result<ui::UiTextureId> MakeTile(int32 side) const noexcept;

    Allocator& allocator_;
    ui::UiRenderer& renderer_;
    MaterialCheckerColors colors_{};
    // 0이면 아직 정하지 않았다.
    int32 cell_ = 0;
    ui::UiTextureId tile_ = ui::NoUiTexture;
    int32 tileSide_ = 0;
};

} // namespace rocks::editor
