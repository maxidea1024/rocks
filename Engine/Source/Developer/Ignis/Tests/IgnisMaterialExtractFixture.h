#pragma once

#include "IgnisExtractFixture.h"

#include <MaterialSchema/Nodes/Coordinates/TextureCoordinateProperties.generated.h>
#include <MaterialSchema/Nodes/Coordinates/TextureCoordinateProperties.h>
#include <MaterialSchema/Nodes/Math/ComponentMaskProperties.generated.h>
#include <MaterialSchema/Nodes/Math/ComponentMaskProperties.h>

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

} // namespace rocks::ignis_extract_test
