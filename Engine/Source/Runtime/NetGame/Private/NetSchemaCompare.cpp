#include "NetSchemaCompare.h"

#include "NetSchemaDigest.h"

#include <NetReplication/NetSchemaTable.h>
#include <NetReplication/NetTypeNames.h>
#include <NetReplication/NetTypeSchema.h>
#include <Object/TypeRegistry.h>

namespace rocks::net {
namespace {

// 필드까지 싣는 타입의 수다.
constexpr uint32 MostDetailedTypes = 8;
// 한 타입에서 적는 필드의 수다.
constexpr uint32 MostFieldNotes = 16;

uint32 ShortTypeHash(const ContentHash& hash) noexcept {
    uint32 value = 0;
    for (usize index = 0; index < sizeof(value); ++index) {
        value |= uint32{hash.bytes[index]} << (index * 8);
    }

    return value;
}

// 등록이 풀렸으면 빈 글이다. 결과는 타입이 등록된 동안 유효하다.
StringView RegisteredName(TypeRegistry& types, TypeId id) noexcept {
    auto type = types.Acquire(id);
    return type ? NetTypeName(type.Value()) : StringView();
}

const NetTypeSchema* FindSchema(const NetSchemaTable* table, uint64 id) noexcept {
    for (uint32 number = 0; table != nullptr && number < table->Count(); ++number) {
        if (table->At(number)->Type().Id().high == id) {
            return table->At(number).Get();
        }
    }

    return nullptr;
}

Result<void> AddFields(const NetSchemaTable* table, NetSchemaDiffType& type,
                       NetSchemaDiff& target) noexcept {
    const NetTypeSchema* known = FindSchema(table, type.id);
    if (known == nullptr) {
        return Result<void>::Success();
    }

    const NetSchema& schema = known->Schema();
    type.hasFields = true;
    type.firstField = static_cast<uint32>(target.fields.Size());
    type.fieldCount = static_cast<uint32>(schema.Fields().Size());
    for (usize field = 0; field < schema.Fields().Size(); ++field) {
        const NetSchemaDiffField added{schema.Fields()[field].name, schema.FieldHash(field)};
        if (auto pushed = target.fields.TryPushBack(added); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// "name, name and 3 more"처럼 한 줄에 이어 적는다.
class NameLine {
public:
    NameLine(StringBuilderBase& out, StringView label) noexcept : out_(out), label_(label) {
    }

    void Add(StringView name, uint64 id) noexcept {
        out_.Append(count_ == 0 ? label_ : StringView(", "));
        ++count_;
        if (name.IsEmpty()) {
            out_.AppendFormat("{:016x}", id);
        } else {
            out_.Append(name);
        }
    }

    // total은 적지 못한 것까지 센 수다.
    void Finish(uint32 total) noexcept {
        if (total > count_) {
            out_.AppendFormat("{}{} more", count_ == 0 ? label_ : StringView(" and "),
                              total - count_);
            ++count_;
        }

        out_.Append(count_ != 0 ? StringView("\n") : StringView());
    }

private:
    StringBuilderBase& out_;
    StringView label_;
    uint32 count_ = 0;
};

StringView ClientTypeName(const NetSchemaDigest& client, TypeRegistry& types, uint64 id) noexcept {
    for (const NetTypeHash& known : client.Types()) {
        if (known.type.high == id) {
            return RegisteredName(types, known.type);
        }
    }

    return {};
}

// 두 필드 목록을 견준 줄이다. 이름이 잘렸을 수 있으므로 이쪽의 것도 같은 길이로 견준다.
void DescribeFields(StringView name, Span<const NetSchemaDiffField> theirs, const NetSchema& ours,
                    StringBuilderBase& out) noexcept {
    const usize ownCount = ours.Fields().Size();
    uint32 ownHashes[NetMaxSchemaFields] = {};
    for (usize field = 0; field < ownCount; ++field) {
        ownHashes[field] = ours.FieldHash(field);
    }

    out.AppendFormat("{}: ", name);
    uint32 notes = 0;
    const auto note = [&](StringView before, StringView field, StringView after) noexcept {
        if (++notes <= MostFieldNotes) {
            out.AppendFormat("{}{}'{}'{}", notes == 1 ? StringView() : StringView("; "), before,
                             field, after);
        }
    };
    bool sameOrder = theirs.Size() == ownCount;
    for (usize index = 0; index < theirs.Size(); ++index) {
        const NetSchemaDiffField& field = theirs[index];
        bool sameHash = false;
        bool sameName = false;
        for (usize own = 0; own < ownCount; ++own) {
            sameHash = sameHash || ownHashes[own] == field.hash;
            sameName = sameName || NetShortSchemaName(ours.Fields()[own].name) == field.name;
        }

        sameOrder = sameOrder && ownHashes[index] == field.hash;
        if (!sameHash && sameName) {
            note("", field.name, " differs");
        } else if (!sameHash) {
            note("only the server has ", field.name, "");
        }
    }

    for (usize own = 0; own < ownCount; ++own) {
        const StringView ownName = NetShortSchemaName(ours.Fields()[own].name);
        bool known = false;
        for (const NetSchemaDiffField& field : theirs) {
            known = known || field.hash == ownHashes[own] || field.name == ownName;
        }

        if (!known) {
            note("only the client has ", ownName, "");
        }
    }

    if (notes > MostFieldNotes) {
        out.AppendFormat(" and {} more", notes - MostFieldNotes);
    }

    if (notes == 0) {
        out.Append(sameOrder ? StringView("the fields are the same, so its default values or "
                                          "declared subobjects differ")
                             : StringView("the fields are the same but in another order"));
    }

    out.Append("\n");
}

} // namespace

Result<void> ListSchemaTypes(const NetSchemaDigest& digest,
                             Array<NetSchemaListType>& target) noexcept {
    if (auto reserved = target.TryReserve(digest.Types().Size()); !reserved) {
        return reserved;
    }

    for (const NetTypeHash& type : digest.Types()) {
        if (auto added =
                target.TryPushBack(NetSchemaListType{type.type.high, ShortTypeHash(type.hash)});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> CompareSchemas(const NetSchemaDigest& digest, const NetSchemaTable* table,
                            TypeRegistry& types, const NetSchemaList& theirs,
                            NetSchemaDiff& target) noexcept {
    const Span<const NetTypeHash> own = digest.Types();
    const Span<const NetSchemaListType> other = theirs.Types();
    Array<NetSchemaDiffType> changed{NetAllocator()};
    usize left = 0;
    usize right = 0;
    while (left < own.Size() || right < other.Size()) {
        // 잘린 목록의 끝을 지났다. 이 뒤는 상대에게 있는지 모른다.
        if (right == other.Size() && theirs.IsCut()) {
            break;
        }

        NetSchemaDiffType type;
        const bool onlyServer =
            right == other.Size() || (left < own.Size() && own[left].type.high < other[right].id);
        const bool onlyClient =
            !onlyServer && (left == own.Size() || other[right].id < own[left].type.high);
        if (onlyServer) {
            type.difference = NetSchemaDifference::ServerOnly;
            type.id = own[left].type.high;
            type.name = RegisteredName(types, own[left].type);
            ++target.serverOnly;
            ++left;
        } else if (onlyClient) {
            type.difference = NetSchemaDifference::ClientOnly;
            type.id = other[right].id;
            ++target.clientOnly;
            ++right;
        } else {
            const bool same = ShortTypeHash(own[left].hash) == other[right].hash;
            type.id = own[left].type.high;
            type.name = same ? StringView() : RegisteredName(types, own[left].type);
            ++left;
            ++right;
            if (same) {
                continue;
            }

            ++target.changed;
        }

        Array<NetSchemaDiffType>& list =
            type.difference == NetSchemaDifference::Changed ? changed : target.types;
        if (auto added = list.TryPushBack(type); !added) {
            return added;
        }
    }

    for (usize index = 0; index < changed.Size(); ++index) {
        if (index < MostDetailedTypes) {
            if (auto added = AddFields(table, changed[index], target); !added) {
                return added;
            }
        }
    }

    return target.types.TryAppend(changed.View());
}

Result<void> DescribeSchemaDiff(const NetSchemaDiff& diff, TypeRegistry& types,
                                const NetSchemaDigest* client, const NetSchemaTable* clientTable,
                                StringBuilderBase& out) noexcept {
    struct Line {
        NetSchemaDifference difference;
        const char* label;
        uint32 total;
    };
    const Line lines[] = {
        {NetSchemaDifference::ServerOnly, "only the server has: ", diff.serverOnly},
        {NetSchemaDifference::ClientOnly, "only the client has: ", diff.clientOnly},
        {NetSchemaDifference::Changed, "different: ", diff.changed}};
    for (const Line& line : lines) {
        NameLine names(out, line.label);
        for (const NetSchemaDiffType& type : diff.types) {
            if (type.difference == line.difference) {
                const bool own = type.name.IsEmpty() && client != nullptr;
                names.Add(own ? ClientTypeName(*client, types, type.id) : type.name, type.id);
            }
        }

        names.Finish(line.total);
    }

    for (const NetSchemaDiffType& type : diff.types) {
        const NetTypeSchema* own = type.hasFields ? FindSchema(clientTable, type.id) : nullptr;
        if (own != nullptr) {
            DescribeFields(type.name, diff.FieldsOf(type), own->Schema(), out);
        }
    }

    if (diff.serverOnly == 0 && diff.clientOnly == 0 && diff.changed == 0) {
        out.Append("no type differs in the lists; one side may have more types than a list holds, "
                   "or compares them in another way\n");
    }

    return out.Status();
}

} // namespace rocks::net
