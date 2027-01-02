using Rocks.MetaCompiler;

namespace Rocks.ToolTests;

// 각 테스트는 실제 도구와 동일한 읽기 전용 명세를 제공한다. 테스트 데이터의 ID는
// 저작 API가 한 번 발급하며 선언 본문에 GUID를 직접 넣지 않는다.
internal static class MetaProbeIdentity
{
    // Sparks binding 시험(MetaTests.SparksBinding)의 타입이다. rocks::Asset은 probe가 asset 종류 판정을 위해 두는 최소 선언이다.
    private static readonly string[] SparksBindingTypes =
        ["rocks::Asset", "probe::Mood", "probe::Secret", "probe::Cut", "probe::Sound", "probe::Thing", "probe::Sealed", "probe::Internal",
            "probe::Again", "probe::Vec3d", "probe::Both", "probe::Sword", "probe::Label", "probe::Empty", "probe::Bell", "probe::Quiet", "probe::Note",
            "rocks::tags::Tag", "rocks::tags::TagSet", "probe::Gun", "probe::Rack", "probe::Order", "probe::Rush", "probe::Ticket", "probe::Sheet", "probe::Lone",
            "probe::Brush", "probe::Stamp"];

    // Sparks binding 시험의 필드다.
    private static readonly string[] SparksBindingFields =
        ["probe::Base::count", "probe::Base::hidden", "probe::Cut::extra", "probe::Sound::variant", "probe::Thing::alive_",
            "probe::Thing::score", "probe::Thing::label_", "probe::Thing::mood", "probe::Thing::next", "probe::Thing::anything", "probe::Thing::owner", "probe::Thing::sound",
            "probe::Thing::others", "probe::Thing::names", "probe::Thing::scores", "probe::Thing::tags", "probe::Thing::limit", "probe::Thing::leaf",
            "probe::Thing::ratio", "probe::Thing::secret", "probe::Thing::label", "probe::Thing::kind", "probe::Thing::plain", "probe::Thing::any",
            "probe::Thing::self", "probe::Thing::count", "probe::Thing::max_count", "probe::Thing::total", "probe::Thing::sum", "probe::Thing::tick",
            "probe::Thing::onStart", "probe::Thing::update", "probe::Thing::note", "probe::Child::level", "probe::Child::other",
            "probe::Value::where", "probe::Vec3d::x", "probe::Vec3d::y", "probe::Vec3d::z", "probe::Thing::tiny", "probe::Thing::small",
            "probe::Thing::wide", "probe::Thing::big", "probe::Thing::huge", "probe::Thing::byMood", "probe::Thing::sounds", "probe::Thing::maybeMood",
            "probe::Thing::leaves", "probe::Thing::key", "probe::Thing::grid", "probe::Tool::count", "probe::Thing::health", "probe::Thing::speed", "probe::Thing::flag",
            "probe::Thing::level", "rocks::tags::Tag::id", "rocks::tags::TagSet::tags", "probe::Thing::marker", "probe::Thing::traits",
            "probe::Thing::markers", "probe::Thing::byName", "probe::Thing::maybe", "probe::Thing::sets", "probe::Thing::kinds",
            "probe::Thing::byId", "probe::Thing::counts", "probe::Rack::kind", "probe::Thing::rack", "probe::Order::amount", "probe::Order::hidden",
            "probe::Rush::hurry", "probe::Ticket::number", "probe::Brush::size"];

    // 리플렉션 함수 시험(MetaTests.Functions)의 함수다.
    private static readonly string[] FunctionNames =
        ["probe::Value::Touch", "probe::Value::Count", "probe::Value::Build", "probe::Value::Apply", "probe::Value::Inspect", "probe::Value::Secret",
            "probe::Value::touch", "probe::Child::touch", "probe::Value::Place", "probe::Value::Settle", "probe::Value::Label", "probe::Value::Rest",
            "probe::Value::Guess", "probe::Thing::Jump", "probe::Thing::TryMove", "probe::Thing::TryCount", "probe::Thing::Make", "probe::Thing::Hidden",
            "probe::Thing::Limit", "probe::Thing::Act", "probe::Thing::TryAct", "probe::Thing::Do_It", "probe::Thing::Score", "probe::Thing::Update",
            "probe::Child::Jump", "probe::Plain::Act", "probe::Thing::TryParse", "probe::Thing::SetScore", "probe::Thing::Pinged", "probe::Thing::Pick",
            // generic 함수 시험(MetaTests.SparksFunctions — B14 개정 10)의 함수다.
            "probe::Thing::Service", "probe::Thing::Find", "probe::Thing::Count", "probe::Thing::Owner", "probe::Thing::Swap",
            // Array 반환(ScriptRuntime 27장 31.4절 i3-D2)의 함수다.
            "probe::Thing::Near",
            // 루트 Object(ScriptRuntime 49장 — ObjectHandle 인자·Object 원소 Array 반환)의 함수다.
            "probe::Thing::Show", "probe::Thing::Items",
            // interface 함수 시험(MetaTests.Interfaces — IF1c)의 함수다.
            "probe::IScore::Score", "probe::IScore::Peek", "probe::IScore2::Score", "probe::IScore2::Rank", "probe::IMark::Ping", "probe::IPong::Ping",
            "probe::Impl::Score", "probe::Impl::Peek", "probe::Impl::Other", "probe::Impl2::Rank", "probe::IRank::Rank", "probe::IPick::Pick"];

    // 재정의 가능 함수 시험(MetaTests.ScriptOverrides — ScriptRuntime 40장 a-D1)의 타입·함수다.
    private static readonly string[] OverrideTypes = ["probe::Shape", "probe::Bare", "probe::Square", "probe::Grandchild"];

    private static readonly string[] OverrideFunctions =
        ["probe::Thing::Ping", "probe::Thing::Check", "probe::Thing::Refresh", "probe::Thing::Quiet", "probe::Thing::Signal", "probe::Thing::Evaluate",
            "probe::Shape::Signal", "probe::Shape::Evaluate", "probe::Bare::Jump", "probe::IUse::Use"];

    // 리플렉션 함수 시험의 타입·필드다(base가 있고 접근 수준이 섞인 struct 매개변수).
    private static readonly string[] FunctionTypes = ["probe::Root", "probe::Mixed"];

    private static readonly string[] FunctionFields = ["probe::Root::a", "probe::Mixed::b", "probe::Mixed::c", "probe::Thing::time"];

    // binding 용도 지정자 시험(MetaTests.BindUsage)의 타입·필드다.
    private static readonly string[] BindUsageTypes = ["probe::Slots"];

    private static readonly string[] BindUsageFields =
        ["probe::Slots::input", "probe::Slots::output", "probe::Slots::context", "probe::Slots::optional", "probe::Slots::value",
            "probe::Holder::result", "probe::Holder::value"];

    // 이벤트 필드 시험(MetaTests.Events)의 필드다.
    private static readonly string[] EventFields =
        ["probe::Value::changed", "probe::Value::named", "probe::Value::pinged", "probe::Value::placed", "probe::Value::edited",
            "probe::Value::secret", "probe::Value::many", "probe::Holder::changed", "probe::Root::changed",
            // Sparks 이벤트 시험(MetaTests.SparksEvents)의 이벤트·필드다.
            "probe::Thing::scored", "probe::Thing::pinged", "probe::Thing::place_it", "probe::Thing::picked", "probe::Thing::hidden", "probe::Thing::quiet",
            "probe::Thing::value", "probe::Thing::was_hit", "probe::Thing::struck", "probe::Thing::changed",
            "probe::Thing::edited", "probe::Bell::rang", "probe::Quiet::rang", "probe::Thing::opened", "probe::Thing::pinged2",
            "probe::Note::rang"];

    // 생성 setter 시험(MetaTests.Setters)의 타입·필드·함수다.
    private static readonly string[] SetterTypes = ["probe::Shade", "probe::Cached"];

    private static readonly string[] SetterFields =
        ["probe::Value::note", "probe::Value::shade", "probe::Value::cached", "probe::Value::partner", "probe::Value::partners",
            "probe::Shade::tone", "probe::Shade::hint", "probe::Cached::value", "probe::Base::inherited",
            "probe::Value::total", "probe::Value::words"];

    private static readonly string[] SetterFunctions = ["probe::Value::Total"];

    // Sparks 계산 속성 시험(MetaTests.SparksComputed — SparksBinding B30–B38)의 접근자 함수다.
    private static readonly string[] ComputedFunctions =
        ["probe::Thing::GetLevel", "probe::Thing::SetLevel", "probe::Thing::GetTitle", "probe::Thing::SetTitle", "probe::Thing::GetOwner", "probe::Thing::GetRoot",
            "probe::Thing::Peek", "probe::Thing::Poke", "probe::Thing::TryLevel", "probe::Child::Peek", "probe::Child::GetLevel", "probe::Child::SetLevel",
            "probe::Plain::GetLevel"];

    // 선언 subobject 시험(MetaTests.Subobjects)의 타입·필드·subobject다. legacy는 field로 등록해 kind 변경 거부를 본다.
    // interface 시험(MetaTests.Interfaces — Docs/Design/InterfaceReflection.ko.md IF1a)의 타입이다.
    private static readonly string[] InterfaceTypes = ["probe::IUse", "probe::IReuse", "probe::IMark", "probe::Impl", "probe::Holder2", "probe::Impl2", "probe::ITag", "probe::Partial", "probe::IEd", "probe::IScore", "probe::IScore2", "probe::IPong", "probe::IRank", "probe::INative", "probe::IPick", "probe::Concealed", "probe::Shown", "probe::IButton"];

    // native 편집 데이터 hook 짝 시험(MetaTests.EditHooks — CN-D30)과 쿠킹 레벨 데이터 hook 시험(MetaTests.CookedLevelData — TNR13b1)의 기반 타입이다.
    private static readonly string[] EditHookTypes = ["probe::NativeBase", "probe::CookedBase"];

    private static readonly string[] SubobjectTypes = ["probe::Part", "probe::ScenePart", "probe::Owner", "probe::Sub", "probe::EdPart", "probe::AbsPart", "probe::OtherPart", "probe::ListBase", "probe::ListHolder",
        "probe::Swap", "probe::Swap2", "probe::FancyPart", "probe::FancierPart", "probe::PlainPlus", "probe::OtherScene", "probe::AbsScene", "probe::EdScene", "probe::Blob", "probe::Tint"];

    private static readonly string[] SubobjectFields = ["probe::Part::count", "probe::ScenePart::parent", "probe::Owner::parts", "probe::Owner::root",
        "probe::Owner::legacy", "probe::Owner::edRoot", "probe::OtherPart::link", "probe::ListBase::items", "probe::FancyPart::shine", "probe::Blob::value"];

    private static readonly string[] SubobjectNames = ["probe::Owner::arm", "probe::Owner::body", "probe::Owner::plain", "probe::Sub::hand_",
        "probe::Sub::hand", "probe::Owner::other"];

    // 편집 메타데이터 지정자 진단 시험(MetaTests.EditorMeta.cs)의 타입·필드다. rocks::SoftEntityId는 시험 원본 안의 최소 선언이다.
    private static readonly string[] EditorMetaTypes = ["probe::Entry", "probe::Pack", "rocks::SoftEntityId"];

    private static readonly string[] EditorMetaFunctions =
        ["probe::Value::Choices", "probe::Value::Ready", "probe::Value::Impure", "probe::Value::Global", "probe::Value::Edited"];

    private static readonly string[] EditorMetaFields =
        ["probe::Value::value", "probe::Value::items", "probe::Entry::rank", "probe::Value::a", "probe::Value::b", "probe::Pack::rank",
         "probe::Pack::inner", "probe::Pack::on", "probe::Pack::gate", "probe::Value::on", "probe::Value::small", "probe::Value::ratio",
         "probe::Value::link", "probe::Value::toggle", "probe::Value::gate", "probe::Value::hint", "probe::Root::value", "rocks::SoftEntityId::entity",
         // 하위 클래스 필드 숨김·여러 줄 시험(EditorMetadata 2.12절 — Overrides 원본)이다.
         "probe::Root::count", "probe::Root::text", "probe::Root::note", "probe::Root::plain", "probe::Root::toggle", "probe::Root::gated",
         "probe::Value::own"];

    // 치트 함수 지정자 시험(MetaTests.Cheats — CVarSystem 24.2절)의 타입·필드·함수다. rocks::CheatSet은 시험 원본 안의 최소 선언이다.
    private static readonly string[] CheatTypes = ["rocks::CheatSet", "probe::Cheats", "probe::Team", "probe::Spot", "probe::Bag"];

    private static readonly string[] CheatFields = ["probe::Spot::x", "probe::Spot::y", "probe::Bag::target"];

    // 세부 패널 버튼 시험(MetaTests.EditorButtons)의 함수다.
    private static readonly string[] EditorButtonFunctions =
        ["probe::Value::Rebuild", "probe::Value::Check", "probe::Value::Plain", "probe::Value::Hidden", "probe::Value::TryRefresh", "probe::Value::Refresh",
            "probe::Value::Go", "probe::IButton::Go"];

    private static readonly string[] CheatFunctions =
        ["probe::Cheats::God", "probe::Cheats::GiveItem", "probe::Cheats::Teleport", "probe::Cheats::Plain", "probe::Cheats::Count",
            "probe::Cheats::Level", "probe::Cheats::SetLevel", "probe::Cheats::Pick", "probe::Cheats::Tune", "probe::Cheats::Long",
            "probe::Cheats::Place", "probe::Cheats::Give_Item"];

    // 복제 지정자 시험(MetaTests.NetSpecifiers — GameNetworking 6.16절)의 필드다. f0…는 필드 수 상한(256)을 넘기는 원본이 쓴다.
    private static readonly string[] NetFields =
        ["probe::Leaf::low", "probe::Leaf::plain", "probe::Value::zeta", "probe::Value::local", "probe::Value::jump", "probe::Value::aim",
            "probe::Value::open", "probe::Value::gold", "probe::Press::number", "probe::Press::pitch", "probe::Move::move", "probe::Move::sprint",
            "probe::Move::jump", "probe::Move::fire", "probe::Move::target", "probe::Move::name", "probe::Move::steps", "probe::Move::deep", "probe::Move::other",
            "probe::Swim::dive", "probe::Deep::name", "probe::Other::held", .. Enumerable.Range(0, 257).Select(index => $"probe::Value::f{index}")];

    private static readonly string[] NetTypes = ["probe::Press", "probe::Move", "probe::Swim", "probe::Deep"];

    // RPC 시험(MetaTests.Rpc)의 함수다. 함께 쓰는 Value::Plain은 EditorButtonFunctions가 등록한다(같은 이름은 한 번만).
    private static readonly string[] RpcFunctions = ["probe::Value::Aim", "probe::Value::Blink", "probe::Value::Boom", "probe::Child::Extra"];

    // 숫자 struct 배열 묶음 저장 시험(MetaTests.Packed)의 타입·필드다. PackedLevel 사슬은 노드 수 한도를 넘기는 원본이 쓴다.
    private static readonly string[] PackedTypes =
        ["probe::PackedCell", "probe::PackedTile", "probe::PackedLayer", "probe::PackedInner",
            .. Enumerable.Range(0, 3).Select(level => $"probe::PackedLevel{level}")];

    private static readonly string[] PackedFields =
        ["probe::Value::tiles", "probe::Value::layer", "probe::Value::shared", "probe::Value::listed", "probe::PackedCell::x", "probe::PackedCell::y", "probe::PackedLayer::inner",
            "probe::PackedInner::good", "probe::PackedInner::id",
            .. new[] { "cell", "a", "b", "c", "d", "e", "f", "g", "h", "on", "mode", "id", "name", "codes", "good", "inner", "rest" }
                .Select(name => "probe::PackedTile::" + name),
            .. new[] { "PackedTile", "PackedLevel0", "PackedLevel1", "PackedLevel2" }
                .SelectMany(type => Enumerable.Range(0, 8).Select(index => $"probe::{type}::member{index}"))];

    public static void Create(string path)
    {
        StableIdManifest.Update(path, true, manifest =>
        {
            foreach (string name in new[] { "probe::Value", "probe::Outer::Inner", "probe::Object", "probe::Parent",
                "first::Good", "example::Invalid", "a::Thing", "b::Thing", "a::ThingExtended", "probe::Mode", "probe::Value::Nested",
                "probe::Leaf", "probe::Middle", "probe::Holder", "probe::Outer", "probe::WorldBits", "probe::WorldValue", "probe::Box",
                "probe::Zeta", "probe::Alpha", "probe::Vec3Binding", "probe::Vec3dBinding", "probe::PairBinding", "probe::OtherBinding",
                "probe::RealBinding", "probe::ABinding", "probe::BBinding", "probe::MixedBinding", "probe::HiddenBinding",
                "probe::FixedBinding", "probe::SplitBinding", "probe::GridBinding", "probe::Bundle", "probe::WorldBundle", "probe::Movable", "probe::Node", "probe::MovableBundle",
                "probe::Tiny", "probe::Signed", "probe::Short", "probe::Wide", "probe::Huge", "probe::Bits",
                "probe::Point", "probe::Segment", "probe::Plain", "probe::Derived", "probe::Other", "probe::none",
                "probe::Target", "probe::Slot", "probe::Host", "probe::Flags", "probe::Base", "probe::Mid", "probe::Tagged", "probe::AtomicBase",
                "probe::AtomicLeaf", "probe::A", "probe::B", "probe::RefBase", "probe::Range", "probe::Hidden", "probe::Child",
                "probe::Range::Inner", "probe::ModeBinding", "probe::KeeperBinding", "probe::Tone", "probe::Hollow", "probe::Cell",
                "probe::ViaAliasTemplate", "probe::ViaMemberTypedef", "probe::ViaDecltype", "probe::TwoTags", "probe::Tool" }
                .Concat(Enumerable.Range(1, 17).Select(level => $"probe::Chain{level}")).Concat(SparksBindingTypes).Concat(FunctionTypes).Concat(SubobjectTypes).Concat(SetterTypes).Concat(InterfaceTypes).Concat(EditHookTypes).Concat(OverrideTypes).Concat(CheatTypes).Concat(BindUsageTypes).Concat(NetTypes))
            {
                manifest.Register("type", name);
            }

            foreach (string name in new[] { "probe::Value::count", "probe::Value::next", "probe::Value::other", "probe::Object::value",
                "probe::Value::soft", "probe::Value::id", "probe::Value::portrait", "probe::Value::levels", "probe::Value::slot",
                "probe::Value::weights", "probe::Slot::icon", "probe::Value::editorSlot", "probe::Value::bagged", "probe::Value::lazyBags",
                "probe::ViaAliasTemplate::extra", "probe::ViaMemberTypedef::extra", "probe::ViaDecltype::extra", "probe::TwoTags::extra",
                "probe::Value::mode", "probe::Value::nested",
                "example::Invalid::valid", "example::Invalid::bad",
                "probe::Leaf::count", "probe::Leaf::label", "probe::Leaf::mode", "probe::Middle::leaf", "probe::Middle::offset",
                "probe::Holder::target", "probe::Holder::middle", "probe::Holder::flag", "probe::Outer::holder", "probe::Outer::inner",
                "probe::WorldBits::value", "probe::Value::holder", "probe::Value::plain", "probe::Value::extra", "probe::Value::bits",
                "probe::Value::leaf", "probe::WorldValue::bits", "probe::Box::count", "probe::Chain1::value",
                "probe::Zeta::v", "probe::Alpha::x", "probe::Value::alpha",
                "probe::Vec3Binding::x", "probe::Vec3Binding::y", "probe::Vec3Binding::z", "probe::Vec3Binding::a", "probe::Vec3Binding::count",
                "probe::Vec3dBinding::x", "probe::Vec3dBinding::y", "probe::Vec3dBinding::z", "probe::PairBinding::a", "probe::PairBinding::b",
                "probe::KeeperBinding::count_", "probe::KeeperBinding::mode_", "probe::Value::keeper",
                "probe::OtherBinding::x", "probe::OtherBinding::y", "probe::OtherBinding::z", "probe::RealBinding::inner", "probe::ABinding::inner",
                "probe::BBinding::inner", "probe::MixedBinding::a", "probe::MixedBinding::b", "probe::HiddenBinding::a",
                "probe::Value::position", "probe::Value::pair", "probe::GridBinding::cells", "probe::FixedBinding::v", "probe::SplitBinding::x", "probe::SplitBinding::y",
                "probe::SplitBinding::z",
                "probe::Leaf::codes", "probe::Holder::weights", "probe::Bundle::refs", "probe::Bundle::holders", "probe::WorldBundle::inner",
                "probe::WorldValue::bundle", "probe::Movable::target", "probe::Node::children", "probe::Node::target",
                "probe::Node::count", "probe::Hidden::value",
                "probe::Value::ints", "probe::Value::names", "probe::Value::modes", "probe::Value::softs", "probe::Value::leaves",
                "probe::Value::refs", "probe::Value::anyRefs", "probe::Value::holders", "probe::Value::bundle", "probe::Value::boxes",
                "probe::Value::cache", "probe::Value::values", "probe::Value::bundles", "probe::Value::movables",
                "probe::Value::points", "probe::Box::refs", "probe::MovableBundle::refs",
                "probe::Value::tiny", "probe::Value::signedValue", "probe::Value::shortValue", "probe::Value::wide", "probe::Value::huge",
                "probe::Value::narrow", "probe::Value::tinies", "probe::Value::narrows", "probe::Leaf::tiny", "probe::Leaf::narrow",
                "probe::Value::letter", "probe::Value::letters", "probe::Value::label", "probe::Leaf::socket", "probe::Leaf::aliases",
                "probe::Point::x", "probe::Point::y", "probe::Segment::from", "probe::Segment::owner", "probe::Plain::at",
                "probe::Value::point", "probe::Value::segment", "probe::Value::target", "probe::Value::targets", "probe::Value::peers",
                "probe::Leaf::anything", "probe::Leaf::links", "probe::Value::strong",
                "probe::Value::kind", "probe::Value::kinds", "probe::Value::self", "probe::Leaf::kind", "probe::Leaf::kinds",
                "probe::Derived::extra", "probe::Other::value",
                "probe::Leaf::value", "probe::Leaf::bit", "probe::Base::shared", "probe::Base::secret", "probe::Derived::leaf",
                "probe::Leaf::weight", "probe::Value::text", "probe::Value::name", "probe::Value::list", "probe::Value::pointer",
                "probe::Leaf::x", "probe::Leaf::tags", "probe::Value::byMode", "probe::Value::assets", "probe::Value::byRatio",
                "probe::Value::byObject", "probe::Value::byWeak", "probe::Value::byLeaf", "probe::Value::ratios", "probe::Value::lists",
                "probe::Value::sets", "probe::Value::maybe", "probe::Value::maybeSet", "probe::Value::maybeKey", "probe::Value::unordered",
                "probe::Value::maybeMap", "probe::Value::byAsset", "probe::Value::tags", "probe::Value::custom", "probe::Value::unorderedSet",
                "probe::Value::constKey", "probe::Value::constValue", "probe::Value::pointers", "probe::Leaf::named",
                "probe::Bundle::byName", "probe::Value::bySlot", "probe::Value::anything", "probe::Value::required", "probe::Value::notClass",
                "probe::Value::maps", "probe::Value::nestedRefs", "probe::Value::slots", "probe::Slot::material", "probe::Slot::byKey",
                "probe::Slot::target", "probe::Slot::codes", "probe::Value::watchers", "probe::Value::smalls", "probe::Value::shorts",
                "probe::Value::grid", "probe::Value::fixed", "probe::Leaf::target",
                "probe::Value::row", "probe::Value::rows", "probe::Value::table", "probe::Value::host", "probe::Host::row",
                "probe::Host::count", "probe::Plain::count", "probe::Base::a", "probe::Mid::b", "probe::Tagged::c", "probe::AtomicBase::x",
                "probe::AtomicLeaf::z", "probe::A::a", "probe::B::b", "probe::Leaf::c", "probe::Leaf::A", "probe::RefBase::target",
                "probe::Value::mid", "probe::Value::tagged", "probe::Value::atomic", "probe::Value::shape", "probe::Value::shapes",
                "probe::Host::shape", "probe::RealBinding::a", "probe::Value::title", "probe::Value::lines",
                "probe::Value::byKey", "probe::Value::titles", "probe::Flags::on", "probe::Flags::wide",
                "probe::Flags::wider", "probe::Flags::widest", "probe::Flags::plain", "probe::Value::visible", "probe::Value::locked",
                "probe::Value::flags", "probe::Value::hidden", "probe::Value::flag", "probe::Value::keyed",
                "probe::Range::low", "probe::Range::high", "probe::Range::owner", "probe::Range::Inner::n", "probe::Hidden::range", "probe::Child::extra",
                "probe::Holder::range", "probe::Holder::plain", "probe::Value::range", "probe::Value::child",
                "probe::Holder::cell", "probe::Holder::array", "probe::Holder::fixed", "probe::Holder::mapKey", "probe::Holder::mapValue",
                "probe::Holder::set", "probe::Holder::maybe", "probe::Cell::cell" }
                .Concat(Enumerable.Range(2, 16).Select(level => $"probe::Chain{level}::inner")).Concat(SparksBindingFields).Concat(FunctionFields).Concat(EventFields).Concat(SubobjectFields).Concat(SetterFields).Concat(CheatFields).Concat(BindUsageFields).Concat(NetFields).Append("probe::Holder2::target"))
            {
                manifest.Register("field", name);
            }

            foreach (string name in EditorMetaTypes.Concat(PackedTypes))
            {
                manifest.Register("type", name);
            }

            foreach (string name in EditorMetaFields.Concat(PackedFields))
            {
                manifest.Register("field", name);
            }

            foreach (string name in EditorMetaFunctions)
            {
                manifest.Register("function", name);
            }

            foreach (string name in FunctionNames.Concat(SetterFunctions).Concat(ComputedFunctions).Concat(OverrideFunctions).Concat(CheatFunctions).Concat(EditorButtonFunctions).Concat(RpcFunctions))
            {
                manifest.Register("function", name);
            }

            foreach (string name in SubobjectNames)
            {
                manifest.Register("subobject", name);
            }

            return 0;
        });
    }
}
