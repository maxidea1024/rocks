#pragma once

#include <Base/Compiler.h>
#include <Meta/Annotations.h>
#include <World/Actor.h>
#include <WorldText/TextRenderComponent.h>

namespace rocks {

// 월드에 글자를 놓는 Actor다(UE ATextRenderActor — Docs/Design/Font 18.3절). 뿌리가
// TextRenderComponent다.
//
// 사용 예:
//   auto sign = world.SpawnActor<TextRenderActor>(SpawnParams::At(place));
//   world.With<TextRenderActor>(sign.Value(), [&](TextRenderActor& actor) noexcept {
//       text = actor.TextRenderHandle();
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Text Render Actor")
class ROCKS_WORLDTEXT_API TextRenderActor : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit TextRenderActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

#if ROCKS_WITH_EDITOR_DATA
    // 뷰포트 아이콘이다(Docs/Design/RocksStrata 45.3절). 글이 비었어도 눌러 고를 수 있다.
    AssetId RootEditorSprite() const noexcept override;
#endif

    // 뿌리 컴포넌트다(UE GetTextRender). 파괴되면 null이다.
    ObjectHandle TextRenderHandle() const noexcept {
        return textRender.Handle();
    }

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<TextRenderComponent> textRender;
};

} // namespace rocks
