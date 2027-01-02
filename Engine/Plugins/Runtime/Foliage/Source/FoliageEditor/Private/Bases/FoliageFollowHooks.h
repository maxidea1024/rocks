#pragma once

#include "../Tools/FoliageTypeOpener.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

// FoliageBaseFollower가 편집기에 묻는 것이다. 모두 부를 때의 답을 준다.
struct FoliageFollowHooks {
    // 레벨을 고칠 수 있는지다. 읽기 전용이면 거짓이다.
    Delegate<bool()> canWrite;
    // 바뀐 땅에 식생을 붙이는지다(FoliageSettings::followTerrain).
    Delegate<bool()> followsTerrain;
    // 식생 타입의 편집하는 판을 연다(FoliageTypeOpener::Open과 같다). 비어 있으면 법선에 맞춘
    // 식생의 기울기를 두고 자리만 옮긴다.
    Delegate<Result<FoliageOpenType>(const AssetId&)> openType;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
