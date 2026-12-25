#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 글자와 줄을 합친 상한이다(넘으면 넣지 않는다).
inline constexpr usize DebugTextBatchMaxItems = 4096;

// 월드의 한 자리에 뜨는 글자다. 글은 DebugTextBatch::TextOf로 읽는다.
struct DebugTextLabel {
    Vec3d location;
    Color color;
    usize textBegin = 0;
    usize textBytes = 0;
};

// 화면 왼쪽 위에서 아래로 쌓이는 줄이다. 글이 비면 한 줄을 띄운다.
struct DebugTextLine {
    Color color;
    usize textBegin = 0;
    usize textBytes = 0;
};

// view 하나에 보일 디버그 글자다(Docs/Design/EngineRuntime 45.4절). DebugTextSource가 채우고 그리는
// 쪽이 읽는다. 글을 한 버퍼에 모으므로 자리가 잡힌 뒤에는 매 프레임 다시 채워도 할당하지 않는다.
//
// 사용 예(채우기):
//   out.AddLine("Cover points");
//   out.AddLabel(point.location, "12", Color::Green());
// 사용 예(읽기):
//   for (const DebugTextLabel& label : batch.Labels()) {
//       Draw(label.location, batch.TextOf(label), label.color);
//   }
class ROCKS_WORLD_API DebugTextBatch {
public:
    explicit DebugTextBatch(Allocator& allocator) noexcept;

    DebugTextBatch(const DebugTextBatch&) = delete;
    DebugTextBatch& operator=(const DebugTextBatch&) = delete;

    // 흰 글자를 넣는다. 자리가 유한하지 않거나 글이 비었거나 잘못된 UTF-8이면 넣지 않는다.
    void AddLabel(const Vec3d& location, StringView text) noexcept;
    void AddLabel(const Vec3d& location, StringView text, Color color) noexcept;
    // 흰 줄을 넣는다. 줄은 넣은 차례로 쌓인다. 잘못된 UTF-8이면 넣지 않는다.
    void AddLine(StringView text) noexcept;
    void AddLine(StringView text, Color color) noexcept;

    Span<const DebugTextLabel> Labels() const noexcept {
        return labels_.View();
    }

    Span<const DebugTextLine> Lines() const noexcept {
        return lines_.View();
    }

    // 글이다. 다음 Add와 Clear까지 유효하다.
    StringView TextOf(const DebugTextLabel& label) const noexcept;
    StringView TextOf(const DebugTextLine& line) const noexcept;

    bool IsEmpty() const noexcept {
        return labels_.IsEmpty() && lines_.IsEmpty();
    }

    // 상한에 닿았다. 가까운 것부터 넣는 공급자는 여기서 멈춘다.
    bool IsFull() const noexcept {
        return labels_.Size() + lines_.Size() >= DebugTextBatchMaxItems;
    }

    // 상한이나 할당 실패로 넣지 못한 것이 있다. Clear가 지운다.
    bool IsIncomplete() const noexcept {
        return incomplete_;
    }

    void Clear() noexcept;

private:
    // 글을 버퍼 끝에 붙인다. 자리가 없거나 상한이면 거짓이다.
    bool Store(StringView text, usize& begin) noexcept;

    Array<DebugTextLabel> labels_;
    Array<DebugTextLine> lines_;
    Array<char> text_;
    bool incomplete_ = false;
};

} // namespace rocks
