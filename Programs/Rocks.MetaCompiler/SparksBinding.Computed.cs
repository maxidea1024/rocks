using System.Text.Json;

namespace Rocks.MetaCompiler;

// Sparks binding schema의 계산 속성(Docs/Design/SparksBinding.ko.md EI1d B30–B37)이다. ROCKS_FUNCTION(ScriptGetter = "X")·ScriptSetter = "X"인
// 접근자 함수 쌍을 `fields` 배열의 `computed` 항목(getter·setter FunctionId)으로 낸다. 접근자는 `functions`에 나오지 않는다.
internal static partial class SparksBinding
{
    private const string ComputedRemedy = "remove ScriptGetter/ScriptSetter from the accessor";

    private const string ShapeRemedy =
        "A getter is a Pure const member with no parameters returning a value; a setter is a non-const, non-Pure member with one parameter of the " +
        "property type returning void or Result<void> (SparksBinding B31).";

    // 계산 속성 하나다. Setter가 null이면 읽기 전용이다.
    private sealed record ComputedProperty(string Name, FunctionModel Getter, FunctionModel? Setter);

    // 타입의 자기 계산 속성이다(getter 선언 순서). 짝·모양은 CheckComputed가 이미 보았다고 본다 — setter는 같은 이름의 것이다.
    private static List<ComputedProperty> ComputedOf(ClassModel type) =>
        [.. type.Functions.Where(function => function.Spec.ScriptGetter.Length != 0).Select(getter => new ComputedProperty(getter.Spec.ScriptGetter, getter,
            type.Functions.FirstOrDefault(function => function.Spec.ScriptSetter == getter.Spec.ScriptGetter)))];

    // 이 모듈 타입의 접근자 규칙이다(B31·B32): 노출 타입·EditorOnly, 모양, 짝(같은 클래스에 getter 하나·setter 하나, setter만은 안 됨), 이름,
    // 속성 표기와 getter·setter 표기 일치.
    private static void CheckComputed(SchemaModel schema, ClassModel owner, SparksNames names)
    {
        List<FunctionModel> accessors = [.. owner.Functions.Where(function => function.Spec.ScriptProperty.Length != 0)];
        foreach (FunctionModel function in accessors)
        {
            string symbol = owner.Name + "::" + function.Name;
            bool getter = function.Spec.ScriptGetter.Length != 0;
            string specifier = getter ? "ScriptGetter" : "ScriptSetter";
            bool hiddenOwner = IsHiddenEditorOnly(owner);
            if (hiddenOwner || function.Spec.EditorOnly)
            {
                throw new MetadataException($"{symbol}: an EditorOnly accessor{(hiddenOwner ? " of the EditorOnly type " + owner.Name : "")} cannot back a Sparks property",
                    "RMC2607", $"Editor-only functions are not in shipping builds; remove {specifier}.").At(function.Site);
            }

            if (!owner.ScriptType)
            {
                throw new MetadataException($"{symbol}: the function is a Sparks property accessor but {owner.Name} is not a Sparks type", "RMC2608",
                    $"Add ScriptType (or ScriptExtensible) to the type, or remove {specifier} from the function.").At(function.Site);
            }

            string? shape = getter
                ? function.IsStatic ? "is static" : !function.IsConst ? "is not const" : !function.Spec.Pure ? "is not Pure" :
                    function.Parameters.Count != 0 ? "has parameters" : function.ReturnsResult ? "returns a Result" : function.Result is null ? "returns void" : null
                : function.IsStatic ? "is static" : function.IsConst ? "is const" : function.Spec.Pure ? "is Pure" :
                    function.Parameters.Count != 1 ? "does not take exactly one parameter" : function.Result is not null ? "returns a value" : null;
            if (shape is not null)
            {
                throw new MetadataException($"{symbol}: the {(getter ? "getter" : "setter")} of the Sparks property '{function.Spec.ScriptProperty}' {shape}", "RMC2609",
                    ShapeRemedy).At(function.Site);
            }
        }

        foreach (IGrouping<string, FunctionModel> group in accessors.GroupBy(function => function.Spec.ScriptProperty, StringComparer.Ordinal))
        {
            FunctionModel[] getters = [.. group.Where(function => function.Spec.ScriptGetter.Length != 0)];
            FunctionModel[] setters = [.. group.Where(function => function.Spec.ScriptSetter.Length != 0)];
            FunctionModel first = group.First();
            if (getters.Length > 1 || setters.Length > 1)
            {
                FunctionModel second = getters.Length > 1 ? getters[1] : setters[1];
                throw new MetadataException($"{owner.Name}: the Sparks property '{group.Key}' has two {(getters.Length > 1 ? "getters" : "setters")}", "RMC2609",
                    "Give each property one getter and at most one setter.").At(second.Site);
            }

            if (getters.Length == 0)
            {
                throw new MetadataException($"{owner.Name}::{first.Name}: the Sparks property '{group.Key}' has a setter but no getter in {owner.Name}", "RMC2609",
                    "Declare the getter (ROCKS_FUNCTION(Pure, ScriptGetter = \"...\")) in the same class as the setter.").At(first.Site);
            }

            FunctionModel getterFunction = getters[0];
            string name = group.Key;
            string getterSymbol = owner.Name + "::" + getterFunction.Name;
            if (names.IsReserved(name))
            {
                throw new MetadataException($"{getterSymbol}: Sparks property name '{name}' is a reserved Sparks name", "RMC2606",
                    "Name the property differently (prelude, built-in, core engine type and context names cannot be member names).").At(getterFunction.Site);
            }

            if (Kind(schema, owner) == "object" && names.HookFor(name) is string hook)
            {
                throw new MetadataException($"{getterSymbol}: Sparks property name '{name}' collides with the lifecycle hook '{hook}'", "RMC2606",
                    "Name the property differently (hook names, On + hook and Unity hook names are reserved on engine object types).").At(getterFunction.Site);
            }

            if (getterFunction.Spec.ScriptNonNull && getterFunction.Result is not FieldModel { Kind: "ObjectReference" or "WeakObjectReference" })
            {
                throw new MetadataException($"{getterSymbol}: ScriptNonNull needs an object reference result", "RMC2603",
                    "ScriptNonNull shows a WeakObjectRef<T> property as T instead of T?; remove it from getters with other results.").At(getterFunction.Site);
            }

            if (getterFunction.Spec.ScriptNonNull && setters.Length != 0)
            {
                throw new MetadataException($"{getterSymbol}: the ScriptNonNull Sparks property '{name}' cannot have a setter", "RMC2609",
                    "A setter takes T? (null included) but the property reads as T; remove ScriptNonNull, or remove the setter.").At(getterFunction.Site);
            }

            string type = ComputedType(schema, getterFunction, getterSymbol);
            if (setters.Length != 0)
            {
                FunctionModel setter = setters[0];
                string setterSymbol = owner.Name + "::" + setter.Name;
                string parameter = Notation(schema, setter.Parameters[0], $"{setterSymbol}: the property type", topLevel: true, ComputedRemedy);
                if (parameter != type)
                {
                    throw new MetadataException($"{setterSymbol}: the setter of the Sparks property '{name}' takes {parameter} but the getter returns {type}", "RMC2609",
                        ShapeRemedy).At(setter.Site);
                }
            }
        }
    }

    // 보이는 사슬의 계산 속성 이름을 멤버 이름 공간에 넣는다(B32 — 필드·이벤트(seen)·서로와 겹치면 RMC2605). 기반부터 본다.
    private static Dictionary<string, FunctionModel> CheckComputedNames(SchemaModel schema, ClassModel type, List<string> chain, Dictionary<string, FieldModel> seen)
    {
        Dictionary<string, FunctionModel> properties = new(StringComparer.Ordinal);
        foreach (ClassModel owner in Enumerable.Reverse(chain).Select(schema.Find))
        {
            foreach (FunctionModel getter in owner.Functions.Where(function => function.Spec.ScriptGetter.Length != 0))
            {
                string name = getter.Spec.ScriptGetter;
                string? clash = seen.TryGetValue(name, out FieldModel? field) ? Member(field)
                    : properties.TryGetValue(name, out FunctionModel? other) ? $"the property of {other.Owner}::{other.Name}" : null;
                if (clash is not null)
                {
                    throw new MetadataException($"{type.Name}: Sparks member name '{name}' of the property {getter.Owner}::{getter.Name} is also used by {clash}", "RMC2605",
                        "Properties share one Sparks name space with fields, events and functions; an override does not repeat ScriptGetter/ScriptSetter.")
                        .At(getter.Owner == type.Name ? getter.Site : type.Site);
                }

                properties.Add(name, getter);
            }
        }

        return properties;
    }

    // 계산 속성 타입 표기다(getter 반환 — ScriptNonNull getter는 객체 참조의 `?`를 뗀다, 개정 14 B32).
    private static string ComputedType(SchemaModel schema, FunctionModel getter, string symbol)
    {
        string type = Notation(schema, getter.Result!, $"{symbol}: the property type", topLevel: true, ComputedRemedy);
        return getter.Spec.ScriptNonNull && type.EndsWith('?') ? type[..^1] : type;
    }

    // 계산 속성 항목이다(B34 — key 순서 name·type·access·computed·getter·setter·changed).
    private static void WriteComputed(Utf8JsonWriter json, SchemaModel schema, ClassModel type, ComputedProperty property)
    {
        json.WriteStartObject();
        json.WriteString("name", property.Name);
        json.WriteString("type", ComputedType(schema, property.Getter, type.Name + "::" + property.Getter.Name));
        if (property.Setter is not null)
        {
            json.WriteString("access", "readWrite");
        }

        json.WriteBoolean("computed", true);
        json.WriteString("getter", property.Getter.Id);
        if (property.Setter is not null)
        {
            json.WriteString("setter", property.Setter.Id);
        }

        // `X.Changed`는 getter가 통지 대상일 때다(B35 — ChangeNotification CN-D1).
        if (property.Getter.Spec.Notify)
        {
            json.WriteBoolean("changed", true);
        }

        json.WriteEndObject();
    }
}
