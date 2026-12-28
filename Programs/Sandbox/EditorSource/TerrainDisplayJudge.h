#pragma once

#include "ShowcasePicture.h"
#include "TerrainDisplayFacts.h"
#include "TerrainDisplayProbe.h"
#include "TerrainDisplayScreenMap.h"
#include "TerrainDisplayStage.h"
#include "TerrainMergedGrid.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Gameplay/Camera/CameraDirector.h>

namespace sandbox {

// 편집 표시 장면의 판정이다(Docs/Design/Terrain 7.8.6절). 화면은 Unlit 보기라 색이 표시 머티리얼의
// 값 그대로다(표시 값은 선형 색의 1/2.2 제곱). 그래서 픽셀마다 있어야 할 색을 계산해 견준다.
//
// 사용 예:
//   TerrainDisplayJudge judge(allocator, facts, merged);
//   if (auto gathered = judge.Gather(camera, terrainToWorld, width, height); !gathered) { ... }
//   const bool passed = judge.Accept(TerrainDisplayStage::Brush, brushPicture, plainPicture);
//
// 수명: facts와 merged를 빌린다. 스레드: 한 스레드에서 쓴다.
class TerrainDisplayJudge final {
public:
    TerrainDisplayJudge(rocks::Allocator& allocator, const TerrainDisplayFacts& facts,
                        const TerrainMergedGrid& merged) noexcept
        : facts_(facts), merged_(merged), probes_(allocator) {
    }

    // 로그와 그림 이름에 쓰는 화면 이름이다.
    static rocks::StringView NameOf(TerrainDisplayStage stage) noexcept;

    // 견줄 픽셀을 모은다. 카메라와 화면 크기는 모든 화면에서 같아야 한다. component 가장자리의 칸은
    // 뺀다. 오류: 뒤집을 수 없는 terrainToWorld와 지형이 보이지 않는 카메라 InvalidArgument, 할당
    // 실패.
    rocks::Result<void> Gather(const rocks::CameraView& camera,
                               const rocks::Transform& terrainToWorld, rocks::int32 width,
                               rocks::int32 height) noexcept;

    // stage의 화면을 판정한다. plain은 Plain 화면이고 stage가 Plain이면 같은 그림이다. 두 그림은
    // 온전해야 한다(계약). 어긋난 까닭은 Error로 남긴다.
    bool Accept(TerrainDisplayStage stage, const ShowcasePicture& picture,
                const ShowcasePicture& plain) const noexcept;

private:
    // probe 자리에 있어야 할 선형 색이다. base는 Plain 화면의 선형 색이다. 경계에 가까워 색을 정할
    // 수 없으면 거짓이다.
    bool Expect(TerrainDisplayStage stage, const TerrainDisplayProbe& probe,
                const rocks::LinearColor& base, rocks::LinearColor& out) const noexcept;
    bool ExpectStripe(const TerrainDisplayProbe& probe, rocks::LinearColor& out) const noexcept;
    bool ExpectBrush(const rocks::TerrainBrushDisplay& brush, const TerrainDisplayProbe& probe,
                     const rocks::LinearColor& base, rocks::LinearColor& out) const noexcept;
    bool AcceptPlain(const ShowcasePicture& plain) const noexcept;
    // 지형 안쪽의 모든 픽셀이 지형 색인지 본다. LOD가 다른 component의 경계만 예외다(3.10.4절).
    bool AcceptCoverage(const ShowcasePicture& plain) const noexcept;
    // 자리가 LOD가 다른 component의 경계에서 margin(quad) 안쪽인지다.
    bool IsLodBorder(double vertexX, double vertexY, double margin) const noexcept;
    bool AcceptWireframe(const ShowcasePicture& picture,
                         const ShowcasePicture& plain) const noexcept;

    const TerrainDisplayFacts& facts_;
    const TerrainMergedGrid& merged_;
    rocks::Array<TerrainDisplayProbe> probes_;
    TerrainDisplayScreenMap map_;
    // 화면에서 quad 하나의 너비(픽셀)다.
    double pixelsPerQuad_ = 0.0;
};

} // namespace sandbox
