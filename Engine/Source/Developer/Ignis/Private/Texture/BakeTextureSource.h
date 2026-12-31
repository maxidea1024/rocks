#pragma once

#include "BakeTextureFailure.h"
#include "BakeTextureSampler.h"

#include <AssetRuntime/BulkData.h>
#include <Core/Memory/Allocator.h>
#include <GraphicsTypes/PixelFormat.h>
#include <MaterialCompiler/MaterialIrType.h>
#include <MaterialRuntime/MaterialTextureExtent.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Texture/TextureBuildSettings.h>
#include <Texture/TextureSource.h>

namespace rocks {

class EditorPackageSet;
struct TargetProfile;

} // namespace rocks

// 굽기 텍스처 검사 결과다(Docs/Design/Ignis 14.9.4절 "검사와 빌드를 나눈다", 결정 IGD58). byte는
// 없다: 무엇을 어떻게 빌드할지와 크기만 정한다. 게임 스레드에서 한 번 만들고, 빌드가 필요할 때
// LocateBakeTexture(게임 스레드)와 ReadBakeTextureInput·BuildBakeTexture(작업 스레드)에 넘긴다.
//
// 사용 예:
//   BakeTextureSource source(allocator);
//   if (auto done = DescribeBakeTexture(allocator, packages, profile, texture, source); !done) {
//       return done;   // 할당 실패
//   }
//   if (source.failure.failed) { /* 진단 — source.failure.cause */ }
namespace rocks::bake_texture {

struct ROCKS_IGNIS_API BakeTextureSource {
    explicit BakeTextureSource(Allocator& allocator) noexcept : platform(allocator) {
    }

    BakeTextureSource(BakeTextureSource&&) noexcept = default;
    BakeTextureSource& operator=(BakeTextureSource&&) noexcept = default;

    BakeTextureFailure failure;
    material::IrTextureKind kind = material::IrTextureKind::Texture2D;
    // 원본이 없어 쿠킹 데이터를 쓴다(IGN023).
    bool cooked = false;
    // 빌드 결과 mip 0의 크기다(sizeZ는 Texture3D의 깊이, 그 밖 1).
    uint32 sizeX = 0;
    uint32 sizeY = 0;
    uint32 sizeZ = 1;
    // 배열은 층 수, cube는 6, cube 배열은 6 × cube 수, 그 밖은 1이다.
    uint32 slices = 1;
    // 굽기 사슬의 mip 수다. 쿠킹이 mip 하나만 남기는 텍스처(OnlyFirstMip)는 1이다.
    uint32 mips = 0;
    // 저장 형식과 텍스처 자신의 샘플러다.
    graphics::PixelFormat format = graphics::PixelFormat::Unknown;
    BakeTextureSampler sampler;
    // 텍스처 패키지다(bulk를 여기서 읽는다).
    AssetId package;
    // 원본이 있는 텍스처의 유효 빌드 설정과 원본 bulk다.
    TextureBuildSettings settings;
    BulkDataRef sourceBulk{};
    // 합성하면(composite) 참조의 원본 bulk다. compositePackage는 참조의 패키지다. 참조에 원본이
    // 없어 합성하지 않을 때도 있다.
    bool composite = false;
    AssetId compositePackage;
    BulkDataRef compositeBulk{};
    // cooked일 때 쿠킹 데이터의 사본이다.
    TexturePlatformData platform;

    // TextureSize 값에 쓰는 크기다(배열 z = 층 수, Texture3D z = 깊이, 그 밖 1).
    material::MaterialTextureExtent Extent() const noexcept;
};

// texture(Texture 파생 객체)를 profile의 쿠킹 규칙으로 검사해 out을 채운다(앞 값은 지운다). 합성
// 참조 패키지를 열 수 있다. 쓸 수 없는 텍스처는 out.failure에 남기고 성공을 돌려준다.
// 오류: 할당 실패. 스레드: 게임 스레드.
ROCKS_IGNIS_API Result<void> DescribeBakeTexture(Allocator& allocator, EditorPackageSet& packages,
                                                 const TargetProfile& profile, ObjectHandle texture,
                                                 BakeTextureSource& out) noexcept;

} // namespace rocks::bake_texture
