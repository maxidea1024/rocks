#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <PlumeCook/PlumeCutoutBakeInput.h>
#include <PlumeCook/PlumeCutoutBakeResult.h>

// Sprite cutout 굽기다(Docs/Design/Plume/10-Renderers/10.13-Pu6bCutoutBake.ko.md 10.13.3절 — UE
// FSubUVDerivedData::Build). 쿠킹 처리기(PlumeEmitterCookProcessor)와 편집기 미리보기(PU16)가 쓴다.
namespace rocks {

// SubUV 프레임 수 상한이다(64 × 64 — UE에 없는 막음, PUD208).
inline constexpr int64 PlumeCutoutMaxFrames = 4096;

// 굽기 결과 배치 버전이다(너겟 키 성분 — 결과가 바뀌면 올린다).
inline constexpr uint32 PlumeCutoutBakeVersion = 1;

// input 텍스처의 SubUV 프레임마다 불투명 texel을 감싸는 4·8 정점 다각형을 out에 쓴다(앞 내용은
// 지운다). out은 subImagesX × subImagesY × 정점 수개이고 프레임 순서는 행 우선(세로 바깥, 가로
// 안), 정점은 프레임 안 UV [0, 1]²다. 모두 투명한 프레임은 (0, 0)을 되풀이하고, 껍질을 만들지
// 못하거나 다각형을 찾지 못한 프레임은 기본 사각형이다(껍질이 끝나지 않은 프레임은 결과
// degenerateFrames로 센다 — PUD209). UE가 그 파일을 굽지 않는 원본 형식(G16·R16F)은 모든 프레임이
// 기본 사각형이고 결과 unsupportedFormat이 참이다. GA8·GA16은 UE가 BGRA8·RGBA16으로 가져오는
// 파일이라 굽는다(알파 모드는 A, 그 밖은 회색 — PUD211).
//
// 사용 예:
//   Array<Vec2> vertices(allocator);
//   auto baked = BakePlumeCutout(input, vertices);
//   if (!baked) { return baked.Error(); }
//
// 오류: subImagesX·subImagesY < 1, 프레임 수 > PlumeCutoutMaxFrames, 비유한 문턱, Invalid 형식·
// 크기 0 InvalidArgument, mip0이 sizeX × sizeY × texel byte보다 짧음 CorruptData, 할당 실패
// OutOfMemory. 실패하면 out은 빈다. 스레드: 순수 함수라 어느 스레드에서도 부를 수 있다.
ROCKS_PLUMECOOK_API Result<PlumeCutoutBakeResult> BakePlumeCutout(const PlumeCutoutBakeInput& input,
                                                                  Array<Vec2>& out) noexcept;

// frames개 프레임의 기본 사각형 정점을 out에 쓴다(앞 내용은 지운다 — UE DefaultFrame: 4 정점
// (0,0)·(0,1)·(1,1)·(1,0), 8 정점은 그 뒤 (1,0) 넷). 처리기가 텍스처 원본이 없을 때 쓴다(UE
// Source.IsValid() 거짓 갈래).
//
// 사용 예:
//   if (texture.source.format == TextureSourceFormat::Invalid) {
//       (void)MakePlumeCutoutDefaultFrames(frames, PlumeCutoutVertexCount::Eight, vertices);
//   }
//
// 오류: frames < 1 또는 > PlumeCutoutMaxFrames InvalidArgument, 할당 실패 OutOfMemory. 실패하면
// out은 빈다.
ROCKS_PLUMECOOK_API Result<void> MakePlumeCutoutDefaultFrames(int32 frames,
                                                              PlumeCutoutVertexCount vertexCount,
                                                              Array<Vec2>& out) noexcept;

} // namespace rocks
