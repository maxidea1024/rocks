#include <LocalizationTools/MetadataTextGather.h>

#include <Core/Algorithms.h>
#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/MetadataTextId.h>
#include <Localization/Text.h>
#include <Localization/TextKeyView.h>
#include <Localization/TextMemory.h>
#include <Object/EditorDisplayText.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>

namespace rocks {

namespace {

// 문맥의 종류 낱말·구분자다(7.3절 "LZ5a2d1 구현 규칙" — `<한정 이름>::<항목> DisplayName`,
// `Category <경로>`).
constexpr StringView GatherDisplayNameKind = "DisplayName";
constexpr StringView GatherHelpKind = "Help";
constexpr StringView GatherCategoryWord = "Category";
constexpr StringView GatherMemberSeparator = "::";
constexpr StringView GatherKindSeparator = " ";

// 범주 경로의 조각 구분자다(EditorMetadata 1.2절 — "A|B"). 경로 앞부분을 나누는 데만 쓰고, 각
// 앞부분의 id·원문은 CategoryText가 정한다(표시와 수집이 같은 규칙).
constexpr char GatherCategorySeparator = '|';

StringView GatherView(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

// 입력 전체에서 타입 하나의 쓰임이다(order는 모듈·타입 입력 순 번호 — 같은 타입이 두 번 이상
// 귀속되면 처음 쓰임만 모은다).
struct GatherTypeUse {
    Guid id{};
    usize order = 0;
};

// 모듈 하나를 모으는 동안의 상태다. 모은 문구는 domain_에, 모으지 못한 항목은 problems_에 넣는다.
class MetadataGatherer {
public:
    MetadataGatherer(TypeRegistry& types, const Array<TypeVersionEntry>& entries,
                     const Array<bool>& repeated, Array<MetadataGatherProblem>& problems) noexcept
        : types_(types), entries_(entries), repeated_(repeated), problems_(problems),
          categories_(TextAllocator()) {
    }

    Result<void> GatherModule(const MetadataGatherModule& module, TextSyncDomain& domain) noexcept {
        module_ = &module;
        domain_ = &domain;
        categories_.Clear();
        if (auto named = domain.name.TryAssign(module.name.View()); !named) {
            return named;
        }

        for (const MetadataGatherType& type : module.types) {
            const bool again = repeated_[order_++];
            auto gathered =
                again ? AddProblem(type.name.View(), ErrorCode::AlreadyExists) : GatherType(type);
            if (!gathered) {
                return gathered;
            }
        }

        return Result<void>::Success();
    }

private:
    // 등록부 목록(TypeId 순)에서 id의 종류를 찾는다. 없으면 false다.
    bool FindKind(Guid id, TypeKind& kind) const noexcept {
        usize low = 0;
        usize high = entries_.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            if (GuidLess(entries_[middle].type, id)) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        if (low == entries_.Size() || entries_[low].type != id) {
            return false;
        }

        kind = entries_[low].kind;
        return true;
    }

    Result<void> GatherType(const MetadataGatherType& type) noexcept {
        TypeKind kind = TypeKind::Class;
        if (!FindKind(type.id, kind)) {
            return AddProblem(type.name.View(), ErrorCode::NotFound);
        }

        if (kind == TypeKind::Class) {
            auto lease = types_.Acquire(type.id);
            if (!lease) {
                return AddProblem(type.name.View(), lease.Error());
            }

            return GatherRecord(lease.Value(), kind);
        }

        auto lease = types_.AcquireValueType(type.id, kind);
        if (!lease) {
            return AddProblem(type.name.View(), lease.Error());
        }

        if (kind == TypeKind::Enum) {
            return GatherEnum(lease.Value().Enum());
        }

        return GatherRecord(lease.Value(), kind);
    }

    // Class·Struct·Interface: 타입 항목, 자기 버튼 함수, 자기 필드(기반 타입에 같은 FieldId가 없는
    // 필드), 범주.
    Result<void> GatherRecord(const TypeLease& lease, TypeKind kind) noexcept {
        const TypeSchema& schema = lease.Schema();
        const StringView owner = GatherView(schema.name);
        String source(TextAllocator());
        if (auto built = TypeDisplayNameSource(schema, source); !built) {
            return built;
        }

        if (auto added =
                AddText(MetadataTextId(schema.id, Guid{}, MetadataTextKind::TypeDisplayName),
                        source.View(), owner, StringView(), GatherDisplayNameKind);
            !added) {
            return added;
        }

        if (auto added = AddHelp(MetadataTextId(schema.id, Guid{}, MetadataTextKind::TypeHelp),
                                 TypeHelpSource(schema), owner, StringView());
            !added) {
            return added;
        }

        if (schema.editor != nullptr) {
            if (auto added = AddCategories(GatherView(schema.editor->category)); !added) {
                return added;
            }

            for (const EditorButtonMeta& button : schema.editor->buttons) {
                if (auto gathered = GatherButton(schema, button); !gathered) {
                    return gathered;
                }
            }
        }

        // 기반 타입은 필드가 있을 때만 연다(interface는 필드가 없다).
        TypeLease base;
        if (schema.baseType != TypeId{} && schema.fields.Size() != 0) {
            auto acquired = kind == TypeKind::Class
                                ? types_.Acquire(schema.baseType)
                                : types_.AcquireValueType(schema.baseType, kind);
            if (!acquired) {
                return AddProblem(owner, acquired.Error());
            }

            base = Move(acquired.Value());
        }

        for (const FieldSchema& field : schema.fields) {
            if (base.IsValid() && base.FieldIndex(field.id) != TypeLease::NoField) {
                continue;
            }

            if (auto gathered = GatherField(schema, field); !gathered) {
                return gathered;
            }
        }

        return Result<void>::Success();
    }

    // 세부 패널 버튼 함수다(ScriptRuntime 55.4절). 버튼 목록은 상속한 것을 담지 않는다.
    Result<void> GatherButton(const TypeSchema& schema, const EditorButtonMeta& button) noexcept {
        const StringView owner = GatherView(schema.name);
        const StringView member = GatherView(button.name);
        String source(TextAllocator());
        if (auto built = EditorButtonDisplayNameSource(button, source); !built) {
            return built;
        }

        if (auto added = AddText(
                MetadataTextId(schema.id, button.function, MetadataTextKind::FunctionDisplayName),
                source.View(), owner, member, GatherDisplayNameKind);
            !added) {
            return added;
        }

        if (auto added =
                AddHelp(MetadataTextId(schema.id, button.function, MetadataTextKind::FunctionHelp),
                        GatherView(button.help), owner, member);
            !added) {
            return added;
        }

        return AddCategories(GatherView(button.category));
    }

    Result<void> GatherField(const TypeSchema& schema, const FieldSchema& field) noexcept {
        const StringView owner = GatherView(schema.name);
        const StringView member = GatherView(field.name);
        String source(TextAllocator());
        if (auto built = FieldDisplayNameSource(field, source); !built) {
            return built;
        }

        if (auto added =
                AddText(MetadataTextId(schema.id, field.id, MetadataTextKind::FieldDisplayName),
                        source.View(), owner, member, GatherDisplayNameKind);
            !added) {
            return added;
        }

        if (auto added = AddHelp(MetadataTextId(schema.id, field.id, MetadataTextKind::FieldHelp),
                                 FieldHelpSource(field), owner, member);
            !added) {
            return added;
        }

        return AddCategories(FieldCategorySource(field));
    }

    // Enum: enum 항목·범주, 열거자마다(Hidden 포함) 표시 이름·도움말.
    Result<void> GatherEnum(const EnumSchema& schema) noexcept {
        const StringView owner = GatherView(schema.name);
        String source(TextAllocator());
        if (auto built = EnumDisplayNameSource(schema, source); !built) {
            return built;
        }

        if (auto added =
                AddText(MetadataTextId(schema.id, Guid{}, MetadataTextKind::EnumDisplayName),
                        source.View(), owner, StringView(), GatherDisplayNameKind);
            !added) {
            return added;
        }

        if (auto added = AddHelp(MetadataTextId(schema.id, Guid{}, MetadataTextKind::EnumHelp),
                                 EnumHelpSource(schema), owner, StringView());
            !added) {
            return added;
        }

        if (schema.editor != nullptr) {
            if (auto added = AddCategories(GatherView(schema.editor->category)); !added) {
                return added;
            }
        }

        for (usize index = 0; index < schema.values.Size(); ++index) {
            const StringView member = GatherView(schema.values[index].name);
            const Guid item = MetadataEnumeratorItem(schema.values[index].value);
            if (auto built = EnumeratorDisplayNameSource(schema, index, source); !built) {
                return built;
            }

            if (auto added = AddText(
                    MetadataTextId(schema.id, item, MetadataTextKind::EnumeratorDisplayName),
                    source.View(), owner, member, GatherDisplayNameKind);
                !added) {
                return added;
            }

            if (auto added =
                    AddHelp(MetadataTextId(schema.id, item, MetadataTextKind::EnumeratorHelp),
                            EnumeratorHelpSource(schema, index), owner, member);
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 범주 경로의 앞부분마다(`A`·`A|B`·…) 문구 하나다. 모듈 안에서는 한 번만 넣는다.
    Result<void> AddCategories(StringView category) noexcept {
        for (usize index = 0; index < category.ByteCount(); ++index) {
            if (category.Data()[index] == GatherCategorySeparator) {
                if (auto added = AddCategory(category.SliceBytes(0, index)); !added) {
                    return added;
                }
            }
        }

        if (category.IsEmpty()) {
            return Result<void>::Success();
        }

        return AddCategory(category);
    }

    // 경로 하나의 문구다. id·원문은 표시가 쓰는 CategoryText의 것이다. CategoryText가 받지 않는
    // 경로(할당 실패 밖)는 problem이다.
    Result<void> AddCategory(StringView path) noexcept {
        for (const String& seen : categories_) {
            if (seen.View() == path) {
                return Result<void>::Success();
            }
        }

        String kept(TextAllocator());
        if (auto assigned = kept.TryAssign(path); !assigned) {
            return assigned;
        }

        if (auto pushed = categories_.TryPushBack(Move(kept)); !pushed) {
            return pushed;
        }

        auto text = CategoryText(path);
        if (!text) {
            if (text.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(text.Error());
            }

            return AddProblemAt(GatherCategoryWord, StringView(), path, text.Error());
        }

        TextKeyPartIdentity identity;
        if (auto read = ReadTextKeyPart(text.Value(), identity); !read) {
            return read;
        }

        return AddText(identity.id, text.Value().SourcePattern(), GatherCategoryWord, StringView(),
                       path);
    }

    Result<void> AddHelp(TextId id, StringView help, StringView owner, StringView member) noexcept {
        if (help.IsEmpty()) {
            return Result<void>::Success();
        }

        return AddText(id, help, owner, member, GatherHelpKind);
    }

    // 문맥 `<owner>[::<member>] <kind>`를 context에 짓는다.
    static Result<void> BuildContext(StringView owner, StringView member, StringView kind,
                                     String& context) noexcept {
        if (auto appended = context.TryAppend(owner); !appended) {
            return appended;
        }

        if (!member.IsEmpty()) {
            if (auto appended = context.TryAppend(GatherMemberSeparator); !appended) {
                return appended;
            }

            if (auto appended = context.TryAppend(member); !appended) {
                return appended;
            }
        }

        if (auto appended = context.TryAppend(GatherKindSeparator); !appended) {
            return appended;
        }

        return context.TryAppend(kind);
    }

    Result<void> AddText(TextId id, StringView source, StringView owner, StringView member,
                         StringView kind) noexcept {
        TextSyncText text;
        auto key = TryFormat(TextAllocator(), "{}", id);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        text.key = Move(key.Value());
        if (auto assigned = text.source.TryAssign(source); !assigned) {
            return assigned;
        }

        if (auto built = BuildContext(owner, member, kind, text.context); !built) {
            return built;
        }

        if (auto assigned = text.file.TryAssign(module_->idsFile.View()); !assigned) {
            return assigned;
        }

        return domain_->texts.TryPushBack(Move(text));
    }

    Result<void> AddProblemAt(StringView owner, StringView member, StringView kind,
                              ErrorCode error) noexcept {
        String context(TextAllocator());
        if (auto built = BuildContext(owner, member, kind, context); !built) {
            return built;
        }

        return AddProblem(context.View(), error);
    }

    Result<void> AddProblem(StringView context, ErrorCode error) noexcept {
        MetadataGatherProblem problem;
        if (auto assigned = problem.module.TryAssign(module_->name.View()); !assigned) {
            return assigned;
        }

        if (auto assigned = problem.context.TryAssign(context); !assigned) {
            return assigned;
        }

        problem.error = error;
        return problems_.TryPushBack(Move(problem));
    }

    TypeRegistry& types_;
    const Array<TypeVersionEntry>& entries_;
    const Array<bool>& repeated_;
    Array<MetadataGatherProblem>& problems_;
    const MetadataGatherModule* module_ = nullptr;
    TextSyncDomain* domain_ = nullptr;
    usize order_ = 0;
    Array<String> categories_;
};

// 입력 순 번호마다 앞선 쓰임과 같은 타입인지를 repeated에 채운다.
Result<void> MarkRepeatedTypes(Span<const MetadataGatherModule> modules,
                               Array<bool>& repeated) noexcept {
    Array<GatherTypeUse> uses(TextAllocator());
    for (const MetadataGatherModule& module : modules) {
        for (const MetadataGatherType& type : module.types) {
            if (auto pushed = uses.TryPushBack(GatherTypeUse{type.id, uses.Size()}); !pushed) {
                return pushed;
            }
        }
    }

    if (auto sized = repeated.TryResize(uses.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < repeated.Size(); ++index) {
        repeated[index] = false;
    }

    algo::Sort(uses.View(), [](const GatherTypeUse& left, const GatherTypeUse& right) noexcept {
        if (left.id != right.id) {
            return GuidLess(left.id, right.id);
        }

        return left.order < right.order;
    });
    for (usize index = 1; index < uses.Size(); ++index) {
        if (uses[index].id == uses[index - 1].id) {
            repeated[uses[index].order] = true;
        }
    }

    return Result<void>::Success();
}

} // namespace

MetadataGatherType::MetadataGatherType() noexcept : name(TextAllocator()) {
}

MetadataGatherModule::MetadataGatherModule() noexcept
    : name(TextAllocator()), idsFile(TextAllocator()), types(TextAllocator()) {
}

MetadataGatherProblem::MetadataGatherProblem() noexcept
    : module(TextAllocator()), context(TextAllocator()) {
}

Result<void> GatherMetadataTexts(TypeRegistry& types, Span<const MetadataGatherModule> modules,
                                 Array<TextSyncDomain>& out,
                                 Array<MetadataGatherProblem>& problems) noexcept {
    out.Clear();
    problems.Clear();
    for (usize index = 0; index < modules.Size(); ++index) {
        for (usize other = 0; other < index; ++other) {
            if (EqualsIgnoringAsciiCase(modules[other].name.View(), modules[index].name.View())) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    Array<TypeVersionEntry> entries(TextAllocator());
    if (auto listed = types.ListTypeVersions(entries); !listed) {
        return listed;
    }

    Array<bool> repeated(TextAllocator());
    if (auto marked = MarkRepeatedTypes(modules, repeated); !marked) {
        return marked;
    }

    MetadataGatherer gatherer(types, entries, repeated, problems);
    for (const MetadataGatherModule& module : modules) {
        TextSyncDomain domain;
        auto gathered = gatherer.GatherModule(module, domain);
        if (gathered) {
            gathered = out.TryPushBack(Move(domain));
        }

        if (!gathered) {
            out.Clear();
            problems.Clear();
            return gathered;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
