#pragma once

#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class TerrainGrassType;

// 열려 있는 grass 종류 에셋을 답하는 쪽이다(Docs/Design/Terrain 6.8.4절 "편집 중인 종류"). 에디터가
// 구현한다: 저장하지 않은 편집이 저장하기 전에 화면에 보인다. 게임에는 없다.
//
// 사용 예(구현):
//   Result<bool> Read(const AssetId& id, const Visitor& visit) noexcept override {
//       const TerrainGrassType* open = FindOpenType(id);
//       if (open == nullptr) {
//           return Result<bool>::Success(false);   // 저장된 에셋을 읽는다
//       }
//
//       visit.Execute(*open);
//       return Result<bool>::Success(true);
//   }
//
// 스레드: World의 게임 스레드에서만 부른다.
class TerrainGrassTypeSource {
public:
    using Visitor = Delegate<void(const TerrainGrassType&)>;

    virtual ~TerrainGrassTypeSource() = default;

    // id가 열려 있으면 그 객체로 visit를 한 번 부르고 참을 준다. 열려 있지 않으면 부르지 않고
    // 거짓이다. 객체는 visit 안에서만 유효하다. 오류: 열려 있지만 읽을 수 없는 에셋(grass 종류가
    // 아닌 것 포함)의 오류. 그때는 visit를 부르지 않는다.
    virtual Result<bool> Read(const AssetId& id, const Visitor& visit) noexcept = 0;
};

} // namespace rocks
