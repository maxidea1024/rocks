#pragma once

#include <Core/Containers/Span.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

class EditorWorldSource;

// 패널이 보는 World가 바뀌는 것을 듣는다(Docs/Design/RocksStrata/54-TryoutWorldViews.ko.md STD370).
// 콜백 안에서 World를 바꾸는 호출(레벨 열기·닫기, 보일 World 고르기)을 하지 않는다.
//
// 수명: EditorWorldSource::RemoveListener까지 산다.
//
// 사용 예:
//   class Outliner final : public EditorWorldSourceListener {
//       void OnWorldReleasing(EditorWorldSource& source) noexcept override {
//           source.Document()->RemoveListener(*this);
//       }
//       void OnWorldChanged(EditorWorldSource& source) noexcept override { rebuild = true; }
//   };
//   (void)source.AddListener(outliner);
class EditorWorldSourceListener {
public:
    // 보던 World를 곧 놓는다. 문서와 World는 이 호출 동안 살아 있고 source가 아직 그것을 준다.
    // 여기서 문서와 선택의 구독을 풀고 World를 가리키는 것을 버린다. 이 뒤에 World가 사라질 수도
    // 있고(레벨 닫기), 살아 있는 채 보이지 않게 될 수도 있다(다른 World로 바꾸기). 문서를 새로
    // 편집하지 않는다. 열린 끌기 기록은 source가 이어서 취소한다. 곧 OnWorldChanged가 온다.
    // source가 부서지는 길에서는 오지 않는다.
    virtual void OnWorldReleasing(EditorWorldSource& source) noexcept = 0;

    // 보는 World가 바뀌었다. source가 새 World와 문서를 주거나, 열린 것이 없다.
    virtual void OnWorldChanged(EditorWorldSource& source) noexcept = 0;

    // objects(Actor나 컴포넌트)에 화면을 맞춰 달라는 요청이다(EditorWorldSource::RequestFrame —
    // 레벨 viewport가 받는다). objects는 부르는 동안만 유효하다. 기본은 아무것도 하지 않는다.
    virtual void OnFrameRequested(EditorWorldSource&, Span<const ObjectHandle>) noexcept {
    }

    // 도는 World가 한 프레임을 지났다. 편집 World에서는 오지 않는다. 게임이 값을 바꿨을 수 있으므로
    // 보이는 값을 다시 읽는다. 문서 revision은 그대로다. structureChanged면 앞 알림 뒤에 Actor나
    // 컴포넌트가 생기거나 없어졌거나 Actor의 부모가 바뀌었다. 기본은 아무것도 하지 않는다.
    virtual void OnWorldAdvanced(EditorWorldSource&, bool structureChanged) noexcept {
        (void)structureChanged;
    }

    // objects의 속성을 보여 달라는 요청이다(EditorWorldSource::RequestInspect — 잠기지 않은
    // Inspector가 받는다). 비었으면 선택으로 돌아간다. objects는 부르는 동안만 유효하다.
    // 기본은 아무것도 하지 않는다.
    virtual void OnInspectRequested(EditorWorldSource&, Span<const ObjectHandle>) noexcept {
    }

protected:
    ~EditorWorldSourceListener() = default;
};

} // namespace rocks::editor
