#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeSystemCookTestScene.h"

#include <AssetDatabase/AssetIndex.h>
#include <Base/InitializerList.h>
#include <AssetRuntime/PackageTags.h>
#include <Core/Text/StringBuilder.h>
#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeMeshRendererProperties.generated.h>
#include <Plume/PlumeMeshRendererProperties.h>
#include <Plume/PlumeParameterBindings.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeRendererProperties.h>
#include <PlumeCook/PlumeRefreshRendererStaticValues.h>
#include <PlumeSchema/PlumeCookOutTags.h>
#include <TargetProfiles/TargetProfile.h>

// PU6d2 렌더러 쿠킹 제외 시험이다(Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md
// 10.19.4·10.19.6절): 표지 태그가 있으면 꺼진 렌더러와(설정이 참이면) 저장 칸이 거짓인 렌더러가
// 쿠킹 패키지에서 빠지고 목록에 빈 칸이 없으며 에디터 목록은 되돌아온다. 표지가 없으면 빼지
// 않는다. 저장 칸과 컴파일 값의 어긋남은 방향에 따라 Error·Warning이다. 저장 태그가 뺀다고 한
// 의존이 남으면 Error다. 의존 분류는 태그로 Skip한다. 빠진 렌더러는 LOD 굽기를 거치지 않는다.
// 저장 칸 다시 고치기는 --apply 없이 바꾸지 않는다.
namespace rocks::plume_renderer_cook_out_test {

using namespace rocks::plume_system_cook_test;

namespace {

constexpr usize CookOutFirst = 0;
constexpr StringView CookOutParticle = "Particles.Bad";
constexpr uint64 CookOutOtherLow = 0x7710;

// version에 Mesh 렌더러를 더한다.
ObjectHandle CookOutRenderer(SystemCookScene& scene, ObjectHandle version,
                             StringView name) noexcept {
    const ObjectHandle made = scene.NewInner<PlumeMeshRendererProperties>(version, name);
    scene.AddRef(version, &PlumeEmitterVersion::renderers, made);
    return made;
}

// renderer의 enabledBinding을 Emitter.Show로 묶고 저장 칸을 saved로 둔다.
void CookOutBind(SystemCookScene& scene, ObjectHandle renderer, Optional<bool> saved) noexcept {
    PlumeRendererProperties& value = scene.At<PlumeRendererProperties>(renderer);
    Need(PlumeSetBindingName(value.enabledBinding, SystemCookShowName,
                             PlumeRendererSourceMode::Particles, SystemEmitterA)
             .IsOk(),
         "binding was not named");
    value.resolvedStaticEnabled = saved;
}

// 쿠킹 대상 색인 항목에 태그 하나를 더한다.
void CookOutTag(SystemCookScene& scene, StringView key, StringView value) noexcept {
    PackageTag tag(scene.env.allocator);
    Need(tag.key.TryAssign(key).IsOk() && tag.value.TryAssign(value).IsOk() &&
             scene.entry.tags.TryPushBack(Move(tag)).IsOk(),
         "tag was not added");
}

void CookOutMarker(SystemCookScene& scene) noexcept {
    CookOutTag(scene, PlumeCookOutVersionTagKey, PlumeCookOutVersionValue);
}

void CookOutAssetTag(SystemCookScene& scene, StringView key, AssetId id) noexcept {
    auto text = TryFormat(scene.env.allocator, "{}", id);
    Need(static_cast<bool>(text), "id was not formatted");
    CookOutTag(scene, key, text.Value().View());
}

template <class T>
T& CookOutCookedAt(SystemCookScene& scene, ObjectHandle handle) noexcept {
    auto borrow = scene.cooked->Resolve<T>(scene.cooked->OwnerAccess(), handle);
    Need(static_cast<bool>(borrow), "cooked object was not resolved");
    auto pointer = borrow.Value().Get();
    Need(static_cast<bool>(pointer), "cooked object was not read");
    return *pointer.Value();
}

// 로드한 쿠킹 시스템 slot 0 이미터의 첫 판 렌더러 목록이다(이름 — 빈 칸은 빈 이름).
Array<String> CookOutCookedNames(SystemCookScene& scene, Span<const uint8> bytes) noexcept {
    const ObjectHandle system = scene.Load(bytes);
    const ObjectHandle emitter =
        CookOutCookedAt<PlumeSystem>(scene, system).emitters[CookOutFirst].emitter.Handle();
    const ObjectHandle version = CookOutCookedAt<PlumeEmitter>(scene, emitter).versions[0];
    const PlumeEmitterVersion& value = CookOutCookedAt<PlumeEmitterVersion>(scene, version);
    Array<String> names(scene.env.allocator);
    for (usize index = 0; index < value.renderers.Size(); ++index) {
        String name(scene.env.allocator);
        const ObjectHandle renderer = value.renderers[index];
        if (!renderer.IsNull()) {
            Need(scene.cooked->GetName(scene.cooked->OwnerAccess(), renderer, name).IsOk(),
                 "renderer name was not read");
        }

        Need(names.TryPushBack(Move(name)).IsOk(), "name was not kept");
    }

    return names;
}

// 에디터 판 렌더러 목록이 expected와 같은가(되돌림 확인).
bool CookOutEditorList(SystemCookScene& scene, Span<const ObjectHandle> expected) noexcept {
    const PlumeEmitterVersion& value = scene.At<PlumeEmitterVersion>(scene.emitterVersion);
    if (value.renderers.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        if (!(value.renderers[index] == expected[index])) {
            return false;
        }
    }

    return true;
}

usize CookOutWarnings(const SystemCookOut& out, AssetDiagnosticCode code) noexcept {
    usize count = 0;
    for (const CookDiagnostic& warning : out.warnings) {
        count += warning.warning && warning.code == code ? 1 : 0;
    }

    return count;
}

SystemCookShape CookOutShape(bool show) noexcept {
    SystemCookShape shape;
    shape.callScript = false;
    shape.writeShow = true;
    shape.showValue = show;
    return shape;
}

PackageDependencyEntry CookOutHard(AssetId id) noexcept {
    PackageDependencyEntry dependency;
    dependency.asset = id;
    dependency.kind = PackageDependencyKind::Hard;
    return dependency;
}

} // namespace

// 표지가 있으면 꺼진 렌더러가 빠지고 남은 목록에 빈 칸이 없다. 에디터 목록은 되돌아온다.
TEST(PlumeRendererCookOut_DisabledRenderer) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    scene.Build(CookOutShape(true));
    const ObjectHandle first = CookOutRenderer(scene, scene.emitterVersion, "First");
    const ObjectHandle off = CookOutRenderer(scene, scene.emitterVersion, "Off");
    const ObjectHandle last = CookOutRenderer(scene, scene.emitterVersion, "Last");
    scene.At<PlumeRendererProperties>(off).enabled = false;
    CookOutMarker(scene);

    SystemCookOpener opener;
    SystemCookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out, &opener));
    const ObjectHandle expected[] = {first, off, last};
    CHECK(CookOutEditorList(scene, expected));
    const Array<String> names = CookOutCookedNames(scene, out.sink.Bytes());
    REQUIRE(names.Size() == 2);
    CHECK(names[0].View() == "First");
    CHECK(names[1].View() == "Last");
    CHECK(CookOutWarnings(out, AssetDiagnosticCode::PlumeRendererExcludedReferences) == 0);
}

// 표지가 없는 옛 에셋은 꺼진 렌더러도 그대로 쿠킹한다.
TEST(PlumeRendererCookOut_NoMarkerKeeps) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    scene.Build(CookOutShape(true));
    (void)CookOutRenderer(scene, scene.emitterVersion, "First");
    const ObjectHandle off = CookOutRenderer(scene, scene.emitterVersion, "Off");
    scene.At<PlumeRendererProperties>(off).enabled = false;

    SystemCookOpener opener;
    SystemCookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out, &opener));
    CHECK(CookOutCookedNames(scene, out.sink.Bytes()).Size() == 2);
}

// 컴파일 값과 저장 칸이 모두 거짓이면 설정이 참일 때 빠지고, 거짓이면 남는다(경고 없음).
TEST(PlumeRendererCookOut_StaticFalse) {
    for (const bool setting : {true, false}) {
        SystemCookScene scene;
        REQUIRE(scene.ready);
        scene.Build(CookOutShape(false));
        const ObjectHandle hidden = CookOutRenderer(scene, scene.emitterVersion, "Hidden");
        (void)CookOutRenderer(scene, scene.emitterVersion, "Shown");
        CookOutBind(scene, hidden, Optional<bool>(false));
        scene.profile.plumeCookOutStaticDisabledRenderers = setting;
        CookOutMarker(scene);

        SystemCookOpener opener;
        SystemCookOut out(scene.env.allocator);
        REQUIRE(scene.Cook(out, &opener));
        CHECK(CookOutWarnings(out, AssetDiagnosticCode::PlumeRendererStaticValueOutdated) == 0);
        const Array<String> names = CookOutCookedNames(scene, out.sink.Bytes());
        if (setting) {
            REQUIRE(names.Size() == 1);
            CHECK(names[0].View() == "Shown");
        } else {
            CHECK(names.Size() == 2);
        }
    }
}

// 저장 칸이 거짓인데 컴파일 값이 참이면, 그 칸이 빼기를 정하는 쿠킹(표지·설정 참)은 Error다(detail
// = slot << 32 | 렌더러 번호). 표지가 없으면 Warning이고 렌더러가 남는다.
TEST(PlumeRendererCookOut_StaleSavedValue) {
    {
        SystemCookScene scene;
        REQUIRE(scene.ready);
        scene.Build(CookOutShape(true));
        (void)CookOutRenderer(scene, scene.emitterVersion, "First");
        const ObjectHandle stale = CookOutRenderer(scene, scene.emitterVersion, "Stale");
        CookOutBind(scene, stale, Optional<bool>(false));
        CookOutMarker(scene);

        SystemCookOpener opener;
        SystemCookOut out(scene.env.allocator);
        auto cooked = scene.Cook(out, &opener);
        REQUIRE(!cooked);
        CHECK(cooked.Error() == ErrorCode::InvalidArgument);
        CHECK(out.failure.code == AssetDiagnosticCode::PlumeRendererStaticValueStale);
        CHECK(out.failure.detail == 1);
        CHECK(out.sink.Bytes().IsEmpty());
    }

    {
        SystemCookScene scene;
        REQUIRE(scene.ready);
        scene.Build(CookOutShape(true));
        const ObjectHandle stale = CookOutRenderer(scene, scene.emitterVersion, "Stale");
        CookOutBind(scene, stale, Optional<bool>(false));

        SystemCookOpener opener;
        SystemCookOut out(scene.env.allocator);
        REQUIRE(scene.Cook(out, &opener));
        CHECK(CookOutWarnings(out, AssetDiagnosticCode::PlumeRendererStaticValueOutdated) == 1);
        CHECK(CookOutCookedNames(scene, out.sink.Bytes()).Size() == 1);
    }
}

// 컴파일 값이 거짓인데 저장 칸이 비었거나 참이면 Warning(setting = slot << 16 | 렌더러 번호)이고
// 렌더러가 남는다.
TEST(PlumeRendererCookOut_OutdatedSavedValue) {
    for (const bool empty : {true, false}) {
        SystemCookScene scene;
        REQUIRE(scene.ready);
        scene.Build(CookOutShape(false));
        (void)CookOutRenderer(scene, scene.emitterVersion, "First");
        const ObjectHandle outdated = CookOutRenderer(scene, scene.emitterVersion, "Outdated");
        CookOutBind(scene, outdated, empty ? Optional<bool>() : Optional<bool>(true));
        CookOutMarker(scene);

        SystemCookOpener opener;
        SystemCookOut out(scene.env.allocator);
        REQUIRE(scene.Cook(out, &opener));
        REQUIRE(CookOutWarnings(out, AssetDiagnosticCode::PlumeRendererStaticValueOutdated) == 1);
        for (const CookDiagnostic& warning : out.warnings) {
            if (warning.code == AssetDiagnosticCode::PlumeRendererStaticValueOutdated) {
                CHECK(warning.setting == 1);
            }
        }

        CHECK(CookOutCookedNames(scene, out.sink.Bytes()).Size() == 2);
    }
}

// 빠진 렌더러는 LOD 굽기를 거치지 않는다: 교환에 실패할 binding(Particles.)을 가진 Mesh 렌더러를
// 끄면 쿠킹이 성공한다. 표지가 없으면 그 렌더러가 남아 교환이 InvalidArgument로 실패한다.
TEST(PlumeRendererCookOut_SkipsLodBake) {
    for (const bool marker : {true, false}) {
        SystemCookScene scene;
        REQUIRE(scene.ready);
        scene.Build(CookOutShape(true));
        const ObjectHandle bad = CookOutRenderer(scene, scene.emitterVersion, "Bad");
        scene.WithOwner<PlumeMeshRendererProperties>(
            bad, [&](PlumeMeshRendererProperties& value) noexcept {
                auto added = scene.Objects().AddElement(scene.Access(), bad, value.meshes);
                if (!added) {
                    return false;
                }

                PlumeMeshRendererMesh& entry = value.meshes[added.Value()];
                entry.lodMode = PlumeMeshLodMode::LodLevel;
                return entry.lodLevelBinding.binding.name.TryAssign(CookOutParticle).IsOk() &&
                       PlumeSetBindingInt(entry.lodLevelBinding, 1).IsOk();
            });
        scene.At<PlumeRendererProperties>(bad).enabled = false;
        if (marker) {
            CookOutMarker(scene);
        }

        SystemCookOpener opener;
        SystemCookOut out(scene.env.allocator);
        auto cooked = scene.Cook(out, &opener);
        CHECK(static_cast<bool>(cooked) == marker);
        if (!marker) {
            CHECK(cooked.Error() == ErrorCode::InvalidArgument);
        }

        const ObjectHandle expected[] = {bad};
        CHECK(CookOutEditorList(scene, expected));
    }
}

// 저장 태그가 뺀다고 한 의존(따로 패키지 이미터)이 쿠킹 패키지에 남으면 PlumeCookOutTagStale
// (related = 그 의존)이다. 설정이 고른 쪽 키만 본다.
TEST(PlumeRendererCookOut_TagStale) {
    for (const bool setting : {false, true}) {
        SystemCookScene scene;
        REQUIRE(scene.ready);
        SystemCookShape shape = CookOutShape(true);
        shape.separateEmitter = true;
        scene.Build(shape);
        const AssetId emitter = SystemCookId(SystemCookEmitterLow);
        CookOutMarker(scene);
        CookOutAssetTag(scene, PlumeCookOutDisabledTagKey, emitter);
        scene.profile.plumeCookOutStaticDisabledRenderers = setting;

        SystemCookOpener opener;
        opener.Add(emitter, scene.emitterPackage.Handle());
        SystemCookOut out(scene.env.allocator);
        auto cooked = scene.Cook(out, &opener);
        if (setting) {
            CHECK(static_cast<bool>(cooked));
            continue;
        }

        REQUIRE(!cooked);
        CHECK(out.failure.code == AssetDiagnosticCode::PlumeCookOutTagStale);
        CHECK(out.failure.related == emitter);
    }
}

// 의존 분류: 표지와 설정이 고른 키에 든 Hard 의존만 Skip이다.
TEST(PlumeRendererCookOut_ClassifyDependency) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    const AssetId dropped = SystemCookId(CookOutOtherLow);
    const AssetId other = SystemCookId(CookOutOtherLow + 1);
    const AssetId disabled = SystemCookId(CookOutOtherLow + 2);
    CookOutAssetTag(scene, PlumeCookOutStaticTagKey, dropped);
    CookOutAssetTag(scene, PlumeCookOutDisabledTagKey, disabled);
    TargetProfile profile(scene.env.allocator);

    // 표지가 없으면 Default다.
    CHECK(scene.processor.ClassifyCookDependency(scene.entry, profile, CookOutHard(dropped)) ==
          CookDependencyRule::Default);

    CookOutMarker(scene);
    CHECK(scene.processor.ClassifyCookDependency(scene.entry, profile, CookOutHard(dropped)) ==
          CookDependencyRule::Skip);
    CHECK(scene.processor.ClassifyCookDependency(scene.entry, profile, CookOutHard(other)) ==
          CookDependencyRule::Default);
    CHECK(scene.processor.ClassifyCookDependency(scene.entry, profile, CookOutHard(disabled)) ==
          CookDependencyRule::Default);
    PackageDependencyEntry soft = CookOutHard(dropped);
    soft.kind = PackageDependencyKind::Soft;
    CHECK(scene.processor.ClassifyCookDependency(scene.entry, profile, soft) ==
          CookDependencyRule::Default);

    // 설정이 거짓이면 Disabled 키를 본다.
    profile.plumeCookOutStaticDisabledRenderers = false;
    CHECK(scene.processor.ClassifyCookDependency(scene.entry, profile, CookOutHard(dropped)) ==
          CookDependencyRule::Default);
    CHECK(scene.processor.ClassifyCookDependency(scene.entry, profile, CookOutHard(disabled)) ==
          CookDependencyRule::Skip);
}

// 저장 칸 다시 고치기: --apply 없이는 바꾸지 않고 바뀜만 알린다. apply면 칸을 컴파일 값으로(묶이지
// 않은 렌더러는 빈 칸으로) 바꾸고, 다시 부르면 바뀜이 없다.
TEST(PlumeRendererCookOut_RefreshStaticValues) {
    SystemCookScene scene;
    REQUIRE(scene.ready);
    scene.Build(CookOutShape(false));
    const ObjectHandle bound = CookOutRenderer(scene, scene.emitterVersion, "Bound");
    const ObjectHandle loose = CookOutRenderer(scene, scene.emitterVersion, "Loose");
    const ObjectHandle right = CookOutRenderer(scene, scene.emitterVersion, "Right");
    CookOutBind(scene, bound, Optional<bool>(true));
    CookOutBind(scene, right, Optional<bool>(false));
    scene.At<PlumeRendererProperties>(loose).resolvedStaticEnabled = Optional<bool>(true);

    SystemCookOpener opener;
    SystemCookOut out(scene.env.allocator);
    CookContext context = scene.Context(out, &opener, ObjectHandle{}, AssetId{});
    Array<uint8> format(scene.env.allocator);
    REQUIRE(scene.processor.Compile(context, format));
    PlumeCompiledSystemData compiled;
    REQUIRE(ReadPlumeCompiledSystemData(format.View(), compiled));

    Array<PlumeRendererStaticValueChange> changes(scene.env.allocator);
    REQUIRE(PlumeRefreshRendererStaticValues(scene.Objects(), scene.Access(), scene.system,
                                             compiled, false, changes));
    REQUIRE(changes.Size() == 2);
    CHECK(changes[0].handle == bound);
    CHECK(changes[0].renderer == 0);
    CHECK(changes[0].before == Optional<bool>(true));
    CHECK(changes[0].after == Optional<bool>(false));
    CHECK(changes[1].handle == loose);
    CHECK(changes[1].renderer == 1);
    CHECK(!changes[1].after.HasValue());
    CHECK(scene.At<PlumeRendererProperties>(bound).resolvedStaticEnabled == Optional<bool>(true));
    CHECK(scene.At<PlumeRendererProperties>(loose).resolvedStaticEnabled == Optional<bool>(true));

    REQUIRE(PlumeRefreshRendererStaticValues(scene.Objects(), scene.Access(), scene.system,
                                             compiled, true, changes));
    CHECK(changes.Size() == 2);
    CHECK(scene.At<PlumeRendererProperties>(bound).resolvedStaticEnabled == Optional<bool>(false));
    CHECK(!scene.At<PlumeRendererProperties>(loose).resolvedStaticEnabled.HasValue());
    CHECK(scene.At<PlumeRendererProperties>(right).resolvedStaticEnabled == Optional<bool>(false));

    REQUIRE(PlumeRefreshRendererStaticValues(scene.Objects(), scene.Access(), scene.system,
                                             compiled, true, changes));
    CHECK(changes.IsEmpty());
}

} // namespace rocks::plume_renderer_cook_out_test

#endif
