#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/BulkData.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <TargetProfiles/TargetProfile.h>
#include <Texture/TextureBuildSettings.h>
#include <TextureTools/TextureBuild.h>

// 텍스처 빌드 입력 준비다(Docs/Design/AssetSystem 12.13.1절 — 쿠킹 처리기 앞 단계를 옮긴 공용
// 함수, 텍스처 쿠킹과 Ignis 굽기 추출이 함께 쓴다).
//
// 사용 예(쿠킹 밖 — 패키지가 Hard·EditorOnly 참조 닫힘째 열려 있다):
//   TextureBuildPreparation prepared;
//   if (auto done = PrepareTextureBuild(allocator, registry, access, texture, profile, prepared);
//   !done) {
//       // prepared.failureCode·failureDetail이 진단이다.
//   }
//   if (prepared.settings.compositeMode != TextureCompositeMode::Disabled) {
//       // 합성 참조 패키지를 연 뒤
//       (void)DescribeTextureComposite(registry, access, prepared);
//   }
//   // prepared.settings와 원본 bulk byte로 BuildTexture·BuildTextureLinear를 부른다.
namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// 준비 결과다.
struct TextureBuildPreparation {
    TextureDimension dimension = TextureDimension::Texture2D;
    // 프로필의 LOD 그룹 값이다(쿠킹 샘플러가 maxAniso·filter를 읽는다).
    TextureLodGroup group;
    // 유효 빌드 설정이다(형식 대상·samplerPointFilter 포함 — 합성 원본 기술은
    // DescribeTextureComposite가 채운다).
    TextureBuildSettings settings;
    // 합성 참조 텍스처다(settings.compositeMode가 Disabled가 아닐 때만 뜻이 있다).
    ObjectHandle composite{};
    // 합성 원본 bulk다(DescribeTextureComposite가 채운다 — 참조 원본이 없으면 합성을 끄고 비운다).
    BulkDataRef compositeBulk{};
    // 실패 진단이다(실패 반환일 때만 뜻이 있다 — 쿠킹 진단과 같은 코드·detail).
    AssetDiagnosticCode failureCode = AssetDiagnosticCode::None;
    uint64 failureDetail = 0;
};

// texture(Texture 파생 객체)를 profile 규칙으로 빌드할 설정을 만든다(쿠킹 처리기 1–3단계와 형식
// 대상 — 차원 판정, 설정 판정 CheckTextureSettings, LOD 그룹·downscale 프로필 이름,
// ResolveTextureBuildSettings, samplerPointFilter, norm16Supported, cookPlatform·cookBackends, TD12
// 사전 검사). out은 앞 값을 지운다.
//
// 오류(out.failureCode): Texture 파생이 아님 TypeMismatch(TypeMismatch), 설정 판정 이슈
// InvalidArgument·Unsupported(첫 이슈 코드, detail = 이슈 수), 유효 설정 실패(그 진단),
// 프로필 플랫폼·backend 이름이나 형식을 고를 수 없는 대상 InvalidArgument(InvalidSetting), 객체를
// 읽지 못함(진단 None).
ROCKS_TEXTURETOOLS_API Result<void>
PrepareTextureBuild(Allocator& allocator, ObjectRegistry& registry,
                    const ObjectAccessContext& access, ObjectHandle texture,
                    const TargetProfile& profile, TextureBuildPreparation& out) noexcept;

// prepared의 합성 참조 원본을 기술한다(참조 패키지가 열린 뒤 — 형식·크기·slice·감마와 bulk). 참조
// 원본이 없으면 UE와 같이 합성을 끈다. 합성이 꺼져 있으면 아무것도 하지 않는다.
//
// 오류(prepared.failureCode): 참조를 풀 수 없음 MissingDependency, 객체를 읽지 못함(진단 None).
ROCKS_TEXTURETOOLS_API Result<void>
DescribeTextureComposite(ObjectRegistry& registry, const ObjectAccessContext& access,
                         TextureBuildPreparation& prepared) noexcept;

} // namespace rocks
