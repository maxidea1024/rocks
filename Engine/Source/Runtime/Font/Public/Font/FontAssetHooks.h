#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks {

// 글꼴 에셋의 타입 hook을 등록한다. Font는 미리 구운 페이지 텍스처를 Build 의존으로 낸다.
// 머티리얼은 글꼴만 의존으로 적으므로, 페이지의 압축 설정이 바뀌면 이 의존을 거쳐 머티리얼이 다시
// 쿠킹된다(Docs/Design/MaterialSystem 6.15절 9항).
//
// 사용 예(에셋 서비스 초기화 — 등록 handle을 서비스 수명 동안 쥔다):
//   Array<AssetTypeHookRegistration> registrations(allocator);
//   if (auto registered = RegisterFontAssetHooks(table, registrations); !registered) { ... }
//
// table의 소유 스레드에서 부른다. 오류: 이미 등록했으면 AlreadyExists, 할당 실패.
ROCKS_FONT_API Result<void> RegisterFontAssetHooks(AssetTypeHookTable& table,
                                                   Array<AssetTypeHookRegistration>& out) noexcept;

} // namespace rocks
