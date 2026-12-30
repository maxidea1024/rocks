#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class ShellAssetEditors;
class ShellAssets;

// 창이 열린 정적 메시 mesh의 첫 머티리얼 칸을 materialPath의 머티리얼로 바꾼다(셸 self-test용 —
// 저장하지 않는다). 머티리얼 패키지는 열린 채 남는다. 바꾸지 못하면 Error 로그와 거짓이다.
bool SetSelfTestMeshMaterial(Allocator& allocator, ShellAssets& assets,
                             ShellAssetEditors& assetEditors, AssetId mesh,
                             StringView materialPath) noexcept;

} // namespace rocks::editor
