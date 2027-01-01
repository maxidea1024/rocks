#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks {

// 글꼴 에셋의 타입 hook이다. Font에 글자의 크기를 셈할 값을 만드는 확장(AssetBoundsDataExtension —
// 값은 FontBoundsData)을 건다. 레벨을 저장할 때 아직 읽지 않은 글꼴로 쓴 월드 글자의 크기를 구하는
// 데 쓴다(Docs/Design/Font 18.5절).
//
// 사용 예:
//   AssetTypeHookTable table(allocator, types);
//   Array<AssetTypeHookRegistration> tokens(allocator);
//   if (auto registered = RegisterFontTypeHooks(table, tokens); !registered) { return registered; }
//
// 오류: 이미 등록했으면 AlreadyExists, 할당 실패. 실패하면 tokens에 더한 것이 없다. 수명: tokens가
// table보다 먼저 사라져야 한다(AssetTypeHookTable 계약).
ROCKS_FONTTOOLS_API Result<void>
RegisterFontTypeHooks(AssetTypeHookTable& table, Array<AssetTypeHookRegistration>& tokens) noexcept;

} // namespace rocks
