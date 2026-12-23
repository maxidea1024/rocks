namespace Rocks.MetaCompiler;

/// <summary>
/// Core 키워드 표다(Docs/Design/ReflectionHeaderParser.ko.md 5절 — UE UHT 프로퍼티 키워드 표·TypeRedirects 대응). 리플렉션 헤더가 쓰는 Core 이름을 clang이
/// 내던 정규 철자로 바꾸는 자료다.
/// <list type="bullet">
/// <item><see cref="Aliases"/>: namespace에 속한 별칭 → 정규 철자. 정수 별칭은 대상 데이터 모델(LLP64·LP64)에 따라 다르다.</item>
/// <item><see cref="Values"/>: 별칭이 아닌 Core 값·클래스 이름(정규 철자 = 한정 이름).</item>
/// <item><see cref="Templates"/>: Core 템플릿과 그 기본 인자(정규 철자). 기본값과 같은 끝 인자는 clang처럼 철자에서 뺀다(<c>ObjectRef&lt;Object&gt;</c> →
/// <c>rocks::ObjectRef&lt;&gt;</c>). 인자 철자의 <c>{0}</c>은 첫 인자의 정규 철자다(<c>SeededHash&lt;K&gt;</c>).</item>
/// </list>
/// 표가 Core 헤더와 맞는지는 CoreTypeBindings 생성 소스의 static_assert가 확인한다(같은 문서 HP2 — 표가 어긋나면 그 빌드에서 깨진다).
/// </summary>
internal static class CoreKeywordTable
{
    /// <summary>
    /// <c>usize</c>·<c>isize</c>(<c>decltype(sizeof(0))</c> — Core/Types.h)의 데이터 모델이다(Windows는 LLP64 — <c>unsigned long long</c>, 그 밖 64비트 대상은
    /// LP64 — <c>unsigned long</c>). <c>int64</c>·<c>uint64</c>는 Core가 모든 대상에서 <c>long long</c>으로 정의하므로 모델과 무관하다.
    /// </summary>
    public enum DataModel
    {
        Llp64,
        Lp64
    }

    /// <summary>namespace 별칭 → 정규 철자다(데이터 모델별).</summary>
    public static IReadOnlyDictionary<string, string> Aliases(DataModel model) => model == DataModel.Llp64 ? Llp64Aliases : Lp64Aliases;

    /// <summary>별칭이 아닌 Core 이름이다(정규 철자 = 그 이름).</summary>
    public static readonly IReadOnlySet<string> Values = new HashSet<string>(StringComparer.Ordinal)
    {
        "rocks::String", "rocks::Name", "rocks::Guid", "rocks::Text", "rocks::AssetId", "rocks::ContentHash", "rocks::Object", "rocks::ObjectHandle",
        "rocks::StringView", "rocks::Allocator", "rocks::PropertyBag"
    };

    /// <summary>Core 템플릿 → 매개변수 기본 인자(없으면 null, 가변 인자 템플릿은 빈 배열이고 <see cref="Variadic"/>에 든다).</summary>
    public static readonly IReadOnlyDictionary<string, string?[]> Templates = new Dictionary<string, string?[]>(StringComparer.Ordinal)
    {
        ["rocks::Array"] = [null],
        ["rocks::NetArray"] = [null],
        ["rocks::NetList"] = [null],
        ["rocks::NetMap"] = [null, null],
        ["rocks::NetSet"] = [null],
        ["rocks::Optional"] = [null],
        ["rocks::OrderedMap"] = [null, null, "rocks::SeededHash<{0}>", "rocks::Equal<{0}>"],
        ["rocks::OrderedSet"] = [null, "rocks::SeededHash<{0}>", "rocks::Equal<{0}>"],
        ["rocks::HashMap"] = [null, null, "rocks::SeededHash<{0}>", "rocks::Equal<{0}>"],
        ["rocks::HashSet"] = [null, "rocks::SeededHash<{0}>", "rocks::Equal<{0}>"],
        ["rocks::ObjectRef"] = ["rocks::Object"],
        ["rocks::SoftObjectRef"] = ["rocks::Object"],
        ["rocks::WeakObjectRef"] = ["rocks::Object"],
        ["rocks::ClassRef"] = [null],
        ["rocks::ObjectRefArray"] = ["rocks::Object"],
        ["rocks::StructRefArray"] = [null],
        ["rocks::ObjectRefMap"] = [null, "rocks::Object"],
        ["rocks::InstancedStruct"] = ["void"],
        ["rocks::Event"] = [],
        ["rocks::Result"] = [null],
        ["rocks::SharedPtr"] = [null],
        ["rocks::WeakPtr"] = [null],
        ["rocks::UniquePtr"] = [null],
        ["rocks::Span"] = [null],
        ["rocks::Delegate"] = [null],
        ["rocks::MulticastDelegate"] = [null],
        ["rocks::SeededHash"] = [null],
        ["rocks::Equal"] = [null]
    };

    /// <summary>가변 인자 템플릿이다(기본 인자 비교 없이 인자를 그대로 쓴다).</summary>
    public static readonly IReadOnlySet<string> Variadic = new HashSet<string>(StringComparer.Ordinal) { "rocks::Event" };

    // 정수 별칭(rocks::int8 … — Core/Types.h)과 Core 수학 별칭(Core/Math)이다.
    private static readonly Dictionary<string, string> CommonAliases = new(StringComparer.Ordinal)
    {
        ["rocks::int8"] = "signed char",
        ["rocks::int16"] = "short",
        ["rocks::int32"] = "int",
        ["rocks::uint8"] = "unsigned char",
        ["rocks::uint16"] = "unsigned short",
        ["rocks::uint32"] = "unsigned int",
        ["rocks::int64"] = "long long",
        ["rocks::uint64"] = "unsigned long long",
        ["rocks::TypeId"] = "rocks::Guid",
        ["rocks::Vec2"] = "rocks::Vector2<float>",
        ["rocks::Vec2d"] = "rocks::Vector2<double>",
        ["rocks::Vec3"] = "rocks::Vector3<float>",
        ["rocks::Vec3d"] = "rocks::Vector3<double>",
        ["rocks::Vec4"] = "rocks::Vector4<float>",
        ["rocks::Vec4d"] = "rocks::Vector4<double>",
        ["rocks::Quat"] = "rocks::Quaternion<float>",
        ["rocks::Quatd"] = "rocks::Quaternion<double>",
        ["rocks::Transform3f"] = "rocks::Transform3<float>",
        ["rocks::Transform3d"] = "rocks::Transform3<double>",
        ["rocks::Mat4"] = "rocks::Matrix4<float>",
        ["rocks::Mat4d"] = "rocks::Matrix4<double>"
    };

    private static readonly Dictionary<string, string> Llp64Aliases = new(CommonAliases, StringComparer.Ordinal)
    {
        ["rocks::usize"] = "unsigned long long",
        ["rocks::isize"] = "long long"
    };

    private static readonly Dictionary<string, string> Lp64Aliases = new(CommonAliases, StringComparer.Ordinal)
    {
        ["rocks::usize"] = "unsigned long",
        ["rocks::isize"] = "long"
    };
}
