#include "DrawDebuggerScreen.h"

#include "DebuggerKeys.h"
#include "DebuggerPlayer.h"
#include "DrawReport.h"

#include <Core/Text/StringBuilder.h>
#include <InputActions/InputKey.h>
#include <World/Debug/DebugTextBatch.h>

namespace rocks::detail {

namespace {

constexpr usize LineBytes = 512;
constexpr Color HeaderBackground(0, 0, 0, 100);
constexpr Color DisabledColor(128, 128, 128, 255);

// 안내 줄에 보이는 키의 이름이다. 기본 키는 짧게 적는다.
void AppendKey(input::Key key, StringBuilderBase& out) noexcept {
    const usize first = static_cast<usize>(input::Key::Numpad0);
    const usize last = static_cast<usize>(input::Key::Numpad9);
    const usize code = static_cast<usize>(key);
    if (key == input::Key::Apostrophe) {
        out.Append("'");
    } else if (code >= first && code <= last) {
        out.AppendFormat("Num{}", static_cast<uint64>(code - first));
    } else if (key == input::Key::NumpadAdd) {
        out.Append("Num+");
    } else if (key == input::Key::NumpadSubtract) {
        out.Append("Num-");
    } else if (key == input::Key::Grave) {
        out.Append("`");
    } else {
        out.Append(input::InputKeyName(input::InputKey::FromKey(key)));
    }
}

void DrawHelp(const DebuggerPlayer& player, const DebuggerKeys& keys,
              DebugTextBatch& out) noexcept {
    char buffer[LineBytes];
    FixedStringBuilder text(buffer);
    text.Append("Tap [");
    AppendKey(keys.activation, text);
    text.Append("] to close or hold to select a new pawn (hold [Shift+");
    AppendKey(keys.activation, text);
    text.Append("] to select the local player). Use [");
    AppendKey(keys.slots[0], text);
    text.Append("]-[");
    AppendKey(keys.slots[DebuggerSlotsPerRow - 1], text);
    text.Append("] to toggle categories");
    if (player.RowCount() > 1) {
        text.Append(" and [");
        AppendKey(keys.previousRow, text);
        text.Append("], [");
        AppendKey(keys.nextRow, text);
        text.Append("] to change the row");
    }

    text.Append(".");
    out.BeginLine();
    out.SetLineBackground(HeaderBackground);
    out.AddRun(text.View());
}

void DrawTarget(const DebuggerPlayer& player, double gameSeconds, DebugTextBatch& out) noexcept {
    out.BeginLine();
    out.SetLineBackground(HeaderBackground);
    out.AddRun("Debug actor: ");
    if (player.TargetName().IsEmpty()) {
        out.AddRun("none", DisabledColor);
    } else {
        out.AddRun(player.TargetName(), Color::Yellow());
        if (player.Target().IsNull()) {
            out.AddRun(" (destroyed)", Color::Red());
        }
    }

    char buffer[LineBytes];
    FixedStringBuilder time(buffer);
    time.AppendFormat("   Time: {:.2f}s", gameSeconds);
    out.AddRun(time.View());
}

void DrawScreenTools(const DebuggerPlayer& player, const DebuggerKeys& keys,
                     DebugTextBatch& out) noexcept {
    char buffer[LineBytes];
    FixedStringBuilder text(buffer);
    AppendKey(keys.camera, text);
    text.Append(": Camera");
    out.BeginLine();
    out.SetLineBackground(HeaderBackground);
    out.AddRun(text.View(), player.camera.IsOn() ? Color::Green() : DisabledColor);
    text.Clear();
    text.Append("   Ctrl+");
    AppendKey(keys.gameUi, text);
    text.Append(": Game UI");
    out.AddRun(text.View(), player.isGameUiHidden ? DisabledColor : Color::Green());
}

void DrawCategoryRows(const DebuggerPlayer& player, DebugTextBatch& out) noexcept {
    usize row = player.RowCount();
    for (const DebuggerCategory& category : player.Categories()) {
        const usize categoryRow = category.slot / DebuggerSlotsPerRow;
        if (categoryRow != row) {
            row = categoryRow;
            out.BeginLine();
            out.SetLineBackground(HeaderBackground);
        }

        // 숫자 키가 듣는 줄에만 숫자를 보인다.
        if (row == player.Row()) {
            char buffer[LineBytes];
            FixedStringBuilder digit(buffer);
            digit.AppendFormat("{}:", static_cast<uint64>(category.slot % DebuggerSlotsPerRow));
            out.AddRun(digit.View(), Color::Yellow());
        }

        out.AddRun(category.type.name, category.isEnabled ? Color::Green() : DisabledColor);
        out.AddRun("  ");
    }
}

} // namespace

void DrawDebuggerScreen(const DebuggerPlayer& player, const DebuggerKeys& keys, double gameSeconds,
                        DebugTextBatch& out) noexcept {
    DrawHelp(player, keys, out);
    DrawTarget(player, gameSeconds, out);
    DrawScreenTools(player, keys, out);
    DrawCategoryRows(player, out);
    for (const DebuggerCategory& category : player.Categories()) {
        const bool isShown =
            category.isEnabled && (!category.type.needsTarget || !player.Target().IsNull());
        if (!isShown) {
            continue;
        }

        if (category.type.showsName) {
            out.BeginLine();
            out.AddRun("[CATEGORY: ");
            out.AddRun(category.type.name, Color::Green());
            out.AddRun("]");
        }

        AppendTexts(category.report->Texts(), out);
        if (category.report->IsIncomplete()) {
            out.AddLine("(incomplete)", Color::Red());
        }
    }
}

} // namespace rocks::detail
