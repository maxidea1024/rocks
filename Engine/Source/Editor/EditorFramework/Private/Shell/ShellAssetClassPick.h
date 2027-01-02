#pragma once

#include <Core/Text/StringView.h>
#include <Localization/Loc.h>

namespace rocks::editor {

// 새 에셋이 이름보다 먼저 고르는 클래스다(Docs/Design/RocksStrata 33.12절 16). 셸 기본 종류 표의
// 줄이 가리킨다. 문자열은 프로그램이 끝날 때까지 산다.
struct ShellAssetClassPick {
    // 고른 클래스를 쓸 ClassRef 필드의 이름이다. 후보는 그 필드의 기반 클래스에서 나온다.
    StringView field;
    // 고르는 창의 제목이다.
    TextLiteral title;
    // 이름을 지을 때 처음 보이는 이름이다.
    StringView defaultName;
};

} // namespace rocks::editor
