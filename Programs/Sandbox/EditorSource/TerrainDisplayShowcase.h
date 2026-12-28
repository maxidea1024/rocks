#pragma once

#include "MaterialShowcaseSupply.h"
#include "SourceShowcase.h"
#include "TerrainDisplayFacts.h"
#include "TerrainDisplayJudge.h"
#include "TerrainDisplayStage.h"
#include "TerrainMergedGrid.h"
#include "TerrainPictureWait.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/Display/TerrainWorldDisplay.h>
#include <TerrainTools/World/TerrainPackageLayers.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace sandbox {

// 편집 표시 장면이다(`--showcase terrain-display` — Docs/Design/Terrain 7.8.6절). component 3 × 3의
// 평평한 지형을 15° 돌려 놓고 위에서 본다. 에디터가 쓸 TerrainWorldDisplay에 보기 모드, 선택, mask,
// 붓을 차례로 넣으며 화면마다 그림을 남기고, Finish가 픽셀의 색을 계산한 값과 견준다.
//
// capturePath가 null이면 판정하지 않고 창을 열어 둔다. 그때 보기 모드는 콘솔 변수
// terrain.debug_view_mode를 따르고 선택과 붓을 함께 보인다.
//
// 표시 머티리얼은 게임에 쿠킹하지 않으므로 소스 모드에서만 돈다.
class TerrainDisplayShowcase final : public SourceShowcase {
public:
    // allocator, packages(칠 layer 값을 읽는 에디터 패키지), capturePath는 이 객체보다 오래 산다.
    TerrainDisplayShowcase(rocks::Allocator& allocator, rocks::EditorPackageSet& packages,
                           const char* capturePath) noexcept;

    rocks::Result<void> Populate(rocks::World& world) noexcept override;
    bool Update(const SourceShowcaseFrame& frame) noexcept override;
    void LeaveWorld() noexcept override;
    bool Finish(const screen::ScreenRenderer& renderer) noexcept override;

private:
    // 그림이 있는 두 붓을 facts_에 적는다.
    rocks::Result<void> MakeImageBrushes() noexcept;
    rocks::Result<void> SpawnTerrain(rocks::World& world) noexcept;
    // component 안쪽에 칠 layer를 칠한다. 섞는 비율은 component마다 다르다.
    rocks::Result<void> PaintLayers(rocks::World& world) noexcept;
    // component를 facts_에 적고 병합한 배치와 표시 색을 읽는다.
    rocks::Result<void> ReadComponents(rocks::World& world) noexcept;
    rocks::Result<void> Select(rocks::World& world) noexcept;
    // 표시를 만들고 화면마다 같은 입력을 넣는다.
    rocks::Result<void> MakeDisplay(rocks::World& world) noexcept;
    // stage의 표시와 view로 바꾸고, 그 화면이 쓰는 머티리얼을 공급 판정에 건다.
    rocks::Result<void> Enter(const SourceShowcaseFrame& frame, TerrainDisplayStage stage) noexcept;
    rocks::Result<void> WatchMaterials(rocks::World& world, TerrainDisplayStage stage) noexcept;
    rocks::Result<void> GatherProbes(const SourceShowcaseFrame& frame) noexcept;
    // 편집 표시를 가진 component가 있는지다.
    bool HasDisplay(rocks::World& world) const noexcept;
    // 장치가 stage를 그릴 수 있는지다.
    bool CanDraw(const SourceShowcaseFrame& frame, TerrainDisplayStage stage) const noexcept;
    // 오류를 남기고 장면을 끝낸다. 늘 참이다.
    bool Fail(const char* what, rocks::ErrorCode error) noexcept;
    bool WritePicture(TerrainDisplayStage stage, const ShowcasePicture& picture) noexcept;

    rocks::Allocator& allocator_;
    rocks::EditorPackageSet& packages_;
    const char* capturePath_ = nullptr;
    MaterialShowcaseSupply supply_;
    TerrainPictureWait wait_;
    TerrainDisplayFacts facts_;
    TerrainMergedGrid merged_;
    TerrainDisplayJudge judge_;
    // 표시는 World보다 먼저 부순다(LeaveWorld).
    rocks::UniquePtr<rocks::TerrainPackageLayers> layers_;
    rocks::UniquePtr<rocks::TerrainWorldDisplay> display_;
    rocks::ObjectHandle terrain_;
    rocks::Guid terrainGuid_;
    TerrainDisplayStage stage_ = TerrainDisplayStage::Plain;
    // 지금 화면의 입력을 넣은 프레임이다(0이면 아직 넣지 않았다).
    rocks::uint64 enteredFrame_ = 0;
    // 앞 프레임에 지금 화면을 남겼는지다.
    bool captured_ = false;
    bool failed_ = false;
    // 장치가 그릴 수 없어 건너뛴 화면이다.
    bool skipped_[TerrainDisplayStageCount] = {};
};

} // namespace sandbox
