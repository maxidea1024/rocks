#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks {

// 커브 에셋의 타입 hook이다. FloatCurveAsset에 커브의 사본을 만드는 확장(AssetBoundsDataExtension,
// 값은 FloatCurveBoundsData)을 건다. 레벨을 저장할 때 아직 읽지 않은 커브로 크기가 정해지는
// 컴포넌트(머티리얼 빌보드)의 경계를 구하는 데 쓴다(Docs/Design/EngineRuntime 48.4절).
//
// 사용 예:
//   AssetTypeHookTable table(allocator, types);
//   Array<AssetTypeHookRegistration> tokens(allocator);
//   if (auto registered = RegisterCurveAssetTypeHooks(table, tokens); !registered) {
//       return registered;
//   }
//
// 오류: 이미 등록했으면 AlreadyExists, 할당 실패. 실패하면 tokens에 더한 것이 없다. 수명: tokens가
// table보다 먼저 사라져야 한다(AssetTypeHookTable 계약).
ROCKS_CURVEASSETTOOLS_API Result<void>
RegisterCurveAssetTypeHooks(AssetTypeHookTable& table,
                            Array<AssetTypeHookRegistration>& tokens) noexcept;

} // namespace rocks
