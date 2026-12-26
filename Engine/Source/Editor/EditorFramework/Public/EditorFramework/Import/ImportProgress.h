#pragma once

#include <Base/Types.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <Progress/ProgressBinding.h>
#include <Progress/ProgressScope.h>
#include <Progress/ProgressTaskHandle.h>

namespace rocks::editor {

// 진행 창의 글을 고른다.
enum class ImportProgressKind : uint8 {
    Import,
    Reimport,
};

// 임포트·재임포트 한 바퀴(기다림 없이 도는 동기 구간)의 진행 작업이다(Docs/Design/RocksStrata
// 23.9절·23.10절 7 — UE FScopedSlowTask "Importing"·"Reimporting..."). Asset Browser와 에셋 창이
// 함께 쓴다. 최상위 Blocking 작업(셸 진행 창)을 열어 이 스레드에 바인딩하고, 항목마다 한 구간씩
// 비율로 보인다. 그래서 임포터가 알리는 진행이 그 항목의 몫을 채우고, 진행 창의 Cancel을 임포터가
// 본다. 일괄이 둘 이상이거나 임포터가 취소를 받으면 Cancel을 보인다.
//
// 사용(흐름의 바퀴 — 스택 객체):
//   ImportProgress progress(ImportProgressKind::Import, files.Size(), next, progressWarned);
//   while (next < files.Size()) {
//       if (progress.IsCancellationRequested()) { progress.MarkCancelled(); break; }
//       progress.EnterItem(name);      // "Importing \"Rock\"..." — 앞 항목을 끝낸다
//       ... 파일 하나 ...
//   }
//
// 진행 hub가 꺼져 있으면(NotReady — 명령 도구·hub 없는 시험) 작업 없이 돌고 Debug 한 줄이다. 그
// 밖의 시작·바인딩 실패는 동작마다 Warning 한 번(warned) 뒤 진행 없이 돈다(임포트를 막지 않는다 —
// 바인딩 실패면 연 작업도 바로 끝낸다, 보고가 없으면 창도 Cancel도 없으므로). 소멸이 작업을
// 끝낸다(Succeeded, MarkCancelled 뒤면 Cancelled). UI 스레드 전용이고 스택 객체로만 쓴다.
class ROCKS_EDITORFRAMEWORK_API ImportProgress {
public:
    // total은 일괄 항목 수, done은 이미 지난 항목 수다(다시 연 바퀴도 전체에서 이어 보인다). done이
    // total 이상이면 작업을 열지 않는다. warned는 동작 하나의 Warning 여부다(흐름 소유 — 이
    // 객체보다 오래 산다). itemCancellable은 남은 항목 가운데 도중에 취소할 수 있는 것이 있는지다
    // (AssetImporterInfo::reportsProgress).
    ImportProgress(ImportProgressKind kind, usize total, usize done, bool& warned,
                   bool itemCancellable = false) noexcept;
    ~ImportProgress() noexcept;

    ImportProgress(const ImportProgress&) = delete;
    ImportProgress& operator=(const ImportProgress&) = delete;

    // 앞 항목을 끝내고 다음 항목에 들어간다(임포트는 원본 파일 이름에서 확장자를 뗀 줄기,
    // 재임포트는 에셋 이름). total보다 많이 들어가면 문구만 바뀐다.
    void EnterItem(StringView name) noexcept;

    // 사용자가 진행 창 Cancel을 눌렀는지다(작업이 없으면 거짓).
    bool IsCancellationRequested() const noexcept;
    // 작업을 Cancelled로 끝내게 한다.
    void MarkCancelled() noexcept {
        task_.cancelled = true;
    }

private:
    // 작업이다. 바인딩과 구간이 닫힌 뒤에 끝나게 첫 멤버로 둔다.
    struct Task {
        ~Task() noexcept;

        ProgressTaskHandle handle;
        bool cancelled = false;
    };

    // 작업을 열고 이 스레드에 바인딩한다. 열지 못하면 빈 값이고 handle도 비어 있다.
    static Optional<ProgressBinding> Open(Task& task, ImportProgressKind kind, usize total,
                                          usize done, bool& warned, bool itemCancellable) noexcept;

    Task task_;
    Optional<ProgressBinding> binding_;
    ProgressScope scope_;
    ImportProgressKind kind_;
    // 아직 들어가지 않은 항목 수다.
    usize remaining_ = 0;
};

} // namespace rocks::editor
