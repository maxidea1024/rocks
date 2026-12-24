#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetCooker/CookProcessor.h>
#include <TerrainTools/Collision/TerrainCollisionSource.h>

namespace rocks::terrain_tools {

// 쿠킹의 의존 열기로 답하는 충돌 소스다(Docs/Design/Terrain 9.7.4절). 에셋은 쿠킹하는 에디터
// 패키지의 registry(context.registry)에서 읽는다. 연 패키지는 쿠킹 실행기가 닫는다. 읽지 못한 물리
// 재질은 쿠킹 진단에 Warning으로 남긴다.
//
// 사용 예:
//   TerrainCookCollisionSource source(context);   // context.dependencies는 null이 아니다
//   auto made = TerrainCollisionBuild::RebuildMaterials(data, defaultMaterial, source);
//   if (auto pushed = source.WarningStatus(); !pushed) { return pushed; }
class TerrainCookCollisionSource final : public TerrainCollisionSource {
public:
    explicit TerrainCookCollisionSource(CookContext& context) noexcept : context_(context) {
    }

    Result<void> FindLayer(const AssetId& layerInfo, TerrainCollisionLayer& out) noexcept override;
    Result<void> FindBodyMaterial(const AssetId& physicalMaterial,
                                  BodyMaterial& out) noexcept override;

    // 진단을 남기다 생긴 할당 실패다.
    Result<void> WarningStatus() const noexcept {
        return warningError_ == ErrorCode::None ? Result<void>::Success()
                                                : Result<void>::Failure(warningError_);
    }

private:
    // asset 패키지를 열고 대표 에셋을 찾는다. 쿠킹 registry의 문맥 안에서 부른다.
    Result<ObjectHandle> OpenRepresentative(const AssetId& asset) noexcept;

    CookContext& context_;
    ErrorCode warningError_ = ErrorCode::None;
};

} // namespace rocks::terrain_tools

#endif // ROCKS_WITH_EDITOR_DATA
