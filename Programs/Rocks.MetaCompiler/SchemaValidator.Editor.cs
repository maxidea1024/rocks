using System.Globalization;

namespace Rocks.MetaCompiler;

// 필드 편집 메타데이터 지정자의 형식별 규칙이다(Docs/Design/EditorMetadata 2장·4.1절 — CU1b1). 값 모양·문자열 규칙은
// EditorSpecifiers가 이미 봤다. 여기서는 필드 종류가 정해진 뒤에만 알 수 있는 것을 본다: 노출이 필요한 지정자(RMC3401), 숫자 한정자의
// 종류·폭·순서(RMC3406·RMC3407), 지정자와 필드 종류(RMC3408), 단위 대상(RMC3409), 배열 제목 멤버(RMC3416), 표시 순서(RMC3417).
internal static partial class SchemaValidator
{
    private static readonly string[] SignedKinds = ["Int8", "Int16", "Int32", "Int64"];
    private static readonly string[] UnsignedKinds = ["UInt8", "UInt16", "UInt32", "UInt64"];
    private static readonly string[] RealKinds = ["Float32", "Float64"];

    // 숫자 한정자가 맞는 분류다. struct 대상은 모든 리플렉션 멤버(재귀)가 같은 분류일 때 그 분류다.
    private enum NumberClass
    {
        None,
        Signed,
        Unsigned,
        Real,
    }

    private static NumberClass ClassOfKind(string? kind) =>
        kind is null ? NumberClass.None
        : SignedKinds.Contains(kind) ? NumberClass.Signed
        : UnsignedKinds.Contains(kind) ? NumberClass.Unsigned
        : RealKinds.Contains(kind) ? NumberClass.Real
        : NumberClass.None;

    // 생성 코드가 쓰는 숫자 한정자 종류("Int"·"UInt"·"Float", 숫자가 아니면 "")다.
    internal static string EditNumberKind(FieldModel field, Func<string, ClassModel> find) => TargetNumberClass(field, find) switch
    {
        NumberClass.Signed => "Int",
        NumberClass.Unsigned => "UInt",
        NumberClass.Real => "Float",
        _ => "",
    };

    private static void ValidateEditorFields(Dictionary<string, ClassModel> classes, Func<string, ClassModel> find, Func<string, ClassModel?> tryFind,
        bool engineModule)
    {
        foreach (ClassModel model in classes.Values.Where(model => !model.IsEnum && !model.Imported).OrderBy(model => model.Name, StringComparer.Ordinal))
        {
            foreach (FieldModel field in model.OwnFields)
            {
                ValidateEditorField(model, field, find, tryFind, engineModule);
                ValidateEditorFilters(model, field, tryFind);
            }

            ValidateEditConditions(model, find, tryFind);
            ValidateCategoryCase(model);
        }
    }

    // 한 클래스(상속 필드 포함)의 필드 범주 경로는 대소문자만 다른 철자를 둘 수 없다(UiToolkit 7.3 (d) — 상위 경로 마디까지, RMC3405).
    // 타입 범주 목록(병합 값 — Hide·Show·AutoExpand·AutoCollapse·Prioritize)의 경로도 필드 범주와 같은 철자여야 한다(목록 대조는 대소문자를
    // 구분한다 — UE는 FName이라 무시하고 맞춘다. 철자가 다르면 숨김이 조용히 듣지 않는다).
    private static void ValidateCategoryCase(ClassModel model)
    {
        Dictionary<string, string> spellings = new(StringComparer.OrdinalIgnoreCase);
        void Check(string category, string where, SourceSite site)
        {
            string[] segments = category.Split('|');
            for (int count = 1; count <= segments.Length; ++count)
            {
                string path = string.Join('|', segments.Take(count));
                if (spellings.TryGetValue(path, out string? seen) && seen != path)
                {
                    throw new MetadataException($"{where}: Category path {path} differs only in case from {seen} in {model.Name}", "RMC3405",
                        "Spell the category the same way in every field and category list of the class (Docs/Design/UiToolkit/07-CorePrerequisites.ko.md 7.3 (d)).").At(site);
                }

                spellings.TryAdd(path, path);
            }
        }

        foreach (FieldModel field in model.Fields.Where(field => field.Spec.Category.Length != 0))
        {
            Check(field.Spec.Category, $"{field.Owner}::{field.Name}", field.Site);
        }

        TypeEditorSpec lists = model.EffectiveEditor;
        foreach (string category in lists.HideCategories.Concat(lists.ShowCategories).Concat(lists.AutoExpandCategories)
            .Concat(lists.AutoCollapseCategories).Concat(lists.PrioritizeCategories))
        {
            Check(category, model.Name + " category list", model.Site);
        }
    }

    // 편집 조건(EditorMetadata 3장 — RMC3410–3413)과 인라인 토글 규칙(3.5·3.6절)이다. 식은 필드를 선언한 타입(model — 기반 포함) 기준이다.
    private static void ValidateEditConditions(ClassModel model, Func<string, ClassModel> find, Func<string, ClassModel?> tryFind)
    {
        Dictionary<FieldModel, CompiledEditCondition> enableIf = [];
        foreach (FieldModel field in model.OwnFields)
        {
            FieldEditorSpec editor = field.Spec.Editor;
            string where = $"{field.Owner}::{field.Name}";
            if (editor.EnableIf.Length != 0)
            {
                enableIf[field] = EditConditionCompiler.Compile(model, field, "EnableIf", editor.EnableIf, find, tryFind);
            }

            if (editor.ShowIf.Length != 0)
            {
                EditConditionCompiler.Compile(model, field, "ShowIf", editor.ShowIf, find, tryFind);
            }

            bool inline = editor.HasFlag("InlineToggle");
            if (inline && (field.Kind != "Bool" || editor.Exposure != "Edit"))
            {
                throw new MetadataException($"{where}: InlineToggle applies only to bool fields with Edit", "RMC3413",
                    "The toggle writes the bool from another field's row, so the bool must be editable (Docs/Design/EditorMetadata section 3.5).").At(field.Site);
            }

            if (inline && (editor.EnableIf.Length != 0 || editor.ShowIf.Length != 0))
            {
                throw new MetadataException($"{where}: an InlineToggle bool cannot have EnableIf or ShowIf (its own row is hidden)", "RMC3413").At(field.Site);
            }

            if (editor.HasFlag("NoInlineToggle") && editor.EnableIf.Length == 0)
            {
                throw new MetadataException($"{where}: NoInlineToggle needs EnableIf", "RMC3413").At(field.Site);
            }
        }

        foreach ((FieldModel field, CompiledEditCondition condition) in enableIf)
        {
            // NoInlineToggle 필드의 행에는 체크 상자가 없으므로 맞출 것도 없다.
            if (condition.SingleBool is not { } toggle || !toggle.Spec.Editor.HasFlag("InlineToggle") ||
                field.Spec.Editor.HasFlag("NoInlineToggle"))
            {
                continue;
            }

            string where = $"{field.Owner}::{field.Name}";
            if (field.Spec.Editor.Scope != toggle.Spec.Editor.Scope)
            {
                throw new MetadataException($"{where}: EditScope must match the InlineToggle bool {toggle.Name}", "RMC3413",
                    "The toggle is drawn on this row, so both must be editable in the same place (Docs/Design/EditorMetadata section 3.5).").At(field.Site);
            }
        }

        foreach (FieldModel toggle in model.OwnFields.Where(field => field.Spec.Editor.HasFlag("InlineToggle")))
        {
            // 체크 상자는 NoInlineToggle이 아닌 필드의 행에만 보인다.
            bool shown = model.Fields.Any(field => field != toggle && field.Spec.Editor.EnableIf.Length != 0 &&
                !field.Spec.Editor.HasFlag("NoInlineToggle") &&
                (enableIf.TryGetValue(field, out CompiledEditCondition? own)
                    ? own
                    : EditConditionCompiler.Compile(model, field, "EnableIf", field.Spec.Editor.EnableIf, find, tryFind)).SingleBool == toggle);
            if (!shown)
            {
                throw new MetadataException($"{toggle.Owner}::{toggle.Name}: no field shows the InlineToggle bool: none without NoInlineToggle has an EnableIf that reads only this bool", "RMC3413",
                    "Its row is hidden, so it would not be editable anywhere; add EnableIf = \"" + (toggle.Spec.ToolName.Length != 0 ? toggle.Spec.ToolName : toggle.Name) +
                    "\" to the field it toggles or remove InlineToggle (Docs/Design/EditorMetadata sections 3.5 and 3.6).").At(toggle.Site);
            }
        }
    }

    // 타입 편집 메타데이터(EditorMetadata 2.9절 — RMC3418)를 검사하고 부모와 병합한 값(EffectiveEditor)을 채운다. 부모(기반 클래스)를 먼저
    // 채운다(이 모듈 기반은 재귀로, import 기반은 descriptor의 병합 값).
    private static void ValidateTypeEditors(Dictionary<string, ClassModel> classes, Func<string, ClassModel?> tryFind)
    {
        HashSet<string> done = new(StringComparer.Ordinal);
        void Resolve(ClassModel model, int depth)
        {
            if (model.Imported || !done.Add(model.Name))
            {
                return;
            }

            TypeEditorSpec own = model.Editor;
            if (own.NotPlaceable && !model.WorldOnly)
            {
                throw new MetadataException($"{model.Name}: NotPlaceable applies only to WorldOnly classes", "RMC3418",
                    "Only WorldOnly classes are placed in levels (Docs/Design/UiToolkit/07-CorePrerequisites.ko.md 7.3 (e)).").At(model.Site);
            }

            if (!model.IsClass)
            {
                model.EffectiveEditor = own;
                return;
            }

            // 뿌리 클래스도 빈 부모와 병합한다(UHT도 SuperClass 없이 MergeCategories를 돈다 — 숨긴 것이 없는 보임 항목은 남지 않는다).
            ClassModel? parent = model.Base.Length == 0 || model.Base == "rocks::Object" || depth > 64 ? null : tryFind(model.Base);
            if (parent is not null)
            {
                Resolve(parent, depth + 1);
            }

            TypeEditorSpec merged = own.MergeWith(parent?.EffectiveEditor ?? TypeEditorSpec.None, out IReadOnlyList<string> dropped);
            if (dropped.Count != 0)
            {
                throw new MetadataException($"{model.Name}: ShowCategories entry {dropped[0]} shows nothing (it is not hidden and no parent path of it is hidden)", "RMC3418",
                    "ShowCategories re-shows a category hidden by a base class (or a sub-category of a hidden path); remove the entry (Docs/Design/EditorMetadata section 2.9).").At(model.Site);
            }

            foreach ((string key, IReadOnlyList<string> list) in new[]
            {
                ("HideCategories", merged.HideCategories), ("ShowCategories", merged.ShowCategories),
                ("AutoExpandCategories", merged.AutoExpandCategories), ("AutoCollapseCategories", merged.AutoCollapseCategories),
            })
            {
                if (System.Text.Encoding.UTF8.GetByteCount(string.Join(';', list)) > EditorSpecifiers.MaxCategoryListBytes)
                {
                    throw new MetadataException($"{model.Name}: the merged {key} list exceeds {EditorSpecifiers.MaxCategoryListBytes} bytes", "RMC3418").At(model.Site);
                }
            }

            model.EffectiveEditor = MergeFieldOverrides(model, merged, parent?.EffectiveEditor ?? TypeEditorSpec.None);
        }

        foreach (ClassModel model in classes.Values.OrderBy(model => model.Name, StringComparer.Ordinal))
        {
            Resolve(model, 0);
        }

        // 이 모듈 타입 Category는 대소문자만 다른 철자를 둘 수 없다(7.3 (d) — 모듈 사이는 편집기가 합치고 진단한다).
        Dictionary<string, (string Path, ClassModel Type)> typeSpellings = new(StringComparer.OrdinalIgnoreCase);
        foreach (ClassModel model in classes.Values.Where(model => !model.Imported && model.Editor.Category.Length != 0)
            .OrderBy(model => model.Name, StringComparer.Ordinal))
        {
            string[] segments = model.Editor.Category.Split('|');
            for (int count = 1; count <= segments.Length; ++count)
            {
                string path = string.Join('|', segments.Take(count));
                if (typeSpellings.TryGetValue(path, out (string Path, ClassModel Type) seen) && seen.Path != path)
                {
                    throw new MetadataException($"{model.Name}: Category path {path} differs only in case from {seen.Path} of {seen.Type.Name}", "RMC3405",
                        "Spell type categories the same way across the module (Docs/Design/UiToolkit/07-CorePrerequisites.ko.md 7.3 (d)).").At(model.Site);
                }

                typeSpellings.TryAdd(path, (path, model));
            }
        }
    }

    // 하위 클래스 필드 숨김·여러 줄(EditorMetadata 2.12절 — RMC3420)을 검사하고 부모의 병합 값과 합친 필드 ID 목록을 merged에 채운다.
    // 숨김 = 부모 숨김 − 자기 ShowFields ∪ 자기 HideFields, 여러 줄 = 부모 여러 줄 ∪ 자기 MultiLineFields(부모 순서 뒤 자기 선언 순서).
    private static TypeEditorSpec MergeFieldOverrides(ClassModel model, TypeEditorSpec merged, TypeEditorSpec parent)
    {
        TypeEditorSpec own = model.Editor;
        FieldModel Find(string name, string key, bool ancestorOnly)
        {
            FieldModel? field = model.Fields.FirstOrDefault(candidate => string.Equals(candidate.EffectiveToolName, name, StringComparison.Ordinal));
            if (field is null)
            {
                throw new MetadataException($"{model.Name}: {key} entry {name} is not a field tool name of {model.Name} or its bases", "RMC3420").At(model.Site);
            }

            if (ancestorOnly && field.Owner == model.Name)
            {
                throw new MetadataException($"{model.Name}: {key} entry {name} is a field of {model.Name} itself", "RMC3420",
                    key == "MultiLineFields"
                        ? "Put the MultiLine specifier on the field instead (Docs/Design/EditorMetadata section 2.12)."
                        : "ShowFields re-shows a field hidden by a base class (Docs/Design/EditorMetadata section 2.12).").At(model.Site);
            }

            // 자기 행이 있는 필드만 받는다: 노출(Edit·DisplayOnly)되고 이벤트·InlineToggle bool(짝 필드 행 안의 토글)이 아니다.
            FieldEditorSpec editor = field.Spec.Editor;
            if (editor.Exposure.Length == 0 || field.IsEvent || editor.HasFlag("InlineToggle"))
            {
                throw new MetadataException($"{model.Name}: {key} entry {name} has no Inspector row of its own (not exposed, an event, or an InlineToggle bool)", "RMC3420",
                    "Hide the field whose row holds the toggle instead (Docs/Design/EditorMetadata section 2.12).").At(model.Site);
            }

            return field;
        }

        List<string> hidden = [.. parent.HiddenFieldIds];
        foreach (string name in own.ShowFields)
        {
            if (!hidden.Remove(Find(name, "ShowFields", ancestorOnly: true).Id))
            {
                throw new MetadataException($"{model.Name}: ShowFields entry {name} shows nothing (no base class hides it)", "RMC3420").At(model.Site);
            }
        }

        foreach (string name in own.HideFields)
        {
            string id = Find(name, "HideFields", ancestorOnly: false).Id;
            if (hidden.Contains(id))
            {
                throw new MetadataException($"{model.Name}: HideFields entry {name} hides nothing (a base class already hides it)", "RMC3420").At(model.Site);
            }

            hidden.Add(id);
        }

        List<string> multiLine = [.. parent.MultiLineFieldIds];
        foreach (string name in own.MultiLineFields)
        {
            FieldModel field = Find(name, "MultiLineFields", ancestorOnly: true);
            if (field.TargetKind is not ("Utf8String" or "Text"))
            {
                throw new MetadataException($"{model.Name}: MultiLineFields entry {name} is not a string or Text field", "RMC3420",
                    "MultiLine applies to string and Text fields and their containers (Docs/Design/EditorMetadata section 2.12).").At(model.Site);
            }

            if (field.Spec.Editor.HasFlag("MultiLine") || multiLine.Contains(field.Id))
            {
                throw new MetadataException($"{model.Name}: MultiLineFields entry {name} is already multi-line", "RMC3420").At(model.Site);
            }

            multiLine.Add(field.Id);
        }

        foreach ((string key, List<string> list) in new[] { ("hidden field", hidden), ("multi-line field", multiLine) })
        {
            if (list.Count > EditorSpecifiers.MaxTypeFieldOverrides)
            {
                throw new MetadataException($"{model.Name}: the merged {key} list has more than {EditorSpecifiers.MaxTypeFieldOverrides} fields", "RMC3420").At(model.Site);
            }
        }

        return merged with { HiddenFieldIds = hidden, MultiLineFieldIds = multiLine };
    }

    // name이 baseName이거나 그 파생인지다(기반 사슬 — rocks::Object는 모든 클래스의 기반).
    private static bool IsEditorTypeA(string name, string baseName, Func<string, ClassModel?> tryFind)
    {
        if (baseName == "rocks::Object" || name == baseName)
        {
            return true;
        }

        string current = name;
        for (int depth = 0; depth < 64 && tryFind(current) is ClassModel type && type.Base.Length != 0; ++depth)
        {
            if (type.Base == baseName)
            {
                return true;
            }

            current = type.Base;
        }

        return false;
    }

    // 후보 함수(Options — EditorMetadata 2.5절)를 찾는다: "Function"이면 model과 기반의 함수, "Type::Function"이면 그 타입(과 기반)의
    // 함수다. 없으면 null이다. 생성 코드(FunctionId·static)가 같은 함수로 찾는다.
    internal static FunctionModel? ResolveEditorOptions(ClassModel model, string options, Func<string, ClassModel?> tryFind)
    {
        int split = options.LastIndexOf("::", StringComparison.Ordinal);
        ClassModel? owner = split < 0 ? model : tryFind(options[..split]);
        string name = split < 0 ? options : options[(split + 2)..];
        for (int depth = 0; depth < 64 && owner is not null; ++depth)
        {
            if (owner.Functions.FirstOrDefault(function => function.Name == name) is FunctionModel found)
            {
                return found;
            }

            owner = owner.Base.Length != 0 && owner.Base != "rocks::Object" ? tryFind(owner.Base) : null;
        }

        return null;
    }

    // 필드별 enum 거름(EditorMetadata 2.11절 — RMC3419)이다. 대상은 Flags 아닌 enum(원소·Optional 값·Map 값 — Map 키는 미룬다)이고
    // 이름은 숨기지 않은 열거자의 도구 이름이다. 실효 후보가 비면 거부한다. 함께 쓰기·중복·상한은 EditorSpecifiers가 이미 봤다.
    // 값 목록은 생성 코드가 EditorEnumFilterValues로 다시 푼다.
    private static void ValidateEditorEnumFilter(FieldModel field, string where, Func<string, ClassModel?> tryFind)
    {
        FieldEditorSpec editor = field.Spec.Editor;
        IReadOnlyList<string> names = editor.AllowedValues.Count != 0 ? editor.AllowedValues : editor.ExcludedValues;
        if (names.Count == 0)
        {
            return;
        }

        string key = editor.AllowedValues.Count != 0 ? "AllowedValues" : "ExcludedValues";
        if (editor.Exposure.Length == 0)
        {
            throw new MetadataException($"{where}: {key} needs Edit or DisplayOnly", "RMC3401").At(field.Site);
        }

        ClassModel? type = field.TargetKind == "Enum" && field.Reference is string enumName ? tryFind(enumName) : null;
        if (type is not { IsEnum: true } || type.FlagsEnum)
        {
            throw new MetadataException($"{where}: {key} applies only to fields of a non-Flags enum (also as an array, set or map value or optional value)", "RMC3419",
                "Flags enums are edited as a check list; map keys are not filtered yet (Docs/Design/EditorMetadata section 2.11).").At(field.Site);
        }

        foreach (string name in names)
        {
            EnumeratorModel? value = type.Enumerators.FirstOrDefault(candidate => string.Equals(candidate.EffectiveToolName, name, StringComparison.Ordinal));
            if (value is null)
            {
                throw new MetadataException($"{where}: {key} entry {name} is not an enumerator tool name of {type.Name}", "RMC3419",
                    "Write the enumerator tool name without the enum ToolPrefix (the same spelling as Enum::Value in EnableIf conditions).").At(field.Site);
            }

            if (value.Hidden)
            {
                throw new MetadataException($"{where}: {key} entry {name} is a Hidden enumerator of {type.Name}", "RMC3419",
                    "Hidden enumerators are never offered; remove the entry (Docs/Design/EditorMetadata section 2.11).").At(field.Site);
            }
        }

        if (editor.ExcludedValues.Count != 0 && type.Enumerators.All(value => value.Hidden || editor.ExcludedValues.Contains(value.EffectiveToolName)))
        {
            throw new MetadataException($"{where}: ExcludedValues leaves no enumerator of {type.Name} to offer", "RMC3419").At(field.Site);
        }
    }

    // 필드별 enum 거름 목록의 열거자 값이다(지정자에 쓴 순서 — 런타임 FieldEditorMeta::allowedValues·excludedValues). 이 모듈 필드는 검사를 통과한
    // 이름이고, 상속 필드는 descriptor 이름이라 enum이 그 뒤 바뀌었으면 여기서 거부한다(기반 모듈을 다시 생성해야 한다).
    internal static IReadOnlyList<long> EditorEnumFilterValues(IReadOnlyList<string> names, ClassModel type) =>
        [.. names.Select(name => (type.Enumerators.FirstOrDefault(value => string.Equals(value.EffectiveToolName, name, StringComparison.Ordinal)) ??
            throw new MetadataException($"enum filter entry {name} is no longer an enumerator tool name of {type.Name}", "RMC3419",
                "Regenerate the module that declares the field so its descriptor matches the enum.")).Value)];

    // 저장되는 객체 참조 struct의 C++ 이름이다. 그 필드는 World 객체를 고르므로 참조 필드처럼 좁힌다(EditorMetadata 2.6절).
    private const string EntityReferenceType = "rocks::SoftEntityId";

    // 객체·클래스 필터와 후보 함수(EditorMetadata 2.5·2.6절 — RMC3408·RMC3414·RMC3415).
    private static void ValidateEditorFilters(ClassModel model, FieldModel field, Func<string, ClassModel?> tryFind)
    {
        FieldEditorSpec editor = field.Spec.Editor;
        string where = $"{field.Owner}::{field.Name}";
        string? target = field.TargetKind;
        bool referenceTarget = target is "ObjectReference" or "WeakObjectReference" or "SoftObjectReference" or "ClassReference";
        bool entityTarget = target == "Struct" && field.Reference == EntityReferenceType;
        bool filterTarget = referenceTarget || entityTarget || target is "AssetId" or "InstancedStruct";
        bool hasFilters = editor.AllowedTypes.Count != 0 || editor.ExcludedTypes.Count != 0 || editor.MustImplement.Length != 0;
        if ((hasFilters || editor.Options.Length != 0) && editor.Exposure.Length == 0)
        {
            throw new MetadataException($"{where}: editor specifiers need Edit or DisplayOnly", "RMC3401").At(field.Site);
        }

        if (hasFilters && !filterTarget)
        {
            throw new MetadataException($"{where}: AllowedTypes, ExcludedTypes and MustImplement apply only to object, class, soft and weak reference, SoftEntityId, AssetId and InstancedStruct fields", "RMC3415",
                "Docs/Design/EditorMetadata section 2.6.").At(field.Site);
        }

        foreach (string name in editor.AllowedTypes.Concat(editor.ExcludedTypes))
        {
            ClassModel? type = tryFind(name);
            if (type is null || type.IsEnum || (target == "InstancedStruct") != type.IsStruct)
            {
                string expected = target == "InstancedStruct" ? "a reflected struct" : "a reflected class or interface";
                throw new MetadataException($"{where}: type filter {name} is not {expected} visible to this module", "RMC3415",
                    "Use the C++ qualified name of a reflected type from this module or a module it depends on.").At(field.Site);
            }

            // 기대 타입과 무관한 클래스(파생도 조상도 아님)는 아무것도 고르지 않는다. interface는 구현 클래스로 넓힌다(UE와 같다).
            if (referenceTarget && !type.IsInterface && field.Reference is string expectedType &&
                !IsEditorTypeA(name, expectedType, tryFind) && !IsEditorTypeA(expectedType, name, tryFind))
            {
                throw new MetadataException($"{where}: type filter {name} is unrelated to the field type {expectedType}", "RMC3415").At(field.Site);
            }
        }

        if (editor.MustImplement.Length != 0 && (tryFind(editor.MustImplement) is not { IsInterface: true } || target == "InstancedStruct"))
        {
            throw new MetadataException($"{where}: MustImplement {editor.MustImplement} is not a reflected interface usable on this field", "RMC3415").At(field.Site);
        }

        ValidateEditorEnumFilter(field, where, tryFind);
        if (editor.HasFlag("AllowAbstract") && target != "ClassReference")
        {
            throw new MetadataException($"{where}: AllowAbstract applies only to class reference fields", "RMC3408").At(field.Site);
        }

        if (editor.HasFlag("NoClear") && !filterTarget)
        {
            throw new MetadataException($"{where}: NoClear applies only to reference, SoftEntityId, AssetId and InstancedStruct fields", "RMC3408").At(field.Site);
        }

        // 안쪽 객체를 만들어 담는 필드다(EditorMetadata 2.6절). 에셋은 패키지마다 하나라 안쪽에 만들 수 없고, 선언 subobject는 타입이 만든다.
        if (editor.HasFlag("Instanced") &&
            (target != "ObjectReference" || field.Spec.Subobject || (field.Reference is string held && IsEditorTypeA(held, "rocks::Asset", tryFind))))
        {
            throw new MetadataException($"{where}: Instanced applies only to strong object reference fields whose type is not an asset and that are not declared subobjects", "RMC3408",
                "The editor creates an object of the picked class inside the object that owns the field (Docs/Design/EditorMetadata section 2.6).").At(field.Site);
        }

        if (editor.Options.Length == 0)
        {
            return;
        }

        if (target is not ("Utf8String" or "Name"))
        {
            throw new MetadataException($"{where}: Options applies only to String and Name fields and their containers", "RMC3414").At(field.Site);
        }

        bool qualified = editor.Options.Contains("::", StringComparison.Ordinal);
        if (model.IsStruct && !qualified)
        {
            throw new MetadataException($"{where}: a struct member needs a static Options function (Type::Function)", "RMC3414",
                "A struct has no owner object to call a member function on (Docs/Design/EditorMetadata section 2.5).").At(field.Site);
        }

        FunctionModel? function = ResolveEditorOptions(model, editor.Options, tryFind);
        if (function is null || (qualified && !function.IsStatic) || !function.Spec.Pure || function.Parameters.Count != 0 || function.Spec.EditorOnly ||
            function.ReturnsResult || function.Result is not { IsArray: true, ElementKind: "Utf8String" or "Name" })
        {
            throw new MetadataException($"{where}: Options {editor.Options} must be a ROCKS_FUNCTION(Pure) without parameters returning Array<String> or Array<Name> (not EditorOnly{(qualified ? ", static" : "")})", "RMC3414",
                "Docs/Design/EditorMetadata section 2.5.").At(field.Site);
        }
    }

    // 필드 대상(컨테이너면 원소·값)의 숫자 분류다. struct면 멤버를 재귀로 보고, 분류가 섞이거나 숫자가 아닌 멤버가 있으면 None이다.
    private static NumberClass TargetNumberClass(FieldModel field, Func<string, ClassModel> find)
    {
        string? kind = field.TargetKind;
        if (kind == "Struct" && field.Reference is string structure)
        {
            return StructNumberClass(find(structure), find, 0);
        }

        return ClassOfKind(kind);
    }

    private static NumberClass StructNumberClass(ClassModel structure, Func<string, ClassModel> find, int depth)
    {
        if (depth > 16 || structure.Fields.Count == 0)
        {
            return NumberClass.None;
        }

        NumberClass common = NumberClass.None;
        foreach (FieldModel member in structure.Fields)
        {
            // 컨테이너 멤버는 원소로, Map은 값으로 본다(PerPlatformFloat의 perPlatform — EditorMetadata 2.4절).
            NumberClass memberClass = member.TargetKind == "Struct" && member.Reference is string inner
                ? StructNumberClass(find(inner), find, depth + 1)
                : ClassOfKind(member.TargetKind);
            if (memberClass == NumberClass.None || (common != NumberClass.None && memberClass != common))
            {
                return NumberClass.None;
            }

            common = memberClass;
        }

        return common;
    }

    private static void ValidateEditorField(ClassModel model, FieldModel field, Func<string, ClassModel> find, Func<string, ClassModel?> tryFind,
        bool engineModule)
    {
        FieldEditorSpec editor = field.Spec.Editor;
        string where = $"{field.Owner}::{field.Name}";
        bool exposed = editor.Exposure.Length != 0;
        // 노출이 필요한 지정자(EditorMetadata 2.1절): 범위·단위·표시 플래그·배열 제목·표시 순서와 Category. DisplayName·Help는 실행 중
        // 소비처(콘솔 설정·명령줄)가 있어 노출 없이 받고, 이벤트 필드의 Category도 받는다(EventReflection ED14).
        bool needsExposure = editor.Flags.Count != 0 || editor.Min.Length != 0 || editor.Max.Length != 0 || editor.SliderMin.Length != 0 ||
            editor.SliderMax.Length != 0 || editor.Step.Length != 0 || editor.SliderExponent.Length != 0 || editor.Units.Length != 0 ||
            editor.ElementTitle.Length != 0 || editor.DisplayAfter.Length != 0 || editor.EnableIf.Length != 0 || editor.ShowIf.Length != 0 ||
            (field.Spec.Category.Length != 0 && !field.IsEvent);
        if (needsExposure && !exposed)
        {
            throw new MetadataException($"{where}: editor specifiers need Edit or DisplayOnly", "RMC3401",
                "Add Edit (editable Inspector row) or DisplayOnly (read-only row); fields without either are not shown (Docs/Design/EditorMetadata section 2.1).").At(field.Site);
        }

        if (exposed && field.IsEvent)
        {
            throw new MetadataException($"{where}: an Event field is not an Inspector row", "RMC3408",
                "Remove Edit/DisplayOnly; events are bound in the event binding UI (Docs/Design/EditorMetadata section 2.1).").At(field.Site);
        }

        // 엔진 모듈의 노출 필드는 범주가 있어야 한다(UE와 같다 — UhtProperty.cs:2552-2560, EditorMetadata 2.1절).
        if (engineModule && exposed && field.Spec.Category.Length == 0)
        {
            throw new MetadataException($"{where}: an exposed field of an engine module needs a Category", "RMC3403",
                "Add Category = \"A|B\" (Docs/Design/EditorMetadata section 2.1).").At(field.Site);
        }

        // 편집 위치(UiToolkit 7.3 (a)): WorldOnly·Widget 클래스(기반 체인에 rocks::Widget) 필드와 struct 멤버만(EditorMetadata 1.6절).
        bool widget = !model.IsStruct && IsEditorTypeA(model.Name, "rocks::Widget", tryFind);
        if (editor.Scope.Length != 0 && !model.IsStruct && !model.WorldOnly && !widget)
        {
            throw new MetadataException($"{where}: EditScope applies only to WorldOnly and widget class fields and struct members", "RMC3402",
                "Archetype and instance are separate only for prefab nodes (WorldOnly classes) and UI widgets; remove EditScope here (Docs/Design/UiToolkit/07-CorePrerequisites.ko.md 7.3 (a)).").At(field.Site);
        }

        // Atomic struct는 통째 단위라 멤버만 따로 막을 수 없다(UiToolkit 7.3 (a)).
        if (editor.Scope.Length != 0 && model.IsStruct && model.Atomic)
        {
            throw new MetadataException($"{where}: a member of an Atomic struct cannot have EditScope", "RMC3402",
                "An Atomic struct is edited as one value; put EditScope on the field that holds the struct (Docs/Design/UiToolkit/07-CorePrerequisites.ko.md 7.3 (a)).").At(field.Site);
        }

        // 바깥 필드 위치와 struct 안 멤버 위치가 반대면 그 멤버는 어디서도 편집할 수 없다(정적 모순 — 7.3 (a) 중첩 전파).
        if (editor.Scope.Length != 0 && field.TargetKind == "Struct" && field.Reference is string held &&
            FindOppositeScope(find(held), editor.Scope, find, 0) is FieldModel opposite)
        {
            throw new MetadataException($"{where}: EditScope = \"{editor.Scope}\" contradicts {opposite.Owner}::{opposite.Name} (EditScope = \"{opposite.Spec.Editor.Scope}\") inside the struct", "RMC3402",
                "The effective place is the intersection along the path, so the inner member could never be edited (Docs/Design/UiToolkit/07-CorePrerequisites.ko.md 7.3 (a)).").At(field.Site);
        }

        NumberClass numbers = TargetNumberClass(field, find);
        string[] limits = [editor.Min, editor.Max, editor.SliderMin, editor.SliderMax, editor.Step, editor.SliderExponent];
        bool hasNumbers = limits.Any(limit => limit.Length != 0);
        if ((hasNumbers || editor.Units.Length != 0) && numbers == NumberClass.None)
        {
            throw new MetadataException($"{where}: Min, Max, SliderMin, SliderMax, Step, SliderExponent and Units apply only to numeric fields", "RMC3408",
                "Use them on integer or floating-point fields, their containers, or structs whose members are all numbers of one kind (Docs/Design/EditorMetadata sections 2.3-2.4).").At(field.Site);
        }

        if (hasNumbers)
        {
            ValidateEditorNumbers(field, editor, numbers, where, find);
            if (field.TargetKind == "Struct" && field.Reference is string structure)
            {
                ValidateInnerRanges(field, numbers, where, find(structure), find, 0);
            }
        }

        // 표시 문구 Text도 여러 줄 입력을 받는다(EditorMetadata 2.2절 MultiLine — UE FText MultiLine과 같다).
        bool StringTarget() => field.TargetKind is "Utf8String" or "Text";
        bool StructTarget() => field.TargetKind == "Struct";
        // Core 색 타입은 CoreTypeBindings 미러(ColorBinding 등)로 들어오므로 미러가 묶는 실제 타입 이름으로 본다.
        bool ColorTarget() => field.TargetKind == "Struct" && field.Reference is string color && tryFind(color) is ClassModel colorType &&
            (colorType.Binds.Length != 0 ? colorType.Binds : colorType.Name) is "rocks::LinearColor" or "rocks::Color";
        (string Flag, Func<bool> Allowed, string Where)[] flagRules =
        [
            ("MultiLine", StringTarget, "string and Text fields"),
            ("FlattenStruct", () => field.Kind == "Struct" || field.IsInstancedStruct, "struct and instanced struct fields"),
            ("NoAlpha", ColorTarget, "LinearColor and Color fields"),
            ("FixedSize", () => field.IsArray || field.IsMap || field.IsSet, "arrays, maps and sets"),
            ("FixedOrder", () => field.IsArray, "arrays"),
            ("NoDuplicate", () => field.IsArray || field.IsMap || field.IsSet, "arrays, maps and sets"),
        ];
        foreach ((string flag, Func<bool> allowed, string target) in flagRules)
        {
            if (editor.HasFlag(flag) && !allowed())
            {
                throw new MetadataException($"{where}: {flag} applies only to {target}", "RMC3408").At(field.Site);
            }
        }

        if (editor.ElementTitle.Length != 0)
        {
            ValidateElementTitle(field, editor.ElementTitle, find, where, StructTarget() && (field.HasElement));
        }

        if (editor.DisplayAfter.Length != 0)
        {
            FieldModel? target = model.Fields.FirstOrDefault(candidate =>
                string.Equals(candidate.Spec.ToolName.Length != 0 ? candidate.Spec.ToolName : candidate.Name, editor.DisplayAfter, StringComparison.Ordinal));
            if (target is null || ReferenceEquals(target, field) || target.Name == field.Name)
            {
                throw new MetadataException($"{where}: DisplayAfter names no other field of {model.Name}", "RMC3417",
                    "Name a field (tool name) of this class or a base class.").At(field.Site);
            }

            if (target.Spec.Editor.Exposure.Length == 0 || target.Spec.Category != field.Spec.Category)
            {
                throw new MetadataException($"{where}: DisplayAfter target {editor.DisplayAfter} must be an exposed field of the same Category", "RMC3417").At(field.Site);
            }

            // 순환(A 뒤 B, B 뒤 A …)을 막는다.
            HashSet<string> seen = new(StringComparer.Ordinal) { field.Name };
            FieldModel? cursor = target;
            while (cursor is not null && cursor.Spec.Editor.DisplayAfter.Length != 0)
            {
                if (!seen.Add(cursor.Name))
                {
                    throw new MetadataException($"{where}: DisplayAfter forms a cycle", "RMC3417").At(field.Site);
                }

                string next = cursor.Spec.Editor.DisplayAfter;
                cursor = model.Fields.FirstOrDefault(candidate =>
                    string.Equals(candidate.Spec.ToolName.Length != 0 ? candidate.Spec.ToolName : candidate.Name, next, StringComparison.Ordinal));
            }
        }
    }

    // 숫자 한정자가 닿는 값 종류다: struct 대상은 리플렉션 멤버(재귀)의 잎 종류 전부, 아니면 대상 종류 하나다.
    private static IReadOnlyList<string> EditLeafKinds(FieldModel field, Func<string, ClassModel> find)
    {
        List<string> kinds = [];
        void Collect(ClassModel structure, int depth)
        {
            foreach (FieldModel member in structure.Fields)
            {
                if (member.TargetKind == "Struct" && member.Reference is string inner && depth < 16)
                {
                    Collect(find(inner), depth + 1);
                }
                else if (!kinds.Contains(member.TargetKind))
                {
                    kinds.Add(member.TargetKind);
                }
            }
        }

        if (field.TargetKind == "Struct" && field.Reference is string structure)
        {
            Collect(find(structure), 0);
        }
        else if (field.TargetKind is string kind)
        {
            kinds.Add(kind);
        }

        return kinds;
    }

    // 실수 한정자를 float로 반올림하는지다: 닿는 값이 모두 Float32일 때(Vector3f 같은 float struct 포함 — EditorMetadata 2.3절).
    internal static bool EditFloat32(FieldModel field, Func<string, ClassModel> find)
    {
        IReadOnlyList<string> kinds = EditLeafKinds(field, find);
        return kinds.Count != 0 && kinds.All(kind => kind == "Float32");
    }

    // structure 멤버(재귀 — struct 값과 struct 원소 컨테이너)에서 scope와 반대 EditScope를 가진 첫 멤버다.
    private static FieldModel? FindOppositeScope(ClassModel structure, string scope, Func<string, ClassModel> find, int depth)
    {
        foreach (FieldModel member in structure.Fields)
        {
            string inner = member.Spec.Editor.Scope;
            if (inner.Length != 0 && inner != scope)
            {
                return member;
            }

            if (depth < 16 && member.TargetKind == "Struct" && member.Reference is string nested &&
                FindOppositeScope(find(nested), scope, find, depth + 1) is FieldModel found)
            {
                return found;
            }
        }

        return null;
    }

    private static void ValidateEditorNumbers(FieldModel field, FieldEditorSpec editor, NumberClass numbers, string where, Func<string, ClassModel> find)
    {
        IReadOnlyList<string> leafKinds = EditLeafKinds(field, find);
        string? kind = numbers == NumberClass.Real ? (EditFloat32(field, find) ? "Float32" : "Float64") : field.TargetKind;
        (string Name, string Token)[] values =
            [("Min", editor.Min), ("Max", editor.Max), ("SliderMin", editor.SliderMin), ("SliderMax", editor.SliderMax), ("Step", editor.Step)];
        Dictionary<string, decimal> exact = new(StringComparer.Ordinal);
        Dictionary<string, double> real = new(StringComparer.Ordinal);
        foreach ((string name, string token) in values.Where(value => value.Token.Length != 0))
        {
            if (numbers is NumberClass.Signed or NumberClass.Unsigned)
            {
                if (!EditorSpecifiers.IsIntegerToken(token) || !decimal.TryParse(token, NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture, out decimal value) ||
                    !leafKinds.All(leaf => FitsEditInteger(value, leaf)))
                {
                    throw new MetadataException($"{where}: {name} = {token} is not an integer value of the field type", "RMC3406").At(field.Site);
                }

                exact[name] = value;
            }
            else
            {
                double value = EditorSpecifiers.ParseReal(token);
                if (double.IsInfinity(value) || double.IsNaN(value))
                {
                    throw new MetadataException($"{where}: {name} = {token} is out of range", "RMC3406").At(field.Site);
                }

                // Float32 필드의 한정자는 float로 반올림한 값으로 비교·저장한다(EditorMetadata 2.3절).
                real[name] = kind == "Float32" ? (double)(float)value : value;
                if (kind == "Float32" && float.IsInfinity((float)value))
                {
                    throw new MetadataException($"{where}: {name} = {token} is out of the float range", "RMC3406").At(field.Site);
                }
            }
        }

        if (editor.SliderExponent.Length != 0)
        {
            double exponent = EditorSpecifiers.ParseReal(editor.SliderExponent);
            if (!(exponent > 0.0) || double.IsInfinity(exponent))
            {
                throw new MetadataException($"{where}: SliderExponent must be greater than 0", "RMC3406").At(field.Site);
            }
        }

        int Compare(string left, string right) =>
            exact.Count != 0 ? exact[left].CompareTo(exact[right]) : real[left].CompareTo(real[right]);
        bool Has(string name) => exact.ContainsKey(name) || real.ContainsKey(name);
        if (Has("Step") && (exact.TryGetValue("Step", out decimal step) ? step <= 0 : real["Step"] <= 0.0))
        {
            throw new MetadataException($"{where}: Step must be greater than 0", "RMC3406").At(field.Site);
        }

        (string Low, string High)[] ordered = [("Min", "Max"), ("SliderMin", "SliderMax"), ("Min", "SliderMin"), ("SliderMax", "Max")];
        foreach ((string low, string high) in ordered)
        {
            if (Has(low) && Has(high) && Compare(low, high) > 0)
            {
                throw new MetadataException($"{where}: {low} must not exceed {high}", "RMC3407",
                    "The slider range must lie inside Min..Max and each lower bound must not exceed its upper bound (Docs/Design/EditorMetadata section 2.3).").At(field.Site);
            }
        }

        string? effectiveLow = Has("SliderMin") ? "SliderMin" : Has("Min") ? "Min" : null;
        string? effectiveHigh = Has("SliderMax") ? "SliderMax" : Has("Max") ? "Max" : null;
        // 실효 끌기 범위는 아래 끝이 위 끝보다 작아야 한다(같으면 빈 범위, 크면 뒤집힘 — SliderMin > Max, SliderMax < Min).
        if (effectiveLow is not null && effectiveHigh is not null && Compare(effectiveLow, effectiveHigh) >= 0)
        {
            throw new MetadataException($"{where}: the slider range is empty or inverted ({effectiveLow} is not below {effectiveHigh})", "RMC3407").At(field.Site);
        }
    }

    // struct 필드의 강제 범위와 안 멤버의 강제 범위가 겹치는지다(EditorMetadata 2.3절 5). 겹치지 않으면 어떤 값도 둘을 함께 지킬 수
    // 없다.
    private static void ValidateInnerRanges(FieldModel field, NumberClass numbers, string where, ClassModel structure, Func<string, ClassModel> find, int depth)
    {
        bool integer = numbers is NumberClass.Signed or NumberClass.Unsigned;
        bool Disjoint(string low, bool exclusiveLow, string high, bool exclusiveHigh)
        {
            if (low.Length == 0 || high.Length == 0)
            {
                return false;
            }

            int order;
            if (integer)
            {
                // 정수가 아닌 토큰은 그 필드 자신의 검사가 알린다.
                if (!decimal.TryParse(low, NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture, out decimal lowValue) ||
                    !decimal.TryParse(high, NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture, out decimal highValue))
                {
                    return false;
                }

                order = lowValue.CompareTo(highValue);
            }
            else
            {
                order = EditorSpecifiers.ParseReal(low).CompareTo(EditorSpecifiers.ParseReal(high));
            }

            return order > 0 || (order == 0 && (exclusiveLow || exclusiveHigh));
        }

        FieldEditorSpec outer = field.Spec.Editor;
        foreach (FieldModel member in structure.Fields)
        {
            FieldEditorSpec inner = member.Spec.Editor;
            if (Disjoint(outer.Min, outer.HasFlag("ExclusiveMin"), inner.Max, inner.HasFlag("ExclusiveMax")) ||
                Disjoint(inner.Min, inner.HasFlag("ExclusiveMin"), outer.Max, outer.HasFlag("ExclusiveMax")))
            {
                throw new MetadataException($"{where}: the range does not overlap the range of {member.Owner}::{member.Name} inside the struct", "RMC3407",
                    "A range on a struct field applies to every number in the struct (Docs/Design/EditorMetadata section 2.3).").At(field.Site);
            }

            if (depth < 16 && member.TargetKind == "Struct" && member.Reference is string nested)
            {
                ValidateInnerRanges(field, numbers, where, find(nested), find, depth + 1);
            }
        }
    }

    // 정수 값이 그 정수 종류 범위 안인지다(범위 한정자와 편집 조건 리터럴이 같이 쓴다).
    internal static bool FitsEditInteger(decimal value, string kind) => kind switch
    {
        "Int8" => value is >= sbyte.MinValue and <= sbyte.MaxValue,
        "Int16" => value is >= short.MinValue and <= short.MaxValue,
        "Int32" => value is >= int.MinValue and <= int.MaxValue,
        "Int64" => value is >= long.MinValue and <= long.MaxValue,
        "UInt8" => value is >= 0 and <= byte.MaxValue,
        "UInt16" => value is >= 0 and <= ushort.MaxValue,
        "UInt32" => value is >= 0 and <= uint.MaxValue,
        "UInt64" => value is >= 0 and <= ulong.MaxValue,
        _ => false,
    };

    // ElementTitle(EditorMetadata 2.7절): struct 원소(또는 Map struct 값) 컨테이너에만. "{member}" 자리표시자의 멤버(도구 이름)를 확인한다.
    // 자리표시자가 없으면 원문 전체가 멤버 이름이다("name" = "{name}").
    private static void ValidateElementTitle(FieldModel field, string title, Func<string, ClassModel> find, string where, bool structElements)
    {
        if (!structElements || field.Reference is not string structure)
        {
            throw new MetadataException($"{where}: ElementTitle applies only to containers of structs", "RMC3416").At(field.Site);
        }

        ClassModel element = find(structure);
        bool Known(string name) => element.Fields.Any(member =>
            string.Equals(member.Spec.ToolName.Length != 0 ? member.Spec.ToolName : member.Name, name, StringComparison.Ordinal));
        if (!title.Contains('{'))
        {
            if (!Known(title))
            {
                throw new MetadataException($"{where}: ElementTitle names no member of {structure}", "RMC3416").At(field.Site);
            }

            return;
        }

        int position = 0;
        while (position < title.Length)
        {
            int open = title.IndexOf('{', position);
            int close = title.IndexOf('}', position);
            if (open < 0)
            {
                if (close >= 0)
                {
                    throw new MetadataException($"{where}: ElementTitle has an unmatched '}}'", "RMC3416").At(field.Site);
                }

                break;
            }

            close = title.IndexOf('}', open);
            if (close < 0 || (title.IndexOf('}', position) is int early && early >= 0 && early < open))
            {
                throw new MetadataException($"{where}: ElementTitle has an unmatched brace", "RMC3416").At(field.Site);
            }

            string name = title[(open + 1)..close];
            if (!Specifiers.IsAsciiIdentifier(name) || !Known(name))
            {
                throw new MetadataException($"{where}: ElementTitle placeholder {{{name}}} names no member of {structure}", "RMC3416").At(field.Site);
            }

            position = close + 1;
        }
    }
}
