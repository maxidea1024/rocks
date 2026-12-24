#pragma once

#include <Core/Containers/Array.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::bake_extract {

// 결과를 게시할 수 있는 Level 하나다(Level 인스턴스와 영구 Level은 아니다).
struct BakeLevel {
    ObjectHandle handle{};
    // 저장하지 않은 Level이면 비어 있다.
    AssetId asset;
    bool isMain = false;
    // 라이트맵을 굽는 Level이다.
    bool isInBuildSet = false;
};

// buildLevels가 구울 수 있는 Level만 담았는지다(BakeExtractOptions::buildLevels). 아니면
// InvalidArgument다: World에 없는 Level, 영구 Level, Level 인스턴스.
Result<void> CheckBuildLevels(World& world, Span<const ObjectHandle> buildLevels) noexcept;

// World에 편입된 Level 가운데 Level 인스턴스·영구 Level·지우는 중인 것을 뺀 전부를 에셋 id 순으로
// out에 담는다. buildLevels가 비면 모두 굽는다. 실패: CheckBuildLevels의 오류, OutOfMemory.
Result<void> ListBakeLevels(World& world, Span<const ObjectHandle> buildLevels,
                            Array<BakeLevel>& out) noexcept;

} // namespace rocks::bake_extract
