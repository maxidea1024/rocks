#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 글자, 줄, 조각, 막대를 합친 상한이다(넘으면 넣지 않는다). 줄과 그 첫 조각은 하나로 센다.
inline constexpr usize DebugTextBatchMaxItems = 4096;
// 앞 조각에 이어 붙는 조각의 x다.
inline constexpr float DebugTextRunFollows = -1.0f;
// 조각, 막대, 단의 자리와 폭의 상한이다(픽셀). 넘는 값은 이 값으로 자른다.
inline constexpr float DebugTextMaxPixels = 1.0e6f;
// 단에 들지 않은 줄의 단 번호다.
inline constexpr usize DebugTextNoColumn = NumericLimits<usize>::Max();

// 월드의 자리에 글자를 놓는 방법이다.
enum class DebugTextAnchor : uint8 {
    // 자리가 글자의 왼쪽 위다.
    TopLeft,
    // 자리 바로 위에 글자를 가운데 맞춘다.
    BottomCenter
};

// 월드의 한 자리에 뜨는 글자다. 글은 DebugTextBatch::TextOf로 읽는다.
struct DebugTextLabel {
    Vec3d location;
    Color color;
    usize textBegin = 0;
    usize textBytes = 0;
    DebugTextAnchor anchor = DebugTextAnchor::TopLeft;
};

// 줄 안에서 색이 같은 글 한 조각이다. 줄바꿈은 들어 있지 않다.
struct DebugTextRun {
    Color color;
    // 줄 왼쪽에서 잰 픽셀이다. DebugTextRunFollows면 앞 조각 바로 뒤다.
    float x = DebugTextRunFollows;
    usize textBegin = 0;
    usize textBytes = 0;
};

// 화면 왼쪽 위에서 아래로 쌓이는 줄이다. 조각이 없으면 한 줄을 띄운다.
struct DebugTextLine {
    usize firstRun = 0;
    usize runCount = 0;
    usize firstBar = 0;
    usize barCount = 0;
    // DebugTextBatch::Columns의 번호다. 단 밖이면 DebugTextNoColumn이다.
    usize column = DebugTextNoColumn;
    // 줄의 바탕이다. 알파가 0이면 없다.
    Color background = Color(0, 0, 0, 0);
};

// 줄 아래에 그리는 막대다.
struct DebugTextBar {
    // 줄 왼쪽에서 잰 픽셀이다.
    float x = 0.0f;
    float width = 0.0f;
    // 채운 몫이다(0에서 1).
    float fraction = 0.0f;
    Color color;
};

// 줄이 따로 쌓이는 단이다.
struct DebugTextColumn {
    // 단 밖의 줄이 시작하는 자리에서 잰 픽셀이다.
    float x = 0.0f;
    // 같은 높이에서 시작하는 단의 묶음 번호다.
    usize group = 0;
};

// view 하나에 보일 디버그 글자다(Docs/Design/EngineRuntime 45.4절). DebugTextSource가 채우고 그리는
// 쪽이 읽는다. 글을 한 버퍼에 모으므로 자리가 잡힌 뒤에는 매 프레임 다시 채워도 할당하지 않는다.
//
// 사용 예(채우기):
//   out.AddLine("Cover points");
//   out.AddLabel(point.location, "12", Color::Green());
//
//   out.BeginLine();                              // 한 줄에 여러 색
//   out.AddRun("State: ");
//   out.AddRun("Running", Color::Yellow());
//   out.AddRunAt(300.0f, "0.82");                 // 표의 다음 칸
//
//   out.BeginColumns(0.0f);                       // 나란한 단 둘
//   out.AddLine("left");
//   out.BeginColumn(600.0f);
//   out.AddLine("right");
//   out.EndColumns();
// 사용 예(읽기):
//   for (const DebugTextLabel& label : batch.Labels()) {
//       Draw(label.location, batch.TextOf(label), label.color);
//   }
//   for (const DebugTextLine& line : batch.Lines()) {
//       for (const DebugTextRun& run : batch.RunsOf(line)) { Draw(batch.TextOf(run), run.color); }
//   }
class ROCKS_WORLD_API DebugTextBatch {
public:
    explicit DebugTextBatch(Allocator& allocator) noexcept;

    DebugTextBatch(const DebugTextBatch&) = delete;
    DebugTextBatch& operator=(const DebugTextBatch&) = delete;

    // 흰 글자를 넣는다. 자리가 유한하지 않거나 글이 비었거나 잘못된 UTF-8이면 넣지 않는다.
    void AddLabel(const Vec3d& location, StringView text) noexcept;
    void AddLabel(const Vec3d& location, StringView text, Color color,
                  DebugTextAnchor anchor = DebugTextAnchor::TopLeft) noexcept;

    // 조각 하나짜리 줄을 넣는다. 줄은 넣은 차례로 쌓인다. 글에 줄바꿈이 있으면 줄을 나눈다. 잘못된
    // UTF-8이면 넣지 않는다.
    void AddLine(StringView text) noexcept;
    void AddLine(StringView text, Color color) noexcept;

    // 새 줄을 시작한다. 조각을 넣지 않으면 빈 줄이다.
    void BeginLine() noexcept;
    // 지금 줄에 조각을 붙인다. 시작한 줄이 없으면(AddLine 뒤도 그렇다) 새 줄을 시작한다. 글에
    // 줄바꿈이 있으면 줄을 나누고, 나뉜 줄은 왼쪽 끝에서 시작한다. 빈 글과 잘못된 UTF-8은 넣지
    // 않는다.
    void AddRun(StringView text) noexcept;
    void AddRun(StringView text, Color color) noexcept;
    // 줄 왼쪽에서 x 픽셀에 조각을 놓는다. 앞 조각이 그 자리를 넘었으면 앞 조각 뒤에 붙는다. x가
    // 유한하지 않거나 0보다 작으면 넣지 않는다.
    void AddRunAt(float x, StringView text) noexcept;
    void AddRunAt(float x, StringView text, Color color) noexcept;
    // 지금 줄의 바탕이다. 단의 폭만큼 칠한다. 글을 넣기 전에 불러도 되고 뒤에 불러도 된다.
    // 줄바꿈으로 나뉜 줄도 모두 같은 바탕이다. 시작한 줄이 없으면 새 줄을 시작한다.
    void SetLineBackground(Color color) noexcept;
    // 지금 줄 아래에 막대를 그린다. fraction은 채운 몫이고 0에서 1로 자른다. 유한하지 않은 값과
    // 0 이하의 폭은 넣지 않는다. 시작한 줄이 없으면 새 줄을 시작한다.
    void AddLineBar(float x, float width, float fraction, Color color) noexcept;

    // 나란한 단을 시작한다. x는 단 밖의 줄이 시작하는 자리에서 잰 첫 단의 픽셀이다(유한하지
    // 않거나 0보다 작으면 0). 단에서 화면 아래로 넘친 줄은 묶음의 단들 오른쪽으로 이어진다. 이미
    // 단 안이면 앞 단을 끝내고 시작한다.
    void BeginColumns(float x) noexcept;
    // 다음 단으로 간다. 첫 단과 같은 높이에서 시작한다. 단 밖이면 BeginColumns와 같다.
    void BeginColumn(float x) noexcept;
    // 지금 줄과 단을 끝낸다. 다음 줄은 가장 긴 단의 아래다. 공급자 하나가 끝나면
    // DebugTextSubsystem이 부른다. 그래서 끝내지 않은 줄과 단이 다음 공급자로 넘어가지 않는다.
    void EndColumns() noexcept;

    Span<const DebugTextLabel> Labels() const noexcept {
        return labels_.View();
    }

    Span<const DebugTextLine> Lines() const noexcept {
        return lines_.View();
    }

    Span<const DebugTextColumn> Columns() const noexcept {
        return columns_.View();
    }

    // 줄의 조각과 막대다. 다음 Add와 Clear까지 유효하다.
    Span<const DebugTextRun> RunsOf(const DebugTextLine& line) const noexcept;
    Span<const DebugTextBar> BarsOf(const DebugTextLine& line) const noexcept;

    // 글이다. 다음 Add와 Clear까지 유효하다.
    StringView TextOf(const DebugTextLabel& label) const noexcept;
    StringView TextOf(const DebugTextRun& run) const noexcept;

    bool IsEmpty() const noexcept {
        return labels_.IsEmpty() && lines_.IsEmpty();
    }

    // 상한에 닿았다. 가까운 것부터 넣는 공급자는 여기서 멈춘다.
    bool IsFull() const noexcept {
        return itemCount_ >= DebugTextBatchMaxItems;
    }

    // 상한이나 할당 실패로 넣지 못한 것이 있다. Clear가 지운다.
    bool IsIncomplete() const noexcept {
        return incomplete_;
    }

    void Clear() noexcept;

private:
    // 지금 줄이 없으면 시작한다. 시작하지 못했으면 거짓이다.
    bool EnsureLine() noexcept;
    // 바탕 없는 새 줄을 시작한다. 시작하지 못했으면 거짓이다.
    bool StartLine() noexcept;
    // 줄 하나를 더한다. 자리가 없거나 상한이면 거짓이다.
    bool PushLine() noexcept;
    // 줄바꿈이 없는 조각을 지금 줄에 붙인다.
    void PushRun(float x, StringView text, Color color) noexcept;
    // 글을 줄바꿈에서 나눠 넣는다. 첫 조각은 x에 놓는다.
    void AddText(float x, StringView text, Color color) noexcept;
    // 글을 버퍼 끝에 붙인다. 자리가 없으면 거짓이다.
    bool Store(StringView text, usize& begin) noexcept;
    void PushColumn(float x) noexcept;
    StringView TextAt(usize begin, usize bytes) const noexcept;

    Array<DebugTextLabel> labels_;
    Array<DebugTextLine> lines_;
    Array<DebugTextRun> runs_;
    Array<DebugTextBar> bars_;
    Array<DebugTextColumn> columns_;
    Array<char> text_;
    // 상한에 세는 수다.
    usize itemCount_ = 0;
    // 지금 단이다.
    usize column_ = DebugTextNoColumn;
    usize columnGroups_ = 0;
    // 지금 줄이 줄바꿈으로 나뉘었으면 그 첫 줄이다.
    usize lineStart_ = 0;
    // 줄바꿈으로 나뉜 줄이 이어받는 바탕이다.
    Color background_ = Color(0, 0, 0, 0);
    // 조각을 더 붙일 줄이 있다.
    bool lineOpen_ = false;
    // 상한에 걸려 버린 줄이다. 뒤의 조각이 앞줄에 붙지 않게 한다.
    bool lineDropped_ = false;
    bool incomplete_ = false;
};

} // namespace rocks
