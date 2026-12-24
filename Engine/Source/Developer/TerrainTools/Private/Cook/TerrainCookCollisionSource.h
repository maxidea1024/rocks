#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetCooker/CookProcessor.h>
#include <TerrainTools/Collision/TerrainCollisionSource.h>

namespace rocks::terrain_tools {

// 쿠킹의 의존 열기로 답하는 충돌 소스다(Docs/Design/Terrain 9.7.4절). 에셋은 쿠킹하는 에디터
// 패키지의 registry(context.registry)에서 읽는다. 연 패키지는 쿠킹 실행기가 닫는다. 없거나 물리
// 재질이 아닌 에셋은 쿠킹 진단에 Warning으로 남긴다. 그 밖의 읽기 실패(손상, 잘못된 물리 값,
// 의존 누락, 파일 오류, 할당 실패)는 엔진 기본 재질로 덮지 않도록 Status에 남긴다.
//
// 사용 예:
//   TerrainCookCollisionSource source(context);   // context.dependencies는 null이 아니다
//   auto made = TerrainCollisionBuild::RebuildMaterials(data, defaultMaterial, source);
//   if (auto status = source.Status(); !status) { return status; }
class TerrainCookCollisionSource final : public TerrainCollisionSource {
public:
    explicit TerrainCookCollisionSource(CookContext& context) noexcept : context_(context) {
    }

    Result<void> FindLayer(const AssetId& layerInfo, TerrainCollisionLayer& out) noexcept override;
    Result<void> FindBodyMaterial(const AssetId& physicalMaterial,
                                  BodyMaterial& out) noexcept override;

    // 쿠킹을 멈춰야 하는 첫 오류다. 물리 재질을 읽지 못한 오류이거나, 진단을 남기다 생긴 할당
    // 실패다. TerrainCollisionBuild는 읽지 못한 물리 재질을 엔진 기본 값으로 두고 성공하므로 만든
    // 뒤에 확인한다.
    Result<void> Status() const noexcept {
        return error_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error_);
    }

private:
    // asset 패키지를 열고 대표 에셋을 찾는다. 쿠킹 registry의 문맥 안에서 부른다.
    Result<ObjectHandle> OpenRepresentative(const AssetId& asset) noexcept;

    CookContext& context_;
    ErrorCode error_ = ErrorCode::None;
};

} // namespace rocks::terrain_tools

#endif // ROCKS_WITH_EDITOR_DATA
