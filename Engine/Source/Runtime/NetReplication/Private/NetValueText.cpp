#include "NetEnumCell.h"
#include "NetExactReals.h"
#include "NetRealCell.h"
#include "NetScalarCell.h"
#include "NetStateTextParts.h"
#include "NetValueOps.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <NetReplication/NetTypeNames.h>
#include <Platform/Fatal.h>

// 상태의 값을 글로 쓴다(Docs/Design/GameNetworking 6.41절).
namespace rocks::net {
namespace {

using scalar_cell::Load;

constexpr usize ShortHashCharacters = 8;
constexpr usize LongHashCharacters = 16;
constexpr usize UnitBytes = 64;

StringView BytesAsText(Span<const uint8> bytes) noexcept {
    return StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
}

Span<const uint8> TextBytes(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

class ValueText {
public:
    ValueText(Span<const NetValueNode> nodes, NetAudience audience, NetReferenceCodec* references,
              const NetValueTextOptions& options, StringBuilderBase& out) noexcept
        : nodes_(nodes), audience_(audience), references_(references), options_(options),
          out_(out) {
    }

    void Write(const NetValueNode& node, const uint8* cell) noexcept;
    // 잘렸으면 전체의 크기와 해시를 붙인다. root는 Write에 준 값이다.
    void Finish(const NetValueNode& root, const uint8* cell) noexcept;

private:
    // 쪼개지 않는 조각 하나다.
    void Put(StringView unit) noexcept {
        if (options_.hashWhole) {
            whole_.Update(TextBytes(unit));
        }

        cut_ = cut_ || unit.ByteCount() > options_.maxBytes - written_;
        if (!cut_) {
            out_.Append(unit);
            written_ += unit.ByteCount();
        }
    }

    template <class... Args>
    void PutFormat(StringView format, const Args&... args) noexcept {
        char storage[UnitBytes];
        FixedStringBuilder unit{Span<char>(storage)};
        unit.AppendFormat(format, args...);
        Put(unit.View());
    }

    // 더 써도 나올 것이 없다.
    bool IsDone() const noexcept {
        return cut_ && !options_.hashWhole;
    }

    const NetValueNode& Child(const NetValueNode& node, uint32 index) const noexcept {
        return nodes_[node.firstChild + index];
    }

    void WriteSigned(ValueKind kind, uint64 value) noexcept;
    void WriteEnumeration(const NetValueNode& node, const uint8* cell) noexcept;
    void WriteReal(const NetValueNode& node, const uint8* cell) noexcept;
    void WriteId(const Guid& id) noexcept;
    void WriteQuoted(StringView text, char32_t quote) noexcept;
    void WriteName(const uint8* cell) noexcept;
    // 상태의 번호는 두 쪽이 다르다. 견줄 수 있게 저장된 이름으로 적는다.
    void WritePlaced(const NetObjectReference& reference) noexcept;
    NetReferenceCodec& References() const noexcept;
    void WriteText(const NetStateBlock* block) noexcept;
    void WriteStruct(const NetValueNode& node, const uint8* cell) noexcept;
    void WriteEntries(const NetValueNode& node, const uint8* entries, usize count) noexcept;

    Span<const NetValueNode> nodes_;
    NetAudience audience_;
    NetReferenceCodec* references_;
    const NetValueTextOptions& options_;
    StringBuilderBase& out_;
    ContentHasher whole_;
    usize written_ = 0;
    bool cut_ = false;
};

void ValueText::WriteSigned(ValueKind kind, uint64 value) noexcept {
    if (scalar_cell::IsSignedInteger(kind)) {
        PutFormat("{}", static_cast<int64>(value));
    } else {
        PutFormat("{}", value);
    }
}

void ValueText::WriteEnumeration(const NetValueNode& node, const uint8* cell) noexcept {
    const int64 value = enum_cell::Load(node, cell);
    if (node.enumeration == nullptr) {
        WriteSigned(node.kind, static_cast<uint64>(value)); // 캡처의 이름 표에는 이름이 없다
        return;
    }

    for (const EnumeratorSchema& known : node.enumeration->values) {
        if (known.value == value) {
            Put(NetEnumeratorName(known));
            return;
        }
    }

    WriteSigned(node.enumeration->underlying, static_cast<uint64>(value)); // flag를 섞은 값이다
}

void ValueText::WriteReal(const NetValueNode& node, const uint8* cell) noexcept {
    double values[real_cell::MaxComponents] = {};
    const NetEncoding& wire = audience_ == NetAudience::Controller ? node.stored : node.observed;
    const uint32 count = real_cell::Observe(node, wire, cell, values);
    const bool single = real_cell::IsSingle(node);
    for (uint32 index = 0; index < count; ++index) {
        if (count > 1) {
            Put(index == 0 ? "(" : ", ");
        }

        if (single) {
            PutFormat("{}", static_cast<float>(values[index]));
        } else {
            PutFormat("{}", values[index]);
        }
    }

    if (count > 1) {
        Put(")");
    }
}

void ValueText::WriteId(const Guid& id) noexcept {
    if (id == Guid{}) {
        Put("null");
    } else {
        PutFormat("{:016x}{:016x}", id.high, id.low);
    }
}

void ValueText::WriteQuoted(StringView text, char32_t quote) noexcept {
    const char mark[] = {static_cast<char>(quote), '\0'};
    Put(mark);
    // 상태에 든 글은 언제나 온전한 UTF-8이다.
    if (const auto points = text.TryCodePoints()) {
        for (const char32_t point : points.Value()) {
            if (IsDone()) {
                return;
            }

            char storage[UnitBytes];
            FixedStringBuilder unit{Span<char>(storage)};
            AppendEscaped(unit, point, quote);
            Put(unit.View());
        }
    }

    Put(mark);
}

void ValueText::WriteName(const uint8* cell) noexcept {
    const auto name = Load<rocks::Name>(cell);
    if (name.IsNone()) {
        Put("None");
        return;
    }

    const NameLease text = References().TextOf(name);
    WriteQuoted(text.View(), U'\'');
}

NetReferenceCodec& ValueText::References() const noexcept {
    if (references_ == nullptr) {
        platform::Fatal("NetSchema::DescribeValue needs a reference codec for names");
    }

    return *references_;
}

void ValueText::WritePlaced(const NetObjectReference& reference) noexcept {
    const NetPlacedName name = References().PlacedNameOf(reference);
    Put("placed ");
    WriteId(name.entity);
    if (name.index != 0) {
        PutFormat(":{}", name.index);
    }
}

void ValueText::WriteText(const NetStateBlock* block) noexcept {
    // 이력을 풀면 언어에 따라 다른 글이 된다.
    if (block == nullptr) {
        Put("text(empty)");
        return;
    }

    char hash[ContentHash::HexBytes + 1];
    ContentHasher::Hash(block->Bytes()).ToHex(hash);
    PutFormat("text({} bytes, {})", block->size, StringView(hash, ShortHashCharacters));
}

void ValueText::WriteStruct(const NetValueNode& node, const uint8* cell) noexcept {
    Put("{");
    for (uint32 index = 0; index < node.childCount && !IsDone(); ++index) {
        const NetValueNode& member = Child(node, index);
        if (index != 0) {
            Put(", ");
        }

        Put(member.name);
        Put(": ");
        Write(member, cell + member.stateOffset);
    }

    Put("}");
}

void ValueText::WriteEntries(const NetValueNode& node, const uint8* entries, usize count) noexcept {
    const bool paired = node.childCount == 2;
    Put(paired ? "{" : "[");
    for (usize index = 0; index < count && !IsDone(); ++index) {
        const uint8* entry = entries + index * node.entrySize;
        if (index != 0) {
            Put(", ");
        }

        for (uint32 child = 0; child < node.childCount; ++child) {
            if (child != 0) {
                Put(": ");
            }

            const NetValueNode& part = Child(node, child);
            Write(part, entry + part.stateOffset);
        }
    }

    Put(paired ? "}" : "]");
}

void ValueText::Write(const NetValueNode& node, const uint8* cell) noexcept {
    switch (node.form) {
    case NetValueForm::None:
        Put("none");
        return;
    case NetValueForm::Bool:
        Put(Load<uint8>(cell) != 0 ? "true" : "false");
        return;
    case NetValueForm::Integer:
        WriteSigned(node.kind, scalar_cell::LoadInteger(node.kind, cell));
        return;
    case NetValueForm::RangedInteger:
        WriteSigned(node.kind, node.minimum + scalar_cell::LoadUnsigned(node.stateSize, cell));
        return;
    case NetValueForm::Enumeration:
        WriteEnumeration(node, cell);
        return;
    case NetValueForm::Real:
    case NetValueForm::Vector:
    case NetValueForm::Rotation:
    case NetValueForm::Angles:
        WriteReal(node, cell);
        return;
    case NetValueForm::Guid:
    case NetValueForm::Asset:
    case NetValueForm::Class:
        WriteId(Load<Guid>(cell));
        return;
    case NetValueForm::Name:
        WriteName(cell);
        return;
    case NetValueForm::String:
    case NetValueForm::Text: {
        const auto* block = Load<NetStateBlock*>(cell);
        if (node.form == NetValueForm::Text) {
            WriteText(block);
        } else {
            WriteQuoted(block != nullptr ? BytesAsText(block->Bytes()) : StringView(), U'"');
        }

        return;
    }
    case NetValueForm::Object: {
        auto reference = Load<NetObjectReference>(cell);
        const bool placed = reference.IsPlaced();
        if (placed) {
            reference = References().CurrentOf(reference);
        }

        if (reference.IsNull()) {
            Put(placed ? "not replicated yet" : "null");
        } else if (reference.IsPlaced()) {
            WritePlaced(reference);
        } else if (reference.part == 0) {
            PutFormat("#{}.{}", reference.object.Index(), reference.object.Generation());
        } else {
            PutFormat("#{}.{}/{}", reference.object.Index(), reference.object.Generation(),
                      reference.part);
        }

        return;
    }
    case NetValueForm::SoftObject: {
        const auto soft = Load<NetSoftCell>(cell);
        WriteId(soft.asset.value);
        if (soft.path != nullptr) {
            Put(" ");
            WriteQuoted(BytesAsText(soft.path->Bytes()), U'"');
        }

        return;
    }
    case NetValueForm::Struct:
        WriteStruct(node, cell);
        return;
    case NetValueForm::List:
    case NetValueForm::Set:
    case NetValueForm::Map:
    case NetValueForm::KeyedMap:
    case NetValueForm::KeyedSet: {
        const auto* block = Load<NetStateBlock*>(cell);
        WriteEntries(node, block != nullptr ? block->Data() : nullptr,
                     block != nullptr ? block->count : 0);
        return;
    }
    case NetValueForm::Optional: {
        const NetValueNode& value = Child(node, 0);
        if (Load<uint8>(cell) == 0) {
            Put("none");
        } else {
            Put("some ");
            Write(value, cell + value.stateOffset);
        }

        return;
    }
    case NetValueForm::FixedArray:
        WriteEntries(node, cell, node.maxCount);
        return;
    }
}

void ValueText::Finish(const NetValueNode& root, const uint8* cell) noexcept {
    if (!cut_) {
        return;
    }

    out_.Append("...");
    const auto count = [cell]() noexcept {
        const auto* block = Load<NetStateBlock*>(cell);
        return block != nullptr ? block->count : 0u;
    };
    if (root.form == NetValueForm::String) {
        out_.AppendFormat(" ({} bytes)", count());
    } else if (root.form == NetValueForm::FixedArray) {
        out_.AppendFormat(" ({} entries)", root.maxCount);
    } else if (root.form == NetValueForm::List || IsMapOrSetForm(root.form)) {
        out_.AppendFormat(" ({} entries)", count());
    }

    if (options_.hashWhole) {
        char hash[ContentHash::HexBytes + 1];
        whole_.Finish().ToHex(hash);
        out_.AppendFormat(" {}", StringView(hash, LongHashCharacters));
    }
}

} // namespace

void DescribeNodeValue(const NetValueNode& node, const uint8* cell,
                       StringBuilderBase& out) noexcept {
    const NetValueTextOptions options;
    ValueText text(Span<const NetValueNode>(&node, 1), NetAudience::Controller, nullptr, options,
                   out);
    text.Write(node, cell);
}

Result<void> NetSchema::DescribeValue(usize field, Span<const uint8> state, NetAudience audience,
                                      NetReferenceCodec* references,
                                      const NetValueTextOptions& options,
                                      StringBuilderBase& out) const noexcept {
    ROCKS_ASSERT(state.Size() >= stateSize_);
    const NetValueNode& node = FieldNode(field);
    const uint8* cell = state.Data() + node.stateOffset;
    ValueText text(nodes_.View(), audience, references, options, out);
    WithExactReals([&]() noexcept {
        text.Write(node, cell);
        text.Finish(node, cell);
    });
    return out.Status();
}

} // namespace rocks::net
