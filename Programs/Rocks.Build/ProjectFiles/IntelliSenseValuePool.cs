namespace Rocks.Build;

/// <summary>
/// 모델을 만드는 동안 같은 IntelliSense 값을 하나로 모은다. 소스 × 구성은 십만 개가 넘지만 서로 다른 값은 수백 가지고, 값 하나의 include
/// 목록은 수십 KB다. 모으지 않으면 모델이 수십 GB를 쓴다. 한 스레드에서만 쓴다.
/// </summary>
internal sealed class IntelliSenseValuePool
{
    /// <summary>모듈의 명령이 함께 쓰는 앞부분(<see cref="SharedArguments.Common"/>)을 분류한 값이다.</summary>
    internal sealed record CommonValues(IReadOnlyList<string> Includes, IReadOnlyList<string> Defines, IReadOnlyList<string> Options);

    // 앞부분 목록(객체) → 분류한 값. null은 소스나 계획에 따라 뜻이 달라지는 인자가 있어 나눠 분류하지 않는 앞부분이다.
    private readonly Dictionary<IReadOnlyList<string>, CommonValues?> commonOf = new(ReferenceEqualityComparer.Instance);

    // 이은 글 → 그 내용의 대표 목록, 대표 목록(객체) → 번호.
    private readonly Dictionary<string, IReadOnlyList<string>> lists = new(StringComparer.Ordinal);

    private readonly Dictionary<IReadOnlyList<string>, int> listNumbers = new(ReferenceEqualityComparer.Instance);

    private readonly Dictionary<(int Includes, int Defines, int Forced, int Options), IntelliSenseValues> values = [];

    private readonly Dictionary<IntelliSenseValues, int> valueNumbers = new(ReferenceEqualityComparer.Instance);

    /// <summary>앞부분을 분류한다. 강제 include·언어·소스 인자가 있으면 null이다 — 부르는 쪽이 명령 전체를 분류한다.</summary>
    /// <param name="arguments">앞부분이다. 같은 객체면 처음 분류한 값을 돌려준다.</param>
    /// <param name="source">오류 문구에 쓸 소스다.</param>
    /// <exception cref="ArgumentException">분류표에 없는 인자.</exception>
    public CommonValues? Common(IReadOnlyList<string> arguments, string source)
    {
        if (commonOf.TryGetValue(arguments, out CommonValues? known))
        {
            return known;
        }

        var includes = new List<string>();
        var defines = new List<string>();
        var options = new List<string>();
        bool separable = true;
        foreach (string argument in arguments)
        {
            IntelliSenseArgument classified = IntelliSenseArguments.Classify(argument, source);
            switch (classified.Kind)
            {
                case IntelliSenseArgumentKind.Include:
                    includes.Add(classified.Value);
                    break;
                case IntelliSenseArgumentKind.Define:
                    defines.Add(classified.Value);
                    break;
                case IntelliSenseArgumentKind.Option:
                    options.Add(classified.Value);
                    break;
                case IntelliSenseArgumentKind.Dropped:
                    break;
                default:
                    separable = false;
                    break;
            }
        }

        CommonValues? result = separable ? new(Share(includes), Share(defines), options) : null;
        commonOf.Add(arguments, result);
        return result;
    }

    /// <summary>내용이 같은 값의 대표를 돌려준다. 처음 보는 내용이면 이 값이 대표다.</summary>
    public IntelliSenseValues Share(IntelliSenseValues value)
    {
        IReadOnlyList<string> includes = Share(value.Includes);
        IReadOnlyList<string> defines = Share(value.Defines);
        IReadOnlyList<string> forced = Share(value.ForcedIncludes);
        IReadOnlyList<string> options = Share(value.Options);
        var key = (listNumbers[includes], listNumbers[defines], listNumbers[forced], listNumbers[options]);
        if (!values.TryGetValue(key, out IntelliSenseValues? shared))
        {
            shared = new(includes, defines, forced, options);
            values.Add(key, shared);
            valueNumbers.Add(shared, valueNumbers.Count);
        }

        return shared;
    }

    /// <summary><see cref="Share(IntelliSenseValues)"/>가 돌려준 대표의 번호다. 내용이 같으면 같은 번호다.</summary>
    public int NumberOf(IntelliSenseValues shared) => valueNumbers[shared];

    private IReadOnlyList<string> Share(IReadOnlyList<string> list)
    {
        if (listNumbers.ContainsKey(list))
        {
            return list;
        }

        // 정규 텍스트(IntelliSenseValues.Canonical)와 같은 구분자라 같은 글이면 같은 값이다.
        string text = string.Join('\u001f', list);
        if (!lists.TryGetValue(text, out IReadOnlyList<string>? shared))
        {
            shared = list;
            lists.Add(text, shared);
            listNumbers.Add(shared, listNumbers.Count);
        }

        return shared;
    }
}
