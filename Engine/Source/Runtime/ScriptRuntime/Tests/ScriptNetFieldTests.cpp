#include <ReflectionTestFixtures/MathFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// Sparks `@net` 필드의 등록 시험이다(Docs/Design/ScriptRuntime/56-EI7b.ko.md EI7b1): 인자를 엔진
// FieldNetMeta로 옮긴 값, 클래스마다 0부터인 순서, struct 멤버의 값 인자, 지정자만 바꾼 reload의 새
// revision, 다른 모듈의 상수를 쓴 attribute 인자가 그 상수만 바뀌어도 따라가는지를 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::MathTarget;
namespace script_net_field_tests_file {

namespace {

constexpr usize SchemaBytes = 1024;
constexpr usize ManifestBytes = 8192;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{MathTarget}, "kind": "object", "scriptExtensible": true, "fields": [] },
{ "name": "WorldService", "id": "5a7e0000000000000000000000000005", "kind": "object", "scriptExtensible": true }
] })";

constexpr StringView LimitsText = R"(const Items: int = 8;
const Rate: float = 0.25;
)";

constexpr StringView LimitsMoreItems = R"(const Items: int = 9;
const Rate: float = 0.25;
)";

constexpr StringView LimitsSlower = R"(const Items: int = 9;
const Rate: float = 0.5;
)";

constexpr StringView Program = R"(import Limits;

struct Gear {
    @net(MaxCount: 16) var Label: string = "";
    @net(Min: 2, Max: 7) var Slot: int = 2;
    var Weight: int = 0;
}

open class Base : Actor {
    @net(OwnerOnly, Predicted) var Charge: int = 0;
    var Local: int = 0;
    @net(SkipOwner, Group: "Team") var Marked: bool = false;
    @edit(Min: 0, Max: Items) var Knob: int = 0;

    @tick(Interval: Rate)
    on Tick() {
    }
}

class Derived : Base {
    @net(Min: -5, Max: 10) var Small: int8 = 0;
    @net(Min: -9223372036854775807, Max: 9223372036854775807) var Wide: int = 0;
    @net(Min: 1, Max: 200) var Level: uint8 = 1;
    @net(Min: -1.5, Max: 1.5, Precision: 0.25) var Speed: float32 = 0.0;
    @net(Min: 0, Max: 3.4028235e38, Precision: 1.0e30) var Far: float32 = 0.0;
    @net(Min: 0, Max: 3) var Chance: int? = null;
    @net(MaxCount: 32) var Note: string? = null;
    @net(MaxCount: 64) var Title: string = "";
    @net(MaxCount: Items, MaxElementBytes: 24) var Names: Array<string> = [];
    @net(InitialOnly, Precision: 0.5) var Spot: vec3 = vec3(0.0, 0.0, 0.0);
    @net var Held: Gear = Gear();
}
)";

struct Id {
    StringView kind;
    StringView name;
    uint64 low = 0;
};

constexpr Id Ids[] = {{"type", "Gear", 0xb01},           {"type", "Base", 0xb02},
                      {"type", "Derived", 0xb03},        {"field", "Gear.Label", 0xb11},
                      {"field", "Gear.Slot", 0xb12},     {"field", "Gear.Weight", 0xb13},
                      {"field", "Base.Charge", 0xb21},   {"field", "Base.Local", 0xb22},
                      {"field", "Base.Marked", 0xb23},   {"field", "Base.Knob", 0xb24},
                      {"field", "Derived.Small", 0xb31}, {"field", "Derived.Wide", 0xb32},
                      {"field", "Derived.Level", 0xb33}, {"field", "Derived.Speed", 0xb34},
                      {"field", "Derived.Far", 0xb35},   {"field", "Derived.Chance", 0xb36},
                      {"field", "Derived.Note", 0xb37},  {"field", "Derived.Title", 0xb38},
                      {"field", "Derived.Names", 0xb39}, {"field", "Derived.Spot", 0xb3a},
                      {"field", "Derived.Held", 0xb3b},  {"field", "Derived.Extra", 0xb3c}};

constexpr Guid FieldId(uint64 low) noexcept {
    return Guid{0, low};
}

constexpr TypeId GearType{0, 0xb01};
constexpr TypeId BaseType{0, 0xb02};
constexpr TypeId DerivedType{0, 0xb03};

// main이 선언한 이름인지다(선언이 없는 활성 항목은 S1005다).
bool Declares(StringView main, const Id& entry) noexcept {
    SystemAllocator allocator;
    StringBuilder<64> text(allocator);
    if (entry.kind == "type") {
        text.Append(" ").Append(entry.name).Append(" ");
    } else {
        const usize dot = entry.name.Find(".", StringComparison::CaseSensitive);
        text.Append("var ").Append(
            entry.name.SliceBytes(dot + 1, entry.name.ByteCount() - dot - 1));
        text.Append(":");
    }

    return !text.HasFailed() && main.Contains(text.View());
}

void AppendManifest(StringBuilderBase& out, StringView main) noexcept {
    out.Append("{ \"schema\": 1, \"entries\": [\n");
    bool first = true;
    for (const Id& entry : Ids) {
        if (!Declares(main, entry)) {
            continue;
        }

        out.Append(first ? "" : ",\n");
        out.AppendFormat("{{ \"kind\": \"{}\", \"name\": \"Game/Main.{}\", \"id\": ", entry.kind,
                         entry.name);
        AppendStableId(out, Guid{0, entry.low});
        out.Append(", \"aliases\": [], \"retired\": false }");
        first = false;
    }

    out.Append("\n] }");
}

// Limits와 Main을 함께 컴파일한 것이다(Bench보다 오래 산다).
struct Pair {
    Pair(Allocator& allocator, StringView schema, StringView limits, StringView main) noexcept
        : manifest(allocator), compiled(allocator) {
        AppendManifest(manifest, main);
        ready = compiled.BuildPair(schema, "Limits.spark", limits, "Main.spark", main,
                                   manifest.View()) ||
                FailWith("compile", compiled.FirstDiagnostic());
        modules[0] = ready ? compiled.Module(0) : nullptr;
        modules[1] = ready ? compiled.Module(1) : nullptr;
    }

    StringBuilder<ManifestBytes> manifest;
    Compiled compiled;
    const sparks::BytecodeModule* modules[2] = {};
    bool ready = false;
};

// 타입 등록과 schema 글자다(Pair보다 오래 산다).
struct Stage {
    explicit Stage(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator), schema(allocator) {
        ready = generated::ReflectionTestFixtures::RegisterModuleTypes(registration) &&
                ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema);
    }

    ~Stage() noexcept {
        static_cast<void>(registration.Unregister());
        static_cast<void>(types.Shutdown());
    }

    Stage(const Stage&) = delete;
    Stage& operator=(const Stage&) = delete;

    TypeRegistry types;
    ModuleRegistration registration;
    StringBuilder<SchemaBytes> schema;
    bool ready = false;
};

struct Bench {
    Bench(Allocator& allocator, Stage& owner) noexcept
        : stage(owner), registry(allocator, owner.types, {0x4e45, 1}),
          access(registry.OwnerAccess()), runtime(allocator, registry, access), reason(allocator) {
    }

    ~Bench() noexcept {
        static_cast<void>(registry.Shutdown(access));
        static_cast<void>(runtime.UnregisterClasses());
    }

    Bench(const Bench&) = delete;
    Bench& operator=(const Bench&) = delete;

    bool Start(const Pair& pair) noexcept {
        for (const sparks::BytecodeModule* module : pair.modules) {
            auto linked = runtime.AddModule(*module, reason);
            if (!linked || !runtime.RegisterClasses(*linked.Value(), reason)) {
                return FailWith("register", reason.View());
            }
        }

        return true;
    }

    // 새 revision이 된 클래스 수다(실패면 ~0).
    uint32 Reload(const Pair& pair) noexcept {
        reason.Clear();
        auto report =
            runtime.ReloadModules(pair.modules, sparks::VmReloadExecutions::Cancel, reason);
        if (!report) {
            static_cast<void>(FailWith("reload", reason.View()));
            return NumericLimits<uint32>::Max();
        }

        return report.Value().typeRevisions;
    }

    // type이 선언한 필드의 지정자다. 없으면 기록을 남기고 기본값이다.
    const FieldNetMeta& Net(TypeId type, uint64 field) noexcept {
        for (const ScriptNetField& entry : runtime.NetFields(type)) {
            if (entry.field == Guid{0, field}) {
                return entry.net;
            }
        }

        static constexpr FieldNetMeta None{};
        static_cast<void>(FailWith("net field", "missing"));
        return None;
    }

    // Gear 멤버의 schema 지정자다(없으면 null).
    const FieldNetMeta* MemberNet(TypeLease& lease, uint64 field) noexcept {
        auto acquired = stage.types.AcquireValueType(GearType, TypeKind::Struct);
        if (!acquired) {
            return nullptr;
        }

        lease = Move(acquired.Value());
        for (const FieldSchema& member : lease.Schema().fields) {
            if (member.id == Guid{0, field}) {
                return member.net;
            }
        }

        return nullptr;
    }

    Stage& stage;
    ObjectRegistry registry;
    ObjectAccessContext access;
    ScriptRuntime runtime;
    StringBuilder<256> reason;
};

StringView GroupOf(const FieldNetMeta& net) noexcept {
    return StringView(net.group.Data(), net.group.Size());
}

// 글자 from을 to로 한 번 바꾼 program이다.
bool Replaced(StringBuilderBase& out, StringView program, StringView from, StringView to) noexcept {
    const usize at = program.Find(from, StringComparison::CaseSensitive);
    if (at == StringView::NotFound) {
        return FailWith("replace", from);
    }

    const usize after = at + from.ByteCount();
    out.Append(program.SliceBytes(0, at)).Append(to);
    out.Append(program.SliceBytes(after, program.ByteCount() - after));
    return !out.HasFailed();
}

} // namespace

// 인자마다 엔진 지정자의 값이다. 클래스마다 자기 필드만, 0부터 선언 순서다. 엔진 schema의 클래스
// 필드에는 아직 싣지 않는다(7b-D7).
TEST(ScriptNetFields_Values) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.ready);
    Pair pair(allocator, stage.schema.View(), LimitsText, Program);
    REQUIRE(pair.ready);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(pair));

    const Span<const ScriptNetField> base = bench.runtime.NetFields(BaseType);
    REQUIRE(base.Size() == 2);
    CHECK(base[0].field == FieldId(0xb21));
    CHECK(base[0].net.order == 0);
    CHECK(base[0].net.condition == NetFieldCondition::OwnerOnly);
    CHECK(base[0].net.predicted);
    CHECK(!base[0].net.hasRange);
    CHECK(base[0].net.group.Size() == 0);
    CHECK(base[1].field == FieldId(0xb23));
    CHECK(base[1].net.order == 1);
    CHECK(base[1].net.condition == NetFieldCondition::SkipOwner);
    CHECK(!base[1].net.predicted);
    CHECK(GroupOf(base[1].net) == "Team");

    const Span<const ScriptNetField> derived = bench.runtime.NetFields(DerivedType);
    REQUIRE(derived.Size() == 11);
    for (uint32 at = 0; at < derived.Size(); ++at) {
        CHECK(derived[at].field == FieldId(0xb31 + uint64{at}));
        CHECK(derived[at].net.order == at);
    }

    const FieldNetMeta& small = bench.Net(DerivedType, 0xb31);
    CHECK(small.hasRange);
    CHECK(small.integerMinimum == static_cast<uint64>(int64{-5}));
    CHECK(small.integerSpan == 15);
    const FieldNetMeta& wide = bench.Net(DerivedType, 0xb32);
    CHECK(wide.integerMinimum == static_cast<uint64>(-NumericLimits<int64>::Max()));
    CHECK(wide.integerSpan == NumericLimits<uint64>::Max() - 1);
    const FieldNetMeta& level = bench.Net(DerivedType, 0xb33);
    CHECK(level.integerMinimum == 1);
    CHECK(level.integerSpan == 199);
    const FieldNetMeta& speed = bench.Net(DerivedType, 0xb34);
    CHECK(speed.hasRange);
    CHECK(speed.realMinimum == -1.5);
    CHECK(speed.realMaximum == 1.5);
    CHECK(speed.precision == 0.25);
    CHECK(speed.integerSpan == 0);
    // float32의 범위 끝은 float가 담는 크기까지다.
    CHECK(bench.Net(DerivedType, 0xb35).realMaximum ==
          static_cast<double>(NumericLimits<float>::Max()));
    CHECK(bench.Net(DerivedType, 0xb36).integerSpan == 3);
    // 엔진은 Optional 안의 문자열 상한을 원소 상한 칸에서 읽는다.
    CHECK(bench.Net(DerivedType, 0xb37).maxCount == 0);
    CHECK(bench.Net(DerivedType, 0xb37).maxElementBytes == 32);
    CHECK(bench.Net(DerivedType, 0xb38).maxCount == 64);
    CHECK(bench.Net(DerivedType, 0xb38).maxElementBytes == 0);
    CHECK(bench.Net(DerivedType, 0xb39).maxCount == 8);
    CHECK(bench.Net(DerivedType, 0xb39).maxElementBytes == 24);
    CHECK(bench.Net(DerivedType, 0xb3a).condition == NetFieldCondition::InitialOnly);
    CHECK(bench.Net(DerivedType, 0xb3a).precision == 0.5);
    const FieldNetMeta& held = bench.Net(DerivedType, 0xb3b);
    CHECK(held.condition == NetFieldCondition::None && held.maxCount == 0 && !held.hasRange);

    CHECK(bench.runtime.NetFields(GearType).IsEmpty());
    CHECK(bench.runtime.NetFields(TypeId{0, 0xbff}).IsEmpty());
    auto lease = stage.types.Acquire(DerivedType);
    REQUIRE(lease);
    for (const FieldSchema& field : lease.Value().Schema().fields) {
        CHECK(field.net == nullptr);
    }
}

// struct 멤버의 값 인자는 엔진 struct schema에 바로 있다(7b-D10).
TEST(ScriptNetFields_StructMembers) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.ready);
    Pair pair(allocator, stage.schema.View(), LimitsText, Program);
    REQUIRE(pair.ready);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(pair));
    TypeLease lease;
    const FieldNetMeta* const label = bench.MemberNet(lease, 0xb11);
    REQUIRE(label != nullptr);
    CHECK(label->maxCount == 16);
    CHECK(label->order == 0);
    const FieldNetMeta* const slot = bench.MemberNet(lease, 0xb12);
    REQUIRE(slot != nullptr);
    CHECK(slot->hasRange);
    CHECK(slot->integerMinimum == 2);
    CHECK(slot->integerSpan == 5);
    CHECK(slot->order == 0);
    CHECK(bench.MemberNet(lease, 0xb13) == nullptr);
}

// 지정자 하나만 바꾼 저장도 그 클래스의 새 revision이다(7b-D8). 같은 원문을 다시 컴파일한 것과
// 본문만 바꾼 것은 아니고, 그때도 기록의 값은 옛 모듈의 글을 가리키지 않는다.
TEST(ScriptNetFields_ReloadFollowsSpecifiers) {
    struct Change {
        StringView from;
        StringView to;
        TypeId type;
        uint64 field;
        bool (*applied)(const FieldNetMeta& net) noexcept;
    };
    const Change changes[] = {
        {"SkipOwner, Group: \"Team\"", "SkipOwner, Group: \"Party\"", BaseType, 0xb23,
         [](const FieldNetMeta& net) noexcept { return GroupOf(net) == "Party"; }},
        {"SkipOwner, Group: \"Team\"", "Group: \"Team\"", BaseType, 0xb23,
         [](const FieldNetMeta& net) noexcept { return net.condition == NetFieldCondition::None; }},
        {"OwnerOnly, Predicted", "OwnerOnly", BaseType, 0xb21,
         [](const FieldNetMeta& net) noexcept { return !net.predicted; }},
        {"Min: -5, Max: 10", "Min: -5, Max: 11", DerivedType, 0xb31,
         [](const FieldNetMeta& net) noexcept { return net.integerSpan == 16; }},
        {"Precision: 0.25", "Precision: 0.125", DerivedType, 0xb34,
         [](const FieldNetMeta& net) noexcept { return net.precision == 0.125; }},
        {"MaxCount: 64", "MaxCount: 65", DerivedType, 0xb38,
         [](const FieldNetMeta& net) noexcept { return net.maxCount == 65; }},
        {"MaxElementBytes: 24", "MaxElementBytes: 25", DerivedType, 0xb39,
         [](const FieldNetMeta& net) noexcept { return net.maxElementBytes == 25; }}};
    for (const Change& change : changes) {
        SystemAllocator allocator;
        Stage stage(allocator);
        REQUIRE(stage.ready);
        StringBuilder<4096> text(allocator);
        REQUIRE(Replaced(text, Program, change.from, change.to));
        Pair first(allocator, stage.schema.View(), LimitsText, Program);
        Pair changed(allocator, stage.schema.View(), LimitsText, text.View());
        REQUIRE(first.ready && changed.ready);
        Bench bench(allocator, stage);
        REQUIRE(bench.Start(first));
        // 기반 클래스가 바뀌면 파생도 새 revision이다.
        const uint32 revised = change.type == BaseType ? 2 : 1;
        CHECK(bench.Reload(changed) == revised);
        CHECK(change.applied(bench.Net(change.type, change.field)));
    }

    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.ready);
    StringBuilder<4096> text(allocator);
    REQUIRE(Replaced(text, Program, "on Tick() {\n", "on Tick() {\n        Local = 1;\n"));
    Pair first(allocator, stage.schema.View(), LimitsText, Program);
    Pair again(allocator, stage.schema.View(), LimitsText, Program);
    Pair body(allocator, stage.schema.View(), LimitsText, text.View());
    REQUIRE(first.ready && again.ready && body.ready);
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(first));
    CHECK(bench.Reload(again) == 0);
    CHECK(bench.Reload(body) == 0);
    const StringView group = GroupOf(bench.Net(BaseType, 0xb23));
    CHECK(group == "Team");
    usize groups = 0;
    const Pair* const pairs[] = {&first, &again, &body};
    for (const Pair* const pair : pairs) {
        const sparks::BytecodeModule& module = *pair->modules[1];
        for (const sparks::BytecodeNetField& net : module.netFields) {
            if (net.group != sparks::NoBytecodeIndex) {
                ++groups;
                CHECK(module.String(net.group).Data() != group.Data());
            }
        }
    }

    CHECK(groups == 3);
}

// 앞에 끼운 `@net` 필드는 뒤 필드의 순서를 민다. 멤버의 값 인자만 바꾸면 struct가 새 revision이다.
TEST(ScriptNetFields_ReloadFollowsOrderAndMembers) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.ready);
    StringBuilder<4096> inserted(allocator);
    StringBuilder<4096> member(allocator);
    REQUIRE(Replaced(inserted, Program, "class Derived : Base {\n",
                     "class Derived : Base {\n    @net var Extra: int = 0;\n"));
    REQUIRE(Replaced(member, Program, "MaxCount: 16", "MaxCount: 17"));
    Pair first(allocator, stage.schema.View(), LimitsText, Program);
    Pair longer(allocator, stage.schema.View(), LimitsText, inserted.View());
    Pair wider(allocator, stage.schema.View(), LimitsText, member.View());
    REQUIRE(first.ready && longer.ready && wider.ready);
    {
        Bench bench(allocator, stage);
        REQUIRE(bench.Start(first));
        CHECK(bench.Reload(longer) == 1);
        CHECK(bench.runtime.NetFields(DerivedType).Size() == 12);
        CHECK(bench.Net(DerivedType, 0xb3c).order == 0);
        CHECK(bench.Net(DerivedType, 0xb31).order == 1);
        CHECK(bench.Net(BaseType, 0xb23).order == 1);
    }

    Bench bench(allocator, stage);
    REQUIRE(bench.Start(first));
    CHECK(bench.Reload(wider) != NumericLimits<uint32>::Max());
    TypeLease lease;
    const FieldNetMeta* const label = bench.MemberNet(lease, 0xb11);
    REQUIRE(label != nullptr);
    CHECK(label->maxCount == 17);
}

// 다른 모듈의 상수를 쓴 attribute 인자는 그 상수의 값만 바뀌어도 따라간다(7b-D9): `@net`·`@edit`는
// interface hash로, interface가 아닌 `@tick`은 hook 값으로 안다.
TEST(ScriptNetFields_ReloadFollowsImportedConstants) {
    SystemAllocator allocator;
    Stage stage(allocator);
    REQUIRE(stage.ready);
    Pair first(allocator, stage.schema.View(), LimitsText, Program);
    Pair items(allocator, stage.schema.View(), LimitsMoreItems, Program);
    Pair rate(allocator, stage.schema.View(), LimitsSlower, Program);
    REQUIRE(first.ready && items.ready && rate.ready);
    CHECK(ScriptModuleRevisionChanged(*first.modules[1], *items.modules[1]));
    CHECK(ScriptModuleRevisionChanged(*items.modules[1], *rate.modules[1]));
    Bench bench(allocator, stage);
    REQUIRE(bench.Start(first));
    const auto interval = [&]() noexcept {
        auto lease = stage.types.Acquire(BaseType);
        return lease ? lease.Value().Ops().externalInstance.tickDefaults.intervalSeconds : 0.0;
    };
    CHECK(interval() == 0.25);
    CHECK(bench.Reload(items) == 2);
    CHECK(bench.Net(DerivedType, 0xb39).maxCount == 9);
#if ROCKS_WITH_EDITOR_DATA
    {
        auto lease = stage.types.Acquire(BaseType);
        REQUIRE(lease);
        bool seen = false;
        for (const FieldSchema& field : lease.Value().Schema().fields) {
            if (field.id == Guid{0, 0xb24}) {
                REQUIRE(field.editor != nullptr);
                seen = field.editor->max.integer == 9;
            }
        }

        CHECK(seen);
    }
#endif
    CHECK(interval() == 0.25);
    CHECK(bench.Reload(rate) == 2);
    CHECK(interval() == 0.5);
}

// attribute마다 가져온 상수의 값만 다른 두 컴파일이다. 원문과 함수 본문은 같다.
TEST(ScriptNetFields_ConstantChangesTheModuleRevision) {
    constexpr StringView Low = "const Top: int = 5;\n";
    constexpr StringView High = "const Top: int = 6;\n";
    const StringView programs[] = {
        "import Limits;\nclass A : Actor { @net(MaxCount: Top) var X: string = \"\"; }\n",
        "import Limits;\nclass A : Actor { @edit(Min: 0, Max: Top) var X: int = 0; }\n",
        "import Limits;\nclass A : WorldService { @cvar(\"a.b\", Help: \"H\", Min: 0, Max: Top) "
        "var X: int = 0; }\n",
        "import Limits;\nclass A : Actor { @tick(Priority: Top) on Tick() { } }\n",
        "import Limits;\nstruct A { @net(MaxCount: Top) var X: string = \"\"; }\n"};
    for (const StringView program : programs) {
        SystemAllocator allocator;
        Stage stage(allocator);
        REQUIRE(stage.ready);
        Pair low(allocator, stage.schema.View(), Low, program);
        Pair same(allocator, stage.schema.View(), Low, program);
        Pair high(allocator, stage.schema.View(), High, program);
        REQUIRE(low.ready && same.ready && high.ready);
        CHECK(!ScriptModuleRevisionChanged(*low.modules[1], *same.modules[1]));
        CHECK(ScriptModuleRevisionChanged(*low.modules[1], *high.modules[1]));
    }
}

} // namespace script_net_field_tests_file
