#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderHeterogeneousVolumeDesc.h>
#include <Renderer/RenderView.h>

// 장면 SVT(sparse volume texture 머티리얼 — Docs/Design/MaterialSystem 6.14절 11항)의 배치와 CPU
// 참조다. 카메라(x 100)가 +X를 보고, 빛과 안개가 없는 장면 가운데에 64³ 이종 볼륨 하나(world 중심
// (2100, 0, 0), world 반 크기 300, local unit = 9.375 cm)를 둔다. 볼륨 머티리얼은 A.x를 소멸,
// B.rgb를 발광으로 쓰고 albedo가 0이라, 픽셀은 광선을 따라 SVT 표본을 적분한 값이다.
//
// 참조는 원본 .vdb를 만든 식(Tools/VdbGolden)에서 바로 계산한다. 쿠킹 데이터를 읽지 않으므로 쿠킹의
// 잘못이 참조에 섞이지 않는다.
namespace sandbox {

// run 종류다. 이름 뒤 주석은 에셋 프레임과 기대다.
enum class SparseVolumeSceneMode : rocks::uint8 {
    // 볼륨 없음. 기준 그림이다.
    NoVolume,
    // M_SparseVolume, 프레임 0. 격자로 채운 볼륨이다.
    Checker,
    // M_SparseVolume, 프레임 1. page가 하나도 없는 프레임이다.
    EmptyFrame,
    // M_SparseVolume, 프레임 2. 첫 page만 있는 프레임이다.
    FirstPage,
    // M_SparseVolume, 프레임 3. 시퀀스 끝을 넘은 번호다.
    PastEnd,
    // M_SparseVolumeMip, 프레임 0. MipLevel 0.5라 mip 0과 1의 평균이다.
    HalfMip,
    // M_SparseVolumeParameter, 프레임 0. SVT 파라미터의 기본값(정적 에셋)이다.
    Parameter,
    // M_SparseVolume, 프레임 0, 스트리밍 요청 없음. root mip만 상주한다.
    RootOnly,
    Count
};

inline constexpr rocks::uint32 SparseVolumeSceneRunCount =
    static_cast<rocks::uint32>(SparseVolumeSceneMode::Count);

// run 이름이다(실패 문구용, 정적 수명).
const char* SparseVolumeSceneModeName(SparseVolumeSceneMode mode) noexcept;
// run이 그리는 에셋 프레임이다.
rocks::int32 SparseVolumeSceneFrame(SparseVolumeSceneMode mode) noexcept;

inline constexpr rocks::int32 SparseVolumeSceneSize = 256;
inline constexpr double SparseVolumeSceneCameraX = 100.0;
inline constexpr rocks::int32 SparseVolumeSceneResolution = 64;
// 격자 프레임의 mip 수(64 → 32 → 16 voxel)와 시퀀스의 프레임 수다.
inline constexpr rocks::int32 SparseVolumeSceneMipCount = 3;
inline constexpr rocks::usize SparseVolumeSceneSequenceFrames = 3;

// run의 볼륨이다.
rocks::render::RenderHeterogeneousVolumeDesc
SparseVolumeSceneVolume(rocks::render::RenderMaterialId material,
                        SparseVolumeSceneMode mode) noexcept;

// run readback이다: 장면 색(RGBA16Float, 줄 사이 빈 곳 없음)과 view다.
struct SparseVolumeSceneReadback {
    explicit SparseVolumeSceneReadback(rocks::Allocator& allocator) noexcept : color(allocator) {
    }

    bool present = false;
    SparseVolumeSceneMode mode = SparseVolumeSceneMode::NoVolume;
    rocks::IntVec2 size;
    rocks::Array<rocks::uint8> color;
    rocks::render::RenderView view;
};

using SparseVolumeSceneCheck = void (*)(bool, const char*) noexcept;

// 여덟 run을 대조한다(runs[i]의 mode는 i다).
// - Checker·FirstPage·HalfMip·RootOnly: 화면의 볼륨 위에서 고른 64개 픽셀이 CPU 참조와 상대 1e−2
//   안이다.
// - NoVolume: 모든 픽셀이 0이다(참조는 볼륨의 휘도만 담는다).
// - EmptyFrame·PastEnd: 모든 픽셀이 NoVolume과 같다.
// - Parameter: 모든 픽셀이 Checker와 같다.
// - 참조 자체: 두 축을 바꾼 참조, 한 voxel 민 참조, 다른 mip의 참조가 여러 픽셀에서 허용 오차
//   밖이다. 이것이 실패하면 위 대조가 그 잘못을 잡지 못한다는 뜻이다.
void CheckSparseVolumeScene(const rocks::Array<SparseVolumeSceneReadback>& runs,
                            SparseVolumeSceneCheck check) noexcept;

} // namespace sandbox
