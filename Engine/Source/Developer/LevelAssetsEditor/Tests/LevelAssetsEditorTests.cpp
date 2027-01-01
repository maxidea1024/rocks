#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Object/ConstructionContext.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>

// 레벨 패키지 편집기 도구 시험이다(Docs/Design/LevelPackage 2.4·3.2절): LevelAsset hook 등록(값
// 본문 표지·태그, 두 번 등록 AlreadyExists), 새 레벨 팩토리 → 저장 → 색인 태그·본문 해석(Level
// 하나와 0번 WorldSettings — Docs/Design/WorldSettings 4.1절), 본문 Soft 쓰임 분류(다른 레벨은
// Hard가 아니라 Soft — EditorOnly 쓰임만이면 None, 일반 에셋은 plain Hard·lazy Soft·EditorOnly,
// 없는 대상 Missing·Required면 MissingDependency, 자기 에셋 규칙 None).
using namespace rocks;
using namespace rocks::editor_set_test;
namespace level_assets_editor_tests_file {

namespace {

constexpr uint64 LevelId = 5101;
constexpr uint64 MissingId = 5199;
// 레벨 조명 자료 대상 id다(태그만 본다 — 패키지는 없다).
constexpr uint64 LightingId = 5198;

bool HasTag(const AssetIndexEntry& entry, StringView key, StringView value) noexcept {
    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() == key && tag.value.View() == value) {
            return true;
        }
    }

    return false;
}

// tags에 key 태그가 있는지다.
bool HasTagKey(Span<const PackageTag> tags, StringView key) noexcept {
    for (const PackageTag& tag : tags) {
        if (tag.key.View() == key) {
            return true;
        }
    }

    return false;
}

WorldBodySoftUse Use(Allocator& allocator, uint64 asset, bool plain, bool lazy, bool editorOnly,
                     bool required = false) noexcept {
    WorldBodySoftUse use(allocator);
    CHECK(use.value.TryAssign(FixedId(asset), ""));
    use.plain = plain;
    use.lazy = lazy;
    use.editorOnly = editorOnly;
    use.required = required;
    return use;
}

} // namespace

TEST(LevelAssetsEditor_NewLevelHooksAndClassification) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    TempProject root("level-assets-editor");
    REQUIRE(root.made);
    Project project(env.allocator, root.Root());
    REQUIRE(project.ready && project.files.Ready());
    REQUIRE(project.files.AddFile("Base.rasset", sources.base.View()));
    REQUIRE(project.Rebuild());
    AssetTypeHookTable hooks(env.allocator, env.types);
    {
        auto registration = RegisterLevelAssetHooks(hooks);
        REQUIRE(registration);
        CHECK(RegisterLevelAssetHooks(hooks).Error() == ErrorCode::AlreadyExists);
        auto flagged = hooks.IsValueGraphRepresentative(GeneratedType<LevelAsset>::Id());
        REQUIRE(flagged);
        CHECK(flagged.Value());

        EditorPackageSetConfig config = Config(env, project);
        config.hooks = &hooks;
        EditorPackageSet set(env.allocator, config);
        REQUIRE(set.Initialize());
        AssetDatabaseLock lock;
        REQUIRE(lock.Acquire(project.layout, 0));
        auto path = ParseLogicalPath(env.allocator, "/Game/Maps/Arena");
        REQUIRE(path);

        // 새 레벨 → 저장: 색인 항목은 LevelAsset 타입이고 태그가 본문 수를 말한다.
        auto package = NewLevelAsset(env.allocator, set, env.types, path.Value(), FixedId(LevelId));
        REQUIRE(package);
        const EditorPackageInfo* info = set.Find(FixedId(LevelId));
        REQUIRE(info != nullptr);
        CHECK(info->dirty);
        REQUIRE(set.Save(FixedId(LevelId), lock, EditorSaveOptions{}));
        auto entry = project.index.FindById(FixedId(LevelId));
        REQUIRE(entry);
        CHECK(entry.Value()->type == GeneratedType<LevelAsset>::Id());
        CHECK(HasTag(*entry.Value(), LevelObjectsTagKey, "2"));
        CHECK(HasTag(*entry.Value(), LevelActorsTagKey, "1"));

        // 본문을 다른 Registry로 해석하면 WorldSettings 하나만 가진 Level이다(0번).
        {
            auto representative = set.Registry().FindChild(set.Registry().OwnerAccess(),
                                                           package.Value(), StringView());
            REQUIRE(representative);
            LevelAsset* asset = Pointer<LevelAsset>(set.Registry(), representative.Value());
            Package* owner = Pointer<Package>(set.Registry(), package.Value());
            REQUIRE(asset != nullptr && owner != nullptr);
            CHECK(asset->objectCount == 2 && asset->actorCount == 1 &&
                  asset->bodyTypes.Size() == 2);
            // 저장을 거치지 않은 새 레벨도 WorldSettings의 스트리밍 행을 가진다(Docs/Design/
            // WorldStreaming 2.5절).
            CHECK(!asset->streaming);
            REQUIRE(asset->streamingDescriptors.Size() == 1);
            CHECK(asset->streamingDescriptors[0].kind == StreamingDescriptorKind::Actor);
            CHECK(asset->streamingDescriptors[0].type == GeneratedType<WorldSettings>::Id());
            CHECK(!(asset->streamingDescriptors[0].entity == Guid{}));
            CHECK(!asset->streamingDescriptors[0].spatiallyLoaded);
            // 조명 자료 태그(Docs/Design/Ignis 14.6.9절 IG1c2): 새 레벨은 lightingData가 비어
            // 태그가 없고, 대상이 있으면 그 AssetId 표준 문자열 하나다.
            CHECK(!HasTagKey(entry.Value()->tags.View(), LevelLightingDataTagKey));
            REQUIRE(asset->lightingData.TryAssign(FixedId(LightingId), ""));
            AssetTagSink lightingTags(env.allocator);
            REQUIRE(hooks.CollectTags(set.Registry(), set.Registry().OwnerAccess(),
                                      representative.Value(), GeneratedType<LevelAsset>::Id(),
                                      FixedId(LevelId), lightingTags));
            usize lightingMatches = 0;
            usize lightingKeys = 0;
            for (const PackageTag& tag : lightingTags.Tags()) {
                if (tag.key.View() != LevelLightingDataTagKey) {
                    continue;
                }

                ++lightingKeys;
                auto parsed = AssetId::TryParse(tag.value.View());
                lightingMatches += parsed && parsed.Value() == FixedId(LightingId) ? 1 : 0;
            }

            CHECK(lightingKeys == 1 && lightingMatches == 1);
            REQUIRE(asset->lightingData.TryAssign(AssetId{}, ""));
            AssetTagSink cleared(env.allocator);
            REQUIRE(hooks.CollectTags(set.Registry(), set.Registry().OwnerAccess(),
                                      representative.Value(), GeneratedType<LevelAsset>::Id(),
                                      FixedId(LevelId), cleared));
            CHECK(!HasTagKey(cleared.Tags(), LevelLightingDataTagKey));
            // HLOD 자료 태그도 같다(Docs/Design/Hlod 2.4절).
            CHECK(!HasTagKey(cleared.Tags(), LevelHlodDataTagKey));
            const AssetId hlod = LevelHlodDataId(FixedId(LevelId));
            REQUIRE(asset->hlodData.TryAssign(hlod, ""));
            AssetTagSink hlodTags(env.allocator);
            REQUIRE(hooks.CollectTags(set.Registry(), set.Registry().OwnerAccess(),
                                      representative.Value(), GeneratedType<LevelAsset>::Id(),
                                      FixedId(LevelId), hlodTags));
            usize hlodMatches = 0;
            for (const PackageTag& tag : hlodTags.Tags()) {
                if (tag.key.View() == LevelHlodDataTagKey) {
                    auto parsed = AssetId::TryParse(tag.value.View());
                    hlodMatches += parsed && parsed.Value() == hlod ? 1 : 0;
                }
            }

            CHECK(hlodMatches == 1);
            REQUIRE(asset->hlodData.TryAssign(AssetId{}, ""));
            auto bytes = owner->BulkBytes(asset->body);
            REQUIRE(bytes);
            ObjectRegistry target(env.allocator, env.types, {0x4c4145ull, 7});
            {
                WorldBodyLoadOptions options;
                options.configuration = ClassDefaultsConfiguration::Editor;
                auto stage = BeginLevelBody(
                    env.allocator, target, env.types, target.OwnerAccess(), bytes.Value(),
                    WorldBodyTables{asset->bodyTypes.View(), asset->bodySubobjects.View()},
                    options);
                REQUIRE(stage);
                REQUIRE(ValidateWorldBody(*stage.Value()));
                ConstructionContext transaction(target, target.OwnerAccess());
                auto level = CommitLevelBody(*stage.Value(), transaction, {});
                REQUIRE(level);
                auto loaded = target.Resolve<Level>(target.OwnerAccess(), level.Value().Handle());
                REQUIRE(loaded);
                const Level& value = *loaded.Value().Get().Value();
                REQUIRE(value.Actors().Size() == 1);
                auto settings = target.AcquireType(target.OwnerAccess(), value.Actors()[0]);
                CHECK(settings && settings.Value().IsA(ObjectTypeIdOf<WorldSettings>()));
            }

            CHECK(target.Shutdown(target.OwnerAccess()));
        }

        // 분류(2.4절 표).
        Array<WorldBodySoftUse> uses(env.allocator);
        REQUIRE(uses.TryPushBack(Use(env.allocator, BaseId, true, true, true)));
        REQUIRE(uses.TryPushBack(Use(env.allocator, LevelId, true, false, false)));
        REQUIRE(uses.TryPushBack(Use(env.allocator, LevelId, false, false, true)));
        REQUIRE(uses.TryPushBack(Use(env.allocator, BaseId, false, true, true)));
        REQUIRE(uses.TryPushBack(Use(env.allocator, BaseId, false, false, true)));
        REQUIRE(uses.TryPushBack(Use(env.allocator, MissingId, true, false, false)));
        REQUIRE(uses.TryPushBack(Use(env.allocator, MissingId, false, true, false)));
        REQUIRE(uses.TryPushBack(Use(env.allocator, MissingId, false, false, true)));
        Array<WorldBodyReferenceRow> rows(env.allocator);
        REQUIRE(ClassifyWorldBodyReferences(env.allocator, project.index, uses.View(),
                                            LevelReferenceRules(AssetId{}), rows));
        REQUIRE(rows.Size() == 8);
        CHECK(rows[0].kind == WorldBodyReferenceKind::Hard);
        CHECK(rows[1].kind == WorldBodyReferenceKind::Soft);
        CHECK(rows[2].kind == WorldBodyReferenceKind::None);
        CHECK(rows[3].kind == WorldBodyReferenceKind::Soft);
        CHECK(rows[4].kind == WorldBodyReferenceKind::EditorOnly);
        // 없는 대상은 Soft로 남긴다(EditorOnly 쓰임만 있으면 남기지 않는다).
        for (usize row = 5; row < 8; ++row) {
            CHECK(rows[row].issue == WorldBodyReferenceIssue::Missing);
            CHECK(rows[row].kind ==
                  (row < 7 ? WorldBodyReferenceKind::Soft : WorldBodyReferenceKind::None));
        }

        // 자기 에셋 규칙(프리팹 — WorldBodyEditor): 대상이 self면 None이고 색인을 보지 않는다.
        {
            WorldBodyReferenceRules self;
            self.self = FixedId(BaseId);
            REQUIRE(
                ClassifyWorldBodyReferences(env.allocator, project.index, uses.View(), self, rows));
            CHECK(rows[0].kind == WorldBodyReferenceKind::None &&
                  rows[0].issue == WorldBodyReferenceIssue::None);
            // 대표 타입 규칙이 없으면 다른 레벨의 plain 쓰임도 Hard다.
            CHECK(rows[1].kind == WorldBodyReferenceKind::Hard);
        }

        // 레벨 규칙의 자기 에셋(2.4절 — 저장·쿠킹이 같은 판정): 자기 레벨 값은 Soft 대신 None이고
        // 나머지 행은 레벨 규칙 그대로다.
        {
            REQUIRE(ClassifyWorldBodyReferences(env.allocator, project.index, uses.View(),
                                                LevelReferenceRules(FixedId(LevelId)), rows));
            REQUIRE(rows.Size() == 8);
            CHECK(rows[0].kind == WorldBodyReferenceKind::Hard);
            CHECK(rows[1].kind == WorldBodyReferenceKind::None &&
                  rows[1].issue == WorldBodyReferenceIssue::None);
            CHECK(rows[3].kind == WorldBodyReferenceKind::Soft);
            CHECK(rows[4].kind == WorldBodyReferenceKind::EditorOnly);
        }

        REQUIRE(uses.TryPushBack(Use(env.allocator, MissingId, true, false, false, true)));
        AssetDiagnostic failure;
        CHECK(ClassifyWorldBodyReferences(env.allocator, project.index, uses.View(),
                                          LevelReferenceRules(AssetId{}), rows, &failure)
                  .Error() == ErrorCode::NotFound);
        CHECK(failure.code == AssetDiagnosticCode::MissingDependency &&
              failure.related == FixedId(MissingId));
    }
}

} // namespace level_assets_editor_tests_file
