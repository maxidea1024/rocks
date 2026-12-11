#include "InspectorSource.h"

#include "Editors/ValueEditorSupport.h"
#include "InspectorLog.h"
#include "InspectorStructShapes.h"
#include "InspectorStructText.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <ReflectionText/TextCodecOptions.h>
#include <ReflectionText/TextDiagnostics.h>

// Inspector struct 행 복사·붙여넣기다(Docs/Design/RocksStrata 29장 ST6d2c1 — UE
// FComponentTransformDetails CopyToText·PasteFromText의 "(X=..,Y=..,Z=..)"·"(Pitch=..,Yaw=..,
// Roll=..)" 글자, 수는 왕복이 정확한 ReflectionText 글자).
namespace rocks::editor {

namespace {

// 성분 값 글자 하나의 inline byte 수다(double 왕복 글자가 들어간다).
constexpr usize StructComponentInlineBytes = 64;

// 회전 글자의 키다(UE FRotator — Pitch·Yaw·Roll 순서, 붙여넣기는 P·Y·R도 받는다).
constexpr usize RotationTextComponentCount = 3;
constexpr InspectorTextComponent RotationTextComponents[RotationTextComponentCount] = {
    {.name = "Pitch", .alias = "P"},
    {.name = "Yaw", .alias = "Y"},
    {.name = "Roll", .alias = "R"},
};

// quaternion 멤버 도구 이름이다(x·y·z·w 순).
constexpr StringView StructQuatMembers[InspectorRotationMemberCount] = {"x", "y", "z", "w"};

// Rotator 멤버 도구 이름의 짧은 키다(UE 붙여넣기 바꿈 "Pitch=" → "P=").
StringView RotatorAlias(StringView member) noexcept {
    for (usize index = 0; index < RotationTextComponentCount; ++index) {
        if (EqualsIgnoringAsciiCase(member, RotationTextComponents[index].name)) {
            return RotationTextComponents[index].alias;
        }
    }

    return {};
}

using ComponentText = StringBuilder<StructComponentInlineBytes>;

} // namespace

const InspectorNode* InspectorSource::StructCopyNode(uint64 key) const noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr || node->kind != InspectorNodeKind::Struct) {
        return nullptr;
    }

    const TypeId type = node->value.type;
    const uint32 components = InspectorVectorComponentCount(type);
    if (components == 0 || components > InspectorMaxTextComponents ||
        node->children.Size() != components) {
        return nullptr;
    }

    for (const uint32 child : node->children) {
        const InspectorNode& member = table_.nodes[child];
        if (!IsValueNode(member) || !IsNumericValueKind(member.value.kind)) {
            return nullptr;
        }
    }

    // quaternion 행은 x·y·z·w 멤버여야 한다(Euler 글자로 바꾼다).
    if (IsInspectorQuaternionType(type)) {
        for (const StringView member : StructQuatMembers) {
            if (MemberKey(key, member) == 0) {
                return nullptr;
            }
        }
    }

    return node;
}

bool InspectorSource::StructMembersSettled(const InspectorNode& row) const noexcept {
    for (const uint32 child : row.children) {
        const InspectorNode& member = table_.nodes[child];
        if (member.undetermined || member.unreadable) {
            return false;
        }
    }

    return true;
}

bool InspectorSource::StructPastable(const InspectorNode& row) const noexcept {
    if (commands_ == nullptr || IsReadOnlyNode(row)) {
        return false;
    }

    for (const uint32 child : row.children) {
        if (!CanWrite(table_.nodes[child].key)) {
            return false;
        }
    }

    return true;
}

Result<void> InspectorSource::StructCopyText(const InspectorNode& row, String& out) const noexcept {
    reflection_text::TextCodecOptions options;
    options.names = Registry().Names();
    reflection_text::TextDiagnostics diagnostics(allocator_);
    reflection_text::TextCodecContext context(Registry().Types(), options, diagnostics, allocator_);
    ComponentText texts[InspectorMaxTextComponents] = {
        ComponentText(allocator_), ComponentText(allocator_), ComponentText(allocator_),
        ComponentText(allocator_)};
    StringView names[InspectorMaxTextComponents] = {};
    StringView values[InspectorMaxTextComponents] = {};
    usize count = 0;
    FieldValue value(allocator_);
    if (IsInspectorQuaternionType(row.value.type)) {
        // quaternion은 칸과 같은 Euler 변환이다(29장 ST6b3a 세부 4).
        double parts[InspectorRotationMemberCount] = {};
        for (uint32 index = 0; index < InspectorRotationMemberCount; ++index) {
            const InspectorNode* member = table_.Find(MemberKey(row.key, StructQuatMembers[index]));
            if (member == nullptr) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            if (auto read = ReadNode(*member, value); !read) {
                return Result<void>::Failure(read.Error());
            }

            const Optional<double> number = FieldNumber(value);
            if (!number) {
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }

            parts[index] = *number;
        }

        auto euler =
            Rotator<double>::TryFromQuaternion(Quatd(parts[0], parts[1], parts[2], parts[3]));
        if (!euler) {
            return Result<void>::Failure(euler.Error());
        }

        const double angles[RotationTextComponentCount] = {euler.Value().pitch, euler.Value().yaw,
                                                           euler.Value().roll};
        const reflection_text::TextScalarType angleType{.type = {.kind = ValueKind::Float64}};
        for (usize index = 0; index < RotationTextComponentCount; ++index) {
            value.kind = ValueKind::Float64;
            value.float64 = angles[index];
            if (auto written =
                    reflection_text::FormatTextScalar(context, angleType, value, texts[index]);
                !written) {
                return written;
            }

            names[index] = RotationTextComponents[index].name;
            values[index] = texts[index].View();
        }

        count = RotationTextComponentCount;
    } else {
        for (const uint32 child : row.children) {
            const InspectorNode& member = table_.nodes[child];
            if (auto read = ReadNode(member, value); !read) {
                return Result<void>::Failure(read.Error());
            }

            const reflection_text::TextScalarType type{.type = member.value};
            if (auto written =
                    reflection_text::FormatTextScalar(context, type, value, texts[count]);
                !written) {
                return written;
            }

            names[count] = member.displayName.View();
            values[count] = texts[count].View();
            ++count;
        }
    }

    return FormatInspectorStructText(Span<const StringView>(names, count),
                                     Span<const StringView>(values, count), out);
}

void InspectorSource::PasteStruct(const InspectorNode& row, StringView text) noexcept {
    const bool quaternion = IsInspectorQuaternionType(row.value.type);
    const bool rotator = IsInspectorRotatorType(row.value.type);
    InspectorTextComponent components[InspectorMaxTextComponents] = {};
    usize count = 0;
    if (quaternion) {
        for (const InspectorTextComponent& component : RotationTextComponents) {
            components[count++] = component;
        }
    } else {
        for (const uint32 child : row.children) {
            const InspectorNode& member = table_.nodes[child];
            components[count++] = InspectorTextComponent{
                .name = member.displayName.View(),
                .alias = rotator ? RotatorAlias(member.internalName) : StringView{}};
        }
    }

    StringView texts[InspectorMaxTextComponents] = {};
    auto parsed =
        ParseInspectorStructText(text, Span<const InspectorTextComponent>(components, count),
                                 Span<StringView>(texts, count));
    if (!parsed || parsed.Value() != InspectorStructTextIssue::None) {
        WarnPasteText(row, text,
                      parsed ? InspectorStructTextIssueName(parsed.Value())
                             : ErrorCodeName(parsed.Error()));
        return;
    }

    reflection_text::TextCodecOptions options;
    options.names = Registry().Names();
    reflection_text::TextDiagnostics diagnostics(allocator_);
    reflection_text::TextCodecContext context(Registry().Types(), options, diagnostics, allocator_);
    FieldValue values[InspectorMaxTextComponents] = {FieldValue(allocator_), FieldValue(allocator_),
                                                     FieldValue(allocator_),
                                                     FieldValue(allocator_)};
    InspectorMemberValue members[InspectorMaxTextComponents] = {};
    usize memberCount = 0;
    // 성분 글자 하나를 type 값으로 읽는다(실패는 Warning 뒤 거짓).
    const auto parse = [&](usize index, const ValueType& type, FieldValue& out) noexcept {
        auto read = reflection_text::ParseTextScalar(
            context, reflection_text::TextScalarType{.type = type}, texts[index],
            reflection_text::TextSource::Assignment(0), row.persistId.View(), out);
        if (read && read.Value()) {
            return true;
        }

        WarnPasteText(row, text,
                      read && diagnostics.Count() != 0
                          ? reflection_text::TextDiagnosticCodeName(diagnostics.Get(0).code)
                          : ErrorCodeName(read ? ErrorCode::InvalidArgument : read.Error()));
        return false;
    };

    if (quaternion) {
        // Euler 하나를 quaternion으로 바꿔 모든 대상에 쓴다(UE Paste Rotation과 같다).
        double angles[RotationTextComponentCount] = {};
        FieldValue angle(allocator_);
        for (usize index = 0; index < RotationTextComponentCount; ++index) {
            if (!parse(index, ValueType{.kind = ValueKind::Float64}, angle)) {
                return;
            }

            angles[index] = angle.float64;
        }

        const Quatd quat = Rotator<double>(angles[0], angles[1], angles[2]).ToQuaternion();
        const double parts[InspectorRotationMemberCount] = {quat.x, quat.y, quat.z, quat.w};
        const InspectorNode* first = table_.Find(MemberKey(row.key, StructQuatMembers[0]));
        const ValueKind kind = first != nullptr ? first->value.kind : ValueKind::Float64;
        for (uint32 index = 0; index < InspectorRotationMemberCount; ++index) {
            if (auto converted = NumberToField(kind, parts[index], values[index]); !converted) {
                WarnPasteText(row, text, ErrorCodeName(converted.Error()));
                return;
            }

            members[memberCount++] =
                InspectorMemberValue{.member = StructQuatMembers[index], .value = &values[index]};
        }
    } else {
        for (const uint32 child : row.children) {
            const InspectorNode& member = table_.nodes[child];
            if (!parse(memberCount, member.value, values[memberCount])) {
                return;
            }

            members[memberCount] =
                InspectorMemberValue{.member = member.internalName, .value = &values[memberCount]};
            ++memberCount;
        }
    }

    String title(allocator_);
    if (auto titled = PasteTitle(row, title); !titled) {
        Log::Warning(LogInspector, "The Inspector could not paste into {Field} ({Error})",
                     row.persistId.View(), ErrorCodeName(titled.Error()));
        return;
    }

    // 멤버 쓰기 Transaction 하나다(이미 그 값인 멤버는 건너뛴다 — 끌기 중이면 Busy).
    auto written =
        WriteMembers(row.key, Span<const InspectorMemberValue>(members, memberCount), title.View());
    if (!written) {
        Log::Warning(LogInspector, "The Inspector could not paste into {Field} ({Error})",
                     row.persistId.View(), ErrorCodeName(written.Error()));
    }
}

} // namespace rocks::editor
