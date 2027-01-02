#pragma once

#include <HlodBuild/HlodBuildPart.h>
#include <HlodBuildInterface/HlodBuilder.h>

namespace rocks {

// 소스 메시를 그대로 쓰되 같은 것끼리 묶어 낮은 LOD로 그리는 빌더다(UE UHLODBuilderInstancing —
// Docs/Design/Hlod 4.2절). 메시도 머티리얼도 새로 만들지 않는다. HlodBuild 모듈이 표에 올린다.
//
// 사용 예:
//   HlodInstancesBuilder builder;
//   HlodBuildOutput out(allocator);
//   if (auto built = builder.Build(allocator, input, out); !built) { return built; }
class ROCKS_HLODBUILD_API HlodInstancesBuilder final : public HlodBuilder {
public:
    StringView Name() const noexcept override {
        return HlodInstancesBuilderName;
    }

    uint32 Version() const noexcept override {
        return 1;
    }

    Result<void> ReadSettings(const HlodLayerAsset& layer, TypeRegistry& types,
                              Allocator& allocator, InstancedStruct<>& out) const noexcept override;

    bool UsesLodScreenSizes(const InstancedStruct<>& settings) const noexcept override;

    // 오류: 설정이 HlodInstancesSettings가 아니거나 소스의 메시가 input.meshes에 없음
    // InvalidArgument(Error 로그), 한 묶음의 인스턴스가 int32를 넘음 CapacityExceeded, 할당 실패.
    Result<void> Build(Allocator& allocator, const HlodBuildInput& input,
                       HlodBuildOutput& out) const noexcept override;
};

} // namespace rocks
