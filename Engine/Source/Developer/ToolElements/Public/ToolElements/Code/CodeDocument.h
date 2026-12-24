#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <ToolElements/Code/CodeChange.h>
#include <ToolElements/Code/CodeEditKind.h>
#include <ToolElements/Code/CodeReplacement.h>
#include <ToolElements/Code/CodeSelection.h>
#include <ToolElements/Code/LineEnding.h>

namespace rocks::ui {

// 되돌리기에 보관하는 글자의 한도다. 넘으면 오래된 칸부터 버리고, 마지막 칸은 남긴다.
inline constexpr usize CodeHistoryByteLimit = 16 * 1024 * 1024;

// 줄 단위로 든 소스 글이다(Docs/Design/UiToolkit 53.13.3절). 편집 비용은 문서 크기가 아니라 바뀐
// 줄에 비례한다(줄 수가 달라지면 줄 배열을 옮기는 비용이 더해진다). 화면 없이 쓸 수 있다.
//
//   - 줄은 적어도 하나다. 빈 문서는 빈 줄 하나다.
//   - 줄 끝은 LF·CRLF·CR을 모두 읽고, 처음 만난 형식을 기억해 CopyText가 그 형식으로 내보낸다.
//   - 편집은 모두 되거나 전혀 되지 않는다. 메모리가 모자라면 글자와 되돌리기 기록이 전과 같다.
//   - Line이 돌려준 글자는 다음 편집까지 유효하다.
//
// 스레드: 한 스레드에서만 쓴다.
//
// 사용 예:
//   CodeDocument document(allocator);
//   (void)document.SetText("int a;\nint b;\n");
//   (void)document.Replace({{1, 4}, {1, 5}}, "count", CodeSelection::At({1, 5}));
//   document.Line(1);                       // "int count;"
//   if (auto selection = document.Undo()) { /* selection.Value()를 다시 고른다 */ }
class ROCKS_TOOLELEMENTS_API CodeDocument {
public:
    explicit CodeDocument(Allocator& allocator) noexcept;
    ~CodeDocument() noexcept;
    CodeDocument(const CodeDocument&) = delete;
    CodeDocument& operator=(const CodeDocument&) = delete;

    // 글 전체를 바꾸고 되돌리기 기록을 비운다. 저장한 상태로 본다. 오류: 잘못된 UTF-8은
    // InvalidArgument, 할당 실패는 그 오류다.
    Result<void> SetText(StringView text) noexcept;
    // 문서의 줄 끝 형식으로 out에 더한다.
    Result<void> CopyText(String& out) const noexcept;
    // range를 \n 줄 끝으로 out에 더한다(클립보드). 구간이 문서 밖이면 InvalidArgument다.
    Result<void> CopyRange(const CodeRange& range, String& out) const noexcept;

    usize LineCount() const noexcept;
    StringView Line(usize line) const noexcept;
    CodePosition End() const noexcept;
    // 문서 안의 가장 가까운 자리다. 글자(코드 포인트) 가운데면 그 글자 앞이다.
    CodePosition Clamp(CodePosition position) const noexcept;
    LineEnding GetLineEnding() const noexcept;
    void SetLineEnding(LineEnding ending) noexcept;

    // range를 text로 바꾼다. before는 편집 전 선택이고 되돌리면 돌아온다. 새 글의 끝을 돌려준다.
    // 오류: 구간이 문서 밖이거나 글자 가운데를 자르거나 text가 잘못된 UTF-8이면 InvalidArgument다.
    Result<CodePosition> Replace(const CodeRange& range, StringView text,
                                 const CodeSelection& before,
                                 CodeEditKind kind = CodeEditKind::Separate) noexcept;
    // 여러 구간을 한 번에 바꾼다(되돌리기 한 칸). 구간은 편집 전 자리이고, 앞에서부터 겹치지 않게
    // 있어야 한다(아니면 InvalidArgument). after는 편집 뒤 선택이다(다시 하면 돌아온다).
    Result<void> ReplaceMany(Span<const CodeReplacement> replacements, const CodeSelection& before,
                             const CodeSelection& after) noexcept;
    // 앞 편집 뒤의 선택을 정한다(다시 하기가 되살린다). Replace는 새 글의 끝으로 정해 둔다.
    void SetLastSelection(const CodeSelection& after) noexcept;

    bool CanUndo() const noexcept;
    bool CanRedo() const noexcept;
    // 되돌리거나 다시 하고 그때의 선택을 돌려준다. 할 것이 없으면 NotFound다.
    Result<CodeSelection> Undo() noexcept;
    Result<CodeSelection> Redo() noexcept;
    // 다음 Typing·Erasing 편집을 새 칸으로 시작한다(caret을 옮겼을 때).
    void BreakMerge() noexcept;
    void ClearHistory() noexcept;

    // 지금을 저장한 상태로 본다.
    void MarkSaved() noexcept;
    // 저장한 상태와 다른지다. 되돌려서 저장한 상태로 돌아오면 다시 거짓이다. 조합이 잠시 치운 글
    // (HoldDelete)은 편집이 아니므로 세지 않는다.
    bool IsModified() const noexcept;

    // range를 잠시 지운다. 기록에 남지 않는다(여러 줄을 고른 채 IME 조합을 시작할 때 —
    // 53.13.4절). RestoreHeld가 되살릴 때까지 다른 편집은 NotReady다. 되살리기는 실패하지 않는다.
    Result<void> HoldDelete(const CodeRange& range) noexcept;
    void RestoreHeld() noexcept;
    bool IsHolding() const noexcept;

    // 줄이 바뀔 때마다 부른다. 호출 안에서 문서를 고치지 않는다.
    void SetOnChanged(Delegate<void(const CodeChange&)>&& callback) noexcept;
    // 편집할 때마다 커진다.
    uint64 Revision() const noexcept;

private:
    // 바꾼 구간 하나다. 글자는 Step의 removed·inserted에 차례로 이어 붙인다.
    struct Patch {
        CodeRange before{};
        CodeRange after{};
        usize removedBytes = 0;
        usize insertedBytes = 0;
    };

    // 되돌리기 한 칸이다.
    struct Step {
        explicit Step(Allocator& allocator) noexcept;
        usize ByteCount() const noexcept;

        Array<Patch> patches;
        String removed;
        String inserted;
        CodeSelection selectionBefore{};
        CodeSelection selectionAfter{};
        CodeEditKind kind = CodeEditKind::Separate;
    };

    // 이어진 구간들이 새로 만든 줄 묶음이다. 새 줄은 Prepared::lines의 [firstNewLine,
    // +insertedLines)다.
    struct Block {
        usize firstLine = 0;
        usize removedLines = 0;
        usize firstNewLine = 0;
        usize insertedLines = 0;
    };

    // 실패할 수 있는 일을 모두 끝낸 편집이다. Commit은 옮기기만 한다.
    struct Prepared {
        explicit Prepared(Allocator& allocator) noexcept;

        Array<String> lines;
        Array<Block> blocks;
        // 줄 수가 달라지는 묶음이 여럿이면 줄 배열을 새로 짓는다.
        Array<String> rebuilt;
        bool rebuild = false;
    };

    // HoldDelete가 치운 줄이다.
    struct Held {
        usize firstLine = 0;
        Array<String> lines;
    };

    bool IsValid(const CodeRange& range) const noexcept;
    Result<void> Describe(Span<const CodeReplacement> replacements, Step& step) const noexcept;
    // step을 적용하거나(forward) 되돌릴 새 줄을 만든다.
    Result<void> Prepare(const Step& step, bool forward, Prepared& prepared) noexcept;
    void Commit(Prepared& prepared) noexcept;
    void NotifyBlocks(Span<const Block> blocks) noexcept;
    bool CanMerge(const Step& next) const noexcept;
    // 앞 칸에 next를 합친다. 실패하면 앞 칸은 그대로다.
    Result<void> MergeIntoLast(const Step& next) noexcept;
    void Push(Step&& step) noexcept;
    void DropRedo() noexcept;
    void TrimHistory() noexcept;

    Allocator& allocator_;
    Array<String> lines_;
    Array<Step> undo_;
    Array<Step> redo_;
    Optional<Held> held_{};
    usize historyBytes_ = 0;
    // 저장했을 때의 undo_ 칸 수다. 그 상태로 돌아갈 수 없으면 비어 있다.
    Optional<usize> savedDepth_ = usize{0};
    Delegate<void(const CodeChange&)> changed_;
    uint64 revision_ = 0;
    LineEnding ending_ = LineEnding::Lf;
    bool mergeBroken_ = true;
};

} // namespace rocks::ui
