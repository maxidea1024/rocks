#pragma once

#include <Base/Types.h>
#include <Localization/Text.h>
#include <Progress/ProgressCounter.h>
#include <Progress/ProgressTaskHandle.h>

namespace rocks::editor {

// 여러 항목을 한 번에(기다림 없이) 처리하는 동작의 진행 창이다(Docs/Design/RocksStrata 23.9절
// ST8c5 — UE FScopedSlowTask). 최상위 Blocking 작업 하나를 열고 끝난 항목 수로 진행을 보인다.
// 항목이 둘 이상이면 Cancel을 받는다. 임포트는 글까지 정해 둔 ImportProgress를 쓴다.
//
// 사용 예(스택 객체):
//   ItemProgress progress(Text(TitleText), assets.Size(), 0, warned);
//   for (const Asset& asset : assets) {
//       if (progress.IsCancellationRequested()) { progress.MarkCancelled(); break; }
//       progress.EnterItem(Text::Format(OpeningText, {{"Name", ...}}));
//       ... 항목 하나 ...
//       progress.FinishItem();
//   }
//
// 진행 hub가 꺼져 있으면(명령 도구, hub 없는 시험) 창 없이 돌고 Debug 한 줄이다. 그 밖의 실패도
// 동작을 막지 않는다: Warning 한 번(warned) 뒤 창 없이 돈다. 소멸이 작업을 끝낸다. UI 스레드
// 전용이다.
class ROCKS_EDITORFRAMEWORK_API ItemProgress {
public:
    // done은 이미 지난 항목 수다. done이 total 이상이면 창을 열지 않는다. warned는 동작 하나에서
    // 이미 경고했는지이고, 이 객체보다 오래 산다.
    ItemProgress(const Text& title, usize total, usize done, bool& warned) noexcept;
    ~ItemProgress() noexcept;

    ItemProgress(const ItemProgress&) = delete;
    ItemProgress& operator=(const ItemProgress&) = delete;

    // 창이 열려 있는지다. 아니면 항목의 글을 만들 필요가 없다.
    bool IsShown() const noexcept {
        return task_.IsValid();
    }

    // 항목 하나에 들어간다. message가 창의 글이 된다.
    void EnterItem(const Text& message) noexcept;
    // 들어간 항목을 마친다. 창은 이때 다시 그려진다.
    void FinishItem() noexcept;

    // 사용자가 Cancel을 눌렀는지다. 창이 없으면 거짓이다.
    bool IsCancellationRequested() const noexcept;
    // 작업을 취소된 것으로 끝낸다.
    void MarkCancelled() noexcept {
        cancelled_ = true;
    }

private:
    ProgressTaskHandle task_;
    ProgressCounter counter_;
    bool entered_ = false;
    bool cancelled_ = false;
};

} // namespace rocks::editor
