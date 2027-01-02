#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Plume/PlumeCollectionLayout.h>
#include <Plume/PlumeCollectionOverrides.h>
#include <Plume/PlumeCollectionRead.h>
#include <Plume/PlumeCollectionStore.h>
#include <Plume/PlumeMakeCollectionStores.h>
#include <Plume/PlumeModule.h>
#include <Plume/PlumeParameterArchive.h>
#include <Plume/PlumeParameterCollection.generated.h>
#include <Plume/PlumeParameterCollection.h>
#include <Plume/PlumeParameterCollectionInstance.generated.h>
#include <Plume/PlumeParameterCollectionInstance.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeScriptInputPlan.h>
#include <Plume/PlumeScriptInputSources.h>
#include <Platform/Fatal.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>
#include <TestSupport/Test.h>

// PU11a2 컬렉션 값 저장소 시험이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.12-Pu11a2CollectionRuntime.ko.md 12.12.12절): 레이아웃 만들기·잘못된 컬렉션·Find·SameShape,
// 저장소 Set·Get·오류·반영·override·되돌리기, World 없는 기본 저장소, 읽기 풀이와 입력 계획의
// Collection 근원 채우기.
namespace plume_collection_store_tests_file {

using namespace rocks;
using plume_hand_test::BatchLogs;

namespace {

constexpr uint64 CollectionPackageId = 0x9A00;
constexpr uint64 CollectionAssetId = 0x9A01;

struct Scene {
    Scene() noexcept {
        ready = env.Ready() && RegisterPlumeTypes(env.modules).IsOk();
        if (!ready) {
            return;
        }

        ObjectRegistry& registry = Source();
        auto made = NewPackage(registry, registry.OwnerAccess(),
                               asset_test::FixedId(CollectionPackageId), PackageKind::Editor);
        if (!made) {
            ready = false;
            return;
        }

        package = made.Value().Handle();
        packageRoot = Move(made.Value());
        collection =
            asset_test::Make<Asset>(registry, TypeIdOf<PlumeParameterCollection>(), package, "");
        ready = !collection.IsNull();
        if (ready) {
            Collection().collectionNamespace = Of("Weather");
        }
    }

    Name Of(StringView text) noexcept {
        auto name = env.names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    ObjectRegistry& Source() noexcept {
        return *env.source;
    }

    PlumeParameterCollection& Collection() noexcept {
        return *asset_test::Pointer<PlumeParameterCollection>(Source(), collection);
    }

    // store의 매개변수를 컬렉션 매개변수로 저장하고 객체 표를 채운다.
    bool Save(const PlumeParameterStore& store) noexcept {
        Array<ObjectHandle> objects(env.allocator);
        if (!SavePlumeParameters(store, env.names, Collection().parameters, objects)) {
            return false;
        }

        for (const ObjectHandle object : objects) {
            if (!AddRef(collection, &PlumeParameterCollection::parameterObjects, object)) {
                return false;
            }
        }

        return true;
    }

    template <class Owner, class Field>
    bool SetRef(ObjectHandle owner, Field Owner::* field, ObjectHandle target) noexcept {
        return asset_test::WithBorrow<Owner>(Source(), owner, [&](Owner& value) noexcept {
            return Source()
                .SetReference(Source().OwnerAccess(), owner, value.*field, target)
                .IsOk();
        });
    }

    template <class Owner, class Field>
    bool AddRef(ObjectHandle owner, Field Owner::* field, ObjectHandle target) noexcept {
        return asset_test::WithBorrow<Owner>(Source(), owner, [&](Owner& value) noexcept {
            return Source()
                .AddReference(Source().OwnerAccess(), owner, value.*field, target)
                .IsOk();
        });
    }

    Result<SharedPtr<const PlumeCollectionLayout>> Layout() noexcept {
        return PlumeCollectionLayout::Make(env.allocator, Collection(),
                                           asset_test::FixedId(CollectionAssetId), env.names);
    }

    // 레이아웃과 그 저장소를 만든다(실패면 null).
    SharedPtr<PlumeCollectionStore> Store() noexcept {
        auto layout = Layout();
        if (!layout) {
            return {};
        }

        auto store = PlumeCollectionStore::Create(env.allocator, layout.Value());
        return store ? store.Value() : SharedPtr<PlumeCollectionStore>();
    }

    asset_test::AssetEnv env;
    RootRef<Package> packageRoot;
    ObjectHandle package{};
    ObjectHandle collection{};
    bool ready = false;
};

// 값 매개변수 넷(float·position·half·double)과 객체 하나다. extra면 끝에 float 하나를 더한다.
bool FillMixed(Scene& scene, bool extra = false) noexcept {
    PlumeParameterStore store;
    return store.AddParameter("NPC.Weather.Strength", PlumeTypes::Float) &&
           store.AddParameter("NPC.Weather.Target", PlumeTypes::Position) &&
           store.AddParameter("NPC.Weather.Gust", PlumeTypes::Half) &&
           store.AddParameter("NPC.Weather.Scale", PlumeTypes::Double) &&
           store.AddParameter("NPC.Weather.Look", PlumeTypes::Object) &&
           store.SetFloat("NPC.Weather.Strength", 2.5f).IsOk() &&
           store.SetPosition("NPC.Weather.Target", Vec3d(123456789.25, -5.5, 0.125)).IsOk() &&
           store.SetHalf("NPC.Weather.Gust", 0.5f).IsOk() &&
           store.SetDouble("NPC.Weather.Scale", 1.0e12).IsOk() &&
           store.SetObject("NPC.Weather.Look", scene.collection).IsOk() &&
           (!extra || store.AddParameter("NPC.Weather.Extra", PlumeTypes::Float)) &&
           scene.Save(store);
}

// 값 타입마다 하나다(Set·Get 왕복).
bool FillEveryType(Scene& scene) noexcept {
    PlumeParameterStore store;
    const struct {
        const char* name;
        PlumeTypeId type;
    } parameters[] = {
        {"NPC.Weather.F", PlumeTypes::Float},    {"NPC.Weather.H", PlumeTypes::Half},
        {"NPC.Weather.I", PlumeTypes::Int},      {"NPC.Weather.B", PlumeTypes::Bool},
        {"NPC.Weather.V2", PlumeTypes::Vec2},    {"NPC.Weather.V3", PlumeTypes::Vec3},
        {"NPC.Weather.V4", PlumeTypes::Vec4},    {"NPC.Weather.C", PlumeTypes::Color},
        {"NPC.Weather.Q", PlumeTypes::Quat},     {"NPC.Weather.M", PlumeTypes::Matrix},
        {"NPC.Weather.P", PlumeTypes::Position}, {"NPC.Weather.D", PlumeTypes::Double},
    };
    for (const auto& parameter : parameters) {
        if (!store.AddParameter(parameter.name, parameter.type)) {
            return false;
        }
    }

    return scene.Save(store);
}

float ReadFloat(Span<const uint8> bytes, uint32 offset) noexcept {
    float value = 0.0f;
    platform::MemoryCopy(&value, bytes.Data() + offset, sizeof(value));
    return value;
}

// FillMixed 컬렉션을 읽는 손 조립 형식이다: 컬렉션 하나, 매개변수 넷(Strength float·Target
// position·Gust half·Scale double), 입자 갱신 uniform 셋(Strength slot 0, Target slot 1–3, Gust
// slot 4).
struct HandData {
    HandData() noexcept {
        auto collection = data.collections.TryEmplaceBack(data.collections.GetAllocator());
        Need(static_cast<bool>(collection), "hand collection");
        collection.Value()->asset = asset_test::FixedId(CollectionAssetId);
        Need(collection.Value()->collectionNamespace.TryAppend("Weather").IsOk(), "namespace");
        Parameter("NPC.Weather.Strength", PlumeTypes::Float);
        Parameter("NPC.Weather.Target", PlumeTypes::Position);
        Parameter("NPC.Weather.Gust", PlumeTypes::Half);
        Parameter("NPC.Weather.Scale", PlumeTypes::Double);
        script.role = PlumeScriptRole::ParticleUpdate;
        script.stats.uniformCount = 5;
        Uniform("NPC.Weather.Strength", PlumeTypes::Float, 0, 1, 0);
        Uniform("NPC.Weather.Target", PlumeTypes::Position, 1, 3, 1);
        Uniform("NPC.Weather.Gust", PlumeTypes::Half, 4, 1, 2);
    }

    static void Need(bool condition, const char* what) noexcept {
        if (!condition) {
            platform::Fatal(what);
        }
    }

    void Parameter(StringView name, PlumeTypeId type) noexcept {
        auto added =
            data.collectionParameters.TryEmplaceBack(data.collectionParameters.GetAllocator());
        Need(static_cast<bool>(added), "hand parameter");
        added.Value()->collection = 0;
        added.Value()->type = type;
        Need(added.Value()->name.TryAppend(name).IsOk(), "hand parameter name");
    }

    void Uniform(StringView name, PlumeTypeId type, uint32 first, uint32 count,
                 int32 index) noexcept {
        auto added = script.uniforms.TryEmplaceBack(script.uniforms.GetAllocator());
        Need(static_cast<bool>(added), "hand uniform");
        added.Value()->type = type;
        added.Value()->firstSlot = first;
        added.Value()->slotCount = count;
        added.Value()->source.kind = PlumeUniformSourceKind::Collection;
        added.Value()->source.index = index;
        Need(added.Value()->name.TryAppend(name).IsOk(), "hand uniform name");
    }

    PlumeCompiledSystemData data;
    PlumeCompiledScriptData script;
};

uint32 Bits(float value) noexcept {
    return platform::BitCast<uint32>(value);
}

} // namespace

// 레이아웃: offset·크기·객체 slot·기본값(position·double은 8 byte 정렬).
TEST(Plume_CollectionLayoutMake) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(FillMixed(scene));
    auto made = scene.Layout();
    REQUIRE(static_cast<bool>(made));
    const PlumeCollectionLayout& layout = *made.Value();
    CHECK(layout.Asset() == asset_test::FixedId(CollectionAssetId));
    CHECK(layout.Namespace() == StringView("Weather"));
    const Span<const PlumeCollectionLayoutEntry> entries = layout.Entries();
    REQUIRE(entries.Size() == 5);
    CHECK(entries[0].name.View() == StringView("NPC.Weather.Strength"));
    CHECK(entries[0].type == PlumeTypes::Float);
    CHECK(entries[0].offset == 0);
    CHECK(entries[0].size == 4);
    CHECK(entries[1].type == PlumeTypes::Position);
    CHECK(entries[1].offset == 8);
    CHECK(entries[1].size == 24);
    CHECK(entries[2].type == PlumeTypes::Half);
    CHECK(entries[2].offset == 32);
    CHECK(entries[2].size == 2);
    CHECK(entries[3].type == PlumeTypes::Double);
    CHECK(entries[3].offset == 40);
    CHECK(entries[3].size == 8);
    CHECK(entries[4].type == PlumeTypes::Object);
    CHECK(entries[4].size == 0);
    CHECK(entries[4].objectSlot == 0);
    for (usize index = 0; index < 4; ++index) {
        CHECK(entries[index].objectSlot == -1);
    }

    CHECK(layout.ValueBytes() == 48);
    CHECK(ReadFloat(layout.Defaults(), 0) == 2.5f);
    double target[3] = {};
    platform::MemoryCopy(target, layout.Defaults().Data() + 8, sizeof(target));
    CHECK(target[0] == 123456789.25);
    CHECK(target[1] == -5.5);
    CHECK(target[2] == 0.125);
    REQUIRE(layout.DefaultObjects().Size() == 1);
    CHECK(layout.DefaultObjects()[0] == scene.collection);

    // Find: 짧은 이름·전체 이름·대소문자 무시·없음.
    CHECK(layout.Find("Strength") == 0);
    CHECK(layout.Find("NPC.Weather.Strength") == 0);
    CHECK(layout.Find("npc.weather.strength") == 0);
    CHECK(layout.Find("GUST") == 2);
    CHECK(layout.Find("Look") == 4);
    CHECK(layout.Find("Missing") == -1);
    CHECK(layout.Find("NPC.Other.Strength") == -1);
    CHECK(layout.Find("NPC.Weather.") == -1);
    CHECK(layout.Find("") == -1);
}

// 잘못된 컬렉션 규칙마다 CorruptData다.
TEST(Plume_CollectionLayoutRejects) {
    enum class Break {
        EmptyNamespace,
        DottedNamespace,
        OtherPrefix,
        EmptyShortName,
        Static,
        Duplicate,
        ValueBytes,
        ObjectCount,
    };
    for (const Break kind :
         {Break::EmptyNamespace, Break::DottedNamespace, Break::OtherPrefix, Break::EmptyShortName,
          Break::Static, Break::Duplicate, Break::ValueBytes, Break::ObjectCount}) {
        Scene scene;
        REQUIRE(scene.ready);
        REQUIRE(FillMixed(scene));
        PlumeParameterCollection& collection = scene.Collection();
        switch (kind) {
        case Break::EmptyNamespace:
            collection.collectionNamespace = Name{};
            break;
        case Break::DottedNamespace:
            collection.collectionNamespace = scene.Of("Weather.Sub");
            break;
        case Break::OtherPrefix:
            collection.parameters[0].name = scene.Of("User.Strength");
            break;
        case Break::EmptyShortName:
            collection.parameters[0].name = scene.Of("NPC.Weather.");
            break;
        case Break::Static:
            collection.parameters[0].isStatic = true;
            break;
        case Break::Duplicate:
            collection.parameters[2].name = scene.Of("npc.weather.STRENGTH");
            break;
        case Break::ValueBytes:
            REQUIRE(collection.parameters[0].value.TryResize(3).IsOk());
            break;
        case Break::ObjectCount:
            REQUIRE(asset_test::WithBorrow<PlumeParameterCollection>(
                scene.Source(), scene.collection, [&](PlumeParameterCollection& value) noexcept {
                    return scene.Source()
                        .RemoveReferenceAt(scene.Source().OwnerAccess(), scene.collection,
                                           value.parameterObjects, 0)
                        .IsOk();
                }));
            break;
        }

        BatchLogs logs;
        LogInstallScope installed(logs.logs);
        auto made = scene.Layout();
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::CorruptData);
        // 값 byte 검사는 저장 형식 검사가 Error를 하나 더 낸다.
        CHECK(logs.WarningCount() == (kind == Break::ValueBytes ? 2u : 1u));
    }
}

// SameShape: 같은 자산 두 번은 같음, 기본값만 다르면 같음, 매개변수가 늘면 다름.
TEST(Plume_CollectionLayoutSameShape) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(FillMixed(scene));
    auto first = scene.Layout();
    auto second = scene.Layout();
    REQUIRE(first && second);
    CHECK(first.Value()->SameShape(*second.Value()));
    const float other = 9.0f;
    platform::MemoryCopy(scene.Collection().parameters[0].value.Data(), &other, sizeof(other));
    auto changed = scene.Layout();
    REQUIRE(static_cast<bool>(changed));
    CHECK(first.Value()->SameShape(*changed.Value()));
    CHECK(ReadFloat(changed.Value()->Defaults(), 0) == 9.0f);
    Scene larger;
    REQUIRE(larger.ready);
    REQUIRE(FillMixed(larger, true));
    auto grown = larger.Layout();
    REQUIRE(static_cast<bool>(grown));
    CHECK(!first.Value()->SameShape(*grown.Value()));
}

// 저장소 Set·Get 왕복(타입마다)과 position·double 원값.
TEST(Plume_CollectionStoreSetGet) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(FillEveryType(scene));
    SharedPtr<PlumeCollectionStore> made = scene.Store();
    REQUIRE(static_cast<bool>(made));
    PlumeCollectionStore& store = *made;
    Mat4 matrix;
    for (int32 index = 0; index < 16; ++index) {
        matrix.m[index] = static_cast<float>(index) + 0.5f;
    }

    REQUIRE(store.SetFloat("F", 1.5f).IsOk());
    REQUIRE(store.SetHalf("H", 0.25f).IsOk());
    REQUIRE(store.SetInt("I", -7).IsOk());
    REQUIRE(store.SetBool("B", true).IsOk());
    REQUIRE(store.SetVec2("V2", Vec2(1.0f, 2.0f)).IsOk());
    REQUIRE(store.SetVec3("V3", Vec3(1.0f, 2.0f, 3.0f)).IsOk());
    REQUIRE(store.SetVec4("V4", Vec4(1.0f, 2.0f, 3.0f, 4.0f)).IsOk());
    REQUIRE(store.SetColor("C", LinearColor(0.1f, 0.2f, 0.3f, 0.4f)).IsOk());
    REQUIRE(store.SetQuat("Q", Quat(0.0f, 0.0f, 0.0f, 1.0f)).IsOk());
    REQUIRE(store.SetMatrix("M", matrix).IsOk());
    REQUIRE(store.SetPosition("NPC.Weather.P", Vec3d(987654321.125, 2.0, -3.0)).IsOk());
    REQUIRE(store.SetDouble("d", 1.0e15 + 0.5).IsOk());
    CHECK(store.GetFloat("F").Value() == 1.5f);
    CHECK(store.GetHalf("H").Value() == 0.25f);
    CHECK(store.GetInt("I").Value() == -7);
    CHECK(store.GetBool("B").Value());
    CHECK(store.GetVec2("V2").Value() == Vec2(1.0f, 2.0f));
    CHECK(store.GetVec3("V3").Value() == Vec3(1.0f, 2.0f, 3.0f));
    CHECK(store.GetVec4("V4").Value() == Vec4(1.0f, 2.0f, 3.0f, 4.0f));
    CHECK(store.GetColor("C").Value() == LinearColor(0.1f, 0.2f, 0.3f, 0.4f));
    CHECK(store.GetQuat("Q").Value() == Quat(0.0f, 0.0f, 0.0f, 1.0f));
    CHECK(platform::MemoryEquals(store.GetMatrix("M").Value().m, matrix.m, sizeof(matrix.m)));
    CHECK(store.GetPosition("P").Value() == Vec3d(987654321.125, 2.0, -3.0));
    CHECK(store.GetDouble("D").Value() == 1.0e15 + 0.5);

    // bool은 VM 표현(참 −1)으로 든다.
    const PlumeCollectionLayoutEntry& flag =
        store.Layout().Entries()[static_cast<usize>(store.Layout().Find("B"))];
    int32 bits = 0;
    platform::MemoryCopy(&bits, store.Written().Data() + flag.offset, sizeof(bits));
    CHECK(bits == -1);
}

// NotFound·TypeMismatch와 이름마다 한 번 Warning. 값은 그대로다.
TEST(Plume_CollectionStoreErrors) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(FillMixed(scene));
    SharedPtr<PlumeCollectionStore> made = scene.Store();
    REQUIRE(static_cast<bool>(made));
    PlumeCollectionStore& store = *made;
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    CHECK(store.GetFloat("Missing").Error() == ErrorCode::NotFound);
    CHECK(store.SetFloat("missing", 1.0f).Error() == ErrorCode::NotFound);
    CHECK(logs.WarningCount() == 1);
    CHECK(store.SetInt("Strength", 3).Error() == ErrorCode::TypeMismatch);
    CHECK(store.GetVec3("Strength").Error() == ErrorCode::TypeMismatch);
    CHECK(logs.WarningCount() == 2);
    // 객체 매개변수는 값 Set·Get이 없다.
    CHECK(store.GetFloat("Look").Error() == ErrorCode::TypeMismatch);
    CHECK(store.GetDouble("Look").Error() == ErrorCode::TypeMismatch);
    CHECK(logs.WarningCount() == 3);
    const uint8 bytes[4] = {};
    CHECK(store.SetValue("Strength", PlumeTypes::Float, Span<const uint8>(bytes, 3)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(store.GetFloat("Strength").Value() == 2.5f);
    CHECK(!store.IsDirty());
    CHECK(store.ObjectAt(0) == scene.collection);
    CHECK(store.PortRuntimeAt(0) == nullptr);
}

// Publish: dirty일 때만 참이고 revision이 는다. published는 Set 뒤에도 옛 값이다.
TEST(Plume_CollectionStorePublish) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(FillMixed(scene));
    SharedPtr<PlumeCollectionStore> made = scene.Store();
    REQUIRE(static_cast<bool>(made));
    PlumeCollectionStore& store = *made;
    CHECK(store.Revision() == 1);
    CHECK(!store.IsDirty());
    CHECK(!store.Publish());
    CHECK(store.Revision() == 1);
    REQUIRE(store.SetFloat("Strength", 4.0f).IsOk());
    CHECK(store.IsDirty());
    CHECK(store.GetFloat("Strength").Value() == 4.0f);
    CHECK(ReadFloat(store.Written(), 0) == 4.0f);
    CHECK(ReadFloat(store.Published(), 0) == 2.5f);
    const uint8* published = store.Published().Data();
    CHECK(store.Publish());
    CHECK(store.Revision() == 2);
    CHECK(!store.IsDirty());
    CHECK(ReadFloat(store.Published(), 0) == 4.0f);
    CHECK(store.Published().Data() == published);
    CHECK(!store.Publish());
    CHECK(store.Revision() == 2);
}

// override 입히기: 맞는 것만 입히고 없는 이름·타입 다름은 Warning이다. 객체 수가 틀리면
// CorruptData이고 아무것도 바꾸지 않는다.
TEST(Plume_CollectionStoreOverrides) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(FillMixed(scene));
    PlumeParameterStore source;
    REQUIRE(source.AddParameter("NPC.Weather.Strength", PlumeTypes::Float));
    REQUIRE(source.AddParameter("NPC.Weather.Missing", PlumeTypes::Float));
    REQUIRE(source.AddParameter("NPC.Weather.Target", PlumeTypes::Float));
    REQUIRE(source.AddParameter("NPC.Weather.Look", PlumeTypes::Object));
    REQUIRE(source.SetFloat("NPC.Weather.Strength", 7.0f).IsOk());
    REQUIRE(source.SetFloat("NPC.Weather.Target", 1.0f).IsOk());
    REQUIRE(source.SetObject("NPC.Weather.Look", scene.package).IsOk());
    Array<PlumeStoredParameter> overrides(scene.env.allocator);
    Array<ObjectHandle> objects(scene.env.allocator);
    REQUIRE(SavePlumeParameters(source, scene.env.names, overrides, objects).IsOk());
    REQUIRE(objects.Size() == 1);

    {
        SharedPtr<PlumeCollectionStore> made = scene.Store();
        REQUIRE(static_cast<bool>(made));
        BatchLogs logs;
        LogInstallScope installed(logs.logs);
        CHECK(made->ApplyOverrides(overrides.View(), Span<const ObjectHandle>(), scene.env.names)
                  .Error() == ErrorCode::CorruptData);
        CHECK(!made->IsDirty());
        CHECK(made->GetFloat("Strength").Value() == 2.5f);
        CHECK(made->ObjectAt(0) == scene.collection);
    }

    SharedPtr<PlumeCollectionStore> made = scene.Store();
    REQUIRE(static_cast<bool>(made));
    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    REQUIRE(made->ApplyOverrides(overrides.View(), objects.View(), scene.env.names).IsOk());
    CHECK(logs.WarningCount() == 2);
    CHECK(made->IsDirty());
    CHECK(made->GetFloat("Strength").Value() == 7.0f);
    CHECK(made->GetPosition("Target").Value() == Vec3d(123456789.25, -5.5, 0.125));
    CHECK(made->ObjectAt(0) == scene.package);
    CHECK(made->Publish());
    CHECK(ReadFloat(made->Published(), 0) == 7.0f);
}

// 되돌리기: 같은 모양 layout의 기본값으로 돌아가고, 모양이 다르면 InvalidArgument다. 포트 실행
// 객체는 DataPort slot에만 둔다.
TEST(Plume_CollectionStoreReset) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(FillMixed(scene));
    SharedPtr<PlumeCollectionStore> made = scene.Store();
    REQUIRE(static_cast<bool>(made));
    REQUIRE(made->SetFloat("Strength", 4.0f).IsOk());
    REQUIRE(made->Publish());
    const float other = 6.0f;
    platform::MemoryCopy(scene.Collection().parameters[0].value.Data(), &other, sizeof(other));
    auto next = scene.Layout();
    REQUIRE(static_cast<bool>(next));
    REQUIRE(made->ResetToLayout(next.Value()).IsOk());
    CHECK(made->GetFloat("Strength").Value() == 6.0f);
    CHECK(made->IsDirty());
    CHECK(ReadFloat(made->Published(), 0) == 4.0f);
    CHECK(made->LayoutRef().Get() == next.Value().Get());

    Scene larger;
    REQUIRE(larger.ready);
    REQUIRE(FillMixed(larger, true));
    auto grown = larger.Layout();
    REQUIRE(static_cast<bool>(grown));
    CHECK(made->ResetToLayout(grown.Value()).Error() == ErrorCode::InvalidArgument);
    CHECK(made->ResetToLayout(SharedPtr<const PlumeCollectionLayout>()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(made->LayoutRef().Get() == next.Value().Get());
    CHECK(made->SetPortRuntime(0, UniquePtr<PlumePortRuntime>()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(
        PlumeCollectionStore::Create(scene.env.allocator, SharedPtr<const PlumeCollectionLayout>())
            .Error() == ErrorCode::InvalidArgument);
}

// World 없는 기본 저장소: 기본 인스턴스 override가 든 채 반영되어 있다. 다른 컬렉션의 인스턴스는
// 입히지 않는다. 수가 다르거나 null이면 InvalidArgument다.
TEST(Plume_CollectionMakeDefaultStores) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(FillMixed(scene));
    const ObjectHandle instance = asset_test::Make<Object>(
        scene.Source(), TypeIdOf<PlumeParameterCollectionInstance>(), scene.collection, "Default");
    REQUIRE(!instance.IsNull());
    REQUIRE(scene.SetRef(scene.collection, &PlumeParameterCollection::defaultInstance, instance));
    PlumeParameterStore source;
    REQUIRE(source.AddParameter("NPC.Weather.Strength", PlumeTypes::Float));
    REQUIRE(source.SetFloat("NPC.Weather.Strength", 8.0f).IsOk());
    Array<ObjectHandle> objects(scene.env.allocator);
    REQUIRE(SavePlumeParameters(
                source, scene.env.names,
                asset_test::Pointer<PlumeParameterCollectionInstance>(scene.Source(), instance)
                    ->overrides,
                objects)
                .IsOk());
    const PlumeParameterCollection* collections[] = {&scene.Collection()};
    const AssetId assets[] = {asset_test::FixedId(CollectionAssetId)};
    Array<SharedPtr<PlumeCollectionStore>> stores(scene.env.allocator);

    // 인스턴스가 이 컬렉션을 가리키지 않으면 Warning 하나와 컬렉션 기본값이다.
    {
        BatchLogs logs;
        LogInstallScope installed(logs.logs);
        REQUIRE(PlumeMakeCollectionStores(scene.env.allocator, collections, assets, scene.Source(),
                                          scene.Source().OwnerAccess(), scene.env.names, stores)
                    .IsOk());
        REQUIRE(stores.Size() == 1);
        CHECK(stores[0]->GetFloat("Strength").Value() == 2.5f);
        CHECK(logs.WarningCount() == 1);
    }

    REQUIRE(
        scene.SetRef(instance, &PlumeParameterCollectionInstance::collection, scene.collection));
    REQUIRE(PlumeMakeCollectionStores(scene.env.allocator, collections, assets, scene.Source(),
                                      scene.Source().OwnerAccess(), scene.env.names, stores)
                .IsOk());
    REQUIRE(stores.Size() == 1);
    CHECK(stores[0]->GetFloat("Strength").Value() == 8.0f);
    CHECK(!stores[0]->IsDirty());
    CHECK(stores[0]->Revision() == 2);
    CHECK(ReadFloat(stores[0]->Published(), 0) == 8.0f);
    // 자산 값은 그대로다.
    CHECK(ReadFloat(Span<const uint8>(scene.Collection().parameters[0].value.View()), 0) == 2.5f);

    CHECK(PlumeMakeCollectionStores(scene.env.allocator, collections, Span<const AssetId>(),
                                    scene.Source(), scene.Source().OwnerAccess(), scene.env.names,
                                    stores)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(stores.IsEmpty());
    const PlumeParameterCollection* empty[] = {nullptr};
    CHECK(PlumeMakeCollectionStores(scene.env.allocator, empty, assets, scene.Source(),
                                    scene.Source().OwnerAccess(), scene.env.names, stores)
              .Error() == ErrorCode::InvalidArgument);
}

// 읽기 풀이: 형식 매개변수마다 저장소 번호·offset·꼴. 수·asset이 다르면 InvalidArgument, 이름이
// 없거나 타입이 다르면 CorruptData와 Error다.
TEST(Plume_CollectionResolveReads) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(FillMixed(scene));
    SharedPtr<PlumeCollectionStore> store = scene.Store();
    REQUIRE(static_cast<bool>(store));
    HandData hand;
    const SharedPtr<PlumeCollectionStore> stores[] = {store};
    Array<PlumeCollectionRead> reads(scene.env.allocator);
    REQUIRE(PlumeResolveCollectionReads(hand.data, stores, "FX_Rain", reads).IsOk());
    REQUIRE(reads.Size() == 4);
    CHECK(reads[0].store == 0);
    CHECK(reads[0].offset == 0);
    CHECK(reads[0].form == PlumeCollectionValueForm::Plain);
    CHECK(reads[1].offset == 8);
    CHECK(reads[1].form == PlumeCollectionValueForm::Position);
    CHECK(reads[2].offset == 32);
    CHECK(reads[2].type == PlumeTypes::Half);
    CHECK(reads[3].offset == 40);
    CHECK(reads[3].objectSlot == -1);

    CHECK(PlumeResolveCollectionReads(hand.data, Span<const SharedPtr<PlumeCollectionStore>>(),
                                      "FX_Rain", reads)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(reads.IsEmpty());
    const SharedPtr<PlumeCollectionStore> empty[] = {SharedPtr<PlumeCollectionStore>()};
    CHECK(PlumeResolveCollectionReads(hand.data, empty, "FX_Rain", reads).Error() ==
          ErrorCode::InvalidArgument);
    hand.data.collections[0].asset = asset_test::FixedId(CollectionAssetId + 1);
    CHECK(PlumeResolveCollectionReads(hand.data, stores, "FX_Rain", reads).Error() ==
          ErrorCode::InvalidArgument);
    hand.data.collections[0].asset = asset_test::FixedId(CollectionAssetId);

    BatchLogs logs;
    LogInstallScope installed(logs.logs);
    hand.data.collectionParameters[0].type = PlumeTypes::Int;
    CHECK(PlumeResolveCollectionReads(hand.data, stores, "FX_Rain", reads).Error() ==
          ErrorCode::CorruptData);
    hand.data.collectionParameters[0].type = PlumeTypes::Float;
    hand.data.collectionParameters[3].name.Clear();
    REQUIRE(hand.data.collectionParameters[3].name.TryAppend("NPC.Weather.Nope").IsOk());
    CHECK(PlumeResolveCollectionReads(hand.data, stores, "FX_Rain", reads).Error() ==
          ErrorCode::CorruptData);
    CHECK(reads.IsEmpty());
    CHECK(logs.WarningCount() == 2);
    hand.data.collectionParameters[3].collection = 1;
    CHECK(PlumeResolveCollectionReads(hand.data, stores, "FX_Rain", reads).Error() ==
          ErrorCode::CorruptData);
}

// 입력 계획 Collection 근원: Plain·half는 저장소 값, position은 World 값 − tile 원점(tile을
// 바꾸면 값이 바뀜)이다. 반영 전 Set은 published를 읽는 동안 보이지 않는다. double은 스크립트가
// 읽지 못한다(TypeMismatch), 번호가 표 밖이면 CorruptData다.
TEST(Plume_CollectionInputPlanFill) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(FillMixed(scene));
    SharedPtr<PlumeCollectionStore> store = scene.Store();
    REQUIRE(static_cast<bool>(store));
    HandData hand;
    const SharedPtr<PlumeCollectionStore> stores[] = {store};
    Array<PlumeCollectionRead> reads(scene.env.allocator);
    REQUIRE(PlumeResolveCollectionReads(hand.data, stores, "FX_Rain", reads).IsOk());
    auto plan = PlumeScriptInputPlan::Build(hand.script, hand.data, 0);
    REQUIRE(static_cast<bool>(plan));
    uint32 uniforms[5] = {};
    PlumeCollectionSource source{store->Published()};
    PlumeScriptInputSources sources;
    sources.collections = Span<const PlumeCollectionSource>(&source, 1);
    sources.collectionReads = reads.View();
    sources.tileOrigin = Vec3d(100000.0, 0.0, 0.0);
    plan.Value().FillUniforms(uniforms, sources);
    CHECK(uniforms[0] == Bits(2.5f));
    CHECK(uniforms[1] == Bits(static_cast<float>(123456789.25 - 100000.0)));
    CHECK(uniforms[2] == Bits(-5.5f));
    CHECK(uniforms[3] == Bits(0.125f));
    CHECK(uniforms[4] == Bits(0.5f));

    sources.tileOrigin = Vec3d(123456000.0, -5.0, 0.0);
    plan.Value().FillUniforms(uniforms, sources);
    CHECK(uniforms[1] == Bits(789.25f));
    CHECK(uniforms[2] == Bits(-0.5f));

    // 반영 전 Set은 published에 없다.
    REQUIRE(store->SetFloat("Strength", 4.0f).IsOk());
    plan.Value().FillUniforms(uniforms, sources);
    CHECK(uniforms[0] == Bits(2.5f));
    REQUIRE(store->Publish());
    plan.Value().FillUniforms(uniforms, sources);
    CHECK(uniforms[0] == Bits(4.0f));

    // double 읽기는 TypeMismatch, 표 밖 번호는 CorruptData, 형식 표와 타입이 다르면 TypeMismatch.
    hand.script.uniforms[0].type = PlumeTypes::Double;
    hand.script.uniforms[0].source.index = 3;
    CHECK(PlumeScriptInputPlan::Build(hand.script, hand.data, 0).Error() ==
          ErrorCode::TypeMismatch);
    hand.script.uniforms[0].type = PlumeTypes::Float;
    hand.script.uniforms[0].source.index = 4;
    CHECK(PlumeScriptInputPlan::Build(hand.script, hand.data, 0).Error() == ErrorCode::CorruptData);
    hand.script.uniforms[0].source.index = 2;
    CHECK(PlumeScriptInputPlan::Build(hand.script, hand.data, 0).Error() ==
          ErrorCode::TypeMismatch);
}

// 시스템 override 검사(12.12.10절): 표 차례로 인스턴스 패키지 id를 고르고, 빈 원소·읽지 않는
// 컬렉션은 Warning 뒤 건너뛰며, collection 없음·같은 컬렉션 둘·자기 패키지의 에셋이 아님은
// InvalidArgument와 Error다.
TEST(Plume_CollectionCheckOverrides) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(FillMixed(scene));
    ObjectRegistry& registry = scene.Source();
    const ObjectAccessContext& access = registry.OwnerAccess();

    // 인스턴스 자산 둘(각자 패키지)과 읽지 않는 컬렉션 하나다.
    Array<RootRef<Package>> roots(scene.env.allocator);
    const auto package = [&](uint64 id) noexcept {
        auto made = NewPackage(registry, access, asset_test::FixedId(id), PackageKind::Editor);
        if (!made) {
            return ObjectHandle{};
        }

        const ObjectHandle handle = made.Value().Handle();
        return roots.TryPushBack(Move(made.Value())).IsOk() ? handle : ObjectHandle{};
    };
    const ObjectHandle firstPackage = package(0x9A10);
    const ObjectHandle secondPackage = package(0x9A11);
    const ObjectHandle otherPackage = package(0x9A12);
    REQUIRE(!firstPackage.IsNull() && !secondPackage.IsNull() && !otherPackage.IsNull());
    const TypeId instanceType = TypeIdOf<PlumeParameterCollectionInstance>();
    const ObjectHandle first = asset_test::Make<Asset>(registry, instanceType, firstPackage, "");
    const ObjectHandle second = asset_test::Make<Asset>(registry, instanceType, secondPackage, "");
    const ObjectHandle other =
        asset_test::Make<Asset>(registry, TypeIdOf<PlumeParameterCollection>(), otherPackage, "");
    const ObjectHandle inner =
        asset_test::Make<Object>(registry, instanceType, scene.collection, "Default");
    REQUIRE(!first.IsNull() && !second.IsNull() && !other.IsNull() && !inner.IsNull());
    REQUIRE(scene.SetRef(first, &PlumeParameterCollectionInstance::collection, scene.collection));
    REQUIRE(scene.SetRef(second, &PlumeParameterCollectionInstance::collection, scene.collection));
    REQUIRE(scene.SetRef(inner, &PlumeParameterCollectionInstance::collection, scene.collection));
    asset_test::Pointer<PlumeParameterCollection>(registry, other)->collectionNamespace =
        scene.Of("Rain");

    Array<PlumeCompiledCollectionData> table(scene.env.allocator);
    auto entry = table.TryEmplaceBack(scene.env.allocator);
    REQUIRE(static_cast<bool>(entry));
    entry.Value()->asset = asset_test::FixedId(CollectionPackageId);
    REQUIRE(entry.Value()->collectionNamespace.TryAppend("Weather").IsOk());
    Array<AssetId> chosen(scene.env.allocator);
    Array<PlumeCollectionOverrideIssue> issues(scene.env.allocator);
    using Kind = PlumeCollectionOverrideIssueKind;
    const auto check = [&](std::initializer_list<ObjectHandle> overrides) noexcept {
        return PlumeCheckCollectionOverrides(
            registry, access, scene.env.names,
            Span<const ObjectHandle>(overrides.begin(), overrides.size()), table.View(), "Sys",
            chosen, &issues);
    };

    // 빈 원소·읽지 않는 컬렉션의 인스턴스는 Warning 둘이고, 고른 것은 first 패키지 id다.
    const ObjectHandle rain = asset_test::Make<Asset>(registry, instanceType, package(0x9A13), "");
    REQUIRE(!rain.IsNull());
    REQUIRE(scene.SetRef(rain, &PlumeParameterCollectionInstance::collection, other));
    {
        BatchLogs logs;
        LogInstallScope installed(logs.logs);
        REQUIRE(check({ObjectHandle{}, rain, first}).IsOk());
        CHECK(logs.WarningCount() == 2);
    }

    REQUIRE(chosen.Size() == 1);
    CHECK(chosen[0] == asset_test::FixedId(0x9A10));
    REQUIRE(issues.Size() == 2);
    CHECK(issues[0].kind == Kind::Empty);
    CHECK(issues[0].index == 0);
    CHECK(issues[1].kind == Kind::NotRead);
    CHECK(issues[1].index == 1);

    // override가 없으면 자리는 빈 id다.
    REQUIRE(check({}).IsOk());
    REQUIRE(chosen.Size() == 1);
    CHECK(chosen[0].IsNull());
    CHECK(issues.IsEmpty());

    // 같은 컬렉션 둘·컬렉션 안 기본 인스턴스·collection 없음은 오류이고 out은 비어 있다.
    const ObjectHandle orphan =
        asset_test::Make<Asset>(registry, instanceType, package(0x9A14), "");
    REQUIRE(!orphan.IsNull());
    const struct {
        ObjectHandle a;
        ObjectHandle b;
        Kind kind;
        uint32 index;
    } failures[] = {{first, second, Kind::Duplicate, 1},
                    {inner, ObjectHandle{}, Kind::NotAsset, 0},
                    {orphan, ObjectHandle{}, Kind::NoCollection, 0}};
    for (const auto& failure : failures) {
        BatchLogs logs;
        LogInstallScope installed(logs.logs);
        const Result<void> result =
            failure.b.IsNull() ? check({failure.a}) : check({failure.a, failure.b});
        CHECK(result.Error() == ErrorCode::InvalidArgument);
        CHECK(chosen.IsEmpty());
        REQUIRE(!issues.IsEmpty());
        CHECK(issues.Last().kind == failure.kind);
        CHECK(issues.Last().index == failure.index);
        CHECK(logs.WarningCount() == 1);
    }
}

} // namespace plume_collection_store_tests_file
