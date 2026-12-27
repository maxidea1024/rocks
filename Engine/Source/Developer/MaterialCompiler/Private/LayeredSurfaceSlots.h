#pragma once

#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialIrLayeredOperator.h>

// 진입점 LayeredSurface의 결과 slot 이름이다(Docs/Design/LayeredSurface 8.9절). 이름은 셰이더
// 구조체 LayeredMaterialClosures(Layered/LayeredMaterialClosures.rsh)의 칸을 그대로 가리키므로 생성
// 원문이 "closures.<slot> = 값"으로 쓴다.
namespace rocks::material::detail {

// closure 하나의 칸이다(LayeredMaterialClosure 순서).
enum class LayeredClosureSlot : uint8 {
    DiffuseAlbedo = 0,
    F0,
    F90,
    Roughness,
    Anisotropy,
    PhaseAnisotropy,
    MeanFreePath,
    VolumeMeanFreePath,
    ScatterRadius,
    ScatterProfile,
    Emissive,
    HazeRoughness,
    HazeWeight,
    FuzzRoughness,
    FuzzAmount,
    FuzzColor,
    Thickness,
    Coverage,
    BottomNormal,
    Scatter,
    HasF90,
    HasHaze,
    SimpleClearCoat,
    HasFuzz,
    HasAnisotropy,
    // 글린트가 있는 closure만 낸다(IrLayeredSurface::glintClosures).
    GlintDensity,
    GlintUv,
    GlintUvDx,
    GlintUvDy,
    // specular profile이 있는 closure만 낸다(IrLayeredSurface::specularProfileClosures).
    SpecularProfile
};

inline constexpr uint32 LayeredClosureSlotCount = 30;
// 공유 기저 한도다(LayeredMaxBases — UE SUBSTRATE_MAX_SHAREDLOCALBASES_REGISTERS).
inline constexpr uint32 LayeredBasisSlotCount = 4;

#define ROCKS_LAYERED_CLOSURE_SLOTS(index)                                                         \
    {"items[" #index "].diffuseAlbedo",                                                            \
     "items[" #index "].f0",                                                                       \
     "items[" #index "].f90",                                                                      \
     "items[" #index "].roughness",                                                                \
     "items[" #index "].anisotropy",                                                               \
     "items[" #index "].phaseAnisotropy",                                                          \
     "items[" #index "].meanFreePath",                                                             \
     "items[" #index "].volumeMeanFreePath",                                                       \
     "items[" #index "].scatterRadius",                                                            \
     "items[" #index "].scatterProfile",                                                           \
     "items[" #index "].emissive",                                                                 \
     "items[" #index "].hazeRoughness",                                                            \
     "items[" #index "].hazeWeight",                                                               \
     "items[" #index "].fuzzRoughness",                                                            \
     "items[" #index "].fuzzAmount",                                                               \
     "items[" #index "].fuzzColor",                                                                \
     "items[" #index "].thickness",                                                                \
     "items[" #index "].coverage",                                                                 \
     "items[" #index "].bottomNormal",                                                             \
     "items[" #index "].scatter",                                                                  \
     "items[" #index "].hasF90",                                                                   \
     "items[" #index "].hasHaze",                                                                  \
     "items[" #index "].simpleClearCoat",                                                          \
     "items[" #index "].hasFuzz",                                                                  \
     "items[" #index "].hasAnisotropy",                                                            \
     "items[" #index "].glintDensity",                                                             \
     "items[" #index "].glintUv",                                                                  \
     "items[" #index "].glintUvDx",                                                                \
     "items[" #index "].glintUvDy",                                                                \
     "items[" #index "].specularProfile"}

inline constexpr StringView LayeredClosureSlotNames[IrMaxLayeredClosures][LayeredClosureSlotCount] =
    {ROCKS_LAYERED_CLOSURE_SLOTS(0), ROCKS_LAYERED_CLOSURE_SLOTS(1), ROCKS_LAYERED_CLOSURE_SLOTS(2),
     ROCKS_LAYERED_CLOSURE_SLOTS(3), ROCKS_LAYERED_CLOSURE_SLOTS(4), ROCKS_LAYERED_CLOSURE_SLOTS(5),
     ROCKS_LAYERED_CLOSURE_SLOTS(6), ROCKS_LAYERED_CLOSURE_SLOTS(7)};

#undef ROCKS_LAYERED_CLOSURE_SLOTS

inline constexpr StringView LayeredNormalSlotNames[LayeredBasisSlotCount] = {
    "normals[0]", "normals[1]", "normals[2]", "normals[3]"};
inline constexpr StringView LayeredTangentSlotNames[LayeredBasisSlotCount] = {
    "tangents[0]", "tangents[1]", "tangents[2]", "tangents[3]"};
// 연산 번호 순서다(가로 비율·무게만 있다).
inline constexpr StringView LayeredOperandSlotNames[IrMaxLayeredOperators] = {
    "operands[0]",  "operands[1]",  "operands[2]",  "operands[3]",  "operands[4]",
    "operands[5]",  "operands[6]",  "operands[7]",  "operands[8]",  "operands[9]",
    "operands[10]", "operands[11]", "operands[12]", "operands[13]", "operands[14]"};

} // namespace rocks::material::detail
