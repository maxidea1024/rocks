#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class Allocator;
class World;

} // namespace rocks

namespace sandbox {

// 갑판 승무원의 옷을 펄럭이게 한다(Docs/Design/SkyCarrierDemo.ko.md "멈춤과 옷"). 몸은 클립대로
// 멈춰 서 있고, 천 재질(M_CarrierCrewCloth)의 Flutter만 갑판 시각을 따라 바뀐다.
//
// 사용 예:
//   wind.Add(world, mesh);                 // 승무원마다 한 번
//   wind.Update(world, deckSeconds);       // 프레임마다
class SkyCarrierCrewWind {
public:
    explicit SkyCarrierCrewWind(rocks::Allocator& allocator) noexcept : crew_(allocator) {
    }

    // 오류: 이름 풀이 없으면 NotReady, 할당 실패 OutOfMemory.
    rocks::Result<void> Add(rocks::World& world, rocks::ObjectHandle mesh) noexcept;

    // deckSeconds는 SkyCarrierDeckSecondsAt의 값이다. 오류는 SkyCarrierMeshMaterial과 같다.
    rocks::Result<void> Update(rocks::World& world, double deckSeconds) noexcept;

private:
    rocks::Array<rocks::ObjectHandle> crew_;
    rocks::Name flutter_;
};

// 갑판 시각의 옷 펄럭임 세기(0–1)다. 주기의 끝과 처음이 이어진다.
double SkyCarrierFlutterAt(double deckSeconds) noexcept;

} // namespace sandbox
