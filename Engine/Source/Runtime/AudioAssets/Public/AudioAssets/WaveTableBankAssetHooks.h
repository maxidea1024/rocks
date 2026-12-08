#pragma once

#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Containers/Array.h>

// WaveTable bank 에셋 타입 hook이다(Docs/Design/AudioSystem 3.57.47절 f10b). entry가 쓰는 곡선
// 에셋(Shared의 shared, Custom의 custom 곡선 에셋 참조)을 Build 의존으로 보고한다 — 쿠킹이 곡선을
// 표로 굽고 실행 참조는 남기지 않으므로 곡선을 고치면 bank를 다시 쿠킹해야 한다. 에디터 데이터가
// 없는 빌드에서는 아무것도 등록하지 않는다.
//
// 사용 예(제품 hook 묶음 — ProductAssetHooks):
//   if (auto registered = RegisterWaveTableBankAssetHooks(table, tokens); !registered) { ... }
namespace rocks {

// table에 WaveTableBank의 Build 의존 hook을 등록하고 handle을 out 끝에 더한다. 오류:
// AssetTypeHookTable::Register의 오류, 할당 실패(더한 handle은 되돌린다).
ROCKS_AUDIOASSETS_API Result<void>
RegisterWaveTableBankAssetHooks(AssetTypeHookTable& table,
                                Array<AssetTypeHookRegistration>& out) noexcept;

} // namespace rocks
