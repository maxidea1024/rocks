#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialConstantProgram.h>
#include <MaterialSchema/MaterialFormatArtifact.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <Platform/Memory.h>
#include <RenderData/RenderMaterialDesc.h>
#include <Renderer/RenderMaterialTable.h>

// Renderer 시험의 쿠킹 머티리얼과 판정 문맥이다(Docs/Design/Renderer 23.4절). 장치·셰이더
// 라이브러리 없이 머티리얼 표·section 판정을 시험한다: 형식 id TestFormatId 하나의 artifact, 묶음
// 판정과 텍스처 상태는 TestMaterialContext 칸이 정한다.
//
// 사용 예:
//   renderer_test::TestMaterial unlit(allocator, {});
//   renderer_test::TestMaterialContext context;
//   materials.SetContext(&context.Make());
//   REQUIRE(materials.Add(MaterialId(1), unlit.Desc()));
namespace rocks::renderer_test {

inline constexpr StringView TestFormatId = "TEST_SM6";

struct TestMaterialOptions {
    MaterialDomain domain = MaterialDomain::Surface;
    // decal 쓰기 비트(MaterialDecalWrite* — DeferredDecal 영역 시험)다.
    uint8 decalWrites = 0;
    BlendMode blendMode = BlendMode::Opaque;
    material::TranslucencyPass translucencyPass = material::TranslucencyPass::AfterDepthOfField;
    bool twoSided = false;
    bool usesOpacityMask = false;
    // 그림자 맵과 광선의 그림자다. 쿠킹한 반투명은 castsShadow가 거의 거짓이다.
    bool castsShadow = true;
    bool castsRayTracedShadow = true;
    bool usesWpo = false;
    bool usesPdo = false;
    // opacity mask나 pixel depth offset이 시간이나 카메라를 읽는다.
    bool animatesPixelShape = false;
    // Polyte의 변위 머티리얼이다(Polyte 9장).
    bool usesDisplacement = false;
    render::RenderMaterialDisplacement displacement;
    // 굴절을 쓴다(투명 블렌드일 때 Distortion 항목).
    bool usesDistortion = false;
    // 인스턴스의 WPO 끄기를 무시한다(53.5절 FU5).
    bool alwaysEvaluatesWpo = false;
    // 반투명이 responsive AA bit를 쓴다(53.8절 FU8).
    bool responsiveAntialiasing = false;
    // 화면에서 움직이는 무늬를 가진다(54.1절 TS1).
    bool hasPixelAnimation = false;
    // 반투명이 깊이와 velocity를 쓴다(54.6절 TS5a).
    bool writesVelocity = false;
    bool velocityFromDepth = false;
    // 화소마다의 temporal 반응성을 낸다(54.6절 TS5a).
    bool usesTemporalResponsiveness = false;
    // 화소마다의 motion vector offset을 낸다(54.7절 TS5b).
    bool usesMotionVectorOffset = false;
    // Radia의 앞층 반사를 받는 반투명이다(37.5r절 RD9c).
    bool frontLayerTranslucency = false;
    // 최대 WPO 변위(cm)다(0 = 제한 없음).
    float maxWorldPositionOffset = 0.0f;
    // 반투명이 custom depth에도 그린다(51.9.5절 PP6b).
    bool translucentCustomDepthWrites = false;
    // 하늘 머티리얼이다(53.2절 FU2).
    bool isSky = false;
    uint32 shadingModels = 1u << static_cast<uint32>(ShadingModel::Unlit);
    // 파라미터 컬렉션 하나를 쓴다. 값을 주지 않으면 Skip Collections다.
    bool usesCollection = false;
    // 쿠킹한 머티리얼이 읽는 컬렉션 layout의 서명이다.
    ContentHash collectionLayout{};
    // (형식, 품질) 표가 범위 밖 artifact를 가리킨다(쿠킹 데이터 손상 — Failed).
    bool corrupt = false;
    // artifact가 이 형식 id만 갖는다(다르면 형식 artifact 없음 — Failed).
    StringView formatId = TestFormatId;
    // 셰이더 집합 id 첫 byte다(묶음 id를 가른다 — 엔진 기본 머티리얼 시험).
    uint8 shaderSet = 0x5A;
    // 텍스처 slot 하나를 referencedTextures 0번으로 잇는다.
    bool usesTexture = false;
    // float4 하나를 이 값으로 채우는 상수 프로그램이다.
    float constant[4] = {0.25f, 0.5f, 0.75f, 1.0f};
    // float4를 상수 대신 Vector 파라미터 하나(기본값 constant)로 채운다.
    bool usesParameter = false;
    // subsurface profile 표 크기다(32.6.5절 — 0..3). 0이 아니면 두 번째 float4의 성분 k(< 수)가
    // profile 번호 k의 행/255이고 성분 [수]가 기본 표지(DefaultSubsurfaceProfileReference)의
    // 행/255다.
    uint32 subsurfaceProfiles = 0;
    // profile 표 없이 기본 칸 하나만 둔다(subsurfaceProfiles가 0일 때 — 두 번째 float4 성분 0이
    // 기본 표지의 행/255, instance override만 쓰는 머티리얼).
    bool subsurfaceDefaultOnly = false;
    // toon profile 칸 수다. 같은 배치로 벡터 1에 칸마다의 행과 기본 표지를 담는다(subsurface
    // profile 옵션과 함께 쓰지 않는다).
    uint32 toonProfiles = 0;
    // specular profile 칸 수다(배치와 제한은 toonProfiles와 같다).
    uint32 specularProfiles = 0;
    // 상수 첫 벡터가 텍스처 0의 크기(xyz)다(usesTexture와 함께 쓴다).
    bool textureSizeConstant = false;
    // 런타임 가상 텍스처에 내는 출력의 bit(VirtualTextureOutputBit)다.
    uint8 virtualTextureOutputs = 0;
    // 엔진 기본 머티리얼로 쿠킹한 것이다.
    bool engineDefaultMaterial = false;
};

// 쿠킹 머티리얼 하나(Material의 parameters·artifacts·formatArtifacts)다.
struct TestMaterial {
    TestMaterial(Allocator& allocator, const TestMaterialOptions& options) noexcept
        : parameters(allocator), artifacts(allocator), formatArtifacts(allocator),
          textures(allocator), textureExtents(allocator) {
        material::MaterialShaderTraits traits(allocator);
        traits.domain = options.domain;
        traits.decalWrites = options.decalWrites;
        traits.isSky = options.isSky;
        traits.engineDefaultMaterial = options.engineDefaultMaterial;
        traits.virtualTextureOutputs = options.virtualTextureOutputs;
        traits.blendMode = options.blendMode;
        traits.translucencyPass = options.translucencyPass;
        traits.twoSided = options.twoSided;
        traits.shadingModels = options.shadingModels;
        traits.usesOpacityMask = options.usesOpacityMask;
        traits.castsShadow = options.castsShadow;
        traits.castsRayTracedShadow = options.castsRayTracedShadow;
        traits.usesWpo = options.usesWpo;
        traits.usesPdo = options.usesPdo;
        traits.animatesPixelShape = options.animatesPixelShape;
        traits.usesDisplacement = options.usesDisplacement;
        displacement = options.displacement;
        traits.usesDistortion = options.usesDistortion;
        traits.alwaysEvaluatesWpo = options.alwaysEvaluatesWpo;
        traits.responsiveAntialiasing = options.responsiveAntialiasing;
        traits.hasPixelAnimation = options.hasPixelAnimation;
        traits.writesVelocity = options.writesVelocity;
        traits.velocityFromDepth = options.velocityFromDepth;
        traits.usesTemporalResponsiveness = options.usesTemporalResponsiveness;
        traits.usesMotionVectorOffset = options.usesMotionVectorOffset;
        traits.frontLayerTranslucency = options.frontLayerTranslucency;
        maxWorldPositionOffset = options.maxWorldPositionOffset;
        traits.translucentCustomDepthWrites = options.translucentCustomDepthWrites;
        ready = artifacts.TryEmplaceBack(allocator).IsOk();
        material::MaterialArtifact& artifact = artifacts[0];
        ready = ready && material::WriteMaterialShaderTraits(traits, artifact.traits).IsOk();
        artifact.shaderSetId.bytes[0] = options.shaderSet;
        material::MaterialConstantInstruction constant;
        constant.op = material::MaterialConstantOp::Constant;
        constant.components = 4;
        for (usize index = 0; index < 4; ++index) {
            uint32 bits = 0;
            platform::MemoryCopy(&bits, &options.constant[index], sizeof(bits));
            constant.immediates[index] = bits;
        }

        if (options.usesParameter) {
            constant = material::MaterialConstantInstruction{};
            constant.op = material::MaterialConstantOp::Parameter;
            constant.components = 4;
            ready = ready && artifact.parameters.TryPushBack(0u).IsOk() &&
                    parameters.TryEmplaceBack(allocator).IsOk();
            if (ready) {
                parameters[0].type = material::MaterialParameterType::Vector;
                for (usize index = 0; index < 4; ++index) {
                    parameters[0].defaults[index] = options.constant[index];
                }
            }
        }

        material::MaterialConstantSlot slot;
        slot.vector = 0;
        slot.components = 4;
        slot.instruction = 0;
        if (options.textureSizeConstant) {
            // 텍스처 번호 0을 읽는 명령 뒤에 크기 명령이 온다.
            constant = material::MaterialConstantInstruction{};
            constant.op = material::MaterialConstantOp::Texture;
            constant.scalar = material::MaterialConstantScalar::Texture;
            constant.components = 0;
            ready = ready && artifact.program.TryPushBack(constant).IsOk();
            constant = material::MaterialConstantInstruction{};
            constant.op = material::MaterialConstantOp::TextureSize;
            constant.components = 3;
            constant.operandCount = 1;
            constant.operands[0] = 0;
            slot.components = 3;
            slot.instruction = 1;
        }

        artifact.floatVectors = 1;
        ready = ready && artifact.program.TryPushBack(constant).IsOk() &&
                artifact.constants.TryPushBack(slot).IsOk();
        if (options.subsurfaceProfiles != 0 || options.subsurfaceDefaultOnly ||
            options.toonProfiles != 0 || options.specularProfiles != 0) {
            artifact.floatVectors = 2;
            subsurfaceProfileCount = options.subsurfaceProfiles;
            toonProfileCount = options.toonProfiles;
            specularProfileCount = options.specularProfiles;
            uint32 profileCount = options.subsurfaceProfiles;
            material::MaterialConstantOp op = material::MaterialConstantOp::SubsurfaceProfile;
            uint32 defaultReference = material::DefaultSubsurfaceProfileReference;
            if (options.toonProfiles != 0) {
                profileCount = options.toonProfiles;
                op = material::MaterialConstantOp::ToonProfile;
                defaultReference = material::DefaultToonProfileReference;
            } else if (options.specularProfiles != 0) {
                profileCount = options.specularProfiles;
                op = material::MaterialConstantOp::SpecularProfile;
                defaultReference = material::DefaultSpecularProfileReference;
            }

            for (uint32 index = 0; index <= profileCount; ++index) {
                material::MaterialConstantInstruction profile;
                profile.op = op;
                profile.components = 1;
                profile.immediates[material::MaterialConstantTableImmediate] =
                    index < profileCount ? index : defaultReference;
                material::MaterialConstantSlot profileSlot;
                profileSlot.vector = 1;
                profileSlot.firstComponent = static_cast<uint8>(index);
                profileSlot.components = 1;
                profileSlot.instruction = static_cast<uint32>(artifact.program.Size());
                ready = ready && artifact.program.TryPushBack(profile).IsOk() &&
                        artifact.constants.TryPushBack(profileSlot).IsOk();
            }
        }

        if (options.usesCollection) {
            ready = ready && artifact.collections.TryPushBack(0).IsOk() &&
                    artifact.collectionLayouts.TryPushBack(options.collectionLayout).IsOk();
            collectionCount = 1;
        }

        if (options.usesTexture) {
            material::MaterialTextureSlot texture;
            texture.texture = 0;
            ready = ready && artifact.textures.TryPushBack(texture).IsOk() &&
                    artifact.textureSamples.TryPushBack(material::MaterialTextureSample{}).IsOk();
            referencedTextureCount = 1;
            ready = ready &&
                    textures.TryPushBack(render::RenderTextureRef{SlotHandle{7, 1}}).IsOk() &&
                    textureExtents.TryPushBack(render::RenderTextureExtent{256, 128, 1}).IsOk();
        }

        ready = ready && formatArtifacts.TryEmplaceBack(allocator).IsOk() &&
                formatArtifacts[0].formatId.TryAppend(options.formatId).IsOk();
        if (ready) {
            formatArtifacts[0].artifact = options.corrupt ? 5u : 0u;
        }
    }

    render::RenderMaterialDesc Desc() const noexcept {
        render::RenderMaterialDesc desc;
        desc.parameters = parameters.View();
        desc.artifacts = artifacts.View();
        desc.formatArtifacts = formatArtifacts.View();
        desc.referencedTextureCount = referencedTextureCount;
        desc.parameterCollectionCount = collectionCount;
        desc.textures = textures.View();
        desc.textureExtents = textureExtents.View();
        desc.subsurfaceProfileCount = subsurfaceProfileCount;
        desc.toonProfileCount = toonProfileCount;
        desc.specularProfileCount = specularProfileCount;
        desc.maxWorldPositionOffset = maxWorldPositionOffset;
        desc.displacement = displacement;
        return desc;
    }

    Array<material::MaterialParameterInfo> parameters;
    Array<material::MaterialArtifact> artifacts;
    Array<material::MaterialFormatArtifact> formatArtifacts;
    Array<render::RenderTextureRef> textures;
    Array<render::RenderTextureExtent> textureExtents;
    uint32 referencedTextureCount = 0;
    uint32 collectionCount = 0;
    uint32 subsurfaceProfileCount = 0;
    uint32 toonProfileCount = 0;
    uint32 specularProfileCount = 0;
    float maxWorldPositionOffset = 0.0f;
    render::RenderMaterialDisplacement displacement;
    bool ready = false;
};

// 판정 문맥이다(묶음 판정·텍스처 상태를 시험이 정한다).
struct TestMaterialContext {
    TestMaterialContext() noexcept {
        (void)shader::SetShaderFormatFactsId(context.format, TestFormatId);
        context.user = this;
        context.bundleState = [](void* user, uint64 bundleId, shader::VertexInputTypeId vertexInput,
                                 const material::MaterialShaderTraitsFixed&) noexcept {
            const TestMaterialContext& self = *static_cast<TestMaterialContext*>(user);
            if (vertexInput == render::TerrainVertexInputName.hash && bundleId != 0 &&
                bundleId == self.noTerrainBundle) {
                return render::MaterialBundleState::Incomplete;
            }

            if (vertexInput != render::TerrainVertexInputName.hash && bundleId != 0 &&
                bundleId == self.terrainOnlyBundle) {
                return render::MaterialBundleState::Incomplete;
            }

            if (bundleId != 0 &&
                (bundleId == self.polyteOnlyBundle || bundleId == self.targetDrawOnlyBundle)) {
                return render::MaterialBundleState::Incomplete;
            }

            return bundleId != 0 && bundleId == self.completeBundle
                       ? render::MaterialBundleState::Complete
                       : self.bundle;
        };
        context.bundleProvision = [](void* user, uint64) noexcept {
            return static_cast<TestMaterialContext*>(user)->provision;
        };
        context.polyteShaders = [](void* user, uint64 bundleId,
                                   const material::MaterialShaderTraitsFixed&) noexcept {
            const TestMaterialContext& self = *static_cast<TestMaterialContext*>(user);
            if (bundleId == 0 || bundleId == self.terrainOnlyBundle ||
                bundleId == self.targetDrawOnlyBundle) {
                return false;
            }

            const bool isComplete = self.bundle == render::MaterialBundleState::Complete ||
                                    bundleId == self.completeBundle ||
                                    bundleId == self.polyteOnlyBundle;
            return self.polyteShaders && isComplete;
        };
        context.targetDrawShaders = [](void* user, uint64 bundleId,
                                       const material::MaterialShaderTraitsFixed&) noexcept {
            const TestMaterialContext& self = *static_cast<TestMaterialContext*>(user);
            return bundleId != 0 && bundleId == self.targetDrawOnlyBundle;
        };
        context.textureState = [](void* user, render::RenderTextureRef) noexcept {
            return static_cast<TestMaterialContext*>(user)->texture;
        };
    }

    TestMaterialContext(const TestMaterialContext&) = delete;
    TestMaterialContext& operator=(const TestMaterialContext&) = delete;

    render::RendererMaterialContext context;
    render::MaterialBundleState bundle = render::MaterialBundleState::Complete;
    // bundle과 상관없이 늘 Complete인 묶음 id다(0이면 없음 — 엔진 기본 머티리얼 시험).
    uint64 completeBundle = 0;
    // Terrain 정점 입력 셰이더만 없는 묶음 id다(0이면 없음).
    uint64 noTerrainBundle = 0;
    // Terrain 정점 입력 셰이더만 있는 묶음 id다(0이면 없음 — 지형 조합 머티리얼).
    uint64 terrainOnlyBundle = 0;
    // Polyte 셰이더만 있는 묶음 id다(0이면 없음 — 지형의 Polyte 조합).
    uint64 polyteOnlyBundle = 0;
    // render target에 그릴 셰이더만 있는 묶음 id다(0이면 없음).
    uint64 targetDrawOnlyBundle = 0;
    // 묶음 불완전일 때 공급자 상태다(MaterialSystem 11.6절 MDS-3 세부 — 기본 Unknown).
    render::MaterialBundleProvision provision = render::MaterialBundleProvision::Unknown;
    render::RenderResourceState texture = render::RenderResourceState::Ready;
    // 묶음에 Polyte 셰이더가 있는가다.
    bool polyteShaders = true;
};

// 시험이 쓰는 Draw 머티리얼 id와 section 한 개짜리 목록이다(ReadyMaterials가 넣는다).
inline constexpr render::RenderMaterialId DrawMaterialId{SlotHandle{0, 1}};
inline constexpr render::RenderMaterialId DrawSectionMaterials[1] = {DrawMaterialId};
// 머티리얼 없는 section 하나다(판정 Skip — 그리기 항목이 없다, 장면 표만 보는 시험).
inline constexpr render::RenderMaterialId NullSectionMaterials[1] = {render::RenderMaterialId{}};

// 볼륨 안개에 더하는 Volume 머티리얼의 옵션이다(53.13d절 FU13d).
inline TestMaterialOptions VolumeMaterialOptions() noexcept {
    TestMaterialOptions options;
    options.domain = MaterialDomain::Volume;
    options.blendMode = BlendMode::Additive;
    return options;
}

// 판정 문맥을 둔 머티리얼 표와 Draw 머티리얼(DrawMaterialId — Unlit·Opaque·단면) 하나다. 장면을
// 직접 적용하는 시험이 쓴다(옮기지 않는다 — 문맥이 이 객체 칸을 가리킨다).
struct ReadyMaterials {
    explicit ReadyMaterials(Allocator& allocator) noexcept
        : material(allocator, TestMaterialOptions{}), table(allocator) {
        table.SetContext(&context.context);
        ready = material.ready && table.Add(DrawMaterialId, material.Desc()).IsOk();
    }

    ReadyMaterials(const ReadyMaterials&) = delete;
    ReadyMaterials& operator=(const ReadyMaterials&) = delete;

    operator render::RenderMaterialTable&() noexcept {
        return table;
    }

    TestMaterial material;
    TestMaterialContext context;
    render::RenderMaterialTable table;
    bool ready = false;
};

} // namespace rocks::renderer_test
