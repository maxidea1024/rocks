#include <AnimationTools/NameReplacePlan.h>

#include <Core/Containers/HashSet.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Object/NameField.h>

namespace rocks {

namespace name_replace_plan_file {

namespace {

// name 안의 찾는 글을 모두 바꾼 글을 out에 쓴다. 바꾼 글 안은 다시 찾지 않는다.
Result<void> ReplaceIn(StringView name, const NameReplacePlan::Options& options,
                       String& out) noexcept {
    out.Clear();
    if (options.match.wholeWord) {
        return out.TryAppend(options.replace);
    }

    const StringView find = options.match.find;
    usize done = 0;
    while (done < name.ByteCount()) {
        const StringView rest = name.SliceBytes(done, name.ByteCount() - done);
        const usize at = rest.Find(find, options.match.Comparison());
        const usize kept = at == StringView::NotFound ? rest.ByteCount() : at;
        if (auto added = out.TryAppend(rest.SliceBytes(0, kept)); !added) {
            return added;
        }

        if (at == StringView::NotFound) {
            break;
        }

        if (auto added = out.TryAppend(options.replace); !added) {
            return added;
        }

        done += at + find.ByteCount();
    }

    return Result<void>::Success();
}

} // namespace

} // namespace name_replace_plan_file

using namespace name_replace_plan_file;

bool NameMatch::Matches(StringView name) const noexcept {
    if (find.IsEmpty()) {
        return false;
    }

    return wholeWord ? name.ByteCount() == find.ByteCount() && name.StartsWith(find, Comparison())
                     : name.Contains(find, Comparison());
}

NameReplacePlan::NameReplacePlan(Allocator& allocator) noexcept
    : allocator_(allocator), changes_(allocator), refused_(allocator), targets_(allocator) {
}

Result<void> NameReplacePlan::Make(NamePool& names, Span<const Name> source,
                                   const Options& options) noexcept {
    const auto clear = [this]() noexcept {
        changes_.Clear();
        refused_.Clear();
        targets_.Clear();
    };
    clear();
    auto built = Build(names, source, options);
    if (built && !options.allowsUsed) {
        built = RefuseUsed(source, options.reserved);
    }

    if (built) {
        built = BuildTargets();
    }

    if (!built) {
        clear();
    }

    return built;
}

Result<void> NameReplacePlan::Build(NamePool& names, Span<const Name> source,
                                    const Options& options) noexcept {
    Array<Name> matched(allocator_);
    if (auto collected = CollectMatchingNames(names, source, options.match, matched); !collected) {
        return collected;
    }

    String text(allocator_);
    for (const Name from : matched) {
        const auto before = names.Acquire(from);
        if (!before) {
            return Result<void>::Failure(before.Error());
        }

        if (auto replaced = ReplaceIn(before.Value().View(), options, text); !replaced) {
            return replaced;
        }

        if (text.View() == before.Value().View()) {
            continue;
        }

        const auto valid = ValidateNameFieldText(text.View(), allocator_);
        if (!valid && valid.Error() != ErrorCode::InvalidArgument) {
            return Result<void>::Failure(valid.Error());
        }

        const bool accepted =
            valid && (!options.accepts.IsBound() || options.accepts.Execute(text.View()));
        const auto to = accepted ? names.TryIntern(text.View()) : Result<Name>::Success(Name());
        if (!to) {
            return Result<void>::Failure(to.Error());
        }

        auto added = to.Value().IsNone()
                         ? refused_.TryPushBack({.name = from, .reason = NameRefusal::Invalid})
                         : changes_.TryPushBack({.from = from, .to = to.Value()});
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> NameReplacePlan::BuildTargets() noexcept {
    for (const Change& change : changes_) {
        if (auto added = targets_.InsertOrAssign(change.from, change.to); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> NameReplacePlan::RefuseUsed(Span<const Name> source,
                                         Span<const Name> reserved) noexcept {
    if (auto built = BuildTargets(); !built) {
        return built;
    }

    // 바꾼 뒤에 그 이름을 쓰는 것의 수다. 대소문자만 다른 이름은 한 이름이다. 앞 이름은 Resolve처럼
    // 글 그대로 가려야 결과가 source의 차례에 달리지 않는다.
    HashSet<Name, NameTextHash, NameTextEqual> counted(allocator_);
    HashMap<Name, uint32> users(allocator_);
    const auto count = [&users](Name name) noexcept {
        auto entry = users.FindOrAdd(name, 0u);
        if (entry) {
            ++*entry.Value().value;
        }

        return entry ? Result<uint32>::Success(*entry.Value().value)
                     : Result<uint32>::Failure(entry.Error());
    };
    for (const Name name : source) {
        if (counted.Contains(name)) {
            continue;
        }

        if (auto marked = counted.Add(name); !marked) {
            return Result<void>::Failure(marked.Error());
        }

        if (const auto used = count(Resolve(name)); !used) {
            return Result<void>::Failure(used.Error());
        }
    }

    for (const Name name : reserved) {
        if (const auto used = count(name); !used) {
            return Result<void>::Failure(used.Error());
        }
    }

    // 바뀌는 것끼리 겹치면 뒤의 것부터 물러나 앞의 것이 남는다. 물러난 이름은 제자리를 다시 쓰므로
    // 그 자리로 오려던 것도 물러난다.
    Array<uint8> refused(allocator_);
    if (auto sized = refused.TryResize(changes_.Size()); !sized) {
        return sized;
    }

    for (bool changed = true; changed;) {
        changed = false;
        for (usize index = changes_.Size(); index > 0; --index) {
            const Change& change = changes_[index - 1];
            uint32* const same = users.Find(change.to);
            if (refused[index - 1] != 0 || same == nullptr || *same < 2) {
                continue;
            }

            --*same;
            if (const auto back = count(change.from); !back) {
                return Result<void>::Failure(back.Error());
            }

            refused[index - 1] = 1;
            changed = true;
        }
    }

    usize kept = 0;
    for (usize index = 0; index < changes_.Size(); ++index) {
        const Change change = changes_[index];
        if (refused[index] == 0) {
            changes_[kept++] = change;
        } else if (auto added =
                       refused_.TryPushBack({.name = change.from, .reason = NameRefusal::Used});
                   !added) {
            return added;
        }
    }

    targets_.Clear();
    return changes_.TryResize(kept);
}

Name NameReplacePlan::Resolve(Name name) const noexcept {
    const Name* const target = targets_.Find(name);
    return target != nullptr ? *target : name;
}

Result<void> CollectMatchingNames(NamePool& names, Span<const Name> source, const NameMatch& match,
                                  Array<Name>& out) noexcept {
    HashSet<Name, NameTextHash, NameTextEqual> known(out.GetAllocator());
    for (const Name name : source) {
        const auto text = names.Acquire(name);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        if (name.IsNone() || !match.Matches(text.Value().View()) || known.Contains(name)) {
            continue;
        }

        if (auto marked = known.Add(name); !marked) {
            return Result<void>::Failure(marked.Error());
        }

        if (auto added = out.TryPushBack(name); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
