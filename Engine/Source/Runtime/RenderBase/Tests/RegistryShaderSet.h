#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <RenderBase/ShaderSet.h>
#include <ShaderCore/ShaderBindingLayout.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderLibrary.h>
#include <ShaderCore/ShaderLibraryContents.h>
#include <ShaderCore/ShaderTypeRegistry.h>

// 등록부의 모든 조합(완결성 검사 대상)을 가짜 코드로 담은 쿠킹 라이브러리로 연 셰이더 집합이다
// (RenderBase·RenderGraph 시험 공용). 형식은 D3D12_SM6이고, 항목마다 코드 byte는 (타입 해시, 정점
// 입력, 퍼뮤테이션)에서 만든 4 byte, 값 1은 그 단계만 적은 빈 바인딩 layout이다. 기록 장치는 코드를
// 해석하지 않으므로 파이프라인 캐시·그래프·팩 시험의 셰이더 자리로 쓴다.
//
// 사용 예:
//   shader::ShaderTypeRegistry registry(allocator);
//   (void)registry.Register(render::EngineShaderTypes());
//   (void)registry.Freeze();
//   render::testing::RegistryShaderSet shaders(allocator, device, registry);
//   REQUIRE(shaders.ready);
namespace rocks::render::testing {

struct RegistryShaderSet {
    // 항목의 바인딩 layout을 채우는 hook이다(이름으로 slot을 찾는 쪽의 시험 — 예: UI 렌더러가
    // 텍스처 이름으로 slot을 고른다). 빈 layout에 자원을 더하고, false면 라이브러리 만들기가
    // 실패한다. null이면 단계만 적은 빈 layout이다.
    using LayoutFill = bool (*)(const shader::ShaderTypeDesc& type,
                                shader::ShaderBindingLayout& layout) noexcept;

    // features는 형식의 기능(shader::ShaderFeature*)이고 renderPaths는 형식의 렌더 경로 비트다.
    // 기능을 요구하거나 경로가 정해진 타입은 여기에 적어야 라이브러리에 담긴다(Deferred만 쓰는
    // 셰이더는 shader::ShaderRenderPathDeferred를 준다). log는 파이프라인 만들기 기록이다(없으면
    // 재지 않는다).
    RegistryShaderSet(Allocator& allocator, graphics::Device& device,
                      const shader::ShaderTypeRegistry& registry, LayoutFill fill = nullptr,
                      uint32 features = 0, uint32 renderPaths = shader::ShaderRenderPathForwardPlus,
                      PipelineCreationLog* log = nullptr) noexcept
        : set(Desc(allocator, device, registry, log)) {
        Array<uint8> bytes(allocator);
        ready = BuildLibrary(allocator, registry, bytes, shader::ShaderLibraryKind::Engine, 0,
                             false, fill, features, renderPaths) &&
                set.OpenCooked(Move(bytes));
    }

    // 등록부의 모든 조합을 담은 라이브러리 byte를 out에 만든다(집합을 여러 개 여는 시험 — 교체).
    // kind가 Project면 Project 소유 타입만 담는다(엔진 타입만 등록한 등록부는 빈 Project
    // 라이브러리). materialBundle이 0이 아니면 Project 라이브러리에 엔진 조합을 그 묶음 id로 다시
    // 붙인 머티리얼 묶음 항목을 담는다(묶음 조회 시험). wrongTypeSet이면 타입 집합 SHA를 바꾼다.
    // features는 형식의 능력(shader::ShaderFeature*)이다. 그 능력을 요구하는 타입은 줄 때만 담긴다
    // (compute 셰이더를 찾는 시험은 ShaderFeatureCompute를 준다). renderPaths도 같다. changedType이
    // 0이 아니면 이름 hash가 그것인 타입의 코드만 다른 내용으로 만든다(셰이더 하나를 다시 컴파일한
    // 라이브러리).
    static bool BuildLibrary(Allocator& allocator, const shader::ShaderTypeRegistry& registry,
                             Array<uint8>& out,
                             shader::ShaderLibraryKind kind = shader::ShaderLibraryKind::Engine,
                             uint64 materialBundle = 0, bool wrongTypeSet = false,
                             LayoutFill fill = nullptr, uint32 features = 0,
                             uint32 renderPaths = shader::ShaderRenderPathForwardPlus,
                             uint64 changedType = 0) noexcept {
        shader::ShaderLibraryBuildDesc build;
        build.kind = materialBundle != 0 ? shader::ShaderLibraryKind::Engine : kind;
        if (!shader::SetShaderFormatFactsId(build.facts, "D3D12_SM6")) {
            return false;
        }

        build.facts.backend = shader::ShaderBackend::D3D12;
        build.facts.features = features;
        build.facts.renderPaths = renderPaths;
        Array<shader::ShaderLibraryCombination> combinations(allocator);
        if (!shader::EnumerateShaderLibraryCombinations(registry.Types(), VertexInputs(registry),
                                                        build.facts, build.kind, false,
                                                        combinations)) {
            return false;
        }

        // 항목마다 코드·layout byte다(만들기가 끝날 때까지 산다).
        Array<Array<uint8>> layouts(allocator);
        Array<uint32> codes(allocator);
        Array<shader::ShaderLibraryBuildEntry> entries(allocator);
        Array<shader::ShaderLibraryValue> values(allocator);
        if (!layouts.TryReserve(combinations.Size()) || !codes.TryReserve(combinations.Size()) ||
            !entries.TryReserve(combinations.Size()) ||
            !values.TryReserve(combinations.Size() * 2)) {
            return false;
        }

        for (const shader::ShaderLibraryCombination& combination : combinations) {
            (void)layouts.TryPushBack(Array<uint8>(allocator));
            shader::ShaderBindingLayout binding(allocator);
            binding.stage = combination.type->stage;
            if (fill != nullptr && !fill(*combination.type, binding)) {
                return false;
            }

            if (!shader::EncodeShaderBindingLayout(binding, layouts[layouts.Size() - 1])) {
                return false;
            }

            (void)codes.TryPushBack(
                static_cast<uint32>(combination.type->nameHash) ^
                static_cast<uint32>(combination.vertexInputType) ^
                (combination.permutationId * 0x9E37'79B9u) ^
                (combination.type->nameHash == changedType ? 0x8000'0000u : 0u));
            const usize first = values.Size();
            (void)values.TryPushBack(shader::ShaderLibraryValue{
                shader::ShaderLibraryValueCode,
                Span<const uint8>(reinterpret_cast<const uint8*>(&codes[codes.Size() - 1]),
                                  sizeof(uint32))});
            (void)values.TryPushBack(shader::ShaderLibraryValue{
                shader::ShaderLibraryValueBindingLayout, layouts[layouts.Size() - 1].View()});
            shader::ShaderLibraryBuildEntry entry;
            entry.key = shader::ShaderLibraryCombinationKey(combination);
            entry.key.bundleId = materialBundle;
            entry.typeName = combination.type->name;
            entry.stage = combination.type->stage;
            entry.layoutSignature =
                shader::ShaderParameterLayoutSignature(combination.type->parameterLayouts);
            entry.values = Span<const shader::ShaderLibraryValue>(values.Data() + first, 2);
            (void)entries.TryPushBack(entry);
        }

        build.typeSetHash = registry.TypeSetDigest();
        if (wrongTypeSet) {
            build.typeSetHash.bytes[0] ^= 1;
        }

        build.kind = kind;
        build.entries = entries.View();
        return static_cast<bool>(shader::BuildShaderLibrary(build, allocator, out));
    }

    static ShaderSetDesc Desc(Allocator& allocator, graphics::Device& device,
                              const shader::ShaderTypeRegistry& registry,
                              PipelineCreationLog* log = nullptr) noexcept {
        ShaderSetDesc desc;
        desc.allocator = &allocator;
        desc.device = &device;
        desc.registry = &registry;
        desc.formatId = "D3D12_SM6";
        desc.pipelineLog = log;
        return desc;
    }

    // 등록부의 정점 입력 타입이다(완결성 검사와 같은 목록).
    static Span<const shader::ShaderVertexInputType>
    VertexInputs(const shader::ShaderTypeRegistry& registry) noexcept {
        return registry.VertexInputTypes();
    }

    ShaderSet set;
    bool ready = false;
};

} // namespace rocks::render::testing
