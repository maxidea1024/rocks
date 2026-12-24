#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <Progress/ProgressCounter.h>
#include <Progress/ProgressTaskHandle.h>

namespace rocks::editor {

// 진행 창의 글을 고른다.
enum class ImportProgressKind : uint8 {
    Import,
    Reimport,
};

// 임포트·재임포트 한 바퀴(기다림 없이 도는 동기 구간)의 진행 작업이다(Docs/Design/RocksStrata
// 23.9절 ST8c5 — UE FScopedSlowTask "Importing"·"Reimporting..."). Asset Browser와 에셋 창이 함께
// 쓴다. 최상위 Blocking 작업(셸 진행 창)을 열고 일괄 수 계수로 진행을 보이며, 항목에 들어갈 때 글을
// 바꾼다. 일괄이 둘 이상이면 Cancel을 받는다.
//
// 사용(흐름의 바퀴 — 스택 객체):
//   ImportProgress progress(ImportProgressKind::Import, files.Size(), next, progressWarned);
//   while (next < files.Size()) {
//       if (progress.IsCancellationRequested()) { progress.MarkCancelled(); break; }
//       progress.EnterItem(name);      // "Importing \"Rock\"..."
//       ... 파일 하나 ...
//       progress.FinishItem();
//   }
//
// 진행 hub가 꺼져 있으면(NotReady — 명령 도구·hub 없는 시험) 작업 없이 돌고 Debug 한 줄이다. 그
// 밖의 시작·계수 실패는 동작마다 Warning 한 번(warned) 뒤 진행 없이 돈다(임포트를 막지 않는다 —
// 계수 실패면 연 작업도 바로 끝낸다, 보고가 없으면 창도 Cancel도 없으므로). 소멸이 작업을
// 끝낸다(Succeeded, MarkCancelled 뒤면 Cancelled). UI 스레드 전용이다.
class ROCKS_EDITORFRAMEWORK_API ImportProgress {
public:
    // total은 일괄 항목 수, done은 이미 지난 항목 수다(다시 연 바퀴도 전체에서 이어 보인다). done이
    // total 이상이면 작업을 열지 않는다. warned는 동작 하나의 Warning 여부다(흐름 소유 — 이
    // 객체보다 오래 산다).
    ImportProgress(ImportProgressKind kind, usize total, usize done, bool& warned) noexcept;
    ~ImportProgress() noexcept;

    ImportProgress(const ImportProgress&) = delete;
    ImportProgress& operator=(const ImportProgress&) = delete;

    // 항목 하나에 들어간다(임포트는 원본 파일 이름에서 확장자를 뗀 줄기, 재임포트는 에셋 이름).
    void EnterItem(StringView name) noexcept;
    // 들어간 항목을 마친다(계수 하나 — UI 스레드 보고라 hub UI 펌프가 진행 창을 그린다).
    void FinishItem() noexcept;

    // 사용자가 진행 창 Cancel을 눌렀는지다(작업이 없으면 거짓).
    bool IsCancellationRequested() const noexcept;
    // 작업을 Cancelled로 끝내게 한다.
    void MarkCancelled() noexcept {
        cancelled_ = true;
    }

private:
    ProgressTaskHandle task_;
    ProgressCounter counter_;
    ImportProgressKind kind_;
    bool entered_ = false;
    bool cancelled_ = false;
};

} // namespace rocks::editor
