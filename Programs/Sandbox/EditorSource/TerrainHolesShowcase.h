#pragma once

#include "MaterialShowcaseSupply.h"
#include "SourceShowcase.h"
#include "TerrainHolesProbe.h"
#include "TerrainPictureWait.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace sandbox {

// 구멍 장면이다(`--showcase terrain-holes` — Docs/Design/Terrain 14.7.4절). 바닥 위에 뜬 평평한
// 지형을 위에서 보고, 구멍 없이 그려 그림자를 캐시한 뒤 구멍을 칠한다. 지형은 에디터와 같은 공개
// API(CreateTerrain, TerrainWorldEdit, TerrainWorldMerge, TerrainWorldRenderData)로 만들고 고친다.
//
// judge가 참이면 구멍 없는 지형, 구멍을 칠한 지형, 지형을 숨긴 바닥의 세 장을 남기고 끝낸다.
// Finish가 충돌이 본 구멍과 화면이 본 구멍을 견준다. 거짓이면 구멍까지만 그리고 창을 열어 둔다.
//
// 앞 단계의 셰이더 공급이 가라앉아야 다음으로 간다. 실행의 프레임 상한 안에 끝나지 않으면 Finish가
// 실패한다.
class TerrainHolesShowcase final : public SourceShowcase {
public:
    // allocator와 packages(칠 layer 값을 읽는 에디터 패키지)는 이 객체보다 오래 산다.
    TerrainHolesShowcase(rocks::Allocator& allocator, rocks::EditorPackageSet& packages,
                         bool judge) noexcept;

    rocks::Result<void> Populate(rocks::World& world) noexcept override;
    // 구멍을 칠한 모습을 저장한다.
    rocks::Result<void> Complete(rocks::World& world) noexcept override;
    bool Update(const SourceShowcaseFrame& frame) noexcept override;
    bool Finish(const screen::ScreenRenderer& renderer) noexcept override;

private:
    // 화면 하나를 남기는 단계다(남기는 순서).
    enum class Stage : rocks::uint8 {
        // 구멍 없는 지형이다.
        Covered,
        // 구멍을 칠한 지형이다.
        Holes,
        // 지형을 숨긴 바닥이다.
        Floor,
        // 다 남겼다.
        Done,
        // 이어 갈 수 없다(Error를 남겼다).
        Failed,
    };

    // 단계의 화면을 남길 capture 자리다. 호스트가 PNG로 쓰는 0번이 구멍 화면이다.
    static rocks::uint32 CaptureSlotOf(Stage stage) noexcept;

    // stage의 장면으로 바꾸고 그 단계가 쓰는 머티리얼을 공급 판정에 건다.
    rocks::Result<void> Enter(rocks::World& world, Stage stage) noexcept;
    rocks::Result<void> WatchMaterials(rocks::World& world) noexcept;
    rocks::Result<void> PaintHoles(rocks::World& world) noexcept;
    // 지금 카메라로 볼 칸을 모은다.
    rocks::Result<void> CollectProbes(const SourceShowcaseFrame& frame) noexcept;

    rocks::Allocator& allocator_;
    rocks::EditorPackageSet& packages_;
    MaterialShowcaseSupply supply_;
    TerrainPictureWait wait_;
    rocks::Array<TerrainHolesProbe> probes_;
    rocks::ObjectHandle terrain_;
    rocks::Guid terrainGuid_;
    Stage stage_ = Stage::Covered;
    bool judge_ = false;
    // 화면 capture를 요청했는지다(judge_일 때 첫 프레임에 한 번).
    bool captureRequested_ = false;
    // 앞 프레임에 지금 단계의 화면을 남겼는지다.
    bool captured_ = false;
    // 칠한 weight와 충돌이 어긋난 칸 수다.
    rocks::uint32 collisionMismatches_ = 0;
};

} // namespace sandbox
