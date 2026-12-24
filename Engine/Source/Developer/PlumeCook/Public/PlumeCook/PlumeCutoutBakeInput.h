#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Plume/PlumeCutoutOpacitySource.h>
#include <Plume/PlumeCutoutVertexCount.h>
#include <Texture/TextureEnums.h>

namespace rocks {

// cutout 굽기 입력이다(Docs/Design/Plume/10-Renderers/10.13-Pu6bCutoutBake.ko.md 10.13.3절 — UE
// FSubUVDerivedData::Build 인자). 텍스처 원본 mip 0(slice 0)의 정규 픽셀과 SubUV 격자, 외곽 정점
// 수, 불투명 문턱·소스 모드를 담는다.
//
// 사용 예(쿠킹 처리기 — 텍스처 원본 bulk 앞 mip 0):
//   PlumeCutoutBakeInput input;
//   input.format = texture.source.format;
//   input.sizeX = texture.source.sizeX;
//   input.sizeY = texture.source.sizeY;
//   input.mip0 = bulkBytes;
//   input.subImagesX = 8;
//   input.subImagesY = 8;
//
// 수명: mip0이 가리키는 byte는 BakePlumeCutout 호출 동안 살아 있어야 한다.
struct PlumeCutoutBakeInput {
    // 원본 형식과 크기(texel)다.
    TextureSourceFormat format = TextureSourceFormat::Invalid;
    uint32 sizeX = 0;
    uint32 sizeY = 0;
    // 원본 mip 0 byte(행 우선 — 앞의 sizeX × sizeY × texel byte만 읽는다)다.
    Span<const uint8> mip0;
    // SubUV 가로 수·세로 수(1 이상)다.
    int32 subImagesX = 1;
    int32 subImagesY = 1;
    // 프레임마다 정점 수다.
    PlumeCutoutVertexCount vertexCount = PlumeCutoutVertexCount::Eight;
    // 이 값보다 큰 불투명도가 통과다(UE AlphaThreshold).
    float alphaThreshold = 0.1f;
    // 불투명도를 읽는 채널이다(G8·R32F는 무시).
    PlumeCutoutOpacitySource opacitySource = PlumeCutoutOpacitySource::Alpha;
};

} // namespace rocks
