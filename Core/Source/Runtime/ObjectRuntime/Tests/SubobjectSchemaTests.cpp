#include <ReflectionTestFixtures/StructFixture.generated.h>
#include <ReflectionTestFixtures/SubobjectFixture.generated.h>
#include <ReflectionTestFixtures/ValidateFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// 선언 subobject 표의 생성·등록 시험이다(Docs/Design/Prefab 10.2·10.8절 PF1a): MetaCompiler가 낸
// 펼친 표(base 표 + 자기 항목, 자기 Root가 맨 앞)·소유 구조 지정자·연산표, 그리고 등록 검사(표
// 모양·base 앞부분·지정자 상속·연산표 일치·상한·struct 거부·상속 항목 형 교체 — 16.40절)다.
using namespace rocks;
using reflection_fixture::SubobjectOwner;
using reflection_fixture::SubobjectOwnerChild;
using reflection_fixture::SubobjectPart;
using reflection_fixture::SubobjectScenePart;

namespace subobject_schema_tests_file {

namespace {

// 별칭 등록용 TypeId다(원본 스키마를 복사해 다른 ID로 등록한다 — 도구 이름은 비운다).
constexpr TypeId AliasType{0x5355424F424A4543ULL, 1};
constexpr TypeId AliasChildType{0x5355424F424A4543ULL, 2};
constexpr TypeId AliasGrandChildType{0x5355424F424A4543ULL, 3};

Guid FieldIdOf(const TypeSchema& schema, const char* name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == StringView(name)) {
            return field.id;
        }
    }

    return Guid{};
}

bool RegisterParts(TypeRegistry& types) noexcept {
    return GeneratedType<SubobjectPart>::Register(types) &&
           GeneratedType<SubobjectScenePart>::Register(types);
}

// 원본 스키마의 별칭이다(id·도구 이름만 바꾼다).
TypeSchema Alias(const TypeSchema& schema, TypeId id) noexcept {
    TypeSchema alias = schema;
    alias.id = id;
    alias.toolName = {};
    return alias;
}

// 시험 준비(부품 등록) 실패를 나타내는 값이다(등록 검사가 내지 않는 오류).
constexpr ErrorCode SetupFailed = ErrorCode::WrongContext;

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

} // namespace

TEST(DefaultSubobject_TableGeneratedWithStableGuid) {
    const TypeSchema& owner = GeneratedType<SubobjectOwner>::Schema();
    REQUIRE(owner.subobjects.Size() == 3);
    // 자기 Root가 맨 앞, 나머지는 선언 순서. ID는 소유 필드의 FieldId(= SubobjectGuid)다.
    CHECK(owner.subobjects[0].id == FieldIdOf(owner, "body"));
    CHECK(owner.subobjects[1].id == FieldIdOf(owner, "arm"));
    CHECK(owner.subobjects[2].id == FieldIdOf(owner, "plain"));
    CHECK(owner.subobjects[0].flags == static_cast<uint32>(SubobjectFlags::Root));
    CHECK(owner.subobjects[0].attachParent == -1);
    CHECK(owner.subobjects[1].attachParent == 0);
    CHECK(owner.subobjects[2].attachParent == -1);
    CHECK(owner.subobjects[0].type == TypeIdOf<SubobjectScenePart>());
    CHECK(owner.subobjects[2].type == TypeIdOf<SubobjectPart>());
    CHECK(owner.subobjectListField == FieldIdOf(owner, "parts"));
    CHECK(owner.subobjectRootField == FieldIdOf(owner, "root"));
    CHECK(owner.subobjectAttachField == Guid{});
    // 소유 필드는 암묵 ReadOnly다.
    for (const FieldSchema& field : owner.fields) {
        if (field.id == owner.subobjects[0].id) {
            CHECK(HasFlag(field.flags, FieldFlags::ReadOnly));
        }
    }

    // 파생은 base 표를 앞부분으로 그대로 싣고 지정자를 이어받는다. hand는 도구 이름(Name)이 객체
    // 이름이고 Root에 붙는다.
    const TypeSchema& child = GeneratedType<SubobjectOwnerChild>::Schema();
    REQUIRE(child.subobjects.Size() == 4);
    for (usize index = 0; index < owner.subobjects.Size(); ++index) {
        CHECK(child.subobjects[index].id == owner.subobjects[index].id);
        CHECK(child.subobjects[index].attachParent == owner.subobjects[index].attachParent);
    }

    CHECK(child.subobjects[3].id == FieldIdOf(child, "hand_"));
    CHECK(child.subobjects[3].attachParent == 0);
    CHECK(child.subobjectListField == owner.subobjectListField);
    CHECK(child.subobjectRootField == owner.subobjectRootField);
    const TypeSchema& scene = GeneratedType<SubobjectScenePart>::Schema();
    CHECK(scene.subobjectAttachField == FieldIdOf(scene, "parent"));
    CHECK(scene.subobjects.Size() == 0);

    // 연산표: 표와 같은 수·순서, 자기 hook만.
    const RuntimeTypeOps ownerOps = GeneratedType<SubobjectOwner>::Ops();
    REQUIRE(ownerOps.subobjects.Size() == 3);
    CHECK(ownerOps.subobjects[1].id == owner.subobjects[1].id);
    CHECK(ownerOps.subobjects[1].field != nullptr);
    CHECK(ownerOps.initSubobjectDefaults == &SubobjectOwner::InitSubobjectDefaults);
    const RuntimeTypeOps childOps = GeneratedType<SubobjectOwnerChild>::Ops();
    CHECK(childOps.subobjects.Size() == 4);
    CHECK(childOps.initSubobjectDefaults == &SubobjectOwnerChild::InitSubobjectDefaults);
}

TEST(DefaultSubobject_RegistrationKeepsTable) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterParts(types));
    REQUIRE(GeneratedType<SubobjectOwner>::Register(types));
    REQUIRE(GeneratedType<SubobjectOwnerChild>::Register(types));
    auto lease = types.Acquire(TypeIdOf<SubobjectOwnerChild>());
    REQUIRE(lease.IsOk());
    const TypeSchema& registered = lease.Value().Schema();
    REQUIRE(registered.subobjects.Size() == 4);
    CHECK(registered.subobjects[3].id ==
          GeneratedType<SubobjectOwnerChild>::Schema().subobjects[3].id);
    CHECK(registered.subobjectListField ==
          GeneratedType<SubobjectOwner>::Schema().subobjectListField);
    // 등록 복사본은 입력 배열을 빌리지 않는다.
    CHECK(registered.subobjects.Data() !=
          GeneratedType<SubobjectOwnerChild>::Schema().subobjects.Data());
}

TEST(DefaultSubobject_RegistrationRejectsMalformedTables) {
    SystemAllocator allocator;
    const TypeSchema& owner = GeneratedType<SubobjectOwner>::Schema();
    SubobjectSchema entries[3] = {owner.subobjects[0], owner.subobjects[1], owner.subobjects[2]};
    const auto attempt = [&](const TypeSchema& schema, RuntimeTypeOps ops) noexcept {
        TypeRegistry types(allocator);
        if (!RegisterParts(types)) {
            return SetupFailed;
        }

        return ErrorOf(types.Register(schema, Move(ops)));
    };

    // 손대지 않은 별칭은 받는다(아래 실패가 별칭 자체 때문이 아니다).
    CHECK(attempt(Alias(owner, AliasType), GeneratedType<SubobjectOwner>::Ops()) ==
          ErrorCode::None);

    // 부착 부모가 앞쪽 항목이 아니다.
    entries[1].attachParent = 2;
    TypeSchema forward = Alias(owner, AliasType);
    forward.subobjects = Span<const SubobjectSchema>(entries, 3);
    CHECK(attempt(forward, GeneratedType<SubobjectOwner>::Ops()) == ErrorCode::InvalidArgument);
    entries[1] = owner.subobjects[1];

    // Root 둘.
    entries[2].flags = static_cast<uint32>(SubobjectFlags::Root);
    TypeSchema twoRoots = Alias(owner, AliasType);
    twoRoots.subobjects = Span<const SubobjectSchema>(entries, 3);
    CHECK(attempt(twoRoots, GeneratedType<SubobjectOwner>::Ops()) == ErrorCode::InvalidArgument);
    entries[2] = owner.subobjects[2];

    // 항목 ID가 이 타입의 ObjectRef 필드가 아니다(소유 목록 필드).
    entries[2].id = owner.subobjectListField;
    TypeSchema notOwnerField = Alias(owner, AliasType);
    notOwnerField.subobjects = Span<const SubobjectSchema>(entries, 3);
    CHECK(attempt(notOwnerField, GeneratedType<SubobjectOwner>::Ops()) ==
          ErrorCode::InvalidArgument);
    entries[2] = owner.subobjects[2];

    // 같은 ID 둘.
    entries[2].id = entries[1].id;
    entries[2].type = entries[1].type;
    TypeSchema duplicate = Alias(owner, AliasType);
    duplicate.subobjects = Span<const SubobjectSchema>(entries, 3);
    RuntimeTypeOps duplicateOps = GeneratedType<SubobjectOwner>::Ops();
    RuntimeSubobjectOps duplicateEntries[3] = {
        duplicateOps.subobjects[0], duplicateOps.subobjects[1], duplicateOps.subobjects[1]};
    duplicateOps.subobjects = Span<const RuntimeSubobjectOps>(duplicateEntries, 3);
    CHECK(attempt(duplicate, Move(duplicateOps)) == ErrorCode::AlreadyExists);
    entries[2] = owner.subobjects[2];

    // 연산표 수가 표와 다르다.
    RuntimeTypeOps shortOps = GeneratedType<SubobjectOwner>::Ops();
    shortOps.subobjects = Span<const RuntimeSubobjectOps>(shortOps.subobjects.Data(), 2);
    CHECK(attempt(Alias(owner, AliasType), Move(shortOps)) == ErrorCode::InvalidArgument);

    // 소유 목록 지정자가 없는데 표가 있다.
    TypeSchema noList = Alias(owner, AliasType);
    noList.subobjectListField = Guid{};
    CHECK(attempt(noList, GeneratedType<SubobjectOwner>::Ops()) == ErrorCode::InvalidArgument);

    // 지정자 필드의 종류가 다르다(root 필드를 소유 목록으로).
    TypeSchema wrongList = Alias(owner, AliasType);
    wrongList.subobjectListField = owner.subobjectRootField;
    CHECK(attempt(wrongList, GeneratedType<SubobjectOwner>::Ops()) == ErrorCode::InvalidArgument);
}

TEST(DefaultSubobject_RegistrationChecksBasePrefix) {
    SystemAllocator allocator;
    const TypeSchema& child = GeneratedType<SubobjectOwnerChild>::Schema();
    const RuntimeTypeOps childOps = GeneratedType<SubobjectOwnerChild>::Ops();
    // 표와 연산표를 같은 순서로 골라 파생 별칭을 등록한다(연산표 불일치가 먼저 걸리지 않게).
    const auto attempt = [&](Span<const usize> picks, Span<const int32> parents) noexcept {
        SubobjectSchema entries[4];
        RuntimeSubobjectOps entryOps[4];
        for (usize index = 0; index < picks.Size(); ++index) {
            entries[index] = child.subobjects[picks[index]];
            entries[index].attachParent = parents[index];
            entryOps[index] = childOps.subobjects[picks[index]];
        }

        TypeSchema schema = Alias(child, AliasChildType);
        schema.subobjects = Span<const SubobjectSchema>(entries, picks.Size());
        RuntimeTypeOps ops = GeneratedType<SubobjectOwnerChild>::Ops();
        ops.subobjects = Span<const RuntimeSubobjectOps>(entryOps, picks.Size());
        TypeRegistry types(allocator);
        if (!RegisterParts(types) || !GeneratedType<SubobjectOwner>::Register(types)) {
            return SetupFailed;
        }

        return ErrorOf(types.Register(schema, Move(ops)));
    };

    // 그대로(body·arm·plain·hand)는 받는다.
    const usize same[] = {0, 1, 2, 3};
    const int32 sameParents[] = {-1, 0, -1, 0};
    CHECK(attempt(same, sameParents) == ErrorCode::None);

    // base 항목 순서를 바꾼 파생 표(arm·body·plain·hand).
    const usize swapped[] = {1, 0, 2, 3};
    const int32 swappedParents[] = {-1, -1, -1, 1};
    CHECK(attempt(swapped, swappedParents) == ErrorCode::TypeMismatch);

    // base 항목 하나를 뺀 파생 표(body·arm·hand).
    const usize dropped[] = {0, 1, 3};
    const int32 droppedParents[] = {-1, 0, 0};
    CHECK(attempt(dropped, droppedParents) == ErrorCode::TypeMismatch);
}

TEST(DefaultSubobject_RegistrationLimitAndSpecifierInheritance) {
    SystemAllocator allocator;
    const TypeSchema& owner = GeneratedType<SubobjectOwner>::Schema();
    const TypeSchema& child = GeneratedType<SubobjectOwnerChild>::Schema();

    // 표가 MaxClassSubobjects를 넘으면 CapacityExceeded다(모양 검사보다 먼저).
    {
        static SubobjectSchema many[MaxClassSubobjects + 1];
        for (SubobjectSchema& entry : many) {
            entry = owner.subobjects[2];
        }

        TypeRegistry types(allocator);
        REQUIRE(RegisterParts(types));
        TypeSchema schema = Alias(owner, AliasType);
        schema.subobjects = Span<const SubobjectSchema>(many, MaxClassSubobjects + 1);
        CHECK(ErrorOf(types.Register(schema, GeneratedType<SubobjectOwner>::Ops())) ==
              ErrorCode::CapacityExceeded);
    }

    // base가 정한 소유 구조 지정자는 파생이 같은 값으로 이어받아야 한다. base 별칭은 표 없이 root
    // 지정자만 두고, 파생 별칭은 그 지정자를 지우면 TypeMismatch, 그대로 두면 받는다.
    const auto attempt = [&](bool keepRoot) noexcept {
        TypeRegistry types(allocator);
        if (!RegisterParts(types)) {
            return SetupFailed;
        }

        TypeSchema base = Alias(owner, AliasType);
        base.subobjects = {};
        RuntimeTypeOps baseOps = GeneratedType<SubobjectOwner>::Ops();
        baseOps.subobjects = {};
        if (!types.Register(base, Move(baseOps))) {
            return SetupFailed;
        }

        TypeSchema derived = Alias(child, AliasChildType);
        derived.baseType = AliasType;
        derived.subobjects = {};
        if (!keepRoot) {
            derived.subobjectRootField = Guid{};
        }

        RuntimeTypeOps derivedOps = GeneratedType<SubobjectOwnerChild>::Ops();
        derivedOps.subobjects = {};
        return ErrorOf(types.Register(derived, Move(derivedOps)));
    };
    CHECK(attempt(true) == ErrorCode::None);
    CHECK(attempt(false) == ErrorCode::TypeMismatch);
}

// 상속 항목의 형 교체(Docs/Design/Prefab 16.40절 SC2·16.40.4): 파생 표는 base 항목 형의 엄격한
// 파생으로만 형을 바꾼다. 교체 형이 등록되지 않았으면 NotFound, 파생이 아니면(형제·base 방향·다른
// 사슬) TypeMismatch다. 항목 형만 다른 두 revision은 배치가 다르다.
TEST(DefaultSubobject_RegistrationAllowsDerivedReplacement) {
    SystemAllocator allocator;
    const TypeSchema& child = GeneratedType<SubobjectOwnerChild>::Schema();
    // plain은 SubobjectPart, body(Root)는 SubobjectScenePart 항목이다.
    constexpr usize BodyIndex = 0;
    constexpr usize PlainIndex = 2;
    const auto attempt = [&](usize index, TypeId replacement, bool registerLabeled) noexcept {
        TypeRegistry types(allocator);
        if (!RegisterParts(types) || !GeneratedType<SubobjectOwner>::Register(types) ||
            (registerLabeled &&
             (!GeneratedType<reflection_fixture::ValidRange>::Register(types) ||
              !GeneratedType<reflection_fixture::SubobjectLabeledPart>::Register(types)))) {
            return SetupFailed;
        }

        SubobjectSchema entries[4] = {child.subobjects[0], child.subobjects[1], child.subobjects[2],
                                      child.subobjects[3]};
        entries[index].type = replacement;
        TypeSchema schema = Alias(child, AliasChildType);
        schema.subobjects = Span<const SubobjectSchema>(entries, 4);
        return ErrorOf(types.Register(schema, GeneratedType<SubobjectOwnerChild>::Ops()));
    };
    const TypeId labeled = TypeIdOf<reflection_fixture::SubobjectLabeledPart>();

    // SubobjectPart → 파생 SubobjectLabeledPart는 받는다.
    CHECK(attempt(PlainIndex, labeled, true) == ErrorCode::None);
    // 교체 형이 아직 등록되지 않았다(파생 아님보다 먼저 판정).
    CHECK(attempt(PlainIndex, labeled, false) == ErrorCode::NotFound);
    // Part 사슬이 아닌 클래스.
    CHECK(attempt(PlainIndex, TypeIdOf<SubobjectOwner>(), true) == ErrorCode::TypeMismatch);
    // base 방향(SubobjectScenePart → SubobjectPart)과 형제(SubobjectLabeledPart).
    CHECK(attempt(BodyIndex, TypeIdOf<SubobjectPart>(), true) == ErrorCode::TypeMismatch);
    CHECK(attempt(BodyIndex, labeled, true) == ErrorCode::TypeMismatch);
    // 자기 항목(hand — SubobjectScenePart 필드)은 파생이어도 형을 바꿀 수 없다(필드 T 그 자체).
    constexpr usize HandIndex = 3;
    CHECK(attempt(HandIndex, labeled, true) == ErrorCode::InvalidArgument);

    // 항목 형만 바꾼 revision은 배치가 다르다(HasSameObjectLayout은 형까지 정확히 비교).
    TypeRegistry types(allocator);
    REQUIRE(RegisterParts(types));
    REQUIRE(GeneratedType<SubobjectOwner>::Register(types));
    REQUIRE(GeneratedType<reflection_fixture::ValidRange>::Register(types));
    REQUIRE(GeneratedType<reflection_fixture::SubobjectLabeledPart>::Register(types));
    auto token =
        types.Register(Alias(child, AliasChildType), GeneratedType<SubobjectOwnerChild>::Ops());
    REQUIRE(token);
    auto before = types.Acquire(AliasChildType);
    REQUIRE(before);
    SubobjectSchema entries[4] = {child.subobjects[0], child.subobjects[1], child.subobjects[2],
                                  child.subobjects[3]};
    entries[PlainIndex].type = labeled;
    TypeSchema replaced = Alias(child, AliasChildType);
    replaced.subobjects = Span<const SubobjectSchema>(entries, 4);
    auto revision =
        types.RegisterRevision(token.Value(), replaced, GeneratedType<SubobjectOwnerChild>::Ops());
    REQUIRE(revision);
    auto after = types.Acquire(AliasChildType);
    REQUIRE(after);
    CHECK(after.Value().Schema().subobjects[PlainIndex].type == labeled);
    CHECK(!before.Value().HasSameObjectLayout(after.Value()));
    CHECK(!after.Value().HasSameObjectLayout(before.Value()));
}

// 두 층 교체(16.40.2 SC3): 둘째 층은 첫 층이 바꾼 실효 형을 기준으로 본다. 첫 층(AliasChildType)이
// plain을 SubobjectLabeledPart로 바꾸면, 그 아래 층(자기 필드·항목 없음 — 필드 목록은 상속을 펼친
// 것이라 같다)은 그 형을 그대로 이어받을 수 있고, 필드 T(SubobjectPart)로 되돌리면 TypeMismatch다
// (base 방향).
TEST(DefaultSubobject_RegistrationReplacementIsMonotonic) {
    SystemAllocator allocator;
    const TypeSchema& child = GeneratedType<SubobjectOwnerChild>::Schema();
    constexpr usize PlainIndex = 2;
    constexpr usize EntryCount = 4;
    const TypeId labeled = TypeIdOf<reflection_fixture::SubobjectLabeledPart>();
    const auto attempt = [&](TypeId grandPlain) noexcept {
        TypeRegistry types(allocator);
        if (!RegisterParts(types) || !GeneratedType<SubobjectOwner>::Register(types) ||
            !GeneratedType<reflection_fixture::ValidRange>::Register(types) ||
            !GeneratedType<reflection_fixture::SubobjectLabeledPart>::Register(types)) {
            return SetupFailed;
        }

        SubobjectSchema middle[EntryCount] = {child.subobjects[0], child.subobjects[1],
                                              child.subobjects[2], child.subobjects[3]};
        middle[PlainIndex].type = labeled;
        TypeSchema middleSchema = Alias(child, AliasChildType);
        middleSchema.subobjects = Span<const SubobjectSchema>(middle, EntryCount);
        if (!types.Register(middleSchema, GeneratedType<SubobjectOwnerChild>::Ops())) {
            return SetupFailed;
        }

        SubobjectSchema grand[EntryCount] = {middle[0], middle[1], middle[2], middle[3]};
        grand[PlainIndex].type = grandPlain;
        TypeSchema grandSchema = Alias(child, AliasGrandChildType);
        grandSchema.baseType = AliasChildType;
        grandSchema.subobjects = Span<const SubobjectSchema>(grand, EntryCount);
        // 아래 층의 native 기반은 중간 층(같은 C++ 형의 별칭)이다.
        RuntimeTypeOps grandOps = GeneratedType<SubobjectOwnerChild>::Ops();
        grandOps.nativeBaseType = grandOps.nativeType;
        return ErrorOf(types.Register(grandSchema, Move(grandOps)));
    };

    CHECK(attempt(labeled) == ErrorCode::None);
    CHECK(attempt(TypeIdOf<SubobjectPart>()) == ErrorCode::TypeMismatch);
}

TEST(DefaultSubobject_StructRejectsSubobjectData) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    TypeSchema schema = GeneratedType<reflection_fixture::StructLeaf>::Schema();
    schema.subobjectListField = Guid{1, 1};
    CHECK(ErrorOf(
              types.RegisterStruct(schema, GeneratedType<reflection_fixture::StructLeaf>::Ops())) ==
          ErrorCode::InvalidArgument);
}

} // namespace subobject_schema_tests_file
