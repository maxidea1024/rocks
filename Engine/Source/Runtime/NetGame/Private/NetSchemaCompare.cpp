#include "NetSchemaCompare.h"

#include "NetReplicatedTypes.h"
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
// 한 줄에 적는 타입의 수다. 이름이 모두 가장 길어도 로그가 줄을 자르지 않는다.
constexpr uint32 MostNamesInLine = 24;

uint32 ShortTypeHash(const ContentHash& hash) noexcept {
    uint32 value = 0;
    for (usize index = 0; index < sizeof(value); ++index) {
        value |= uint32{hash.bytes[index]} << (index * 8);
    }

    return value;
}

// 등록이 풀렸으면 빈 글이다. 결과는 타입이 등록된 동안 유효하다.
StringView RegisteredName(TypeRegistry& types, TypeId id) noexcept {
    auto type = AcquireNetType(types, id);
    return type ? NetTypeName(type.Value()) : StringView();
}

// 클래스나 입력 struct 하나다. 입력에는 RPC가 없다.
struct KnownType {
    const NetSchema* fields = nullptr;
    const NetTypeSchema* rpcs = nullptr;
    const NetInputSchema* input = nullptr;

    uint32 FieldHash(usize field) const noexcept {
        return input != nullptr ? input->FieldHash(field) : fields->FieldHash(field);
    }

    uint32 RpcCount() const noexcept {
        return rpcs != nullptr ? static_cast<uint32>(rpcs->Rpcs().Size()) : 0;
    }
};

KnownType FindSchema(const NetSchemaTable* table, uint64 id) noexcept {
    if (table == nullptr) {
        return {};
    }

    for (uint32 number = 0; number < table->Count(); ++number) {
        if (table->At(number)->Type().Id().high == id) {
            return {&table->At(number)->Schema(), table->At(number).Get(), nullptr};
        }
    }

    for (const SharedPtr<const NetInputSchema>& input : table->Inputs()) {
        if (input->Type().Id().high == id) {
            return {&input->Schema(), nullptr, input.Get()};
        }
    }

    return {};
}

Result<void> AddFields(const NetSchemaTable* table, NetSchemaDiffType& type,
                       NetSchemaDiff& target) noexcept {
    const KnownType known = FindSchema(table, type.id);
    if (known.fields == nullptr) {
        return Result<void>::Success();
    }

    const NetSchema& schema = *known.fields;
    type.hasFields = true;
    type.firstField = static_cast<uint32>(target.fields.Size());
    type.fieldCount = static_cast<uint32>(schema.Fields().Size());
    type.rpcCount = known.RpcCount();
    for (usize field = 0; field < schema.Fields().Size(); ++field) {
        const NetSchemaDiffField added{schema.Fields()[field].name, known.FieldHash(field)};
        if (auto pushed = target.fields.TryPushBack(added); !pushed) {
            return pushed;
        }
    }

    for (uint32 number = 0; number < type.rpcCount; ++number) {
        const NetSchemaDiffField added{known.rpcs->Rpcs()[number].Name(),
                                       known.rpcs->RpcHash(number)};
        if (auto pushed = target.fields.TryPushBack(added); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 이름을 모르면 ID다.
void AppendTypeName(StringBuilderBase& out, StringView name, uint64 id) noexcept {
    if (name.IsEmpty()) {
        out.AppendFormat("{:016x}", id);
    } else {
        out.Append(name);
    }
}

// "name, name and 3 more"처럼 한 줄에 이어 적는다.
class NameLine {
public:
    NameLine(StringBuilderBase& out, StringView label) noexcept : out_(out), label_(label) {
    }

    void Add(StringView name, uint64 id) noexcept {
        if (count_ == MostNamesInLine) {
            return;
        }

        out_.Append(count_ == 0 ? label_ : StringView(", "));
        ++count_;
        AppendTypeName(out_, name, id);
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

// 이쪽 타입의 필드나 RPC다.
struct OwnFields {
    static constexpr usize Most = NetMaxSchemaFields;
    static_assert(MaxTypeRpcs <= Most);

    void Add(StringView name, uint32 hash) noexcept {
        names[count] = NetShortSchemaName(name);
        hashes[count] = hash;
        ++count;
    }

    StringView names[Most];
    uint32 hashes[Most] = {};
    // 짝인 상대 것의 자리 + 1이다. 0이면 짝이 없다.
    uint32 pairs[Most] = {};
    usize count = 0;
};

// 두 쪽의 필드와 RPC를 견준 줄이다. 이름이 잘렸을 수 있으므로 이쪽의 것도 같은 길이로 견준다.
class FieldComparison {
public:
    explicit FieldComparison(StringBuilderBase& out) noexcept : out_(out) {
    }

    // label은 이름 앞에 적는다. 한 struct를 나눠 복제하는 필드가 둘이면 이름과 해시가 같은 것이
    // 여럿이므로, 하나를 하나와만 짝짓는다.
    void Compare(Span<const NetSchemaDiffField> theirs, OwnFields& ours,
                 StringView label) noexcept {
        // 같은 것을 모두 짝지은 뒤에 이름만 같은 것을 찾는다.
        sameOrder_ = sameOrder_ && theirs.Size() == ours.count;
        for (usize index = 0; index < theirs.Size(); ++index) {
            sameOrder_ = sameOrder_ && ours.hashes[index] == theirs[index].hash;
            (void)Pair(ours, index,
                       [&](usize own) noexcept { return ours.hashes[own] == theirs[index].hash; });
        }

        for (usize index = 0; index < theirs.Size(); ++index) {
            const StringView name = theirs[index].name;
            if (IsPaired(ours, index)) {
                continue;
            }

            if (Pair(ours, index, [&](usize own) noexcept { return ours.names[own] == name; })) {
                Note("", label, name, " differs");
            } else {
                Note("only the server has ", label, name, "");
            }
        }

        for (usize own = 0; own < ours.count; ++own) {
            if (ours.pairs[own] == 0) {
                Note("only the client has ", label, ours.names[own], "");
            }
        }
    }

    void Finish() noexcept {
        if (notes_ > MostFieldNotes) {
            out_.AppendFormat(" and {} more", notes_ - MostFieldNotes);
        }

        if (notes_ == 0) {
            out_.Append(sameOrder_
                            ? StringView("the fields and RPCs are the same, so its default values "
                                         "or declared subobjects differ")
                            : StringView("the fields and RPCs are the same but in another order"));
        }

        out_.Append("\n");
    }

private:
    static bool IsPaired(const OwnFields& ours, usize index) noexcept {
        for (usize own = 0; own < ours.count; ++own) {
            if (ours.pairs[own] == index + 1) {
                return true;
            }
        }

        return false;
    }

    template <class Matches>
    static bool Pair(OwnFields& ours, usize index, Matches&& matches) noexcept {
        for (usize own = 0; own < ours.count; ++own) {
            if (ours.pairs[own] == 0 && matches(own)) {
                ours.pairs[own] = static_cast<uint32>(index + 1);
                return true;
            }
        }

        return false;
    }

    void Note(StringView before, StringView label, StringView name, StringView after) noexcept {
        if (++notes_ <= MostFieldNotes) {
            out_.AppendFormat("{}{}{}'{}'{}", notes_ == 1 ? StringView() : StringView("; "), before,
                              label, name, after);
        }
    }

    StringBuilderBase& out_;
    uint32 notes_ = 0;
    bool sameOrder_ = true;
};

void DescribeFields(const NetSchemaDiff& diff, const NetSchemaDiffType& type, const KnownType& ours,
                    StringBuilderBase& out) noexcept {
    FieldComparison comparison(out);
    {
        const NetSchema& schema = *ours.fields;
        OwnFields fields;
        for (usize field = 0; field < schema.Fields().Size(); ++field) {
            fields.Add(schema.Fields()[field].name, ours.FieldHash(field));
        }

        comparison.Compare(diff.FieldsOf(type), fields, "");
    }

    OwnFields rpcs;
    for (uint32 number = 0; number < ours.RpcCount(); ++number) {
        rpcs.Add(ours.rpcs->Rpcs()[number].Name(), ours.rpcs->RpcHash(number));
    }

    comparison.Compare(diff.RpcsOf(type), rpcs, "rpc ");
    comparison.Finish();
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
    // 서버가 이름을 모르면 이쪽의 것을 쓴다.
    const auto nameOf = [&](const NetSchemaDiffType& type) noexcept {
        return type.name.IsEmpty() && client != nullptr ? ClientTypeName(*client, types, type.id)
                                                        : type.name;
    };
    for (const Line& line : lines) {
        NameLine names(out, line.label);
        for (const NetSchemaDiffType& type : diff.types) {
            if (type.difference == line.difference) {
                names.Add(nameOf(type), type.id);
            }
        }

        names.Finish(line.total);
    }

    // 답은 믿을 수 없는 상대의 것일 수 있다. 우리가 싣는 수보다 많이 견주지 않는다.
    uint32 detailed = 0;
    for (const NetSchemaDiffType& type : diff.types) {
        const KnownType own = type.hasFields && detailed < MostDetailedTypes
                                  ? FindSchema(clientTable, type.id)
                                  : KnownType{};
        if (own.fields != nullptr) {
            ++detailed;
            AppendTypeName(out, nameOf(type), type.id);
            out.Append(": ");
            DescribeFields(diff, type, own, out);
        }
    }

    if (diff.serverOnly == 0 && diff.clientOnly == 0 && diff.changed == 0) {
        out.Append("no type differs in the lists; the server may have changed its world since, so "
                   "connecting again may work; otherwise one side has more types than a list "
                   "holds, or compares them in another way\n");
    }

    return out.Status();
}

} // namespace rocks::net
