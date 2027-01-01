#pragma once

#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Object/AssetId.h>

namespace rocks::bake_extract {

// 앞의 추출이 읽은 뒤에 에셋이 어떻게 달라졌는지다.
enum class AssetChange : uint8 {
    // 내용이 바뀌었다. 없던 에셋이 생긴 것도 이것이다.
    Content,
    // 사라졌다. 내용을 읽지 않고 가리키기만 한 것에도 닿는다.
    Vanished
};

using AssetChanges = HashMap<AssetId, AssetChange, SeededHash<AssetId>>;

} // namespace rocks::bake_extract
