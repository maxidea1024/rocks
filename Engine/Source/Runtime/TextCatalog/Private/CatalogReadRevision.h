#pragma once

#include <Base/Types.h>

// catalog를 읽을 때마다 새 revision이다(Docs/Design/Localization 7.6절 "LZ5b1c 구현 규칙" — JSON5
// 읽기와 쿠킹한 이진 catalog 읽기가 같은 프로세스 계수를 쓴다).
namespace rocks::textcatalog {

// 다음 catalog revision이다(0이 아니고 프로세스 안에서 겹치지 않는다). 어느 스레드에서 불러도 된다.
uint64 NextCatalogReadRevision() noexcept;

} // namespace rocks::textcatalog
