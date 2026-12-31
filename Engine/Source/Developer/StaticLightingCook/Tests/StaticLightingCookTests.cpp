#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/PackageReader.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Core/Text/StringBuilder.h>
#include <StaticLighting/LevelLightingData.generated.h>
#include <StaticLighting/LevelLightingData.h>
#include <StaticLighting/StaticLightingModule.h>
#include <StaticLightingCook/LevelLightingDataCook.h>
#include <StaticLightingCook/LightingDataTags.h>
#include <TargetProfiles/TargetProfile.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

// 조명 자료 쿠킹 시험이다(Docs/Design/Ignis 14.6.9절 IG1c2a): 타입 hook의 역할별 텍스처 태그(null·
// 패키지 안 텍스처 없음, 같은 쌍 하나), 처리기의 프로파일별 간선 판정(역할 둘에 걸친 텍스처는
// 하나라도 남기면 Default), 쿠킹이 꺼진 역할의 참조를 빼고 에디터 값을 되돌리는지, 태그가 자료보다
// 적으면 StaleIndexTags 경고·많으면 MissingDependency, Validate 위반·타입 거부, 등록과 정체성을
// 본다.
using namespace rocks;

namespace static_lighting_cook_tests_file {

namespace {

// 시험 패키지 id다(atlas 0의 텍스처 넷, atlas 1의 HQ 텍스처, 조명 자료, 목록에 없는 id).
constexpr uint64 HqPackageId = 0x7400;
constexpr uint64 LqPackageId = 0x7401;
constexpr uint64 SkyPackageId = 0x7402;
constexpr uint64 ShadowPackageId = 0x7403;
constexpr uint64 SecondHqPackageId = 0x7404;
constexpr uint64 LightingPackageId = 0x7410;
constexpr uint64 UnknownPackageId = 0x7499;

// 외부 텍스처 패키지 수다(위 id 다섯).
constexpr usize ExternalTextureCount = 5;
constexpr uint64 ExternalTextureIds[ExternalTextureCount] = {HqPackageId, LqPackageId, SkyPackageId,
                                                             ShadowPackageId, SecondHqPackageId};

// 조명 자료 객체 아래 텍스처의 이름이다(atlas 1의 LQ 칸 — 패키지 바로 아래는 대표 에셋뿐이라 그
// 아래에 둔다).
constexpr StringView EmbeddedTextureName = "Embedded";

// 장면의 atlas 수와 atlas 하나의 텍스처 칸 수(hq·lq·sky·shadow)다.
constexpr usize SceneAtlasCount = 3;
constexpr usize AtlasTextureSlots = 4;

// 쓰기가 늘 실패하는 sink다(쓰기 실패 뒤 되돌림 경로).
class FailingSink final : public PackageSink {
public:
    Result<void> Append(Span<const uint8>) noexcept override {
        return Result<void>::Failure(ErrorCode::IoError);
    }

    Result<void> WriteAt(uint64, Span<const uint8>) noexcept override {
        return Result<void>::Failure(ErrorCode::IoError);
    }
};

struct CookOut {
    explicit CookOut(Allocator& allocator) noexcept : sink(allocator), warnings(allocator) {
    }

    MemoryPackageSink sink;
    AssetDiagnostic failure;
    Array<CookDiagnostic> warnings;
};

// 조명 자료 하나와 그 atlas 셋이다. atlas 0 = {hq, lq, sky, shadow}, atlas 1 = {secondHq, 패키지 안
// 텍스처, null, null}, atlas 2 = {hq, null, null, null}(같은 텍스처를 두 atlas가 참조).
struct LightingCookScene {
    LightingCookScene() noexcept
        : hooks(env.allocator, env.types), tokens(env.allocator), bulk(env.allocator),
          profile(env.allocator), entry(env.allocator) {
        ready = env.Ready() && RegisterStaticLightingTypes(env.modules).IsOk() &&
                RegisterLevelLightingDataTypeHooks(nullptr, hooks, tokens).IsOk() &&
                static_cast<bool>(profile.id.TryAssign("Windows")) && Build();
    }

    bool Build() noexcept {
        ObjectRegistry& registry = *env.source;
        for (usize index = 0; index < ExternalTextureCount; ++index) {
            auto made =
                NewPackage(registry, registry.OwnerAccess(),
                           asset_test::FixedId(ExternalTextureIds[index]), PackageKind::Editor);
            if (!made) {
                return false;
            }

            texturePackages[index] = Move(made.Value());
            textures[index] = asset_test::Make<Texture2D>(registry, GeneratedType<Texture2D>::Id(),
                                                          texturePackages[index].Handle(), "");
            if (textures[index].IsNull()) {
                return false;
            }
        }

        auto made = NewPackage(registry, registry.OwnerAccess(),
                               asset_test::FixedId(LightingPackageId), PackageKind::Editor);
        if (!made) {
            return false;
        }

        lightingPackage = Move(made.Value());
        lighting = asset_test::Make<LevelLightingData>(
            registry, GeneratedType<LevelLightingData>::Id(), lightingPackage.Handle(), "");
        embedded = asset_test::Make<Texture2D>(registry, GeneratedType<Texture2D>::Id(), lighting,
                                               EmbeddedTextureName);
        if (lighting.IsNull() || embedded.IsNull()) {
            return false;
        }

        const ObjectHandle atlases[SceneAtlasCount][AtlasTextureSlots] = {
            {textures[0], textures[1], textures[2], textures[3]},
            {textures[4], embedded, ObjectHandle{}, ObjectHandle{}},
            {textures[0], ObjectHandle{}, ObjectHandle{}, ObjectHandle{}},
        };
        const ObjectAccessContext& access = registry.OwnerAccess();
        return asset_test::WithBorrow<LevelLightingData>(
            registry, lighting, [&](LevelLightingData& value) noexcept {
                for (const auto& slots : atlases) {
                    auto at = registry.AddElement(access, lighting, value.atlases);
                    if (!at) {
                        return false;
                    }

                    const usize index = at.Value();
                    LightmapAtlas& atlas = value.atlases[index];
                    ObjectRef<Texture2D>* fields[AtlasTextureSlots] = {
                        &atlas.hqCoefficients, &atlas.lqCoefficients, &atlas.skyOcclusion,
                        &atlas.staticShadow};
                    for (usize slot = 0; slot < AtlasTextureSlots; ++slot) {
                        if (!slots[slot].IsNull() &&
                            !registry
                                 .SetElementReference(access, lighting, value.atlases, index,
                                                      *fields[slot], slots[slot])
                                 .IsOk()) {
                            return false;
                        }
                    }
                }

                return true;
            });
    }

    // 타입 hook으로 태그를 모은다(실패면 빈 sink 상태 그대로 거짓).
    bool CollectTags(AssetTagSink& sink) noexcept {
        ObjectRegistry& registry = *env.source;
        return hooks
            .CollectTags(registry, registry.OwnerAccess(), lighting,
                         GeneratedType<LevelLightingData>::Id(),
                         asset_test::FixedId(LightingPackageId), sink)
            .IsOk();
    }

    // 색인 항목 태그를 타입 hook이 낸 태그로 바꾼다(저장 때 색인이 받는 값).
    bool IndexTags() noexcept {
        AssetTagSink sink(env.allocator);
        if (!CollectTags(sink)) {
            return false;
        }

        entry.tags.Clear();
        for (const PackageTag& tag : sink.Tags()) {
            if (!AddTag(tag.key.View(), tag.value.View())) {
                return false;
            }
        }

        return true;
    }

    bool AddTag(StringView key, StringView value) noexcept {
        PackageTag tag(env.allocator);
        return tag.key.TryAssign(key).IsOk() && tag.value.TryAssign(value).IsOk() &&
               entry.tags.TryPushBack(Move(tag)).IsOk();
    }

    // id를 값으로 한 key 태그를 더한다.
    bool AddIdTag(StringView key, uint64 id) noexcept {
        auto text = TryFormat(env.allocator, "{}", asset_test::FixedId(id));
        return text && AddTag(key, text.Value().View());
    }

    CookContext Context(ObjectHandle package, uint64 id, CookOut& out) noexcept {
        entry.id = asset_test::FixedId(id);
        CookContext context;
        context.allocator = &env.allocator;
        context.registry = env.source.Get();
        context.access = env.source->OwnerAccess();
        context.package = package;
        context.entry = &entry;
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = &bulk;
        context.sink = &out.sink;
        context.failure = &out.failure;
        context.warnings = &out.warnings;
        return context;
    }

    Result<void> Cook(CookOut& out) noexcept {
        CookContext context = Context(lightingPackage.Handle(), LightingPackageId, out);
        return processor.Cook(context);
    }

    // index번 atlas의 LQ 칸을 texture로 쓴다.
    bool SetLqSlot(usize index, ObjectHandle texture) noexcept {
        ObjectRegistry& registry = *env.source;
        return asset_test::WithBorrow<LevelLightingData>(
            registry, lighting, [&](LevelLightingData& value) noexcept {
                return registry
                    .SetElementReference(registry.OwnerAccess(), lighting, value.atlases, index,
                                         value.atlases[index].lqCoefficients, texture)
                    .IsOk();
            });
    }

    // index번 atlas의 LQ 칸 대상이다.
    ObjectHandle LqSlot(usize index) noexcept {
        const LevelLightingData* data =
            asset_test::Pointer<LevelLightingData>(*env.source, lighting);
        return data != nullptr && index < data->atlases.Size()
                   ? data->atlases[index].lqCoefficients.Handle()
                   : ObjectHandle{};
    }

    // id 패키지로의 Hard 간선 판정이다.
    CookDependencyRule Classify(uint64 id, PackageDependencyKind kind) noexcept {
        return processor.ClassifyCookDependency(
            entry, profile, PackageDependencyEntry{asset_test::FixedId(id), kind});
    }

    // 에디터 atlas 칸이 처음 값 그대로인지다.
    bool EditorSlotsIntact() noexcept {
        const LevelLightingData* data =
            asset_test::Pointer<LevelLightingData>(*env.source, lighting);
        if (data == nullptr || data->atlases.Size() != SceneAtlasCount) {
            return false;
        }

        const LightmapAtlas& first = data->atlases[0];
        const LightmapAtlas& second = data->atlases[1];
        const LightmapAtlas& third = data->atlases[2];
        return first.hqCoefficients.Handle() == textures[0] &&
               first.lqCoefficients.Handle() == textures[1] &&
               first.skyOcclusion.Handle() == textures[2] &&
               first.staticShadow.Handle() == textures[3] &&
               second.hqCoefficients.Handle() == textures[4] &&
               second.lqCoefficients.Handle() == embedded &&
               second.skyOcclusion.Handle().IsNull() && second.staticShadow.Handle().IsNull() &&
               third.hqCoefficients.Handle() == textures[0] &&
               third.lqCoefficients.Handle().IsNull();
    }

    asset_test::AssetEnv env;
    AssetTypeHookTable hooks;
    // 등록 handle은 테이블보다 먼저 소멸한다(선언 순서의 역).
    Array<AssetTypeHookRegistration> tokens;
    MemoryBulkSource bulk;
    TargetProfile profile;
    AssetIndexEntry entry;
    LevelLightingDataCookProcessor processor;
    RootRef<Package> texturePackages[ExternalTextureCount];
    RootRef<Package> lightingPackage;
    ObjectHandle textures[ExternalTextureCount]{};
    ObjectHandle lighting{};
    ObjectHandle embedded{};
    bool ready = false;
};

// tags에서 key 태그의 값 가운데 id인 것의 수다.
usize CountTag(Span<const PackageTag> tags, StringView key, uint64 id) noexcept {
    usize count = 0;
    for (const PackageTag& tag : tags) {
        auto parsed = AssetId::TryParse(tag.value.View());
        count +=
            tag.key.View() == key && parsed && parsed.Value() == asset_test::FixedId(id) ? 1 : 0;
    }

    return count;
}

// 쿠킹 byte의 의존 목록에 id가 있는지다.
bool CookedDependsOn(const PackageContents& contents, uint64 id) noexcept {
    for (const PackageDependencyEntry& dependency : contents.dependencies) {
        if (dependency.asset == asset_test::FixedId(id)) {
            return true;
        }
    }

    return false;
}

bool HasStaleWarning(const CookOut& out, uint64 id) noexcept {
    usize count = 0;
    for (const CookDiagnostic& warning : out.warnings) {
        count += warning.code == AssetDiagnosticCode::StaleIndexTags && warning.warning &&
                         warning.asset == asset_test::FixedId(LightingPackageId) &&
                         warning.related == asset_test::FixedId(id)
                     ? 1
                     : 0;
    }

    return count == 1;
}

} // namespace

// 태그: atlas 칸 역할마다 외부 텍스처 패키지 id 하나씩이다(HQ·하늘 가림은 HqTexture, LQ는
// LqTexture, 그림자는 ShadowTexture). null 칸·조명 자료 패키지 안 텍스처는 태그가 없고, 두 atlas가
// 같은 텍스처를 참조해도 쌍은 하나다.
TEST(StaticLightingCook_TagsAtlasTexturesByRole) {
    LightingCookScene scene;
    REQUIRE(scene.ready);
    AssetTagSink sink(scene.env.allocator);
    REQUIRE(scene.CollectTags(sink));
    const Span<const PackageTag> tags = sink.Tags();
    CHECK(tags.Size() == 5);
    CHECK(CountTag(tags, LightBakeHqTextureTagKey, HqPackageId) == 1);
    CHECK(CountTag(tags, LightBakeHqTextureTagKey, SkyPackageId) == 1);
    CHECK(CountTag(tags, LightBakeHqTextureTagKey, SecondHqPackageId) == 1);
    CHECK(CountTag(tags, LightBakeLqTextureTagKey, LqPackageId) == 1);
    CHECK(CountTag(tags, LightBakeShadowTextureTagKey, ShadowPackageId) == 1);
    CHECK(CountTag(tags, LightBakeLqTextureTagKey, LightingPackageId) == 0);

    // 같은 타입 hook 두 번째 등록은 거부한다.
    const Result<void> again =
        RegisterLevelLightingDataTypeHooks(nullptr, scene.hooks, scene.tokens);
    CHECK(!again && again.Error() == ErrorCode::AlreadyExists);
}

// 판정: 꺼진 역할로만 태그된 텍스처의 Hard 간선이 Skip이고, 켜진 역할이 하나라도 있으면 Default다.
// Soft 간선·목록에 없는 id·조명 자료 자신은 Default다.
TEST(StaticLightingCook_ClassifiesByProfile) {
    LightingCookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.IndexTags());
    constexpr PackageDependencyKind hard = PackageDependencyKind::Hard;
    for (const uint64 id : ExternalTextureIds) {
        CHECK(scene.Classify(id, hard) == CookDependencyRule::Default);
    }

    scene.profile.highQualityLightmaps = false;
    CHECK(scene.Classify(HqPackageId, hard) == CookDependencyRule::Skip);
    CHECK(scene.Classify(SkyPackageId, hard) == CookDependencyRule::Skip);
    CHECK(scene.Classify(SecondHqPackageId, hard) == CookDependencyRule::Skip);
    CHECK(scene.Classify(LqPackageId, hard) == CookDependencyRule::Default);
    CHECK(scene.Classify(ShadowPackageId, hard) == CookDependencyRule::Default);
    CHECK(scene.Classify(HqPackageId, PackageDependencyKind::Soft) == CookDependencyRule::Default);
    CHECK(scene.Classify(UnknownPackageId, hard) == CookDependencyRule::Default);
    CHECK(scene.Classify(LightingPackageId, hard) == CookDependencyRule::Default);

    scene.profile.highQualityLightmaps = true;
    scene.profile.lowQualityLightmaps = false;
    CHECK(scene.Classify(LqPackageId, hard) == CookDependencyRule::Skip);
    CHECK(scene.Classify(HqPackageId, hard) == CookDependencyRule::Default);
    CHECK(scene.Classify(ShadowPackageId, hard) == CookDependencyRule::Default);

    scene.profile.highQualityLightmaps = false;
    CHECK(scene.Classify(HqPackageId, hard) == CookDependencyRule::Skip);
    CHECK(scene.Classify(LqPackageId, hard) == CookDependencyRule::Skip);
    CHECK(scene.Classify(ShadowPackageId, hard) == CookDependencyRule::Default);

    // HQ·LQ 두 역할에 걸친 텍스처: 한쪽만 꺼지면 남긴다.
    REQUIRE(scene.AddIdTag(LightBakeLqTextureTagKey, HqPackageId));
    scene.profile.lowQualityLightmaps = true;
    CHECK(scene.Classify(HqPackageId, hard) == CookDependencyRule::Default);
    scene.profile.lowQualityLightmaps = false;
    CHECK(scene.Classify(HqPackageId, hard) == CookDependencyRule::Skip);

    // AssetId가 아닌 태그 값은 무시한다.
    REQUIRE(scene.AddTag(LightBakeLqTextureTagKey, "not-an-id"));
    CHECK(scene.Classify(LqPackageId, hard) == CookDependencyRule::Skip);
}

// 쿠킹: 프로파일마다 꺼진 역할의 텍스처가 쿠킹 byte의 의존 목록에서 빠지고 켜진 역할은 남는다.
// 경고가 없고, 에디터 atlas 칸은 그대로며, 같은 입력의 쿠킹 byte는 같다.
TEST(StaticLightingCook_CookStripsDisabledRoles) {
    LightingCookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.IndexTags());
    struct Case {
        bool hq;
        bool lq;
    };

    const Case cases[] = {{true, true}, {false, true}, {true, false}, {false, false}};
    for (const Case& item : cases) {
        scene.profile.highQualityLightmaps = item.hq;
        scene.profile.lowQualityLightmaps = item.lq;
        CookOut out(scene.env.allocator);
        REQUIRE(scene.Cook(out));
        CHECK(out.warnings.IsEmpty());
        CHECK(scene.EditorSlotsIntact());

        PackageReadOptions read;
        auto contents = ReadPackage(scene.env.allocator, out.sink.Bytes(), read);
        REQUIRE(contents);
        CHECK(CookedDependsOn(contents.Value(), HqPackageId) == item.hq);
        CHECK(CookedDependsOn(contents.Value(), SkyPackageId) == item.hq);
        CHECK(CookedDependsOn(contents.Value(), SecondHqPackageId) == item.hq);
        CHECK(CookedDependsOn(contents.Value(), LqPackageId) == item.lq);
        CHECK(CookedDependsOn(contents.Value(), ShadowPackageId));

        CookOut again(scene.env.allocator);
        REQUIRE(scene.Cook(again));
        CHECK(asset_test::SameBytes(out.sink.Bytes(), again.sink.Bytes()));
    }
}

// 태그가 자료보다 적다(색인이 낡음): 꺼진 역할 외부 텍스처마다 StaleIndexTags 경고 하나(두 atlas가
// 같은 텍스처를 참조해도 하나)를 내고 참조는 뺀다. 패키지 안 텍스처는 경고 없이 뺀다.
TEST(StaticLightingCook_CookWarnsOnMissingTags) {
    LightingCookScene scene;
    REQUIRE(scene.ready);
    scene.profile.highQualityLightmaps = false;
    scene.profile.lowQualityLightmaps = false;
    CookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out));
    CHECK(out.warnings.Size() == 4);
    CHECK(HasStaleWarning(out, HqPackageId));
    CHECK(HasStaleWarning(out, SkyPackageId));
    CHECK(HasStaleWarning(out, SecondHqPackageId));
    CHECK(HasStaleWarning(out, LqPackageId));
    CHECK(scene.EditorSlotsIntact());

    PackageReadOptions read;
    auto contents = ReadPackage(scene.env.allocator, out.sink.Bytes(), read);
    REQUIRE(contents);
    CHECK(!CookedDependsOn(contents.Value(), HqPackageId));
    CHECK(!CookedDependsOn(contents.Value(), LqPackageId));
    CHECK(CookedDependsOn(contents.Value(), ShadowPackageId));
}

// 태그가 자료보다 많다(남길 텍스처를 대상 계산이 뺐다): MissingDependency(NotFound, related = 그
// 텍스처)로 실패하고 쿠킹 byte를 쓰지 않으며 에디터 값은 그대로다.
TEST(StaticLightingCook_CookRejectsWrongTags) {
    LightingCookScene scene;
    REQUIRE(scene.ready);
    // LQ 텍스처를 HQ로 잘못 태그한 색인(LQ 태그 없음).
    REQUIRE(scene.AddIdTag(LightBakeHqTextureTagKey, LqPackageId));
    scene.profile.highQualityLightmaps = false;
    CookOut out(scene.env.allocator);
    const Result<void> cooked = scene.Cook(out);
    REQUIRE(!cooked);
    CHECK(cooked.Error() == ErrorCode::NotFound);
    CHECK(out.failure.code == AssetDiagnosticCode::MissingDependency);
    CHECK(out.failure.error == ErrorCode::NotFound);
    CHECK(out.failure.asset == asset_test::FixedId(LightingPackageId));
    CHECK(out.failure.related == asset_test::FixedId(LqPackageId));
    CHECK(out.sink.Bytes().IsEmpty());
    CHECK(scene.EditorSlotsIntact());
}

// 두 역할에 걸친 텍스처(그림자 텍스처를 atlas 2의 LQ 칸에도 건다): LQ를 끄면 LQ 칸만 null이고
// 그림자 칸 덕분에 의존은 남는다. 색인에 (LqTexture, 그 텍스처) 쌍이 있으면 경고가 없고,
// 없으면(색인이 낡음) StaleIndexTags 하나다.
TEST(StaticLightingCook_CookTwoRoleTexture) {
    LightingCookScene scene;
    REQUIRE(scene.ready);
    constexpr usize sharedAtlas = 2;
    REQUIRE(scene.SetLqSlot(sharedAtlas, scene.textures[3]));
    REQUIRE(scene.IndexTags());
    REQUIRE(scene.Classify(ShadowPackageId, PackageDependencyKind::Hard) ==
            CookDependencyRule::Default);
    scene.profile.lowQualityLightmaps = false;
    CookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out));
    CHECK(out.warnings.IsEmpty());
    CHECK(scene.LqSlot(sharedAtlas) == scene.textures[3]);
    PackageReadOptions read;
    auto contents = ReadPackage(scene.env.allocator, out.sink.Bytes(), read);
    REQUIRE(contents);
    CHECK(CookedDependsOn(contents.Value(), ShadowPackageId));
    CHECK(!CookedDependsOn(contents.Value(), LqPackageId));

    // 저장 뒤 LQ 태그를 얻지 못한 색인(그림자 태그만 있음).
    scene.entry.tags.Clear();
    REQUIRE(scene.AddIdTag(LightBakeShadowTextureTagKey, ShadowPackageId));
    REQUIRE(scene.AddIdTag(LightBakeLqTextureTagKey, LqPackageId));
    CookOut stale(scene.env.allocator);
    REQUIRE(scene.Cook(stale));
    REQUIRE(stale.warnings.Size() == 1);
    CHECK(HasStaleWarning(stale, ShadowPackageId));
    CHECK(scene.LqSlot(sharedAtlas) == scene.textures[3]);
}

// 쓰기 실패: 그 오류로 실패하고 에디터 atlas 칸은 되돌려진다.
TEST(StaticLightingCook_CookRestoresAfterWriteFailure) {
    LightingCookScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.IndexTags());
    scene.profile.highQualityLightmaps = false;
    scene.profile.lowQualityLightmaps = false;
    CookOut out(scene.env.allocator);
    FailingSink failing;
    CookContext context = scene.Context(scene.lightingPackage.Handle(), LightingPackageId, out);
    context.sink = &failing;
    const Result<void> cooked = scene.processor.Cook(context);
    REQUIRE(!cooked);
    CHECK(cooked.Error() == ErrorCode::IoError);
    CHECK(out.warnings.IsEmpty());
    CHECK(scene.EditorSlotsIntact());
}

// Validate 위반은 CorruptPackage(CorruptData)이고, 대표가 조명 자료가 아니면 TypeMismatch다.
TEST(StaticLightingCook_CookRejectsInvalidData) {
    LightingCookScene scene;
    REQUIRE(scene.ready);
    LevelLightingData* data =
        asset_test::Pointer<LevelLightingData>(*scene.env.source, scene.lighting);
    REQUIRE(data != nullptr);
    const uint32 version = data->formatVersion;
    data->formatVersion = 0;
    CookOut out(scene.env.allocator);
    const Result<void> cooked = scene.Cook(out);
    REQUIRE(!cooked);
    CHECK(cooked.Error() == ErrorCode::CorruptData);
    CHECK(out.failure.code == AssetDiagnosticCode::CorruptPackage);
    CHECK(out.sink.Bytes().IsEmpty());
    data->formatVersion = version;

    CookOut texture(scene.env.allocator);
    CookContext context = scene.Context(scene.texturePackages[0].Handle(), HqPackageId, texture);
    const Result<void> mismatched = scene.processor.Cook(context);
    REQUIRE(!mismatched);
    CHECK(mismatched.Error() == ErrorCode::TypeMismatch);
    CHECK(texture.failure.code == AssetDiagnosticCode::TypeMismatch);
}

// 등록: 처리기 표가 LevelLightingData에 이 처리기를 찾고(빈 state는 InvalidArgument), 정체성은
// 공개 상수다.
TEST(StaticLightingCook_RegistersProcessor) {
    LightingCookScene scene;
    REQUIRE(scene.ready);
    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.env.allocator, scene.env.types, fallback);
    const Result<void> empty = RegisterLevelLightingDataCookProcessor(nullptr, table);
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
    REQUIRE(RegisterLevelLightingDataCookProcessor(&scene.processor, table));
    auto found = table.Find(GeneratedType<LevelLightingData>::Id());
    REQUIRE(found);
    CHECK(found.Value() == &scene.processor);
    const NuggetProcessorId identity = scene.processor.Identity();
    CHECK(identity.processor == LevelLightingDataCookProcessorId.processor);
    // 레벨 조명 자료는 언어별 에셋 판을 가질 수 없다(Docs/Design/Localization 6.5절 LZ5d2c).
    CHECK(!scene.processor.AcceptsLocalizedVariants());
    CHECK(identity.version == LevelLightingDataCookProcessorId.version);
}

} // namespace static_lighting_cook_tests_file
