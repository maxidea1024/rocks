#pragma once

#include <Localization/Loc.h>

// 여러 모듈이 같이 쓰는 UI 문구다(Docs/Design/Localization 6.1절 — 같은 문구를 한 번만 번역한다).
// 단추·메뉴·툴팁의 고정 문구가 여기 있는 원문과 같고 문맥이 같으면(편집 동작 이름, 대화상자
// 단추) 부품 키를 새로 만들지 말고 이 상수를 쓴다. 서식이 붙는 문구("Undo {Title}")나 문맥마다
// 번역이 갈릴 수 있는 머리 글자("Type"·"File")는 부품 키를 둔다.
//
// 사용 예:
//   menu.AddEntry(ui::CommonText::Copy, copyAction);
//   CustomDialogButton buttons[] = {{.text = ui::CommonText::Ok},
//                                   {.text = ui::CommonText::Cancel}};
namespace rocks::ui::CommonText {

// 대화상자 단추·창 단추 툴팁이다.
inline constexpr TextLiteral Ok = Loc("Common.Ok", "OK", {.note = "Dialog button that accepts."});
inline constexpr TextLiteral Cancel =
    Loc("Common.Cancel", "Cancel", {.note = "Dialog or progress button that cancels."});
inline constexpr TextLiteral Apply =
    Loc("Common.Apply", "Apply", {.note = "Dialog button that applies changes."});
inline constexpr TextLiteral Close =
    Loc("Common.Close", "Close", {.note = "Verb. Button or tool tip that closes a window."});
inline constexpr TextLiteral Yes =
    Loc("Common.Yes", "Yes", {.note = "Answer button in a question dialog."});
inline constexpr TextLiteral No =
    Loc("Common.No", "No", {.note = "Answer button in a question dialog (not a number)."});
inline constexpr TextLiteral Save =
    Loc("Common.Save", "Save", {.note = "Verb. Command name or dialog button."});

// 편집 동작 이름이다(메뉴 항목·명령 이름 — 동사). "Undo {Operation}" 같은 서식의 인자로 들어가는
// 작업 이름은 언어에 따라 명사형이라 부품 키를 둔다.
inline constexpr TextLiteral Undo = Loc("Common.Undo", "Undo", {.note = "Verb. Command name."});
inline constexpr TextLiteral Redo = Loc("Common.Redo", "Redo", {.note = "Verb. Command name."});
inline constexpr TextLiteral Cut = Loc("Common.Cut", "Cut", {.note = "Verb. Command name."});
inline constexpr TextLiteral Copy = Loc("Common.Copy", "Copy", {.note = "Verb. Command name."});
inline constexpr TextLiteral Paste = Loc("Common.Paste", "Paste", {.note = "Verb. Command name."});
inline constexpr TextLiteral SelectAll =
    Loc("Common.SelectAll", "Select All", {.note = "Verb phrase. Command name in text menus."});
inline constexpr TextLiteral Delete =
    Loc("Common.Delete", "Delete", {.note = "Verb. Command name or dialog button."});
inline constexpr TextLiteral Duplicate =
    Loc("Common.Duplicate", "Duplicate", {.note = "Verb. Command name."});
inline constexpr TextLiteral Rename =
    Loc("Common.Rename", "Rename", {.note = "Verb. Command name."});

} // namespace rocks::ui::CommonText
