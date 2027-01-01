#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>

namespace rocks {

class AssetTypeHookRegistration;
class AssetTypeHookTable;

// 식생 타입의 에셋 hook을 건다(AssetTypeHookSetFunction). FoliageTypeStaticMesh의 크기는 그 메시의
// 크기다. 레벨 저장이 칸의 스트리밍 크기를 구할 때 묻는다(Docs/Design/Foliage 8.8절). state는 쓰지
// 않는다. 오류: 등록 오류, 할당 실패.
ROCKS_FOLIAGETOOLS_API Result<void>
RegisterFoliageTypeHooks(void* state, AssetTypeHookTable& table,
                         Array<AssetTypeHookRegistration>& tokens) noexcept;

} // namespace rocks
