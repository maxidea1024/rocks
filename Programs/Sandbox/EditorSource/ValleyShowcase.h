#pragma once

#include "MaterialShowcaseSupply.h"
#include "SkyCarrierSky.h"
#include "SourceShowcase.h"
#include "TerrainPictureWait.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace sandbox {

struct ValleyLand;
struct ValleyPlants;
struct ValleyRoadStrip;
struct ValleyRoads;

// 공중 항모 데모가 활공하는 골짜기다(`--showcase sky-carrier-valley` —
// Docs/Design/SkyCarrierGlide.ko.md, SkyCarrierGlideJourney.ko.md). 스크립트가 쓴 땅과 길과 심은
// 자리(ValleyFiles.h)를 읽어 지형, 스플라인으로 낸 길, 인스턴스 숲, 물, 먼 산, 안개를 만든다.
// 저장하는 실행은 길까지 만든 땅을 valley.ground로 쓰고, 화면으로 보는 실행은 그 땅을 그대로 놓는다
// (스플라인은 편집 World에만 있다). 심은 자리가 그 땅에 맞춘 것이 아니면 실패한다:
// valley_plants.py를 돌리고 다시 한다. `--save-level`로 /Game/SkyCarrier/Maps/L_Valley에 저장하면
// 데모가 그 레벨을 읽는다.
//
// 저장하는 것은 땅에 속한 것뿐이다. 해, 하늘, 노출은 화면으로 볼 때만 Update가 둔다(데모에서는 항모
// 장면의 것을 쓴다).
//
// capturePath가 있으면 활공 경로의 카메라 자리와 땅에 가까운 자리를 차례로 찍어 <이름>_<번호>.png로
// 쓰고 스스로 끝낸다. 첫 화면은 호스트가 capturePath에 쓴다. tourStart도 있으면 활공의 그 순간 한
// 장만 찍는다.
class ValleyShowcase final : public SourceShowcase {
public:
    // allocator, packages, capturePath는 이 객체보다 오래 산다.
    ValleyShowcase(rocks::Allocator& allocator, rocks::EditorPackageSet& packages,
                   const char* capturePath, rocks::Optional<double> tourStart) noexcept;

    rocks::Result<void> Populate(rocks::World& world) noexcept override;
    bool Update(const SourceShowcaseFrame& frame) noexcept override;
    bool Finish(const screen::ScreenRenderer& renderer) noexcept override;

private:
    // /Game/SkyCarrier/Valley 아래 folder의 name 에셋이다. 없으면 까닭을 남기고 NotFound다.
    rocks::Result<rocks::AssetId> FindAsset(const char* folder, rocks::StringView name) noexcept;
    // land로 지형을 만든다. 병합은 하지 않는다.
    rocks::Result<void> SpawnLand(rocks::World& world, const ValleyLand& land) noexcept;
    // path의 길을 스플라인으로 내고 병합한다. land는 길까지 만든 땅으로 바뀌고, strips는 길에 놓인
    // 메시다. 편집 World에서만 된다.
    rocks::Result<void> MakeRoads(rocks::World& world, rocks::StringView path, double extent,
                                  ValleyLand& land, rocks::Array<ValleyRoadStrip>& strips) noexcept;
    // 병합한 높이와 칠을 land에 읽는다.
    rocks::Result<void> ReadGround(rocks::World& world, ValleyLand& land) noexcept;
    // 한 종류를 구역과 거리 단계마다 인스턴스 컴포넌트 하나로 심는다.
    rocks::Result<void> Plant(rocks::World& world, const ValleyPlants& plants) noexcept;
    // path의 데칼을 땅과 길에 얹는다.
    rocks::Result<void> LayDecals(rocks::World& world, rocks::StringView path, double extent,
                                  const rocks::ContentHash& ground) noexcept;
    // 물의 평면과 먼 산이다.
    rocks::Result<void> SpawnHorizon(rocks::World& world) noexcept;
    // 골짜기 바닥의 안개다.
    rocks::Result<void> SpawnFog(rocks::World& world) noexcept;
    // 호수 위의 반사 캡처다. 화면에 없는 산과 숲이 물에 비친다.
    rocks::Result<void> SpawnReflections(rocks::World& world) noexcept;
    // 보기만 할 때의 해, 하늘, 구름, 화면 효과다(SkyCarrierSky.h).
    rocks::Result<void> SpawnSurroundings(rocks::World& world) noexcept;
    rocks::Result<void> SpawnCameras(rocks::World& world) noexcept;
    // look번째 컷의 빛과 색으로 바꾼다.
    rocks::Result<void> SetLook(rocks::World& world, rocks::uint32 look) noexcept;
    // 첫 카메라로 활공의 경로를 따라간다. 경로의 끝에 닿았거나 이어 갈 수 없으면 참이다.
    bool Fly(const SourceShowcaseFrame& frame) noexcept;
    // 활공의 한 순간만 찍는가다.
    bool IsMoment() const noexcept;
    bool Fail(const char* what, rocks::ErrorCode error) noexcept;

    rocks::Allocator& allocator_;
    rocks::EditorPackageSet& packages_;
    const char* capturePath_ = nullptr;
    MaterialShowcaseSupply supply_;
    TerrainPictureWait wait_;
    rocks::Array<rocks::AssetId> materials_;
    rocks::Array<rocks::ObjectHandle> cameras_;
    // 땅에 가까운 화면의 눈과 보는 점이다(월드 cm).
    static constexpr rocks::usize CloseViewCount = 11;
    rocks::Vec3d closeEyes_[CloseViewCount];
    rocks::Vec3d closeTargets_[CloseViewCount];
    rocks::Guid terrainGuid_;
    rocks::ObjectHandle terrain_;
    // 안개의 컴포넌트와 하늘이다. 컷의 빛과 색을 바꾼다.
    rocks::ObjectHandle fog_;
    SkyCarrierSkyParts sky_;
    rocks::usize shot_ = 0;
    // 지금 카메라로 바꾼 프레임이다(0이면 아직 바꾸지 않았다).
    rocks::uint64 viewFrame_ = 0;
    // 따라 날 때의 시작 시각과 지금 시각(활공의 초), 지금 컷이다.
    rocks::Optional<double> tourStart_;
    double flown_ = 0.0;
    double worldSeconds_ = 0.0;
    rocks::uint32 cut_ = 0;
    bool flying_ = false;
    bool surrounded_ = false;
    bool captureRequested_ = false;
    bool captured_ = false;
    bool failed_ = false;
};

} // namespace sandbox
