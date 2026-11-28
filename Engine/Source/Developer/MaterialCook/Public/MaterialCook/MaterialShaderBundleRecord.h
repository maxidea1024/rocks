#pragma once

#include <AssetNugget/NuggetFileSystemBackend.h>
#include <AssetNugget/NuggetKey.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/Sha256.h>
#include <Core/Result.h>
#include <MaterialCook/MaterialShaderBundleEntry.h>
#include <MaterialCook/MaterialShaderSetData.h>
#include <Object/AssetId.h>

// 쿠킹 머티리얼 패키지 하나의 셰이더 묶음 Record다(Docs/Design/MaterialSystem 12.8절 MS3d3
// 9단계·MS3d4). 처리기가 (쿠킹 대상 AssetId, 패키지 cookKey)로 Put하고, 셰이더 묶음 원천이 쿠킹
// 매니페스트 항목(같은 두 값)으로 찾는다 — 쿠킹 패키지는 Tags를 가질 수 없어 패키지 대신 이
// Record가 셰이더 집합을 잇는다(16절 MAS9).
//
// 사용 예:
//   auto key = MaterialShaderBundleKey(projectGeneration, asset, cookKey);
//   Array<NuggetValue> parts(allocator);
//   WriteMaterialShaderBundleRecord(record, parts);   // Put(MaterialShaderBundleBucket, key)
namespace rocks {

// 셰이더 묶음 Record의 정체다(배치가 바뀌면 버전을 올린다).
inline constexpr NuggetProcessorId MaterialShaderBundleNuggetId{
    Guid{0x524f434b4d534242ull, 0x0000000000000001ull},
    Guid{0x524f434b4d534256ull, 0x0000000000000001ull}};

// bucket이다(소문자 규칙).
inline constexpr StringView MaterialShaderBundleBucket = "material_shader_bundles";

// 값 형식 버전·part 수다.
inline constexpr uint32 MaterialShaderBundleRecordVersion = 2;
inline constexpr uint32 MaterialShaderBundleRecordParts = 2;

struct MaterialShaderBundleRecord {
    explicit MaterialShaderBundleRecord(Allocator& allocator) noexcept
        : sets(allocator), entries(allocator), vertexInputTypes(allocator) {
    }

    // 셰이더 집합(집합 id 중복 없음 — 처음 나온 순)이다.
    Array<MaterialShaderSetData> sets;
    // (형식, 품질) 대상 순이다.
    Array<MaterialShaderBundleEntry> entries;
    // 사용 대상 정점 입력 타입 id다(shader::VertexInputTypeId = ShaderTypeNameHash(usage 이름),
    // 선언 순).
    Array<uint64> vertexInputTypes;
};

// Record 키다(머리 — 정체·결정적 수학 버전·툴체인 지문·projectGeneration, 쿠킹 대상, cookKey).
// 오류: 할당 실패.
ROCKS_MATERIALCOOK_API Result<Sha256Digest>
MaterialShaderBundleKey(Guid projectGeneration, AssetId asset,
                        const Sha256Digest& cookKey) noexcept;

// record를 값 part로 쓴다(out을 비우고 채운다 — part 0 머리·대상·정점 입력, part 1 집합). 오류:
// 할당 실패, 길이 상한 초과 CapacityExceeded.
ROCKS_MATERIALCOOK_API Result<void>
WriteMaterialShaderBundleRecord(const MaterialShaderBundleRecord& record,
                                Array<NuggetValue>& out) noexcept;

// 값 part를 해석한다(out을 비우고 채운다). 형식 버전·part·크기·열거 범위·집합 번호가 맞지 않거나
// 집합 id가 (원문, layout 서명, traits)로 다시 계산한 값과 다르면 CorruptData, 할당 실패는 그
// 오류다. 실패하면 out 내용은 정해지지 않는다.
ROCKS_MATERIALCOOK_API Result<void>
ReadMaterialShaderBundleRecord(Span<const NuggetValue> parts,
                               MaterialShaderBundleRecord& out) noexcept;

} // namespace rocks
