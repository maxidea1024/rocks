// Polyte의 픽셀 하나와 그 이웃의 정점 값에서 머티리얼 입력을 만드는 함수다(Docs/Design/Polyte 6.2.4절과 10.7절).
// MATERIAL_ANALYTIC_DERIVATIVES가 1인 pass에서 MeshPassCommon.rsh 뒤에 include한다.
#pragma once

// 이 픽셀(center), 오른쪽, 아래의 정점 값이다. 이웃은 같은 표면 위의 자리다.
struct MeshPassPolyteCorners {
    VertexInputVaryings center;
    VertexInputVaryings right;
    VertexInputVaryings below;
    bool isFrontFace;
    // 법선이 이미 보는 쪽이라 양면의 부호가 늘 1이다.
    bool isVoxel;
};

// 그 자리의 머티리얼 입력이다. corner는 0 = 이 픽셀, 1 = 오른쪽, 2 = 아래다.
MaterialInputs MeshPassPolyteInputs(VertexInputVaryings varyings, uint corner, MeshPassPolyteCorners corners) {
    MaterialInputs inputs = VertexInputGetMaterialInputs(varyings, corners.isFrontFace);
    inputs.twoSidedSign = corners.isVoxel ? 1.0 : inputs.twoSidedSign;
    inputs.derivativeCorner = corner;
    MaterialPassStoreTexCoords(corner);
#if MATERIAL_SUPPLY_LIGHTMAP
    MaterialPassCornerLightmapUvs[corner] = VertexInputGetLightmapUv(varyings);
#endif
    return inputs;
}

// 이웃 픽셀의 법선은 노멀맵을 다시 읽지 않고, 정점 법선이 달라진 만큼을 이 픽셀의 법선에 더한다.
void MeshPassFinishNeighbor(inout MaterialInputs neighbor, MaterialInputs inputs) {
    neighbor.pixelNormal =
        normalize(inputs.pixelNormal + (neighbor.vertexNormal - inputs.vertexNormal) * inputs.twoSidedSign);
    neighbor.reflectionVector = VertexInputReflectionVector(neighbor);
}

// 이 픽셀의 머티리얼 입력을 만들고 MaterialNeighborX와 MaterialNeighborY를 채운다. depth는 표면의 깊이다: 깊이를 읽는
// 머티리얼과 뒤의 pass가 같은 값을 쓰게 한다.
MaterialInputs MeshPassPolyteCornerInputs(MeshPassPolyteCorners corners, float depth) {
    MaterialNeighborX = MeshPassPolyteInputs(corners.right, 1u, corners);
    MaterialNeighborY = MeshPassPolyteInputs(corners.below, 2u, corners);
    MaterialInputs inputs = MeshPassPolyteInputs(corners.center, 0u, corners);
    inputs.svPosition.z = depth;
    VertexInputFinishMaterialInputs(inputs);
    MeshPassFinishNeighbor(MaterialNeighborX, inputs);
    MeshPassFinishNeighbor(MaterialNeighborY, inputs);
    return inputs;
}
