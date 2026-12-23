#pragma once

#include "../Private/Material/BakeMaterialSupply.h"
#include "BakeMaterialTestInputs.h"

#include <Core/Memory/SystemAllocator.h>
#include <MaterialCompiler/MaterialContextValueType.h>
#include <MaterialCompiler/MaterialIrValue.h>
#include <MaterialSchema/MaterialDoubleSplit.h>
#include <TestSupport/Test.h>

// 공급 시험 틀이다(Docs/Design/Ignis 14.9.3절 시험(IG4a3a)). 손으로 만든 사각형 메시(정점 넷,
// 삼각형 둘)와 회전·비균등 크기·이동이 있는 인스턴스다.
//
//   정점 v2만 법선 (1, 0, 0)·접선 (0, 1, 0)·부호 −1이고 나머지는 (0, 0, 1)·(1, 0, 0)·+1이다.
//   행렬은 x → (0, 2, 0), y → (−3, 0, 0), z → (0, 0, 4), 이동 (100, 200, 300)이다(행렬식 +24).
namespace rocks::bake_material_test {

inline constexpr uint32 SupplyVertices = 4;
inline constexpr uint32 SupplyIndices = 6;
inline constexpr uint32 SupplyChannels = 2;
inline constexpr uint32 SupplyGridSide = 32;
// 값 하나의 최대 word 수다(Float4x4).
inline constexpr uint32 MaxSupplyWords = 16;
inline constexpr uint32 MaxSupplyArguments = 2;
// 모든 칸의 무게중심이다(정점 무게 ½·¼·¼).
inline constexpr float SupplyB1 = 0.25f;
inline constexpr float SupplyB2 = 0.25f;

struct SupplyFixture {
    SystemAllocator allocator;
    bake_material::BakeContextTable table{allocator};
    // 조합 값이다(처음에는 비었다 — 파라미터·컬렉션 시험이 채운다).
    bake_material::BakeMaterialValues values{allocator};
    uint32 indices[SupplyIndices] = {0, 1, 2, 0, 2, 3};
    Vec3 positions[SupplyVertices] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(10.0f, 0.0f, 0.0f),
                                      Vec3(10.0f, 10.0f, 0.0f), Vec3(0.0f, 10.0f, 0.0f)};
    Vec3 normals[SupplyVertices] = {Vec3(0.0f, 0.0f, 1.0f), Vec3(0.0f, 0.0f, 1.0f),
                                    Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f)};
    Vec3 tangents[SupplyVertices] = {Vec3(1.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f),
                                     Vec3(0.0f, 1.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f)};
    float signs[SupplyVertices] = {1.0f, 1.0f, -1.0f, 1.0f};
    // 채널 0은 0–1 사각형, 채널 1(라이트맵)은 0.25–0.75 사각형이다.
    Vec2 texCoords[SupplyVertices * SupplyChannels] = {
        Vec2(0.0f, 0.0f),   Vec2(1.0f, 0.0f),   Vec2(1.0f, 1.0f),   Vec2(0.0f, 1.0f),
        Vec2(0.25f, 0.25f), Vec2(0.75f, 0.25f), Vec2(0.75f, 0.75f), Vec2(0.25f, 0.75f)};
    Vec4 colors[SupplyVertices] = {Vec4(0.0f, 0.0f, 0.0f, 1.0f), Vec4(1.0f, 0.0f, 0.0f, 1.0f),
                                   Vec4(0.0f, 1.0f, 0.0f, 0.0f), Vec4(1.0f, 1.0f, 1.0f, 1.0f)};
    bake_material::BakeSupplyMesh mesh;
    bake_material::BakeSupplyInstance instance;
    bake_material::BakeSupplyView view;
    bake_material::BakeSupplyQuad quads[bake_material::BakeMaterialQuads];
    uint32 vertices[bake_material::BakeMaterialLanes] = {};
    float barycentrics[bake_material::BakeMaterialLanes * 2] = {};
    // 마지막 Call의 결과 칸과 폭이다.
    uint32 words[bake_material::BakeMaterialLanes * MaxSupplyWords] = {};
    uint32 width = 0;
    // 함수형 문맥 값의 인자다(좁은 칸).
    uint32 argumentWords[MaxSupplyArguments][MaxSupplyWords] = {};
    bake_material::BakeMaterialSlot arguments[MaxSupplyArguments];
    uint32 argumentCount = 0;
    material::IrExternVariant variant = material::IrExternVariant::Current;

    SupplyFixture() noexcept {
        CHECK(table.Build(bake_material::BakeMaterialUse::Surface).IsOk());
        mesh.indices = indices;
        mesh.positions = positions;
        mesh.normals = normals;
        mesh.tangents = tangents;
        mesh.binormalSigns = signs;
        mesh.texCoordChannels = SupplyChannels;
        mesh.texCoords = texCoords;
        mesh.colors = colors;
        mesh.lightmapChannel = 1;
        SetMatrix(4.0);
        instance.actorPosition = Vec3d(100.0, 200.0, 300.0);
        instance.boundsCenter = Vec3d(1.0, 2.0, 3.0);
        instance.boundsExtent = Vec3d(1.0, 2.0, 3.0);
        instance.sphereRadius = 1.0;
        view.gridSide = SupplyGridSide;
        for (uint32 quad = 0; quad < bake_material::BakeMaterialQuads; ++quad) {
            // quad마다 원점과 삼각형이 다르다.
            quads[quad] = bake_material::BakeSupplyQuad{quad * 2, 4, quad % 2};
        }

        for (uint32 lane = 0; lane < bake_material::BakeMaterialLanes; ++lane) {
            vertices[lane] = lane % SupplyVertices;
            barycentrics[lane * 2] = SupplyB1;
            barycentrics[lane * 2 + 1] = SupplyB2;
        }
    }

    // z 축 크기가 scaleZ인 행렬을 둔다(음수면 행렬식이 음수다).
    void SetMatrix(double scaleZ) noexcept {
        instance.localToWorld =
            Mat4d::FromRows(Vec4d(0.0, 2.0, 0.0, 0.0), Vec4d(-3.0, 0.0, 0.0, 0.0),
                            Vec4d(0.0, 0.0, scaleZ, 0.0), Vec4d(100.0, 200.0, 300.0, 1.0));
        auto inverse = instance.localToWorld.TryInverse();
        CHECK(inverse.IsOk());
        instance.worldToLocal = inverse ? inverse.Value() : Mat4d::Identity();
        instance.determinantSign = scaleZ < 0.0 ? -1.0f : 1.0f;
    }

    bake_material::BakeMaterialSupply InstanceSupply() const noexcept {
        return bake_material::BakeMaterialSupply(table, values, mesh, instance, view);
    }

    bake_material::BakeSupplyPlace GridPlace() const noexcept {
        bake_material::BakeSupplyPlace place;
        place.quads = quads;
        return place;
    }

    bake_material::BakeSupplyPlace VertexPlace() const noexcept {
        bake_material::BakeSupplyPlace place;
        place.vertices = vertices;
        return place;
    }

    // 격자 묶음이다(corner가 0–2면 정점 단계).
    bake_material::BakeMaterialBatch
    Grid(uint32 corner = bake_material::NoBakeMaterialCorner) const noexcept {
        bake_material::BakeMaterialBatch batch;
        batch.barycentrics = barycentrics;
        batch.corner = corner;
        return batch;
    }

    bake_material::BakeMaterialBatch VertexBatch() const noexcept {
        bake_material::BakeMaterialBatch batch;
        batch.kind = bake_material::BakeMaterialBatchKind::Vertex;
        return batch;
    }

    void SetFloatArgument(uint32 index, Span<const float> values) noexcept {
        for (usize component = 0; component < values.Size(); ++component) {
            argumentWords[index][component] = Bits(values[component]);
        }

        SetArgument(index, static_cast<uint32>(values.Size()));
    }

    void SetUIntArgument(uint32 index, uint32 value) noexcept {
        argumentWords[index][0] = value;
        SetArgument(index, 1);
    }

    void SetDoubleArgument(uint32 index, const Vec3d& value) noexcept {
        const double values[] = {value.x, value.y, value.z};
        for (uint32 component = 0; component < 3; ++component) {
            const material::MaterialDoubleParts parts =
                material::SplitMaterialDouble(values[component]);
            argumentWords[index][component * 2] = Bits(parts.tile);
            argumentWords[index][component * 2 + 1] = Bits(parts.offset);
        }

        SetArgument(index, 6);
    }

    void SetArgument(uint32 index, uint32 argumentWidth) noexcept {
        arguments[index] =
            bake_material::BakeMaterialSlot{argumentWords[index], argumentWidth, false};
        argumentCount = index + 1;
    }

    // name을 넓은 칸(narrow면 한 칸)에 채운다. 형은 문맥 값 테이블에서 온다.
    Result<void> Call(bake_material::BakeMaterialInputs& supply, StringView name,
                      const bake_material::BakeMaterialBatch& batch, bool narrow = false) noexcept {
        const uint32 index = ContextIndex(name);
        const Span<const material::MaterialContextValue> values = material::MaterialContextValues();
        if (!Accept(index < values.Size())) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        material::IrValue value;
        value.op = material::IrOp::Extern;
        value.immediate[0] = index;
        value.immediate[1] = static_cast<uint64>(variant);
        if (!Accept(material::MaterialContextValueIrType(values[index], value.type))) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        width = static_cast<uint32>(value.type.components) * value.type.rows *
                (value.type.scalar == material::IrScalar::Double ? 2 : 1);
        return supply.Extern(value,
                             Span<const bake_material::BakeMaterialSlot>(arguments, argumentCount),
                             batch, bake_material::BakeMaterialSlot{words, width, !narrow});
    }

    float Value(uint32 lane, uint32 component = 0) const noexcept {
        return FloatOf(words[lane * width + component]);
    }

    // Double 결과의 성분이다(tile·offset을 합친 값).
    double DoubleValue(uint32 lane, uint32 component) const noexcept {
        const uint32* parts = words + lane * width + component * 2;
        return static_cast<double>(FloatOf(parts[0])) * material::MaterialDoubleTileSize +
               FloatOf(parts[1]);
    }

    // lane 칸이 expected와 같은가다(tolerance는 절대 오차 — 0이면 같은 값).
    bool Matches(uint32 lane, Span<const float> expected, float tolerance = 0.0f) const noexcept {
        for (usize component = 0; component < expected.Size(); ++component) {
            const float difference =
                Value(lane, static_cast<uint32>(component)) - expected[component];
            if (!(difference <= tolerance && difference >= -tolerance)) {
                return false;
            }
        }

        return true;
    }

    bool MatchesDouble(uint32 lane, const Vec3d& expected) const noexcept {
        return DoubleValue(lane, 0) == expected.x && DoubleValue(lane, 1) == expected.y &&
               DoubleValue(lane, 2) == expected.z;
    }

private:
    static bool Accept(bool passed) noexcept {
        CHECK(passed);
        return passed;
    }
};

} // namespace rocks::bake_material_test
