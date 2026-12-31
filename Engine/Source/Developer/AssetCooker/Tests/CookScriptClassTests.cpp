#include "CookRunScene.h"

#include <AssetCooker/CookKeys.h>
#include <AssetCooker/CookProcessor.h>
#include <AssetCooker/CookTargets.h>
#include <AssetDatabase/ScriptClassTags.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageLoad.h>
#include <AssetRuntime/PackageReader.h>
#include <Base/InitializerList.h>

// 에셋이 고른 Sparks 클래스의 쿠킹 시험이다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.8절):
// 처리기와 관계없이 클래스가 쓰는 에셋이 대상·쿠킹 순서·쿠킹 패키지의 Hard 의존에 들고, 클래스
// 코드가 바뀌면 고른 에셋의 키만 바뀐다.
using namespace rocks;
namespace cook_script_class_tests_file {

using namespace rocks::asset_test;
using namespace rocks::editor_set_test;

namespace {

constexpr uint64 PickId = 2830;
constexpr uint64 PlainId = 2831;
constexpr uint64 AbsentId = 2832;
constexpr TypeId PickedClass{0x5069636b436c6173ull, 1};
constexpr TypeId NativeClass{0x5069636b436c6173ull, 2};

// PickedClass만 Sparks 클래스로 답하는 공급이다.
class PickSource final : public ScriptClassCookSource {
public:
    Result<bool> WriteClassKey(NuggetKeyWriter& writer, TypeId type) const noexcept override {
        if (!(type == PickedClass)) {
            return Result<bool>::Success(false);
        }

        writer.WriteU32(revision);
        return Result<bool>::Success(true);
    }

    Result<void> AppendClassAssets(TypeId type, Array<AssetId>& out) const noexcept override {
        if (!(type == PickedClass)) {
            return Result<void>::Success();
        }

        // 순서와 중복은 쿠커가 정리한다.
        for (const uint64 id : {used, PickId, used}) {
            if (auto pushed = out.TryPushBack(FixedId(id)); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    uint32 revision = 1;
    uint64 used = LeafId;
};

// Pick(PickedClass를 고름, Leaf를 Soft로도 가리킴)과 Plain(고른 클래스 없음)을 더한 장면이다.
struct PickScene {
    explicit PickScene(AssetEnv& env) noexcept : base(env, false, nullptr, false) {
        auto picked = TryFormat(env.allocator, "{}", PickedClass);
        auto native = TryFormat(env.allocator, "{}", NativeClass);
        if (!base.ready || !picked || !native) {
            return;
        }

        const PackageTagInput tags[] = {{ScriptClassTagKey, picked.Value().View()},
                                        {ScriptClassTagKey, native.Value().View()}};
        ready = base.AddSoftAsset("Pick.rasset", PickId, LeafId, tags) &&
                base.AddSoftAsset("Plain.rasset", PlainId, 0, {}) && base.project.Rebuild();
        base.table.SetScriptClassCookSource(&link);
        link.Set(&source);
    }

    Result<void> Targets() noexcept {
        CookTargetRequest request;
        request.index = &base.project.index;
        request.types = &base.env.types;
        request.settings = &base.settings;
        request.engineContent = &base.engineContent;
        request.processors = &base.table;
        request.profile = &base.profile;
        return ComputeCookTargets(base.env.allocator, request, base.targets);
    }

    bool Keys(CookKeySet& out) noexcept {
        CookKeyRequest request;
        request.index = &base.project.index;
        request.files = &base.project.files;
        request.types = &base.env.types;
        request.processors = &base.table;
        request.targets = &base.targets;
        request.profileSettings = CookRunScene::ProfileHash();
        return ComputeCookKeys(base.env.allocator, request, out).IsOk() && !out.HasErrors();
    }

    PickSource source;
    ScriptClassCookSourceLink link;
    CookRunScene base;
    bool ready = false;
};

const CookKey* KeyFor(const CookKeySet& set, uint64 id) noexcept {
    for (const CookKey& key : set.keys) {
        if (key.asset == FixedId(id) && key.hasKey) {
            return &key;
        }
    }

    return nullptr;
}

bool SameKey(const CookKeySet& left, const CookKeySet& right, uint64 id) noexcept {
    const CookKey* a = KeyFor(left, id);
    const CookKey* b = KeyFor(right, id);
    return a != nullptr && b != nullptr && a->cookKey == b->cookKey;
}

} // namespace

TEST(CookScriptClass_ResidentDependency) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PickScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.Targets());
    REQUIRE(!scene.base.targets.HasErrors());
    REQUIRE(scene.Keys(scene.base.keys));
    CookRunOutput output(env.allocator);
    CookRunResult result(env.allocator);
    REQUIRE(CookPackages(env.allocator, scene.base.Request(output), result));
    REQUIRE(!result.HasErrors());
    const CookRunRecord* pick = output.Of(PickId);
    const CookRunRecord* plain = output.Of(PlainId);
    REQUIRE(pick != nullptr && plain != nullptr);
    CHECK(plain->dependencies.IsEmpty());
    CHECK(output.PositionOf(LeafId) < output.PositionOf(PickId));

    // 저장한 값의 Soft와 클래스가 더한 상주 Hard가 함께 남는다. 자기 자신은 의존이 아니다.
    PackageReadOptions read;
    read.expectedKind = PackageKind::Cooked;
    auto contents = ReadPackage(env.allocator, pick->bytes.View(), read);
    REQUIRE(contents);
    usize hard = 0;
    usize soft = 0;
    for (const PackageDependencyEntry& entry : contents.Value().dependencies) {
        CHECK(entry.asset == FixedId(LeafId));
        if (entry.kind == PackageDependencyKind::Hard) {
            ++hard;
            CHECK(entry.expectedType == TestAssetType() && entry.resident);
        } else {
            ++soft;
        }
    }

    CHECK(hard == 1 && soft == 1 && contents.Value().imports.IsEmpty());

    // 실행 중 loader가 받는 패키지다(값과의 대조 — PackageLoadState).
    PackageLoadState state(env.allocator, *env.target, env.types, env.target->OwnerAccess(),
                           LoadOptions(PackageKind::Cooked));
    CHECK(state.Prepare(Copy(env.allocator, pick->bytes.View())).IsOk());

    // 공급이 없으면 저장한 의존만이다.
    scene.link.Set(nullptr);
    REQUIRE(scene.Targets());
    REQUIRE(scene.Keys(scene.base.keys));
    CookRunOutput bare(env.allocator);
    REQUIRE(CookPackages(env.allocator, scene.base.Request(bare), result));
    REQUIRE(!result.HasErrors());
    pick = bare.Of(PickId);
    REQUIRE(pick != nullptr && pick->dependencies.Size() == 1);
    CHECK(pick->dependencies[0].kind == PackageDependencyKind::Soft);
}

TEST(CookScriptClass_KeysFollowTheClassCode) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PickScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.Targets());
    CookKeySet first(env.allocator);
    REQUIRE(scene.Keys(first));
    CookKeySet again(env.allocator);
    REQUIRE(scene.Keys(again));
    CHECK(SameKey(first, again, PickId));

    scene.source.revision = 2;
    CookKeySet changed(env.allocator);
    REQUIRE(scene.Keys(changed));
    CHECK(!SameKey(first, changed, PickId));
    for (const uint64 id : {PlainId, LeafId, HeroId}) {
        CHECK(SameKey(first, changed, id));
    }
}

TEST(CookScriptClass_MissingAssetIsAnError) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PickScene scene(env);
    REQUIRE(scene.ready);
    scene.source.used = AbsentId;
    REQUIRE(scene.Targets());
    REQUIRE(scene.base.targets.diagnostics.Size() == 1);
    const CookDiagnostic& diagnostic = scene.base.targets.diagnostics[0];
    CHECK(diagnostic.code == AssetDiagnosticCode::MissingDependency);
    CHECK(diagnostic.asset == FixedId(PickId) && diagnostic.related == FixedId(AbsentId));
}

// 지난 쿠킹의 Sparks 프로그램을 이어받는 부분 쿠킹은 Sparks 클래스를 고른 에셋을 쿠킹하지 못한다.
TEST(CookScriptClass_PartialCookNeedsTheProgram) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PickScene scene(env);
    REQUIRE(scene.ready);
    scene.link.Set(nullptr);
    CookedManifest existing(env.allocator);
    CookedManifestEntry kept(env.allocator);
    kept.asset = FixedId(PickId);
    REQUIRE(existing.entries.TryPushBack(Move(kept)));
    CookedManifestArtifact program(env.allocator);
    program.kind = CookArtifactKind::ScriptProgram;
    REQUIRE(existing.artifacts.TryPushBack(Move(program)));

    const StringView plain[] = {"/Game/Plain"};
    CookTargetRequest request;
    request.index = &scene.base.project.index;
    request.types = &env.types;
    request.settings = &scene.base.settings;
    request.engineContent = &scene.base.engineContent;
    request.processors = &scene.base.table;
    request.profile = &scene.base.profile;
    request.paths = plain;
    request.existing = &existing;
    request.keepsScriptPrograms = true;
    CookTargetSet out(env.allocator);
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    REQUIRE(out.diagnostics.Size() == 1);
    CHECK(out.diagnostics[0].code == AssetDiagnosticCode::IncompatibleCook &&
          !out.diagnostics[0].warning && out.diagnostics[0].asset == FixedId(PickId));

    // 새 프로그램을 주거나, 지난 쿠킹에 프로그램이 없거나, 고른 에셋이 없으면 상관없다.
    request.keepsScriptPrograms = false;
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    CHECK(out.diagnostics.IsEmpty());
    request.keepsScriptPrograms = true;
    existing.entries.Clear();
    REQUIRE(ComputeCookTargets(env.allocator, request, out));
    CHECK(out.diagnostics.IsEmpty());
}

} // namespace cook_script_class_tests_file
