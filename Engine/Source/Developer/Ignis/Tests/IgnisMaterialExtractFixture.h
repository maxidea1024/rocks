#pragma once

#include "IgnisExtractFixture.h"

#include <MaterialSchema/Nodes/Coordinates/TextureCoordinateProperties.generated.h>
#include <MaterialSchema/Nodes/Coordinates/TextureCoordinateProperties.h>
#include <MaterialSchema/Nodes/Math/ComponentMaskProperties.generated.h>
#include <MaterialSchema/Nodes/Math/ComponentMaskProperties.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.h>

// 머티리얼을 바꿔 끼우는 추출 시험의 도우미다(시험 지원, 공개 헤더가 아니다): 입력 노드 하나를
// BaseColor에 잇는 머티리얼, 부분의 머티리얼 바꾸기, 조합 찾기.
namespace rocks::ignis_extract_test {

inline constexpr uint64 TestMaterialHigh = 0x49474e4d41540000ull;

constexpr AssetId TestMaterialId(uint64 number) noexcept {
    return AssetId{Guid{TestMaterialHigh, number}};
}

// from(fromPin)의 첫 성분을 BaseColor에 잇는다(스칼라는 세 성분으로 넓어진다).
inline Result<void> FirstComponentToBaseColor(TestMaterialGraph& graph, Guid from,
                                              StringView fromPin) noexcept {
    material::ComponentMaskProperties mask;
    mask.r = true;
    const Guid node = TestMaterialNode(90);
    if (auto added = graph.Add(node, "Material.ComponentMask", mask); !added) {
        return added;
    }

    if (auto connected = graph.Connect(from, fromPin, node, "Input"); !connected) {
        return connected;
    }

    return graph.ToSurface(node, "BaseColor");
}

// type 노드(속성 없음) 하나의 출력 pin 첫 성분을 BaseColor로 쓰는 머티리얼이다.
inline Result<void> MakeReadingMaterial(Fixture& fixture, AssetId id, StringView path,
                                        StringView type, StringView pin = "Result") noexcept {
    return MakeTestMaterial(fixture.set, id, path,
                            [&](TestMaterialGraph& graph, Material&) noexcept {
                                const Guid node = TestMaterialNode(1);
                                if (auto added = graph.Add(node, type); !added) {
                                    return added;
                                }

                                return FirstComponentToBaseColor(graph, node, pin);
                            });
}

// 채널 index TexCoord의 첫 성분을 BaseColor로 쓰는 머티리얼이다.
inline Result<void> MakeTexCoordMaterial(Fixture& fixture, AssetId id, StringView path,
                                         int32 index) noexcept {
    return MakeTestMaterial(
        fixture.set, id, path, [&](TestMaterialGraph& graph, Material&) noexcept {
            material::TextureCoordinateProperties coordinate;
            coordinate.coordinateIndex = index;
            const Guid node = TestMaterialNode(1);
            if (auto added = graph.Add(node, "Material.TextureCoordinate", coordinate); !added) {
                return added;
            }

            return FirstComponentToBaseColor(graph, node, "Result");
        });
}

// custom primitive data의 index번을 읽는 Scalar Parameter다.
inline material::ScalarParameterProperties PrimitiveDataScalar(uint8 index) noexcept {
    material::ScalarParameterProperties scalar;
    scalar.useCustomPrimitiveData = true;
    scalar.primitiveDataIndex = index;
    return scalar;
}

// custom primitive data의 index번을 BaseColor로 쓰는 머티리얼이다.
inline Result<void> MakePrimitiveDataMaterial(Fixture& fixture, AssetId id, StringView path,
                                              uint8 index) noexcept {
    return MakeTestMaterial(
        fixture.set, id, path, [&](TestMaterialGraph& graph, Material&) noexcept {
            const Guid node = TestMaterialNode(1);
            if (auto added =
                    graph.Add(node, "Material.ScalarParameter", PrimitiveDataScalar(index));
                !added) {
                return added;
            }

            return graph.ToSurface(node, "BaseColor");
        });
}

// part의 슬롯 0 머티리얼을 material로 바꾼다.
inline bool UseMaterial(Fixture& fixture, CornellPart part, AssetId material) noexcept {
    SoftObjectRef<MaterialBase> reference(fixture.env.allocator);
    if (!reference.TryAssign(material, "").IsOk()) {
        return false;
    }

    return fixture.EditPart(part, [&](StaticMeshComponent& component) noexcept {
        return component.SetMaterial(0, reference);
    });
}

inline const BakeMaterialCombo* FindCombo(const BakeExtractResult& result,
                                          AssetId material) noexcept {
    for (const BakeMaterialCombo& combo : result.scene.materialCombos) {
        if (combo.material == material) {
            return &combo;
        }
    }

    return nullptr;
}

// 한 머티리얼을 Floor에 쓴 장면을 추출한다.
inline bool ExtractWith(Fixture& fixture, AssetId material, BakeExtractResult& out) noexcept {
    return UseMaterial(fixture, CornellPart::Floor, material) && fixture.Extract(out).IsOk();
}

// 라이트맵 UV 채널(Cornell 육면체의 UV 1)을 U로 읽는 머티리얼이다.
inline constexpr uint64 LightmapUvMaterial = 60;
inline constexpr uint64 GlowMaterial = 61;
inline constexpr int32 LightmapUvChannel = 1;
inline constexpr LinearColor GlowColor(4.0f, 2.0f, 0.5f, 1.0f);
inline constexpr Vec3d IsmPlace(3000.0, 0.0, 0.0);
inline constexpr double IsmSize = 10.0;

// Floor에 UV1 머티리얼, Ceiling에 emissive 머티리얼을 쓰고 UV1 머티리얼의 ISM 하나를 더한다(재질
// 공간·격자·정점 평가가 모두 있는 장면).
inline bool BuildMixedScene(Fixture& fixture, ObjectHandle& ism) noexcept {
    const AssetId uv = TestMaterialId(LightmapUvMaterial);
    if (!fixture.Build() ||
        !MakeTexCoordMaterial(fixture, uv, "/Game/Ignis/M_LightmapUv", LightmapUvChannel) ||
        !MakeTestMaterial(fixture.set, TestMaterialId(GlowMaterial), "/Game/Ignis/M_Glow",
                          [](TestMaterialGraph& graph, Material&) noexcept {
                              material::Constant3Properties glow;
                              glow.constant = GlowColor;
                              const Guid node = TestMaterialNode(1);
                              if (auto added = graph.Add(node, "Material.Constant3", glow);
                                  !added) {
                                  return added;
                              }

                              return graph.ToSurface(node, "EmissiveColor");
                          }) ||
        !UseMaterial(fixture, CornellPart::Floor, uv) ||
        !UseMaterial(fixture, CornellPart::Ceiling, TestMaterialId(GlowMaterial))) {
        return false;
    }

    const Transform place(Quatd::Identity(), Vec3d(0.0, 0.0, 0.0),
                          Vec3d(IsmSize, IsmSize, IsmSize));
    ism = fixture.SpawnIsm(fixture.scene.level, IsmPlace, Span<const Transform>(&place, 1));
    SoftObjectRef<MaterialBase> reference(fixture.env.allocator);
    return !ism.IsNull() && reference.TryAssign(uv, "").IsOk() &&
           fixture.Edit<InstancedStaticMeshComponent>(
               ism, [&](InstancedStaticMeshComponent& component) noexcept {
                   return component.SetMaterial(0, reference);
               });
}

} // namespace rocks::ignis_extract_test
