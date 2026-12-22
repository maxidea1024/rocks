#include "BakeMaterialWarpCaseBuilder.h"
#include "BakeMaterialWarpCases.h"

#include <MaterialCompiler/MaterialIrOp.h>

// 행렬 묶음 경우 표다(Docs/Design/Ignis 14.9.2절 IG4a2c "시험 목록" 행렬): Transpose(3×3·4×4),
// MatrixMultiply(벡터 × 행렬, 행렬 × 행렬 — IrBuilder에 행렬 × 벡터는 없다), 행렬 Negate다. 행렬은
// 문맥 값 TangentToWorld(3×3)·CameraViewToTranslatedWorld(4×4)이고 결과 행렬은 행마다 담는다.
namespace rocks::bake_material_warp {

namespace warp_matrix_cases_file {

using material::IrOp;

// parameter 값이다: 어느 행렬인가.
constexpr uint64 Tangent = 0;
constexpr uint64 Camera = 1;

material::IrValueId Matrix(WarpCaseBuilder& b, uint64 which) noexcept {
    return which == Tangent ? b.TangentToWorld() : b.CameraViewToTranslatedWorld();
}

// 행렬(parameter)에 단항 op(Transpose·Negate)를 적용한 결과의 행 parameter2다.
material::IrValueId BuildMatrixUnary(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    const material::IrValueId result = b.Take(b.Ir().Unary(item.op, Matrix(b, item.parameter)));
    return b.PackRow(result, static_cast<uint32>(item.parameter2));
}

// 피연산자 0(행렬 변 길이 성분) × 행렬(parameter)이다.
material::IrValueId BuildVectorMatrix(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    const material::IrValueId matrix = Matrix(b, item.parameter);
    const material::IrValueId vector = b.Operand(0, b.TypeOf(matrix).rows);
    return b.Pack(b.Take(b.Ir().Binary(IrOp::MatrixMultiply, vector, matrix)));
}

// 행렬 × Transpose(행렬)(parameter — 같은 행렬 둘의 곱은 대칭이라 Transpose로 비대칭 곱을 만든다)의
// 행 parameter2다.
material::IrValueId BuildMatrixMatrix(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    const material::IrValueId left = Matrix(b, item.parameter);
    const material::IrValueId right = b.Take(b.Ir().Unary(IrOp::Transpose, left));
    const material::IrValueId product = b.Take(b.Ir().Binary(IrOp::MatrixMultiply, left, right));
    return b.PackRow(product, static_cast<uint32>(item.parameter2));
}

#define IGNIS_WARP_MATRIX_ROW(caseName, caseOp, function, matrix, row)                             \
    {.name = caseName,                                                                             \
     .op = caseOp,                                                                                 \
     .build = function,                                                                            \
     .tolerance = WarpExpanded,                                                                    \
     .fill = FillWarpMatrices,                                                                     \
     .parameter = matrix,                                                                          \
     .parameter2 = row}

const WarpCase MatrixCases[] = {
    IGNIS_WARP_MATRIX_ROW("Transpose.3x3.row0", IrOp::Transpose, BuildMatrixUnary, Tangent, 0),
    IGNIS_WARP_MATRIX_ROW("Transpose.3x3.row1", IrOp::Transpose, BuildMatrixUnary, Tangent, 1),
    IGNIS_WARP_MATRIX_ROW("Transpose.3x3.row2", IrOp::Transpose, BuildMatrixUnary, Tangent, 2),
    IGNIS_WARP_MATRIX_ROW("Transpose.4x4.row0", IrOp::Transpose, BuildMatrixUnary, Camera, 0),
    IGNIS_WARP_MATRIX_ROW("Transpose.4x4.row1", IrOp::Transpose, BuildMatrixUnary, Camera, 1),
    IGNIS_WARP_MATRIX_ROW("Transpose.4x4.row2", IrOp::Transpose, BuildMatrixUnary, Camera, 2),
    IGNIS_WARP_MATRIX_ROW("Transpose.4x4.row3", IrOp::Transpose, BuildMatrixUnary, Camera, 3),
    IGNIS_WARP_MATRIX_ROW("Negate.3x3.row1", IrOp::Negate, BuildMatrixUnary, Tangent, 1),
    IGNIS_WARP_MATRIX_ROW("Negate.4x4.row3", IrOp::Negate, BuildMatrixUnary, Camera, 3),
    {.name = "MatrixMultiply.vector3",
     .op = IrOp::MatrixMultiply,
     .build = BuildVectorMatrix,
     .tolerance = WarpExpanded,
     .fill = FillWarpMatrices,
     .parameter = Tangent},
    {.name = "MatrixMultiply.vector4",
     .op = IrOp::MatrixMultiply,
     .build = BuildVectorMatrix,
     .tolerance = WarpExpanded,
     .fill = FillWarpMatrices,
     .parameter = Camera},
    IGNIS_WARP_MATRIX_ROW("MatrixMultiply.3x3.row0", IrOp::MatrixMultiply, BuildMatrixMatrix,
                          Tangent, 0),
    IGNIS_WARP_MATRIX_ROW("MatrixMultiply.3x3.row1", IrOp::MatrixMultiply, BuildMatrixMatrix,
                          Tangent, 1),
    IGNIS_WARP_MATRIX_ROW("MatrixMultiply.3x3.row2", IrOp::MatrixMultiply, BuildMatrixMatrix,
                          Tangent, 2),
    IGNIS_WARP_MATRIX_ROW("MatrixMultiply.4x4.row0", IrOp::MatrixMultiply, BuildMatrixMatrix,
                          Camera, 0),
    IGNIS_WARP_MATRIX_ROW("MatrixMultiply.4x4.row1", IrOp::MatrixMultiply, BuildMatrixMatrix,
                          Camera, 1),
    IGNIS_WARP_MATRIX_ROW("MatrixMultiply.4x4.row2", IrOp::MatrixMultiply, BuildMatrixMatrix,
                          Camera, 2),
    IGNIS_WARP_MATRIX_ROW("MatrixMultiply.4x4.row3", IrOp::MatrixMultiply, BuildMatrixMatrix,
                          Camera, 3),
};

#undef IGNIS_WARP_MATRIX_ROW

} // namespace warp_matrix_cases_file

Span<const WarpCase> WarpMatrixCases() noexcept {
    return warp_matrix_cases_file::MatrixCases;
}

void FillWarpMatrices(const WarpCase& item, WarpInputs& inputs) noexcept {
    (void)item;
    const float tangent[WarpTangentSide][WarpTangentSide] = {
        {0.5f, -0.25f, 0.75f}, {0.125f, 1.5f, -0.5f}, {-1.0f, 0.375f, 2.0f}};
    const float camera[WarpCameraSide][WarpCameraSide] = {{1.5f, 0.25f, -0.5f, 0.0f},
                                                          {-0.75f, 2.0f, 0.125f, 0.0f},
                                                          {0.25f, -0.375f, 1.25f, 0.0f},
                                                          {10.0f, -20.5f, 30.25f, 1.0f}};
    for (uint32 row = 0; row < WarpTangentSide; ++row) {
        for (uint32 column = 0; column < WarpTangentSide; ++column) {
            inputs.tangentToWorld[row][column] = tangent[row][column];
        }
    }

    for (uint32 row = 0; row < WarpCameraSide; ++row) {
        for (uint32 column = 0; column < WarpCameraSide; ++column) {
            inputs.cameraViewToTranslatedWorld[row][column] = camera[row][column];
        }
    }
}

} // namespace rocks::bake_material_warp
