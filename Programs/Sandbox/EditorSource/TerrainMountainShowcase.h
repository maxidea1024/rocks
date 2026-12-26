#pragma once

#include "MaterialShowcaseSupply.h"
#include "MountainShots.h"
#include "MountainTerrain.h"
#include "MountainViewSamples.h"
#include "SourceShowcase.h"
#include "TerrainMergedGrid.h"
#include "TerrainPictureWait.h"

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
struct CameraView;

} // namespace rocks

namespace sandbox {

// 산맥 장면이다(`--showcase terrain-mountain` — Docs/Design/Terrain 14.7.5절). 한 변 4 km의 지형을
// 에디터와 같은 공개 API(CreateTerrain, TerrainWorldEdit, TerrainWorldMerge,
// TerrainWorldRenderData)로 만들고 네 layer를 칠한다. 이 코드가 정하는 것은 높이와 weight 값, 배치,
// 카메라뿐이다.
//
// capturePath가 있으면 세 카메라(MountainViewKind)의 화면을 차례로 남기고, 같은 카메라에서 충돌과
// 병합 결과로 얻은 weight 그림을 함께 쓴 뒤 스스로 끝낸다. 전경은 호스트가 capturePath에 쓰고,
// 나머지는 그 이름 뒤에 말을 붙인다: <이름>_Middle.png, <이름>_Ground.png,
// <이름>_<화면>Layers.png, <이름>_<화면>Gaps.png(자홍 상자로 감싸고 찍은 화면). Finish가 화면을
// 판정한다. capturePath가 null이면 전경 자리에서 자유
// 이동으로 시작한다.
class TerrainMountainShowcase final : public SourceShowcase {
public:
    // allocator, packages(칠 layer 값을 읽는 에디터 패키지), capturePath는 이 객체보다 오래 산다.
    TerrainMountainShowcase(rocks::Allocator& allocator, rocks::EditorPackageSet& packages,
                            const char* capturePath) noexcept;

    rocks::Result<void> Populate(rocks::World& world) noexcept override;
    bool Update(const SourceShowcaseFrame& frame) noexcept override;
    bool Finish(const screen::ScreenRenderer& renderer) noexcept override;

private:
    // 산맥을 만들고 값과 재현을 확인한다.
    rocks::Result<void> BuildMountain() noexcept;
    // 산맥으로 지형을 만들고 칠한 뒤, 병합 결과가 넣은 값과 같은지 본다.
    rocks::Result<void> SpawnTerrain(rocks::World& world) noexcept;
    rocks::Result<void> PaintLayers(rocks::World& world) noexcept;
    rocks::Result<void> CheckMerge(rocks::World& world) noexcept;
    // layer info의 이름이 이 장면(과 산맥 머티리얼)이 아는 이름과 같은지 본다.
    rocks::Result<void> CheckLayerNames(rocks::World& world) noexcept;
    // 해, 하늘, 노출이다.
    rocks::Result<void> SpawnSurroundings(rocks::World& world) noexcept;
    // 틈을 찾는 자홍 상자로 장면을 감싼다. 첫 세 화면을 찍은 뒤에 부른다.
    rocks::Result<void> SpawnShell(rocks::World& world) noexcept;
    rocks::Result<void> SpawnCameras(rocks::World& world) noexcept;

    // camera가 view의 자리에 있는지다.
    bool IsLookingThrough(rocks::usize view, const rocks::CameraView& camera) const noexcept;
    // 지금 카메라로 화면 격자마다 지형을 본다.
    rocks::Result<void> CollectSamples(const SourceShowcaseFrame& frame,
                                       mountain::MountainViewSamples& samples) noexcept;
    // capturePath에서 확장자를 뗀 이름에 suffix를 붙여 PNG로 쓴다.
    bool WritePicture(rocks::StringView viewName, rocks::StringView suffix,
                      rocks::Span<const rocks::uint8> pixels, rocks::int32 width,
                      rocks::int32 height) noexcept;
    bool Fail(const char* what, rocks::ErrorCode error) noexcept;

    rocks::Allocator& allocator_;
    rocks::EditorPackageSet& packages_;
    const char* capturePath_ = nullptr;
    MaterialShowcaseSupply supply_;
    TerrainPictureWait wait_;
    mountain::MountainTerrain mountain_;
    mountain::MountainShots shots_;
    TerrainMergedGrid merged_;
    mountain::MountainViewSamples samples_[mountain::MountainViewCount];
    rocks::ObjectHandle cameras_[mountain::MountainViewCount];
    rocks::ObjectHandle terrain_;
    rocks::Guid terrainGuid_;
    // 찍을 차례(화면 셋을 두 번)와 그 카메라로 바꾼 프레임이다(0이면 아직 바꾸지 않았다).
    rocks::usize shot_ = 0;
    rocks::uint64 viewFrame_ = 0;
    bool captureRequested_ = false;
    bool captured_ = false;
    bool failed_ = false;
};

} // namespace sandbox
