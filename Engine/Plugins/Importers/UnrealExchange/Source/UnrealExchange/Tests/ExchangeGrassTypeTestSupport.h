#pragma once

#include "ExchangeMeshTestSupport.h"

#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

// 교환 지형 grass 종류 시험이 함께 쓰는 덤프다(Docs/Design/UnrealExchange 24.4절). 시험은 문서 경로
// 편집(JsonEdit)으로 칸을 바꾼다.
namespace rocks::exchange_test {

// 덤프가 가리키는 메시와 재질이다(golden 묶음 Golden.rxbundle의 에셋).
inline constexpr StringView GrassTypeDumpMesh = "/Game/RxGolden/SM_Degenerate.SM_Degenerate";
inline constexpr StringView GrassTypeDumpMaterial = "/Game/RxGolden/M_Golden.M_Golden";

// variety 둘짜리 덤프다. 첫째는 모든 칸이 기본값이 아니고(버리는 칸은 기본값), 둘째는 UE 생성자의
// 값 그대로다.
inline constexpr StringView GrassTypeDump =
    R"({"settings": {"GrassVarieties": [)"
    R"({"GrassMesh": {"objectPath": "/Game/RxGolden/SM_Degenerate.SM_Degenerate"},)"
    R"( "OverrideMaterials": [null, {"objectPath": "/Game/RxGolden/M_Golden.M_Golden"}],)"
    R"( "GrassDensity": {"Default": 250, "PerPlatform": []},)"
    R"( "GrassDensityQuality": {"Default": 300, "PerQuality": [{"key": 0, "value": 50},)"
    R"( {"key": 3, "value": 500}]},)"
    R"( "bUseGrid": false, "PlacementJitter": 0.5,)"
    R"( "StartCullDistance": {"Default": 1500, "PerPlatform": []},)"
    R"( "StartCullDistanceQuality": {"Default": 2500, "PerQuality": []},)"
    R"( "EndCullDistance": {"Default": 3500, "PerPlatform": []},)"
    R"( "EndCullDistanceQuality": {"Default": 4500, "PerQuality": [{"key": 1, "value": 900}]},)"
    R"( "MinLOD": 2, "AllowedDensityRange": {"Min": 0.25, "Max": 0.75}, "Scaling": "LockXY",)"
    R"( "ScaleX": {"Min": 0.5, "Max": 1.5}, "ScaleY": {"Min": 2, "Max": 3},)"
    R"( "ScaleZ": {"Min": 0.25, "Max": 4}, "bWeightAttenuatesMaxScale": true,)"
    R"( "MaxScaleWeightAttenuation": 0.125, "RandomRotation": false, "AlignToSurface": false,)"
    R"( "bAlignToTriangleNormals": false, "bUseLandscapeLightmap": false,)"
    R"( "LightingChannels": {"bChannel0": false, "bChannel1": true, "bChannel2": true},)"
    R"( "bReceivesDecals": false, "bAffectDistanceFieldLighting": true,)"
    R"( "bCastDynamicShadow": false, "bCastContactShadow": false,)"
    R"( "bKeepInstanceBufferCPUCopy": true, "InstanceWorldPositionOffsetDisableDistance": 2500,)"
    R"( "ShadowCacheInvalidationBehavior": "Auto"},)"
    R"( {"GrassMesh": null, "OverrideMaterials": [],)"
    R"( "GrassDensity": {"Default": 400, "PerPlatform": []},)"
    R"( "GrassDensityQuality": {"Default": 400, "PerQuality": []},)"
    R"( "bUseGrid": true, "PlacementJitter": 1,)"
    R"( "StartCullDistance": {"Default": 10000, "PerPlatform": []},)"
    R"( "StartCullDistanceQuality": {"Default": 10000, "PerQuality": []},)"
    R"( "EndCullDistance": {"Default": 10000, "PerPlatform": []},)"
    R"( "EndCullDistanceQuality": {"Default": 10000, "PerQuality": []},)"
    R"( "MinLOD": -1, "AllowedDensityRange": {"Min": 0, "Max": 1}, "Scaling": "Uniform",)"
    R"( "ScaleX": {"Min": 1, "Max": 1}, "ScaleY": {"Min": 1, "Max": 1},)"
    R"( "ScaleZ": {"Min": 1, "Max": 1}, "bWeightAttenuatesMaxScale": false,)"
    R"( "MaxScaleWeightAttenuation": 0.5, "RandomRotation": true, "AlignToSurface": true,)"
    R"( "bAlignToTriangleNormals": true, "bUseLandscapeLightmap": false,)"
    R"( "LightingChannels": {"bChannel0": true, "bChannel1": false, "bChannel2": false},)"
    R"( "bReceivesDecals": true, "bAffectDistanceFieldLighting": false,)"
    R"( "bCastDynamicShadow": true, "bCastContactShadow": true,)"
    R"( "bKeepInstanceBufferCPUCopy": false, "InstanceWorldPositionOffsetDisableDistance": 0,)"
    R"( "ShadowCacheInvalidationBehavior": "Auto"}],)"
    R"( "bEnableDensityScaling": false, "StateHash": 12345},)"
    R"( "data": {"usesQualityLevels": false}})";

// GrassTypeDump에 edits를 더한 에셋 문서(objectPath `/Game/P/GT.GT`)를 out에 쓴다.
inline bool MakeGrassTypeDocument(Allocator& allocator, Span<const JsonEdit> edits,
                                  StringBuilderBase& out) noexcept {
    JsonDocument base(allocator);
    StringBuilder<> text(allocator);
    if (!base.Parse(GrassTypeDump).Succeeded() || !ToText(base.Root(), edits, allocator, text)) {
        return false;
    }

    // 덤프의 여는 중괄호를 공통 헤더로 바꾼다.
    const StringView body = text.View().SliceBytes(1, text.View().ByteCount() - 1);
    return static_cast<bool>(out.TryAppendFormat(
        R"({{"objectPath": "/Game/P/GT.GT", "class": "LandscapeGrassType", )"
        R"("ueClass": "/Script/Landscape.LandscapeGrassType", "dependencies": [)"
        R"({{"objectPath": "{}", "class": "Material", "kind": "hard"}}, )"
        R"({{"objectPath": "{}", "class": "StaticMesh", "kind": "hard"}}], "diagnostics": [], {})",
        GrassTypeDumpMaterial, GrassTypeDumpMesh, body));
}

} // namespace rocks::exchange_test
