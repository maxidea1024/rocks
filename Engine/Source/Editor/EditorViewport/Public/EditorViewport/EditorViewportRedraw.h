#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// viewport 다시 그리기 판정이다(Docs/Design/RocksStrata 37.13절 4 — UE FEditorViewportClient의
// bNeedsRedraw). Realtime이 꺼진 viewport는 마지막으로 그린 뒤 바뀜(MarkChanged — 크기·보기 종류·
// 보기 모드·Frame·장면 바뀜 마커)이나 조작 revision(카메라) 변화가 있을 때만 view를 낸다. 채운
// 때의 값(Filled)을 받아들여진 프레임 통지(Drawn)가 그린 값으로 옮긴다 — 거부된 프레임 뒤에는 다시
// 낸다.
//
// 사용 예(viewport 요소):
//   if (!redraw.Needs(realtime, navigation.Revision())) { return false; }   // FillView
//   redraw.Filled(navigation.Revision());
//   ...장면 프레임이 받아들여지면 redraw.Drawn();
//
// 값 객체다(스레드는 쓰는 요소를 따른다).
class EditorViewportRedraw {
public:
    // 그릴 바뀜을 하나 센다.
    void MarkChanged() noexcept {
        ++changes_;
    }

    // 센 바뀜 수다(처음 그리기 몫 1부터 — 시험·진단).
    uint64 Changes() const noexcept {
        return changes_;
    }

    // 다음 장면 프레임에 view를 낼 일이 있는가다.
    bool Needs(bool realtime, uint64 navigationRevision) const noexcept {
        return realtime || drawnChange_ != changes_ || drawnNavigation_ != navigationRevision;
    }

    // view를 채웠다(그때의 바뀜 번호·조작 revision을 적는다).
    void Filled(uint64 navigationRevision) noexcept {
        filledChange_ = changes_;
        filledNavigation_ = navigationRevision;
    }

    // 채운 view를 실은 프레임이 받아들여졌다(채운 때까지를 그린 것으로 적는다).
    void Drawn() noexcept {
        drawnChange_ = filledChange_;
        drawnNavigation_ = filledNavigation_;
    }

private:
    // 처음 그리기 몫으로 1에서 시작한다.
    uint64 changes_ = 1;
    uint64 filledChange_ = 0;
    uint64 drawnChange_ = 0;
    uint64 filledNavigation_ = 0;
    uint64 drawnNavigation_ = 0;
};

} // namespace rocks::editor
