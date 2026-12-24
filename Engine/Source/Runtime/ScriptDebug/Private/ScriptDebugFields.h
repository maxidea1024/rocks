#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <ReflectionText/TextDiagnostics.h>
#include <ReflectionText/TextValue.h>
#include <ReflectionText/TextVisit.h>
#include <ScriptDebug/ScriptDebugObjects.h>

namespace rocks::script_debug_detail {

// 리플렉션 순회에서 한 값의 자식 가운데 보일 구간만 이름·타입·한 줄 표기로 모은다. 나머지 값은 읽지
// 않는다(원소가 아주 많은 배열도 보이는 만큼만 읽는다).
class FieldCollector final : public reflection_text::ValueVisitor {
public:
    // within: 자식을 보일 값의 경로(비면 대상 자신). first번부터 count개를 out 뒤에 붙인다. 모든
    // 인자는 순회가 끝날 때까지 산다.
    FieldCollector(ScriptDebugObjects& objects, ScriptRuntime& runtime,
                   const reflection_text::TextCodecOptions& options, StringView within,
                   uint32 first, uint32 count, Array<ScriptDebugField>& out) noexcept;

    // type(대상 객체의 타입 — 순회가 끝날 때까지 산다)의 객체 밖 필드를 뺀다.
    void HideExternalFields(const TypeLease& type) noexcept {
        hidden_ = &type;
    }

    // 순회의 결과 visited를 받아 마무리한다: 읽지 못한 자리는 까닭을 값으로 적는다. 실패는 할당
    // 실패뿐이다.
    Result<void> Finish(const Result<void>& visited) noexcept;

    Result<void> BeginStruct() noexcept override;
    Result<void> EndStruct() noexcept override;
    Result<void> Field(StringView name, const FieldSchema& field, uint32 flags) noexcept override;
    bool WantsValue() noexcept override;
    Result<void> Value(const FieldValue& value) noexcept override;
    Result<void> Absent() noexcept override;
    Result<void> Bytes(Span<const uint8> bytes) noexcept override;
    Result<void> BeginArray(usize count) noexcept override;
    Result<void> EndArray() noexcept override;
    Result<void> BeginSet(usize count) noexcept override;
    Result<void> EndSet() noexcept override;
    Result<void> BeginMap(usize count) noexcept override;
    Result<void> MapKey(const FieldValue& key) noexcept override;
    Result<void> EndMap() noexcept override;
    Result<void> Instanced(TypeId type, StringView toolName) noexcept override;

private:
    // 지금 들어와 있는 값을 어떻게 다루는지다.
    enum class Mode : uint8 {
        Walk,    // within으로 가는 길이다
        Capture, // within이 가리키는 값이다: 자식을 모은다
        Preview, // 모으는 자식 struct다: 멤버를 한 줄에 적는다
        Tag,     // 태그다: 이름을 적는다
        Skip     // 보이지 않는다
    };

    // 필드의 값 형식이다. 원소에서는 value만 있다.
    struct Types {
        ValueType value{};
        ValueType element{};
        ValueType key{};
    };

    struct Level {
        Mode mode = Mode::Skip;
        bool set = false;   // 집합이다(원소의 값이 WantsValue 없이 온다)
        bool named = false; // struct다(자식의 이름이 Field로 온다)
        usize next = 0;     // 다음 자식의 번호
        usize path = 0;     // within_에서 이 값의 경로가 끝나는 자리
        Types types;        // 이 값의 형식(자식의 형식을 정한다)
    };

    // 다음에 올 값의 쓰임이다.
    enum class Use : uint8 {
        Pass,   // 길에 있는 값
        Child,  // 모으는 자식
        Member, // 한 줄 표기 속 멤버
        Nothing
    };

    bool InRange(usize index) const noexcept {
        return index >= first_ && index - first_ < count_;
    }

    // 자식의 이름을 name_에, 형식을 types_에 정한 뒤 그 쓰임을 고른다. 모을 자식이면 out_에 자리를
    // 만든다.
    Use Choose(Level& parent) noexcept;
    // 지금 값이 컨테이너나 struct로 시작했다.
    Result<void> Enter(Mode mode, bool named, bool set) noexcept;
    Result<void> Leave() noexcept;
    Result<void> BeginContainer(usize count, bool set) noexcept;
    // 모으던 자식의 표기를 out_에 옮긴다.
    Result<void> FinishChild() noexcept;
    void AppendValue(const ValueType& type, const FieldValue& value) noexcept;
    void AppendKey(const ValueType& type, const FieldValue& key) noexcept;
    void AppendScalar(const ValueType& type, const FieldValue& value,
                      StringBuilderBase& out) noexcept;
    void AppendTypeName(TypeId type, TypeKind kind, StringBuilderBase& out) noexcept;
    void AppendElementType(const ValueType& type, bool top, StringBuilderBase& out) noexcept;
    void AppendType(const Types& types, StringBuilderBase& out) noexcept;
    // 지금 값 하나의 형식이다(Optional이면 담은 값의 것).
    const ValueType& Single() const noexcept {
        return types_.value.kind == ValueKind::Optional ? types_.element : types_.value;
    }

    ScriptDebugObjects& objects_;
    ScriptRuntime& runtime_;
    ObjectRegistry& registry_;
    StringView within_;
    usize first_;
    usize count_;
    Array<ScriptDebugField>& out_;
    const TypeLease* hidden_ = nullptr;
    reflection_text::TextDiagnostics diagnostics_;
    reflection_text::TextCodecContext context_;
    Array<Level> levels_;
    usize walked_ = 0; // within_에서 지금까지 따라간 자리
    StringBuilder<128> name_;
    StringBuilder<64> content_; // 담긴 struct의 이름(InstancedStruct)
    StringBuilder<256> text_;
    Types types_;
    Use use_ = Use::Pass;
    bool hiddenField_ = false;
    bool open_ = false;   // 모으던 자식의 표기가 아직 끝나지 않았다
    bool failed_ = false; // 할당 실패
};

} // namespace rocks::script_debug_detail
