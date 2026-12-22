#pragma once

#include "MountainViewKind.h"
#include "MountainViewReport.h"
#include "MountainViewSamples.h"
#include "ShowcasePicture.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace sandbox::mountain {

// 산맥 장면의 화면을 잰다(Docs/Design/Terrain 14.7.5절 TN5g4). 상태가 없고 World를 모른다.
//
// 사용 예:
//   reports[0] = MountainJudge::Measure(picture, samples);
//   passed = MountainJudge::Accept(reports);   // 까닭은 Error로 남는다
struct MountainJudge {
    // 화면과 같은 카메라에서 얻은 samples로 화면을 잰다. picture는 다 찍힌 것이어야 하고, samples의
    // 격자는 그 크기에서 만든 것이어야 한다.
    static MountainViewReport Measure(const ShowcasePicture& picture,
                                      const MountainViewSamples& samples) noexcept;

    // 자홍 상자로 감싸고 찍은 화면에서 틈을 센다. samples는 같은 카메라의 것이다. 윤곽 가까이는
    // LOD에 따라 몇 픽셀 옮겨지므로 보지 않는다.
    static void MeasureGaps(const ShowcasePicture& picture, const MountainViewSamples& samples,
                            MountainViewReport& report) noexcept;

    // 세 화면(MountainViewKind 번호)이 조건을 채웠는지다. 어긋난 것마다 Error를 남긴다.
    // - 전경에 네 layer가 모두 MinimumLayerShare보다 많이 보인다.
    // - layer마다 다른 색이다: 둘씩 짝지어, 두 layer가 넉넉히 보이는 화면이 하나는 있고 그런 모든
    //   화면에서 평균 색이 MinimumColorDistance보다 벌어진다.
    // - 지형이 있어야 할 자리에 자홍 상자가 비친 픽셀이 없다. 하늘 자리에는 상자가 보여야 한다
    //   (그래야 상자가 비친 것을 알아볼 수 있다).
    static bool Accept(const MountainViewReport (&reports)[MountainViewCount]) noexcept;

    // 칸마다 weight를 정한 색으로 섞은 그림을 만든다(RGBA8, width×height 픽셀 — 화면과 같은 크기라
    // 나란히 견준다). 하늘은 어두운 파랑이다. 오류: 할당 실패는 OutOfMemory다.
    static rocks::Result<void> PaintWeights(const MountainViewSamples& samples, rocks::int32 width,
                                            rocks::int32 height,
                                            rocks::Array<rocks::uint8>& pixels) noexcept;

    static rocks::StringView NameOf(MountainViewKind kind) noexcept;
};

} // namespace sandbox::mountain
