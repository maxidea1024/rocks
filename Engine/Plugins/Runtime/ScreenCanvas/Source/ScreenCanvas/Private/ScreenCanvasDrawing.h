#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <ScreenCanvas/ScreenImageOptions.h>
#include <ScreenCanvas/ScreenTextOptions.h>
#include <ScreenCanvas/ScreenVertex.h>
#include <UiCore/Brush.h>
#include <UiCore/Geometry.h>
#include <UiCore/PaintBlend.h>
#include <UiCore/UiAssetKey.h>

namespace rocks {

class ScreenCanvas;

// render target에 그리는 canvas의 호출을 적어 두었다가 되풀이한다(Docs/Design/ScreenCanvas 7장).
// 글리프의 자리와 텍스처 번호는 프레임이 지나면 바뀔 수 있으므로, 그린 결과가 아니라 부른 값을
// 사본으로 갖는다. 그리는 쪽(ScreenCanvas)이 적는다.
//
// 사용 예:
//   ScreenCanvasTarget target{...}; target.drawing = &drawing;
//   ScreenCanvas first(target);  draw(first);           // 그리면서 적는다
//   drawing.EndRecording();
//   ... 프레임마다 list를 비우고 ...
//   drawing.BeginReplay();
//   ScreenCanvas again(target);  drawing.Replay(again); // 같은 그림을 다시 그린다
//   if (drawing.IsWaiting()) { /* 에셋을 아직 읽는다 */ }
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_SCREENCANVAS_API ScreenCanvasDrawing {
public:
    // 적는 그리기 수의 상한이다.
    static constexpr usize MaxCalls = 65536;

    // 그림 한 장의 소스다. key가 비면 색만 칠한다.
    struct Image {
        ui::UiAssetKey key{};
        bool isMaterial = false;
    };

    explicit ScreenCanvasDrawing(Allocator& allocator) noexcept;

    bool IsRecording() const noexcept {
        return recording_;
    }

    void EndRecording() noexcept {
        recording_ = false;
    }

    // 다시 그리기 앞에서 부른다. 기다림을 지운다.
    void BeginReplay() noexcept {
        waiting_ = false;
        missesService_ = false;
    }

    // 적은 차례대로 canvas에 그린다. canvas는 처음 그릴 때처럼 새로 만든 것이다. 오류는 canvas에
    // 남는다.
    void Replay(ScreenCanvas& canvas) const noexcept;

    // 읽는 중인 글꼴이나 그림 때문에 빠진 것이 있다.
    void Wait() noexcept {
        waiting_ = true;
    }

    bool IsWaiting() const noexcept {
        return waiting_;
    }

    // 화면에 글꼴 서비스나 에셋을 읽는 곳이 없어 빠진 것이 있다. 끝내 생기지 않을 수 있으므로
    // 기다리는 쪽이 끝을 정한다.
    void WaitForService() noexcept {
        waiting_ = true;
        missesService_ = true;
    }

    bool MissesService() const noexcept {
        return missesService_;
    }

    // key의 그림을 그리는지다. 머티리얼이 읽는 텍스처는 보지 않는다.
    bool DrawsImage(ui::UiAssetKey key) const noexcept;

    // --- 적기 ---
    //
    // transform은 그때의 좌표 변환이다. 오류: 할당 실패, MaxCalls를 넘으면 CapacityExceeded.

    Result<void> AddText(const ui::AffineTransform2D& transform, StringView text, Vec2 position,
                         const ScreenTextOptions& options) noexcept;
    Result<void> AddRect(const ui::AffineTransform2D& transform, const Box2<float>& rect,
                         LinearColor color) noexcept;
    Result<void> AddStroke(const ui::AffineTransform2D& transform, Span<const Vec2> points,
                           LinearColor color, float thickness, float dashLength) noexcept;
    Result<void> AddTriangles(const ui::AffineTransform2D& transform, Span<const Vec2> points,
                              LinearColor color) noexcept;
    Result<void> AddMesh(const ui::AffineTransform2D& transform, const Image& image,
                         Span<const ScreenVertex> vertices, ui::PaintBlend blend) noexcept;
    Result<void> AddImage(const ui::AffineTransform2D& transform, const Image& image,
                          const Box2<float>& rect, const ScreenImageOptions& options) noexcept;
    // 그릴 때의 텍스처 크기로 놓는 그림이다.
    Result<void> AddSizedTexture(const ui::AffineTransform2D& transform, AssetId texture,
                                 Vec2 position, float scale, LinearColor color) noexcept;
    Result<void> AddBrush(const ui::AffineTransform2D& transform, const ui::Brush& brush,
                          const Box2<float>& rect, LinearColor color) noexcept;
    Result<void> PushClip(const ui::AffineTransform2D& transform, const Box2<float>& rect) noexcept;
    Result<void> PopClip() noexcept;

private:
    enum class Kind : uint8 {
        Text,
        Rect,
        Stroke,
        Triangles,
        Mesh,
        Image,
        SizedTexture,
        Brush,
        PushClip,
        PopClip
    };

    struct Call {
        Kind kind = Kind::PopClip;
        // 종류마다 다른 목록(texts_, shapes_, images_, brushes_)의 번호다.
        usize index = 0;
        ui::AffineTransform2D transform{};
    };

    // first와 count는 characters_, points_, vertices_의 범위다.
    struct TextCall {
        usize first = 0;
        usize count = 0;
        Vec2 position{};
        ScreenTextOptions options{};
    };

    struct ShapeCall {
        Box2<float> rect{};
        usize first = 0;
        usize count = 0;
        LinearColor color{};
        float thickness = 0.0f;
        float dashLength = 0.0f;
    };

    struct ImageCall {
        Image image{};
        // 크기를 그릴 때 정하는 그림은 min만 쓴다.
        Box2<float> rect{};
        ScreenImageOptions options{};
        float scale = 1.0f;
        usize first = 0;
        usize count = 0;
    };

    struct BrushCall {
        ui::Brush brush{};
        Box2<float> rect{};
        LinearColor color{};
    };

    template <class T>
    Result<void> Add(Kind kind, const ui::AffineTransform2D& transform, Array<T>& list,
                     const T& call) noexcept;

    Array<Call> calls_;
    Array<TextCall> texts_;
    Array<ShapeCall> shapes_;
    Array<ImageCall> images_;
    Array<BrushCall> brushes_;
    Array<char> characters_;
    Array<Vec2> points_;
    Array<ScreenVertex> vertices_;
    bool recording_ = true;
    bool waiting_ = false;
    bool missesService_ = false;
};

} // namespace rocks
