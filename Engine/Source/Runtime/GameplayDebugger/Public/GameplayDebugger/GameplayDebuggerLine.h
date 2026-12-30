#pragma once

#include <Base/TypeTraits.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <World/Debug/DebugTextBatch.h>

namespace rocks {

// 보고서의 줄 하나를 채운다(Docs/Design/GameplayDebugger 3.1절). GameplayDebuggerReport::Line이
// 돌려준다. 다음 줄을 시작하거나 단을 옮기기 전까지 쓴다.
//
// 값은 글, 참거짓, 정수, 실수(소수 둘째 자리까지), Vec3d, Formatter가 있는 타입이다. 잘못된 UTF-8은
// 넣지 않는다.
//
// 사용 예:
//   out.Line().Text("Health: ").Value(health).Text(" / ").Value(maxHealth);
//   out.Line().Text("Point #3").At(312.0f).Colored(Color::Green(), score);
class ROCKS_GAMEPLAYDEBUGGER_API GameplayDebuggerLine {
public:
    explicit GameplayDebuggerLine(DebugTextBatch& batch) noexcept : batch_(batch) {
    }

    // 흰색이다. 이름표에 쓴다.
    template <class T>
    GameplayDebuggerLine& Text(const T& value) noexcept {
        return Colored(Color::White(), value);
    }

    // 노란색이다. 값에 쓴다.
    template <class T>
    GameplayDebuggerLine& Value(const T& value) noexcept {
        return Colored(Color::Yellow(), value);
    }

    template <class T>
    GameplayDebuggerLine& Colored(Color color, const T& value) noexcept {
        using Type = RemoveCvT<T>;
        if constexpr (IsSameV<Type, Vec3d>) {
            return Append(color, "({:.2f}, {:.2f}, {:.2f})", value.x, value.y, value.z);
        } else if constexpr (IsSameV<Type, float> || IsSameV<Type, double>) {
            return Append(color, "{:.2f}", value);
        } else if constexpr (IsSameV<Type, String>) {
            // 긴 글도 자르지 않는다.
            return AppendText(color, value.View());
        } else if constexpr (IsConvertibleV<const T&, StringView>) {
            return AppendText(color, value);
        } else {
            return Append(color, "{}", value);
        }
    }

    // 다음 조각을 줄 왼쪽에서 x 픽셀에 놓는다. 앞 조각이 그 자리를 넘었으면 앞 조각 뒤에 붙는다.
    GameplayDebuggerLine& At(float x) noexcept;
    // 줄의 바탕이다. 단의 폭만큼 칠한다.
    GameplayDebuggerLine& Background(Color color) noexcept;
    // 줄 아래에 막대를 그린다. fraction은 채운 몫이고 0에서 1로 자른다.
    GameplayDebuggerLine& Bar(float x, float width, float fraction, Color color) noexcept;

private:
    static constexpr usize ValueBytes = 256;

    template <class... Args>
    GameplayDebuggerLine& Append(Color color, StringView format, const Args&... args) noexcept {
        char buffer[ValueBytes];
        FixedStringBuilder text(buffer);
        text.AppendFormat(format, args...);
        return AppendText(color, text.View());
    }

    GameplayDebuggerLine& AppendText(Color color, StringView text) noexcept;

    DebugTextBatch& batch_;
    // 다음 조각의 자리다.
    float nextX_ = DebugTextRunFollows;
};

} // namespace rocks
