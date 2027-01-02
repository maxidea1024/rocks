#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Renderer/PostCanvasText.h>

namespace rocks::render {

// 시각화의 이름, 색의 뜻, 통계를 화면의 왼쪽 위에서 아래로 한 줄씩 쌓는다.
//
// 사용 예:
//   VisualizationLabelWriter writer(canvas);
//   writer.Title("Overdraw");
//   writer.Text("Brighter: more triangles over the pixel");
//   writer.Format("Clusters {}", count);
//   return writer.Count();
class VisualizationLabelWriter {
public:
    static constexpr LinearColor TitleColor{1.0f, 1.0f, 0.0f, 1.0f};
    static constexpr LinearColor TextColor{1.0f, 1.0f, 1.0f, 1.0f};

    explicit VisualizationLabelWriter(PostCanvasText& canvas) noexcept : canvas_(canvas) {
    }

    void Title(const char* text) noexcept {
        AddLine(StringView(text), TitleColor);
    }

    void Text(const char* text) noexcept {
        AddLine(StringView(text), TextColor);
    }

    template <class... Arguments>
    void Format(StringView format, const Arguments&... arguments) noexcept {
        FormatColored(TextColor, format, arguments...);
    }

    // LineBytes보다 긴 줄은 쓰지 않는다.
    template <class... Arguments>
    void FormatColored(LinearColor color, StringView format,
                       const Arguments&... arguments) noexcept {
        char storage[LineBytes];
        FixedStringBuilder line{Span<char>(storage)};
        if (line.TryAppendFormat(format, arguments...).IsOk()) {
            AddLine(line.View(), color);
        }
    }

    // 쌓는 줄과 상관없이 그 자리에 쓴다.
    void AddAt(int32 x, int32 y, StringView text, LinearColor color) noexcept {
        count_ += canvas_.AddShadowedString(x, y, text, color) ? 1u : 0u;
    }

    template <class... Arguments>
    void FormatAt(int32 x, int32 y, StringView format, const Arguments&... arguments) noexcept {
        char storage[LineBytes];
        FixedStringBuilder line{Span<char>(storage)};
        if (line.TryAppendFormat(format, arguments...).IsOk()) {
            AddAt(x, y, line.View(), TextColor);
        }
    }

    // 쓴 줄 수다.
    uint32 Count() const noexcept {
        return count_;
    }

private:
    static constexpr int32 Left = 20;
    static constexpr int32 Top = 20;
    static constexpr int32 LineStep = 14;
    static constexpr usize LineBytes = 160;

    void AddLine(StringView text, LinearColor color) noexcept {
        AddAt(Left, y_, text, color);
        y_ += LineStep;
    }

    PostCanvasText& canvas_;
    int32 y_ = Top;
    uint32 count_ = 0;
};

} // namespace rocks::render
