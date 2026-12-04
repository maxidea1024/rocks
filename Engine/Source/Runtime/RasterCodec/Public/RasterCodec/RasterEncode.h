#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RasterCodec/RasterDecode.h>

namespace rocks::raster {

// RasterImage를 PNG 바이트로 부호화한다(Docs/Design/Renderer 23.7절 RS0b4e — 화면 capture 기준
// 영상·도구 출력). 형식은 G8·GA8·RGBA8·G16·GA16·RGBA16(16비트 채널은 리틀엔디언 보관 → PNG
// big-endian)이고, 비월(interlace) 없이 행마다 필터 0, IDAT 하나(공용 압축 모듈 Zlib)다. 색 공간
// chunk는 쓰지 않는다(sRGB 가정 — DecodePng가 nonSrgbSource를 세우지 않는다). out에 이어 쓴다.
// 오류: 형식 Invalid·크기 0·픽셀 바이트 수 불일치 InvalidArgument, 압축 오류, 할당 실패(out은 그
// 전까지 쓴 채다).
//
// 사용 예:
//   raster::RasterImage image(allocator);    // format·width·height·pixels를 채운다
//   Array<uint8> png(allocator);
//   if (auto encoded = raster::EncodePng(image, scratch, png); !encoded) { return encoded; }
ROCKS_RASTERCODEC_API Result<void> EncodePng(const RasterImage& image, Allocator& allocator,
                                             Array<uint8>& out) noexcept;

} // namespace rocks::raster
