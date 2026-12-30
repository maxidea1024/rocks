using Rocks.MetaCompiler;

namespace Rocks.ToolTests;

internal static partial class MetaTests
{
    // 형식 철자 해석(Docs/Design/ReflectionHeaderParser.ko.md 5절 HP2). 저장소 전체 대조(clang 정규 철자와 같음)는 앞단 덤프 비교가 하고, 여기서는 규칙마다
    // 양성·음성을 고정한다.
    private static void RegisterTypeSpelling(MetaContext context)
    {
        TestSuite suite = context.Suite;
        var knownTypes = new HashSet<string>(StringComparer.Ordinal)
        {
            "rocks::Asset", "rocks::ui::Color", "rocks::Color", "rocks::ui::Door", "rocks::ui::Door::Hinge", "rocks::Actor", "rocks::Actor::Kind", "rocks::LinearColor"
        };
        var knownTemplates = new HashSet<string>(StringComparer.Ordinal) { "rocks::Vector3", "rocks::InterpCurvePoint" };
        var windows = new TypeSpellingResolver(knownTypes, knownTemplates, CoreKeywordTable.DataModel.Llp64);
        string[] doorScopes = ["rocks::ui::Door", "rocks::Actor", "rocks::ui", "rocks", ""];
        string Resolve(TypeSpellingResolver resolver, string text, string[]? scopes = null)
        {
            bool ok = resolver.TryResolve(CppTokenizer.Tokenize("Type.h", text), scopes ?? doorScopes, out string spelling, out string? error);
            return ok ? spelling : "ERROR: " + error;
        }

        suite.Add("Meta.TypeSpellingResolvesLikeClang", () =>
        {
            // 내장·정수 별칭·Core 별칭(Core/Types.h, Core/Math).
            Verify.Equal("unsigned int", Resolve(windows, "uint32"), "uint32");
            Verify.Equal("long long", Resolve(windows, "rocks::int64"), "int64 is long long on every target");
            Verify.Equal("unsigned long long", Resolve(windows, "unsigned long long int"), "builtin words in any form");
            Verify.Equal("signed char", Resolve(windows, "int8"), "int8");
            Verify.Equal("rocks::Vector3<double>", Resolve(windows, "Vec3d"), "math alias");
            Verify.Equal("rocks::Guid", Resolve(windows, "TypeId"), "TypeId alias");
            // 기본 인자 생략과 중첩 닫기.
            Verify.Equal("rocks::ObjectRef<>", Resolve(windows, "ObjectRef<Object>"), "default argument dropped");
            Verify.Equal("rocks::ObjectRef<rocks::Asset>", Resolve(windows, "rocks::ObjectRef<Asset>"), "non-default argument kept");
            Verify.Equal("rocks::OrderedMap<rocks::String, int>", Resolve(windows, "OrderedMap<String, int32, SeededHash<String>>"), "explicit default hasher dropped");
            Verify.Equal("rocks::Array<rocks::InterpCurvePoint<rocks::Vector3<double>>>", Resolve(windows, "Array<InterpCurvePoint<Vec3d>>"), "nested close is joined");
            Verify.Equal("rocks::InstancedStruct<>", Resolve(windows, "InstancedStruct<>"), "empty template argument list");
            Verify.Equal("rocks::Event<float, int>", Resolve(windows, "Event<float, int32>"), "variadic template keeps every argument");
            // 수식자 형식.
            Verify.Equal("const rocks::String &", Resolve(windows, "const String&"), "const reference");
            Verify.Equal("const int *", Resolve(windows, "int32 const*"), "pointer to const");
            // 이름 찾기: 안쪽 namespace가 이기고, base·자기 클래스 범위를 본다, 앞 ::는 전역이다.
            Verify.Equal("rocks::ui::Color", Resolve(windows, "Color"), "inner namespace wins");
            Verify.Equal("rocks::Color", Resolve(windows, "::rocks::Color"), "global qualification");
            Verify.Equal("rocks::Actor::Kind", Resolve(windows, "Kind"), "inherited nested type through the base scope");
            Verify.Equal("rocks::ui::Door::Hinge", Resolve(windows, "Hinge"), "own nested type");
            // 대상 데이터 모델: usize만 다르다.
            var linux = new TypeSpellingResolver(knownTypes, knownTemplates, CoreKeywordTable.DataModel.Lp64);
            Verify.Equal("unsigned long long|unsigned long", Resolve(windows, "usize") + "|" + Resolve(linux, "usize"), "usize follows the data model");
            Verify.Equal("long long", Resolve(linux, "int64"), "int64 does not follow the data model");
            return Task.CompletedTask;
        });
        suite.Add("Meta.TypeSpellingRejectsUnknown", () =>
        {
            Verify.Contains("unknown type name 'Mystery'", Resolve(windows, "Mystery"), "unknown name");
            Verify.Contains("unknown type name 'Mystery'", Resolve(windows, "Array<Mystery>"), "unknown template argument");
            Verify.Contains("is not a template", Resolve(windows, "Vec3d<float>"), "alias used as a template");
            Verify.Contains("volatile", Resolve(windows, "volatile int32"), "volatile");
            Verify.Contains("unterminated template argument list", Resolve(windows, "Array<int32"), "unterminated template");
            Verify.Contains("member types of template instances", Resolve(windows, "Vector3<float>::Element"), "dependent member type");
            return Task.CompletedTask;
        });
    }
}
