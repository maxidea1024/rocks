#pragma once

#include <Core/Optional.h>
#include <EditorBackend/WorldEditing/ActorAttachCheck.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 붙일 수 없는 까닭을 화면에 보일 글이다(Outliner 끌어 놓기, 소켓 스냅). 붙일 수 있거나 지워진
// Actor처럼 알릴 것이 없으면 비어 있다.
Optional<Text> ActorAttachReason(ActorAttachCheck check) noexcept;

} // namespace rocks::editor
