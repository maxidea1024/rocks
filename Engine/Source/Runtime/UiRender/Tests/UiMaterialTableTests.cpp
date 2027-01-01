#include <MaterialRuntime/DynamicMaterialInstance.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <MaterialSchema/MaterialArtifactValidation.h>
#include <MaterialSchema/MaterialConstantProgram.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <MaterialSchema/MaterialCollectionValues.h>
#include <ShaderCore/ShaderFormatFacts.h>
#include <TestSupport/Test.h>
#include <UiRender/UiMaterialTable.h>

// UI 머티리얼 표 판정 시험이다(Docs/Design/UiToolkit 41.11절 b3a — 렌더 lane 없이 표를 직접 쓴다).
// 판정 순서 각 행, 텍스처 칸 셋, 원인별 Warning 한 번, revision, 품질 고르기, 고르기 함수, 텍스처
// 크기 변경 재평가를 단언한다.

namespace rocks::ui::ui_material_table_tests_file {

namespace {

constexpr StringView TestFormatId = "TEST_UI";
constexpr UiMaterialId MaterialA{1, 1};
constexpr UiMaterialId MaterialB{2, 1};

struct TestOptions {
    MaterialDomain domain = MaterialDomain::UserInterface;
    material::MaterialCapabilityTier minimumTier = material::MaterialCapabilityTier::Mobile;
    bool usesCollection = false;
    // (형식, 품질) 표가 범위 밖 artifact를 가리킨다(쿠킹 데이터 손상).
    bool corrupt = false;
    StringView formatId = TestFormatId;
    // 텍스처 slot 하나(referencedTextures 0번)와 그 크기를 읽는 상수(TextureSize)다.
    bool usesTexture = false;
    material::MaterialTextureKind textureKind = material::MaterialTextureKind::Texture2D;
    // 품질 High 전용 artifact를 더한다(상수 첫 값 9).
    bool highQualityArtifact = false;
    // 텍스처 slot이 Texture 파라미터(0번 — 기본 텍스처 0)를 읽는다(동적 인스턴스 런타임 칸).
    bool textureParameter = false;
    // sparse volume texture slot 하나(SVT 0번)다. 상수 프로그램은 읽지 않는다.
    bool usesSparseVolume = false;
};

// 상수 float4 하나를 value로 채우는 artifact다.
bool AddArtifact(Array<material::MaterialArtifact>& artifacts, const TestOptions& options,
                 float value, Allocator& allocator) noexcept {
    material::MaterialShaderTraits traits(allocator);
    traits.domain = options.domain;
    traits.minimumTier = options.minimumTier;
    traits.shadingModels = 1u << static_cast<uint32>(ShadingModel::Unlit);
    if (!artifacts.TryEmplaceBack(allocator)) {
        return false;
    }

    material::MaterialArtifact& artifact = artifacts.Last();
    if (!material::WriteMaterialShaderTraits(traits, artifact.traits)) {
        return false;
    }

    artifact.shaderSetId.bytes[0] = 0x5A;
    artifact.floatVectors = 1;
    material::MaterialConstantInstruction constant;
    constant.op = material::MaterialConstantOp::Constant;
    constant.components = 1;
    uint32 bits = 0;
    platform::MemoryCopy(&bits, &value, sizeof(bits));
    constant.immediates[0] = bits;
    material::MaterialConstantSlot slot;
    slot.vector = 0;
    slot.components = 1;
    slot.instruction = 0;
    if (!artifact.program.TryPushBack(constant) || !artifact.constants.TryPushBack(slot)) {
        return false;
    }

    if (options.usesCollection && (!artifact.collections.TryPushBack(0u) ||
                                   !artifact.collectionLayouts.TryPushBack(ContentHash{}))) {
        return false;
    }

    if (options.usesSparseVolume) {
        material::MaterialTextureSlot volumeSlot;
        volumeSlot.kind = material::MaterialTextureKind::SparseVolumeTexture;
        volumeSlot.sampler = material::MaterialSamplerSource::Own;
        volumeSlot.texture = 0;
        material::MaterialTextureSample volumeSample;
        volumeSample.kind = material::MaterialTextureSampleKind::NotSampled;
        if (!artifact.textures.TryPushBack(volumeSlot) ||
            !artifact.textureSamples.TryPushBack(volumeSample)) {
            return false;
        }
    }

    if (options.usesTexture) {
        // 1: Texture(slot 0 — 성분 0), 2: TextureSize(1) → 1번 벡터 xy.
        material::MaterialConstantInstruction texture;
        texture.op = material::MaterialConstantOp::Texture;
        texture.scalar = material::MaterialConstantScalar::Texture;
        texture.components = 0;
        texture.immediates[material::MaterialConstantTableImmediate] = 0;
        material::MaterialConstantInstruction size;
        size.op = material::MaterialConstantOp::TextureSize;
        size.components = 2;
        size.operandCount = 1;
        size.operands[0] = 1;
        material::MaterialConstantSlot sizeSlot;
        sizeSlot.vector = 1;
        sizeSlot.components = 2;
        sizeSlot.instruction = 2;
        material::MaterialTextureSlot textureSlot;
        textureSlot.kind = options.textureKind;
        textureSlot.texture = 0;
        if (options.textureParameter) {
            textureSlot.source = material::MaterialTextureSource::Parameter;
            textureSlot.parameter = 0;
        }
        material::MaterialTextureSample textureSample;
        textureSample.texture = static_cast<uint32>(artifact.textures.Size());
        artifact.floatVectors = 2;
        if (!artifact.program.TryPushBack(texture) || !artifact.program.TryPushBack(size) ||
            !artifact.constants.TryPushBack(sizeSlot) ||
            !artifact.textures.TryPushBack(textureSlot) ||
            !artifact.textureSamples.TryPushBack(textureSample)) {
            return false;
        }
    }

    return true;
}

// 쿠킹 머티리얼 하나(UiMaterialDesc 원본)다.
struct TestMaterial {
    TestMaterial(Allocator& allocator, const TestOptions& options) noexcept
        : parameters(allocator), artifacts(allocator), formatArtifacts(allocator) {
        ready = AddArtifact(artifacts, options, 0.5f, allocator);
        ready = ready && formatArtifacts.TryEmplaceBack(allocator).IsOk() &&
                formatArtifacts.Last().formatId.TryAppend(options.formatId).IsOk();
        if (ready) {
            formatArtifacts.Last().artifact = options.corrupt ? 5u : 0u;
        }

        if (options.highQualityArtifact) {
            ready = ready && AddArtifact(artifacts, options, 9.0f, allocator) &&
                    formatArtifacts.TryEmplaceBack(allocator).IsOk() &&
                    formatArtifacts.Last().formatId.TryAppend(options.formatId).IsOk();
            if (ready) {
                formatArtifacts.Last().quality = material::MaterialQualityLevel::High;
                formatArtifacts.Last().artifact = 1;
            }
        }

        referencedTextureCount = options.usesTexture ? 1u : 0u;
        collectionCount = options.usesCollection ? 1u : 0u;
        sparseVolumeCount = options.usesSparseVolume ? 1u : 0u;
        if (options.textureParameter) {
            ready = ready && parameters.TryEmplaceBack(allocator).IsOk();
            if (ready) {
                parameters.Last().key.parameterId = Guid{1, 1};
                parameters.Last().type = material::MaterialParameterType::Texture;
                parameters.Last().texture = 0;
            }
        }
    }

    // collections를 주지 않으면 컬렉션의 값이 없다.
    UiMaterialSource
    Source(Allocator& allocator,
           Span<const material::MaterialCollectionValues> collections = {}) const noexcept {
        UiMaterialDesc desc;
        desc.parameters = parameters.View();
        desc.artifacts = artifacts.View();
        desc.formatArtifacts = formatArtifacts.View();
        desc.referencedTextureCount = referencedTextureCount;
        desc.parameterCollectionCount = collectionCount;
        desc.parameterCollections = collections;
        desc.referencedSparseVolumeTextureCount = sparseVolumeCount;
        auto copied = UiMaterialSource::TryCopy(desc, allocator);
        if (!copied) {
            platform::Fatal("UiMaterialSource::TryCopy failed in a test");
        }

        return Move(copied.Value());
    }

    Array<material::MaterialParameterInfo> parameters;
    Array<material::MaterialArtifact> artifacts;
    Array<material::MaterialFormatArtifact> formatArtifacts;
    uint32 referencedTextureCount = 0;
    uint32 collectionCount = 0;
    uint32 sparseVolumeCount = 0;
    bool ready = false;
};

// 판정 문맥이다(묶음 완결·텍스처 상태를 시험이 정한다).
struct TestContext {
    TestContext() noexcept {
        (void)shader::SetShaderFormatFactsId(context.format, TestFormatId);
        context.format.capabilityTier = shader::ShaderCapabilityTier::Sm6;
        context.hasProjectSet = true;
        context.user = this;
        context.bundleComplete = [](void* user, uint64) noexcept {
            return static_cast<TestContext*>(user)->complete;
        };
        context.textureState = [](void* user, render::RenderHandle) noexcept {
            return static_cast<TestContext*>(user)->texture;
        };
    }

    TestContext(const TestContext&) = delete;
    TestContext& operator=(const TestContext&) = delete;

    UiMaterialContext context;
    bool complete = true;
    render::RenderResourceState texture = render::RenderResourceState::Ready;
};

UiMaterialTextureInput LiveTexture(uint32 width, uint32 height) noexcept {
    UiMaterialTextureInput input;
    input.kind = UiMaterialTextureKind::Live;
    input.handle = render::RenderHandle{SlotHandle{3, 1}};
    input.extent = {width, height, 1};
    return input;
}

// 표에 머티리얼 하나를 넣고 그 판정을 돌려준다.
const UiMaterialRow* CreateOne(UiMaterialTable& table, Allocator& allocator,
                               const TestOptions& options,
                               Span<const UiMaterialTextureInput> textures = {}) noexcept {
    const TestMaterial material(allocator, options);
    if (!material.ready || !table.Create(MaterialA, material.Source(allocator), textures)) {
        return nullptr;
    }

    return table.Find(MaterialA);
}

bool Is(const UiMaterialRow* row, UiMaterialVerdict verdict, UiMaterialReason reason) noexcept {
    return row != nullptr && row->verdict == verdict && row->reason == reason;
}

// Warning 수를 세는 sink다(Manual 모드에서 Pump로 받는다).
class WarningCount final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        warnings += event.level == LogLevel::Warning ? 1u : 0u;
        sparseVolumes +=
            event.message.Contains("a UI material cannot sample a sparse volume texture",
                                   StringComparison::CaseSensitive)
                ? 1u
                : 0u;
        return Result<void>::Success();
    }

    uint32 warnings = 0;
    // sparse volume texture 거부 문구인 기록 수다(다른 Failed 원인과 가른다).
    uint32 sparseVolumes = 0;
};

struct CapturedLogs {
    CapturedLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(sink)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Warnings() noexcept {
        (void)logs.Pump();
        return sink.warnings;
    }

    SystemAllocator allocator;
    WarningCount sink;
    LogSystem logs;
};

} // namespace

// 컬렉션을 읽는 머티리얼은 쿠킹 때와 배치가 같은 값이 있을 때만 그린다. 값은 표의 사본이다.
TEST(UiRender_MaterialTableCollections) {
    SystemAllocator allocator;
    TestContext context;
    // AddArtifact가 적는 배치다.
    constexpr ContentHash CookedLayout{};
    ContentHash otherLayout;
    otherLayout.bytes[0] = 1;
    const AssetId weather{Guid{0x91, 1}};
    const TestMaterial material(allocator, {.usesCollection = true});
    REQUIRE(material.ready);

    struct Case {
        AssetId collection;
        ContentHash layout;
        UiMaterialVerdict verdict;
        UiMaterialReason reason;
    };

    const Case cases[] = {
        {weather, CookedLayout, UiMaterialVerdict::Draw, UiMaterialReason::None},
        {weather, otherLayout, UiMaterialVerdict::Skip, UiMaterialReason::Collections},
        {AssetId{}, CookedLayout, UiMaterialVerdict::Skip, UiMaterialReason::Collections},
    };
    for (const Case& entry : cases) {
        Vec4 values[] = {Vec4(1.0f, 2.0f, 3.0f, 4.0f), Vec4(5.0f, 6.0f, 7.0f, 8.0f)};
        const material::MaterialCollectionValues collection{entry.collection, entry.layout, values};
        UiMaterialTable table(allocator);
        table.SetContext(&context.context);
        REQUIRE(table.Create(
            MaterialA,
            material.Source(allocator,
                            Span<const material::MaterialCollectionValues>(&collection, 1)),
            {}));
        values[1] = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
        const UiMaterialRow* const row = table.Find(MaterialA);
        CHECK(Is(row, entry.verdict, entry.reason));
        REQUIRE(row != nullptr);
        const UiMaterialCollectionValues* const held = UiMaterialCollectionAt(*row, 0);
        CHECK((held != nullptr) == (entry.verdict == UiMaterialVerdict::Draw));
        CHECK(UiMaterialCollectionAt(*row, 1) == nullptr);
        if (held != nullptr) {
            REQUIRE(held->values.Size() == 2);
            CHECK(held->values[1] == Vec4(5.0f, 6.0f, 7.0f, 8.0f));
        }
    }

    // 값의 수가 표의 크기와 다르면 받지 않는다.
    const material::MaterialCollectionValues two[2] = {};
    UiMaterialDesc desc;
    desc.parameterCollectionCount = 1;
    desc.parameterCollections = two;
    auto copied = UiMaterialSource::TryCopy(desc, allocator);
    REQUIRE(!copied);
    CHECK(copied.Error() == ErrorCode::InvalidArgument);
}

TEST(UiRender_MaterialTableVerdictOrder) {
    SystemAllocator allocator;
    TestContext context;
    // 문맥이 없으면 Wait(NoContext), 문맥을 주면 다시 판정해 Draw다.
    {
        UiMaterialTable table(allocator);
        REQUIRE(Is(CreateOne(table, allocator, {}), UiMaterialVerdict::Wait,
                   UiMaterialReason::NoContext));
        CHECK(table.Format().FormatId().IsEmpty());
        table.SetContext(&context.context);
        // 판정 형식은 문맥 형식이다(코드로 만든 desc가 장치 형식 artifact를 고른다 — 41.15절 b7b2).
        CHECK(table.Format().FormatId() == TestFormatId);
        CHECK(Is(table.Find(MaterialA), UiMaterialVerdict::Draw, UiMaterialReason::None));
        const UiMaterialRow* row = table.Find(MaterialA);
        CHECK(!row->source.freezeTime);
        REQUIRE(row->artifact != nullptr && row->constants.Size() == 4);
        CHECK(row->constants[0] == 0.5f && row->bundleId != 0);
    }

    struct Case {
        TestOptions options;
        UiMaterialVerdict verdict;
        UiMaterialReason reason;
    };

    const Case cases[] = {
        // 쿠킹 데이터 손상·형식 artifact 없음은 Failed다.
        {{.corrupt = true}, UiMaterialVerdict::Skip, UiMaterialReason::Failed},
        {{.formatId = "OTHER_FORMAT"}, UiMaterialVerdict::Skip, UiMaterialReason::Failed},
        {{.usesCollection = true}, UiMaterialVerdict::Skip, UiMaterialReason::Collections},
        // UI 영역이 아니거나 형식 등급이 모자라면 Unsupported다(쿠커 거르기와 같은 술어).
        {{.domain = MaterialDomain::Surface},
         UiMaterialVerdict::Skip,
         UiMaterialReason::Unsupported},
        {{.minimumTier = material::MaterialCapabilityTier::Sm6},
         UiMaterialVerdict::Draw,
         UiMaterialReason::None},
    };
    for (const Case& entry : cases) {
        UiMaterialTable table(allocator);
        table.SetContext(&context.context);
        CHECK(Is(CreateOne(table, allocator, entry.options), entry.verdict, entry.reason));
    }

    // 등급 미달: 문맥 형식을 Sm5로 낮춘다.
    {
        TestContext low;
        low.context.format.capabilityTier = shader::ShaderCapabilityTier::Sm5;
        UiMaterialTable table(allocator);
        table.SetContext(&low.context);
        CHECK(
            Is(CreateOne(table, allocator, {.minimumTier = material::MaterialCapabilityTier::Sm6}),
               UiMaterialVerdict::Skip, UiMaterialReason::Unsupported));
    }

    // Project 집합이 없으면 NoProjectSet, 있는데 UI 묶음이 없으면 Incomplete다.
    {
        TestContext none;
        none.context.hasProjectSet = false;
        UiMaterialTable table(allocator);
        table.SetContext(&none.context);
        CHECK(Is(CreateOne(table, allocator, {}), UiMaterialVerdict::Skip,
                 UiMaterialReason::NoProjectSet));
    }

    {
        TestContext incomplete;
        incomplete.complete = false;
        UiMaterialTable table(allocator);
        table.SetContext(&incomplete.context);
        CHECK(Is(CreateOne(table, allocator, {}), UiMaterialVerdict::Skip,
                 UiMaterialReason::Incomplete));
    }
}

// 시간 멈춤은 사본에도 있다(에디터의 노드 미리보기).
TEST(UiRender_MaterialSourceKeepsFrozenTime) {
    SystemAllocator allocator;
    const TestMaterial material(allocator, {});
    REQUIRE(material.ready);
    UiMaterialDesc desc;
    desc.artifacts = material.artifacts.View();
    desc.formatArtifacts = material.formatArtifacts.View();
    desc.freezeTime = true;
    auto copied = UiMaterialSource::TryCopy(desc, allocator);
    REQUIRE(copied);
    CHECK(copied.Value().freezeTime);
}

TEST(UiRender_MaterialTableTextureInputs) {
    SystemAllocator allocator;
    TestContext context;
    const TestOptions textured{.usesTexture = true};
    // 칸 없음(None)은 기본 흰 텍스처 — Draw이고 크기 상수는 0이다.
    {
        UiMaterialTable table(allocator);
        table.SetContext(&context.context);
        const UiMaterialTextureInput none[] = {UiMaterialTextureInput{}};
        const UiMaterialRow* row = CreateOne(table, allocator, textured, none);
        REQUIRE(Is(row, UiMaterialVerdict::Draw, UiMaterialReason::None));
        CHECK(row->constants[4] == 0.0f && row->constants[5] == 0.0f);
    }

    // 해제·모르는 id(Missing)는 Failed다.
    {
        UiMaterialTable table(allocator);
        table.SetContext(&context.context);
        UiMaterialTextureInput missing;
        missing.kind = UiMaterialTextureKind::Missing;
        CHECK(Is(
            CreateOne(table, allocator, textured, Span<const UiMaterialTextureInput>(&missing, 1)),
            UiMaterialVerdict::Skip, UiMaterialReason::Failed));
    }

    // 살아 있는 텍스처: 크기가 상수 입력이다. 첫 업로드 중이면 Wait이고 RefreshWaiting이 Draw로
    // 바꾼다.
    {
        UiMaterialTable table(allocator);
        table.SetContext(&context.context);
        context.texture = render::RenderResourceState::Pending;
        const UiMaterialTextureInput live[] = {LiveTexture(64, 32)};
        const UiMaterialRow* row = CreateOne(table, allocator, textured, live);
        REQUIRE(Is(row, UiMaterialVerdict::Wait, UiMaterialReason::PendingTexture));
        context.texture = render::RenderResourceState::Ready;
        table.RefreshWaiting();
        REQUIRE(Is(row, UiMaterialVerdict::Draw, UiMaterialReason::None));
        CHECK(row->constants[4] == 64.0f && row->constants[5] == 32.0f);

        // 크기 변경(ResizeRenderTarget): 텍스처 칸만 바꾸면 상수를 다시 평가하고 revision이 오른다.
        const uint64 revision = row->revision;
        const UiMaterialTextureInput resized[] = {LiveTexture(128, 16)};
        REQUIRE(table.UpdateTextures(MaterialA, resized));
        CHECK(row->constants[4] == 128.0f && row->constants[5] == 16.0f);
        CHECK(row->revision > revision);

        // 생성 실패·Retire된 handle은 Failed다.
        context.texture = render::RenderResourceState::Retired;
        REQUIRE(table.UpdateTextures(MaterialA, resized));
        CHECK(Is(row, UiMaterialVerdict::Skip, UiMaterialReason::Failed));
        context.texture = render::RenderResourceState::Ready;
    }

    // UI 텍스처는 2D뿐이다 — Cube slot에 넣으면 Failed다.
    {
        UiMaterialTable table(allocator);
        table.SetContext(&context.context);
        const UiMaterialTextureInput live[] = {LiveTexture(8, 8)};
        CHECK(Is(CreateOne(table, allocator,
                           {.usesTexture = true,
                            .textureKind = material::MaterialTextureKind::TextureCube},
                           live),
                 UiMaterialVerdict::Skip, UiMaterialReason::Failed));
    }

    // 텍스처 칸이 참조 수보다 적으면 InvalidArgument다.
    {
        UiMaterialTable table(allocator);
        const TestMaterial material(allocator, textured);
        REQUIRE(material.ready);
        auto rejected = table.Create(MaterialA, material.Source(allocator), {});
        REQUIRE(!rejected);
        CHECK(rejected.Error() == ErrorCode::InvalidArgument);
    }
}

// UI 머티리얼은 sparse volume texture를 표본하지 않는다(MaterialSystem 6.14절 8항): 쿠킹 데이터는
// 유효하지만 그 slot이 있으면 Failed다.
TEST(UiRender_MaterialTableRejectsSparseVolume) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    TestContext context;
    const TestOptions options{.usesSparseVolume = true};
    const TestMaterial material(allocator, options);
    REQUIRE(material.ready);
    // SVT 수를 알리지 않으면 slot 번호가 표 밖이라 손상이다.
    REQUIRE(material::ValidateCookedMaterial(material.parameters.View(), material.artifacts.View(),
                                             material.formatArtifacts.View(), 0, 0, 0, 1));
    CHECK(!material::ValidateCookedMaterial(material.parameters.View(), material.artifacts.View(),
                                            material.formatArtifacts.View(), 0, 0, 0, 0));
    const UiMaterialSource source = material.Source(allocator);
    CHECK(source.referencedSparseVolumeTextureCount == 1);
    UiMaterialTable table(allocator);
    table.SetContext(&context.context);
    CHECK(Is(CreateOne(table, allocator, options), UiMaterialVerdict::Skip,
             UiMaterialReason::Failed));
    CHECK(logs.Warnings() == 1);
    CHECK(logs.sink.sparseVolumes == 1);
}

// 동적 인스턴스 런타임 칸(41.12절 9항, 41.11절 b3a 리뷰 4항): 인스턴스가 붙인 칸 번호를 텍스처
// 칸이 덮지 않으면 Failed("a runtime texture slot is missing")이고, 칸을 넘기면 그 텍스처로
// 그린다.
TEST(UiRender_MaterialTableRuntimeTextureSlot) {
    SystemAllocator allocator;
    TestContext context;
    const TestMaterial base(allocator, {.usesTexture = true, .textureParameter = true});
    REQUIRE(base.ready);
    material::DynamicMaterialReferenceCounts counts;
    counts.textures = 1;
    auto instance =
        material::DynamicMaterialInstance::TryCreate(base.parameters.View(), counts, allocator);
    REQUIRE(instance);
    REQUIRE(instance.Value().SetTextureCount(2));
    REQUIRE(instance.Value().SetTexture(0, 1));
    UiMaterialDesc desc;
    desc.parameters = instance.Value().Parameters();
    desc.artifacts = base.artifacts.View();
    desc.formatArtifacts = base.formatArtifacts.View();
    desc.referencedTextureCount = 1;

    {
        UiMaterialTable table(allocator);
        table.SetContext(&context.context);
        auto source = UiMaterialSource::TryCopy(desc, allocator);
        REQUIRE(source);
        const UiMaterialTextureInput referencedOnly[] = {LiveTexture(4, 4)};
        REQUIRE(table.Create(MaterialA, Move(source.Value()), referencedOnly));
        CHECK(Is(table.Find(MaterialA), UiMaterialVerdict::Skip, UiMaterialReason::Failed));
    }

    {
        UiMaterialTable table(allocator);
        table.SetContext(&context.context);
        auto source = UiMaterialSource::TryCopy(desc, allocator);
        REQUIRE(source);
        const UiMaterialTextureInput withRuntime[] = {LiveTexture(4, 4), LiveTexture(32, 8)};
        REQUIRE(table.Create(MaterialA, Move(source.Value()), withRuntime));
        const UiMaterialRow* row = table.Find(MaterialA);
        REQUIRE(Is(row, UiMaterialVerdict::Draw, UiMaterialReason::None));
        CHECK(row->constants[4] == 32.0f && row->constants[5] == 8.0f);
    }
}

TEST(UiRender_MaterialTableWarnsOncePerReason) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    TestContext context;
    UiMaterialTable table(allocator);
    table.SetContext(&context.context);
    const TestOptions textured{.usesTexture = true};
    UiMaterialTextureInput missing;
    missing.kind = UiMaterialTextureKind::Missing;
    REQUIRE(
        Is(CreateOne(table, allocator, textured, Span<const UiMaterialTextureInput>(&missing, 1)),
           UiMaterialVerdict::Skip, UiMaterialReason::Failed));
    CHECK(logs.Warnings() == 1);
    // 같은 원인으로 다시 판정해도 더 남기지 않는다.
    REQUIRE(table.UpdateTextures(MaterialA, Span<const UiMaterialTextureInput>(&missing, 1)));
    table.SetContext(&context.context);
    CHECK(logs.Warnings() == 1);
    // 다른 원인(Incomplete)은 한 번 더 남긴다.
    context.complete = false;
    const UiMaterialTextureInput live[] = {LiveTexture(4, 4)};
    REQUIRE(table.UpdateTextures(MaterialA, live));
    CHECK(Is(table.Find(MaterialA), UiMaterialVerdict::Skip, UiMaterialReason::Incomplete));
    CHECK(logs.Warnings() == 2);

    // Project 집합이 없으면 머티리얼 N개여도 표는 Warning을 남기지 않는다(고르는 쪽이 한 줄).
    TestContext none;
    none.context.hasProjectSet = false;
    UiMaterialTable bare(allocator);
    bare.SetContext(&none.context);
    for (uint32 index = 1; index <= 3; ++index) {
        const TestMaterial material(allocator, {});
        REQUIRE(material.ready);
        REQUIRE(bare.Create(UiMaterialId{index, 1}, material.Source(allocator), {}));
        CHECK(bare.Find(UiMaterialId{index, 1})->reason == UiMaterialReason::NoProjectSet);
    }

    CHECK(logs.Warnings() == 2);
}

TEST(UiRender_MaterialTableQualityAndRevision) {
    SystemAllocator allocator;
    TestContext context;
    UiMaterialTable table(allocator);
    table.SetContext(&context.context);
    // 품질 None이면 None artifact(0.5), High면 High artifact(9)다.
    const UiMaterialRow* row = CreateOne(table, allocator, {.highQualityArtifact = true});
    REQUIRE(Is(row, UiMaterialVerdict::Draw, UiMaterialReason::None));
    CHECK(row->constants[0] == 0.5f);
    const uint64 revision = row->revision;
    context.context.quality = material::MaterialQualityLevel::High;
    table.SetContext(&context.context);
    CHECK(row->constants[0] == 9.0f && row->revision > revision);
    // 같은 문맥으로 다시 판정하면 revision은 그대로다.
    const uint64 same = row->revision;
    table.SetContext(&context.context);
    CHECK(row->revision == same);
    // 품질 Low는 Low artifact가 없어 None으로 돌아간다.
    context.context.quality = material::MaterialQualityLevel::Low;
    table.SetContext(&context.context);
    CHECK(row->constants[0] == 0.5f);

    // 파라미터 갱신: 수가 다르면 InvalidArgument, 모르는 id는 StaleHandle이다.
    const material::MaterialParameterValue extra[3]{};
    auto wrong = table.Update(MaterialA, Span<const material::MaterialParameterValue>(extra), {});
    REQUIRE(!wrong);
    CHECK(wrong.Error() == ErrorCode::InvalidArgument);
    auto stale = table.Update(MaterialB, {}, {});
    REQUIRE(!stale);
    CHECK(stale.Error() == ErrorCode::StaleHandle);
}

TEST(UiRender_MaterialChoiceTable) {
    SystemAllocator allocator;
    TestContext context;
    UiMaterialTable table(allocator);
    table.SetContext(&context.context);
    const TestMaterial good(allocator, {});
    const TestMaterial bad(allocator, {.corrupt = true});
    REQUIRE(good.ready && bad.ready);
    REQUIRE(table.Create(MaterialA, bad.Source(allocator), {}));
    REQUIRE(table.Create(MaterialB, good.Source(allocator), {}));
    const UiMaterialRow* own = table.Find(MaterialA);
    const UiMaterialRow* fallback = table.Find(MaterialB);
    // 자기 Draw → Own, 자기 Skip + 대체 Draw → Default, 둘 다 없음 → Tint(문맥 있음)·Wait(없음).
    CHECK(ChooseUiMaterial(fallback, nullptr, true) == UiMaterialChoice::Own);
    CHECK(ChooseUiMaterial(own, fallback, true) == UiMaterialChoice::Default);
    CHECK(ChooseUiMaterial(own, nullptr, true) == UiMaterialChoice::Tint);
    CHECK(ChooseUiMaterial(nullptr, own, true) == UiMaterialChoice::Tint);
    CHECK(ChooseUiMaterial(nullptr, nullptr, false) == UiMaterialChoice::Wait);

    // 대체 머티리얼: 정하고, 해제하면 대체도 지워진다. 살아 있지 않은 id는 StaleHandle이다.
    REQUIRE(table.SetDefault(MaterialB));
    CHECK(table.FindDefault() == fallback);
    table.Release(MaterialB);
    CHECK(table.Default() == NoUiMaterial && table.LiveCount() == 1);
    auto stale = table.SetDefault(MaterialB);
    REQUIRE(!stale);
    CHECK(stale.Error() == ErrorCode::StaleHandle);
    REQUIRE(table.SetDefault(NoUiMaterial));

    // Wait 행: 자기 Wait → Wait, 자기 Skip + 대체 Wait → Wait(문맥 없는 표의 행은 Wait다).
    UiMaterialTable waiting(allocator);
    REQUIRE(waiting.Create(MaterialA, good.Source(allocator), {}));
    const UiMaterialRow* wait = waiting.Find(MaterialA);
    REQUIRE(wait != nullptr && wait->verdict == UiMaterialVerdict::Wait);
    CHECK(ChooseUiMaterial(wait, fallback, true) == UiMaterialChoice::Wait);
    CHECK(ChooseUiMaterial(own, wait, true) == UiMaterialChoice::Wait);

    // 같은 index를 새 generation으로 다시 넣을 수 있다.
    REQUIRE(table.Create(UiMaterialId{2, 2}, good.Source(allocator), {}));
    CHECK(table.Find(UiMaterialId{2, 2}) != nullptr && table.Find(MaterialB) == nullptr);
}

TEST(UiRender_MaterialTableCreateIdentity) {
    SystemAllocator allocator;
    TestContext context;
    UiMaterialTable table(allocator);
    table.SetContext(&context.context);
    const TestMaterial good(allocator, {});
    REQUIRE(good.ready);
    REQUIRE(table.Create(UiMaterialId{1, 3}, good.Source(allocator), {}));
    // 같은 id는 AlreadyExists, 낮은 generation은 StaleHandle이다.
    auto same = table.Create(UiMaterialId{1, 3}, good.Source(allocator), {});
    REQUIRE(!same);
    CHECK(same.Error() == ErrorCode::AlreadyExists);
    auto older = table.Create(UiMaterialId{1, 2}, good.Source(allocator), {});
    REQUIRE(!older);
    CHECK(older.Error() == ErrorCode::StaleHandle);
    // 살아 있는 행보다 새 generation이면 해제를 놓친 것이라 옛 행을 대체한다.
    REQUIRE(table.SetDefault(UiMaterialId{1, 3}));
    REQUIRE(table.Create(UiMaterialId{1, 4}, good.Source(allocator), {}));
    CHECK(table.Find(UiMaterialId{1, 3}) == nullptr && table.Find(UiMaterialId{1, 4}) != nullptr);
    CHECK(table.LiveCount() == 1 && table.Default() == NoUiMaterial);
    // Clear는 generation 기록도 비운다(새 발급자가 1부터 쓴다).
    table.Clear();
    CHECK(table.LiveCount() == 0);
    REQUIRE(table.Create(UiMaterialId{1, 1}, good.Source(allocator), {}));
    CHECK(table.Find(UiMaterialId{1, 1}) != nullptr);
}

TEST(UiRender_MaterialTableHandleChangeRaisesRevision) {
    SystemAllocator allocator;
    TestContext context;
    UiMaterialTable table(allocator);
    table.SetContext(&context.context);
    // 판정·상수가 같아도 handle만 바뀌면 revision이 오른다(GPU 상태가 새 텍스처를 묶는다).
    const UiMaterialTextureInput first[] = {LiveTexture(8, 8)};
    const UiMaterialRow* row = CreateOne(table, allocator, {.usesTexture = true}, first);
    REQUIRE(Is(row, UiMaterialVerdict::Draw, UiMaterialReason::None));
    const uint64 revision = row->revision;
    UiMaterialTextureInput second = LiveTexture(8, 8);
    second.handle = render::RenderHandle{SlotHandle{4, 1}};
    REQUIRE(table.UpdateTextures(MaterialA, Span<const UiMaterialTextureInput>(&second, 1)));
    CHECK(row->revision == revision + 1);
    // 같은 칸이면 그대로다.
    REQUIRE(table.UpdateTextures(MaterialA, Span<const UiMaterialTextureInput>(&second, 1)));
    CHECK(row->revision == revision + 1);
}

} // namespace rocks::ui::ui_material_table_tests_file
