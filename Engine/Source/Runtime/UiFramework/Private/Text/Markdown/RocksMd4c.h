#pragma once

#include <stddef.h>

// md4c glue가 내는 C 함수다(Engine/Source/ThirdParty/Md4c/Md4cGlue.c — Docs/Design/UiToolkit
// 28.1절). entity.h는 extern "C" 막이 없고 이름에 접두가 없어 glue가 Rocks 이름으로 감싼다. 바꾸면
// glue와 같이 고친다.
extern "C" {

// HTML 이름 엔티티를 찾는다. 키는 '&'·';'를 포함한 원문 전체다("&copy;" — entity.c 표 이름과
// strncmp로 비교한다). code point를 최대 두 개 쓰고 그 수를 돌려준다(모르는 이름은 0).
int RocksMd4cLookupEntity(const char* name, size_t nameSize, unsigned* codePoints);
}
