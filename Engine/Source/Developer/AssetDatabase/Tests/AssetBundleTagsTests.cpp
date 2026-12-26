#include "../../../Runtime/AssetRuntime/Tests/AssetTestSupport.h"

#include <AssetDatabase/AssetBundleTags.h>
#include <AssetTestFixtures/BundleAssets.generated.h>
#include <AssetTestFixtures/BundleAssets.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/NFailAllocator.h>

// bundle 태그 수집 시험이다(Docs/Design/AssetSystem 10.2절 "A4e 구현 세부" — A4e2b): 지정자
// AssetBundles의 실효 bundle(경로 목록의 교집합 — 단일·배열·struct 사슬·Map 키·InstancedStruct
// 내용·PropertyBag 멤버), 지정 없음·null·EditorOnly 경로(필드·InstancedStruct)는 태그 없음, bundle
// 대상이 없는 타입은 순회하지 않음, 태그 형식(`Bundle.<이름>` = AssetId 표준 문자열, 같은 쌍 합침),
// 패키지의 하위 객체(EditorOnly 클래스의 부분 트리는 뺌), 할당 실패.
using namespace rocks;
namespace asset_bundle_tags_tests_file {

using namespace rocks::asset_test;
using asset_fixture::BundleAsset;
using asset_fixture::BundlePart;
using asset_fixture::BundleSlot;

namespace {

// 구성원 후보 에셋 id다(태그 값으로만 쓴다 — 대상 패키지는 없어도 된다).
constexpr uint64 PortraitId = 11;
constexpr uint64 LevelA = 12;
constexpr uint64 LevelB = 13;
constexpr uint64 IconId = 14;
constexpr uint64 AnyId = 15;
constexpr uint64 PlainId = 16;
constexpr uint64 WeightId = 17;
constexpr uint64 ExtraIcon = 18;
constexpr uint64 ExtraAny = 19;
constexpr uint64 EditorIcon = 20;
constexpr uint64 EditorSoft = 21;
constexpr uint64 BagArt = 22;
constexpr uint64 BagIcon = 23;
constexpr uint64 BagAny = 24;
constexpr uint64 ListArt = 25;
constexpr uint64 ListIcon = 26;
constexpr uint64 ListAny = 27;
constexpr uint64 TailId = 28;
constexpr uint64 EditorBagArt = 29;
constexpr uint64 EditorBagIcon = 30;
constexpr uint64 EditorBagAny = 31;
constexpr uint64 PartArt = 32;
constexpr uint64 PartSound = 33;
constexpr uint64 NestedArt = 34;
constexpr uint64 EditorPartArt = 35;
constexpr uint64 UnderEditorArt = 36;
// 묶음 서술 id의 상위 값이다(하위는 자리 번호).
constexpr uint64 BagDescIdHigh = 0x42554e42;

bool SetSoft(SoftObjectRef<Asset>& ref, uint64 id) noexcept {
    return static_cast<bool>(ref.TryAssign(FixedId(id), ""));
}

// bag에 Art(SoftObject = art)·Slot(Struct<BundleSlot> — icon, any) 멤버를 서술하고 채운다.
bool FillBundleBag(AssetEnv& env, PropertyBag& bag, uint64 artId = BagArt, uint64 iconId = BagIcon,
                   uint64 anyId = BagAny) noexcept {
    Allocator& objects = env.source->ObjectAllocator();
    Array<PropertyBagPropertyDesc> descs(env.allocator);
    const StringView names[] = {"Art", "Slot"};
    const PropertyBagPropertyType kinds[] = {PropertyBagPropertyType::SoftObject,
                                             PropertyBagPropertyType::Struct};
    const TypeId targets[] = {GeneratedType<Asset>::Id(), GeneratedType<BundleSlot>::Id()};
    for (usize index = 0; index < 2; ++index) {
        PropertyBagPropertyDesc desc(env.allocator);
        desc.id = Guid{BagDescIdHigh, index + 1};
        desc.valueType = kinds[index];
        desc.valueTypeId = targets[index];
        if (!desc.name.TryAssign(names[index]) || !descs.TryPushBack(Move(desc))) {
            return false;
        }
    }

    if (!bag.AddProperties(env.types, objects, descs.View())) {
        return false;
    }

    FieldValue art(env.allocator);
    art.kind = ValueKind::SoftObjectReference;
    art.guid = FixedId(artId).value;
    BundleSlot slot(objects);
    return bag.SetValue("Art", art) && SetSoft(slot.icon, iconId) && SetSoft(slot.any, anyId) &&
           bag.SetStruct("Slot", GeneratedType<BundleSlot>::Id(), &slot);
}

// 모든 칸을 채운 BundleAsset 장면이다.
struct BundleScene {
    explicit BundleScene(AssetEnv& sceneEnv) noexcept : env(sceneEnv) {
        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(), FixedId(1), PackageKind::Editor);
        if (!made) {
            return;
        }

        package = Move(made.Value());
        asset = Make<BundleAsset>(registry, GeneratedType<BundleAsset>::Id(), package.Handle(), "");
        BundleAsset* value = Pointer<BundleAsset>(registry, asset);
        if (value == nullptr) {
            return;
        }

        SoftObjectRef<Asset> levelA(registry.ObjectAllocator());
        SoftObjectRef<Asset> levelB(registry.ObjectAllocator());
        SoftObjectRef<Asset> weight(registry.ObjectAllocator());
        ready = SetSoft(value->portrait, PortraitId) && SetSoft(levelA, LevelA) &&
                SetSoft(levelB, LevelB) && value->levels.TryPushBack(Move(levelA)) &&
                value->levels.TryPushBack(Move(levelB)) && SetSoft(value->slot.icon, IconId) &&
                SetSoft(value->slot.any, AnyId) && SetSoft(value->plain, PlainId) &&
                SetSoft(weight, WeightId) && value->weights.Insert(Move(weight), int32{3}) &&
                value->extra.Emplace<BundleSlot>(env.types, registry.ObjectAllocator()) &&
                value->editorExtra.Emplace<BundleSlot>(env.types, registry.ObjectAllocator()) &&
                SetSoft(value->extra.Get<BundleSlot>()->icon, ExtraIcon) &&
                SetSoft(value->extra.Get<BundleSlot>()->any, ExtraAny) &&
                SetSoft(value->editorExtra.Get<BundleSlot>()->icon, EditorIcon) &&
                SetSoft(value->editorSoft, EditorSoft) && FillBundleBag(env, value->bagged) &&
                value->baggedList.TryEmplaceBack() &&
                FillBundleBag(env, value->baggedList[0], ListArt, ListIcon, ListAny) &&
                SetSoft(value->tail, TailId) &&
                FillBundleBag(env, value->editorBag, EditorBagArt, EditorBagIcon, EditorBagAny);
    }

    Result<void> Collect(Allocator& allocator, AssetTagSink& sink) noexcept {
        ObjectRegistry& registry = *env.source;
        return CollectAssetBundleTags(registry, registry.OwnerAccess(), asset, allocator, sink);
    }

    AssetEnv& env;
    RootRef<Package> package;
    ObjectHandle asset{};
    bool ready = false;
};

// outer 아래에 BundlePart를 만들고 art·sound(0이면 비움)를 채운다. 실패하면 null handle이다.
ObjectHandle AddPart(ObjectRegistry& registry, ObjectHandle outer, StringView name, uint64 art,
                     uint64 sound = 0) noexcept {
    const ObjectHandle part =
        Make<BundlePart>(registry, GeneratedType<BundlePart>::Id(), outer, name);
    BundlePart* value = Pointer<BundlePart>(registry, part);
    if (value == nullptr || !SetSoft(value->art, art) ||
        (sound != 0 && !SetSoft(value->sound, sound))) {
        return ObjectHandle{};
    }

    return part;
}

// sink에 (Bundle.<name>, id 표준 문자열) 태그가 있는지다.
bool HasTag(const AssetTagSink& sink, StringView name, uint64 id) noexcept {
    char key[64] = {};
    char value[64] = {};
    FixedStringBuilder keyText{Span<char>(key)};
    FixedStringBuilder valueText{Span<char>(value)};
    if (!keyText.TryAppendFormat("{}{}", AssetBundleTagPrefix, name) ||
        !valueText.TryAppendFormat("{}", FixedId(id))) {
        return false;
    }

    for (const PackageTag& tag : sink.Tags()) {
        if (tag.key.View() == keyText.View() && tag.value.View() == valueText.View()) {
            return true;
        }
    }

    return false;
}

// id를 값으로 가진 태그가 하나라도 있는지다.
bool HasMember(const AssetTagSink& sink, uint64 id) noexcept {
    char value[64] = {};
    FixedStringBuilder valueText{Span<char>(value)};
    if (!valueText.TryAppendFormat("{}", FixedId(id))) {
        return true;
    }

    for (const PackageTag& tag : sink.Tags()) {
        if (tag.value.View() == valueText.View()) {
            return true;
        }
    }

    return false;
}

} // namespace

// 실효 bundle: portrait {UI, Game}, levels {Game}, slot.icon {UI,Game}∩{UI} = {UI}, slot.any {UI},
// weights 키 {Audio}, extra 내용 icon {UI,Game}∩{Game} = {Game}·any {Game}. plain(지정 없음)·
// bagged 멤버 Art {Game}·Slot.icon {UI,Game}∩{Game} = {Game}·Slot.any {Game}(리플렉션 B9n4a).
// baggedList 원소 묶음도 같은 {Game} 3개, 묶음 뒤 목록 필드 tail은 {UI}만이다(묶음 단계가 남으면
// Game이 섞인다). editorExtra·editorSoft·editorBag(EditorOnly 경로)은 태그가 없다. 태그는 16개다.
TEST(AssetBundleTags_EffectiveBundles) {
    AssetEnv env;
    REQUIRE(env.Ready());
    BundleScene scene(env);
    REQUIRE(scene.ready);
    AssetTagSink sink(env.allocator);
    REQUIRE(scene.Collect(env.allocator, sink));
    CHECK(HasTag(sink, "UI", PortraitId) && HasTag(sink, "Game", PortraitId));
    CHECK(HasTag(sink, "Game", LevelA) && HasTag(sink, "Game", LevelB) &&
          !HasTag(sink, "UI", LevelA));
    CHECK(HasTag(sink, "UI", IconId) && !HasTag(sink, "Game", IconId));
    CHECK(HasTag(sink, "UI", AnyId) && !HasTag(sink, "Game", AnyId));
    CHECK(HasTag(sink, "Audio", WeightId));
    CHECK(HasTag(sink, "Game", ExtraIcon) && !HasTag(sink, "UI", ExtraIcon));
    CHECK(HasTag(sink, "Game", ExtraAny));
    CHECK(HasTag(sink, "Game", BagArt) && !HasTag(sink, "UI", BagArt));
    CHECK(HasTag(sink, "Game", BagIcon) && !HasTag(sink, "UI", BagIcon));
    CHECK(HasTag(sink, "Game", BagAny));
    CHECK(HasTag(sink, "Game", ListArt) && HasTag(sink, "Game", ListIcon) &&
          HasTag(sink, "Game", ListAny) && !HasTag(sink, "UI", ListIcon));
    CHECK(HasTag(sink, "UI", TailId) && !HasTag(sink, "Game", TailId));
    CHECK(!HasMember(sink, EditorBagArt) && !HasMember(sink, EditorBagIcon) &&
          !HasMember(sink, EditorBagAny));
    CHECK(!HasMember(sink, PlainId) && !HasMember(sink, EditorIcon) &&
          !HasMember(sink, EditorSoft));
    CHECK(sink.Tags().Size() == 16);

    // 같은 쌍은 합친다(두 번 모아도 그대로).
    REQUIRE(scene.Collect(env.allocator, sink));
    CHECK(sink.Tags().Size() == 16);

    // 빈 묶음(멤버 0개)은 태그를 내지 않고, 뒤 필드 tail의 목록도 그대로다.
    BundleAsset* value = Pointer<BundleAsset>(*env.source, scene.asset);
    REQUIRE(value != nullptr);
    value->bagged.Reset();
    value->baggedList[0].Reset();
    AssetTagSink emptied(env.allocator);
    REQUIRE(scene.Collect(env.allocator, emptied));
    CHECK(!HasMember(emptied, BagArt) && !HasMember(emptied, ListArt));
    CHECK(HasTag(emptied, "UI", TailId) && !HasTag(emptied, "Game", TailId));
    CHECK(emptied.Tags().Size() == 10);
}

// 묶음 복제 문맥의 sink는 함께 복사한 구성원을 사본 id로 낸다(7.1절 26 A2k). 표에 없는 구성원은
// 그대로다.
TEST(AssetBundleTags_RemapsGroupCopies) {
    constexpr uint64 SceneId = 1;
    constexpr uint64 SceneCopyId = 41;
    constexpr uint64 PortraitCopyId = 42;
    AssetEnv env;
    REQUIRE(env.Ready());
    BundleScene scene(env);
    REQUIRE(scene.ready);
    const PackageAssetRemap remap[] = {{FixedId(PortraitId), FixedId(PortraitCopyId)}};
    AssetTagSink sink(env.allocator, FixedId(SceneId), FixedId(SceneCopyId), remap);
    REQUIRE(scene.Collect(env.allocator, sink));
    CHECK(HasTag(sink, "UI", PortraitCopyId) && HasTag(sink, "Game", PortraitCopyId));
    CHECK(!HasMember(sink, PortraitId));
    CHECK(HasTag(sink, "Game", LevelA) && HasTag(sink, "Game", LevelB));
}

// null 참조는 태그가 없고, 교집합이 비면 태그가 없다(icon을 비우고 바깥 slot 목록과 겹치지 않는
// 경우는 fixture로 만들 수 없어 extra 내용의 any를 null로 둔다). bundle 대상이 없는 타입(TestAsset
// — 목록도 InstancedStruct도 없다)은 순회하지 않는다.
TEST(AssetBundleTags_NullAndSkippedTypes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    BundleScene scene(env);
    REQUIRE(scene.ready);
    ObjectRegistry& registry = *env.source;
    BundleAsset* value = Pointer<BundleAsset>(registry, scene.asset);
    REQUIRE(value != nullptr);
    REQUIRE(value->portrait.TryAssign(AssetId{}, ""));
    REQUIRE(value->extra.Get<BundleSlot>()->any.TryAssign(AssetId{}, ""));
    AssetTagSink sink(env.allocator);
    REQUIRE(scene.Collect(env.allocator, sink));
    CHECK(!HasMember(sink, PortraitId) && !HasMember(sink, ExtraAny) && HasTag(sink, "UI", IconId));
    CHECK(sink.Tags().Size() == 13);

    auto other = NewPackage(registry, registry.OwnerAccess(), FixedId(2), PackageKind::Editor);
    REQUIRE(other);
    const ObjectHandle plain =
        Make<TestAsset>(registry, TestAssetType(), other.Value().Handle(), "");
    REQUIRE(!plain.IsNull());
    REQUIRE(Pointer<TestAsset>(registry, plain)->soft.TryAssign(FixedId(PlainId), ""));
    AssetTagSink none(env.allocator);
    REQUIRE(CollectAssetBundleTags(registry, registry.OwnerAccess(), plain, env.allocator, none));
    CHECK(none.Tags().Size() == 0);
}

// 목록 없는 PropertyBag 필드(리플렉션 B9n4a)도 bundle 대상 타입이다: 배치 struct 멤버 Slot의
// icon은 자기 목록 {UI, Game}이 실효 bundle이고, 목록 없는 any와 SoftObject 멤버 Art는 태그가 없다.
TEST(AssetBundleTags_UnlistedBagMembers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ObjectRegistry& registry = *env.source;
    auto package = NewPackage(registry, registry.OwnerAccess(), FixedId(3), PackageKind::Editor);
    REQUIRE(package);
    const ObjectHandle asset = Make<asset_fixture::BagBundleAsset>(
        registry, GeneratedType<asset_fixture::BagBundleAsset>::Id(), package.Value().Handle(), "");
    auto* value = Pointer<asset_fixture::BagBundleAsset>(registry, asset);
    REQUIRE(value != nullptr);
    REQUIRE(FillBundleBag(env, value->bag));
    AssetTagSink sink(env.allocator);
    REQUIRE(CollectAssetBundleTags(registry, registry.OwnerAccess(), asset, env.allocator, sink));
    CHECK(HasTag(sink, "UI", BagIcon) && HasTag(sink, "Game", BagIcon));
    CHECK(!HasMember(sink, BagAny) && !HasMember(sink, BagArt));
    CHECK(sink.Tags().Size() == 2);
}

// 패키지 수집(Docs/Design/ModularGameplay 6.2절): 대표 에셋에 하위 객체와 그 아래 객체의 태그를
// 더한다. EditorOnly 클래스의 객체는 자신도, 그 아래의 보통 객체도 빠지고, 그 뒤의 형제는 다시
// 본다. 하나짜리 수집은 하위 객체를 보지 않는다. 할당은 어디서 실패해도 OutOfMemory다.
TEST(AssetBundleTags_PackageSubobjects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    BundleScene scene(env);
    REQUIRE(scene.ready);
    ObjectRegistry& registry = *env.source;
    const ObjectHandle part = AddPart(registry, scene.asset, "Part", PartArt, PartSound);
    REQUIRE(!part.IsNull());
    REQUIRE(!AddPart(registry, part, "Nested", NestedArt).IsNull());
    const ObjectHandle editorPart = Make<asset_fixture::EditorBundlePart>(
        registry, GeneratedType<asset_fixture::EditorBundlePart>::Id(), scene.asset, "EditorPart");
    auto* editorValue = Pointer<asset_fixture::EditorBundlePart>(registry, editorPart);
    REQUIRE(editorValue != nullptr);
    REQUIRE(SetSoft(editorValue->art, EditorPartArt));
    REQUIRE(!AddPart(registry, editorPart, "Under", UnderEditorArt).IsNull());
    // 대표와 같은 구성원은 합쳐진다.
    REQUIRE(!AddPart(registry, scene.asset, "Same", PortraitId).IsNull());

    AssetTagSink alone(env.allocator);
    REQUIRE(scene.Collect(env.allocator, alone));
    CHECK(alone.Tags().Size() == 16 && !HasMember(alone, PartArt));

    AssetTagSink sink(env.allocator);
    REQUIRE(CollectPackageBundleTags(registry, registry.OwnerAccess(), scene.package.Handle(),
                                     env.allocator, sink));
    CHECK(HasTag(sink, "Game", PartArt) && HasTag(sink, "Audio", PartSound) &&
          !HasTag(sink, "Audio", PartArt));
    CHECK(HasTag(sink, "Game", NestedArt));
    CHECK(!HasMember(sink, EditorPartArt) && !HasMember(sink, UnderEditorArt));
    CHECK(HasTag(sink, "UI", PortraitId) && HasTag(sink, "Game", PortraitId));
    CHECK(sink.Tags().Size() == 19);

    AssetTagSink stale(env.allocator);
    CHECK(!CollectPackageBundleTags(registry, registry.OwnerAccess(), ObjectHandle{}, env.allocator,
                                    stale));

    // 상한은 무한 반복을 막는 장치다.
    constexpr uint64 MaxAttempts = 10000;
    bool succeeded = false;
    for (uint64 failAt = 1; !succeeded && failAt < MaxAttempts; ++failAt) {
        test::NFailAllocator failing(env.allocator);
        failing.FailOnAttempt(failAt);
        AssetTagSink partial(failing);
        auto collected = CollectPackageBundleTags(registry, registry.OwnerAccess(),
                                                  scene.package.Handle(), failing, partial);
        succeeded = static_cast<bool>(collected);
        CHECK(succeeded ? partial.Tags().Size() == 19
                        : collected.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(succeeded);
}

// 오류: 사라진 객체는 타입 조회 오류, 할당 실패는 모든 지점에서 OutOfMemory(다 지나면 기준과 같다).
TEST(AssetBundleTags_Failures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    BundleScene scene(env);
    REQUIRE(scene.ready);
    ObjectRegistry& registry = *env.source;
    AssetTagSink stale(env.allocator);
    CHECK(!CollectAssetBundleTags(registry, registry.OwnerAccess(), ObjectHandle{}, env.allocator,
                                  stale));

    // 상한은 무한 반복을 막는 장치다(이 장면의 할당은 수십 번이다).
    constexpr uint64 MaxAttempts = 10000;
    bool succeeded = false;
    for (uint64 failAt = 1; !succeeded && failAt < MaxAttempts; ++failAt) {
        test::NFailAllocator failing(env.allocator);
        failing.FailOnAttempt(failAt);
        AssetTagSink sink(failing);
        auto collected = scene.Collect(failing, sink);
        if (collected) {
            succeeded = true;
            CHECK(sink.Tags().Size() == 16);
        } else {
            CHECK(collected.Error() == ErrorCode::OutOfMemory);
        }
    }

    CHECK(succeeded);
}

} // namespace asset_bundle_tags_tests_file
