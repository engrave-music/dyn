// MIT License — Copyright (c) 2026 engrave-music
// Lean C++23 fat-pointer trait objects inspired by Rust's `dyn Trait`.

#pragma once

#include <cassert>
#include <concepts>
#include <cstddef>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

namespace dyn {

template <class... Items>
struct Trait;

template <class TraitT>
class Ref;

template <class TraitT>
class Mut;

template <class TraitT>
class Box;

template <class TraitT, std::size_t Capacity = 2 * sizeof(void *), std::size_t Align = alignof(void *)>
class SmallBox;

namespace detail {

template <class... Ts>
struct TypeList {};

template <class ListA, class ListB>
struct Concat;

template <class... As, class... Bs>
struct Concat<TypeList<As...>, TypeList<Bs...>> {
    using Type = TypeList<As..., Bs...>;
};

template <class... Lists>
struct FlattenLists {
    using Type = TypeList<>;
};

template <class List>
struct FlattenLists<List> {
    using Type = List;
};

template <class First, class Second, class... Rest>
struct FlattenLists<First, Second, Rest...> {
    using Type = typename FlattenLists<typename Concat<First, Second>::Type, Rest...>::Type;
};

// Keep small trivially-copyable values in registers; forward non-trivial value parameters
// as rvalue references across the thunk boundary to avoid an extra move construction.
// Specialize for reference types so incomplete forward-declared `T &` / `T &&` parameters
// never trigger `sizeof(T)` or `std::is_trivially_copyable_v<T>`.
template <class T>
struct ForwardParamImpl {
    using Type = std::conditional_t<std::is_trivially_copyable_v<T> && (sizeof(T) <= 2 * sizeof(void *)), T, T &&>;
};

template <class T>
struct ForwardParamImpl<T &> {
    using Type = T &;
};

template <class T>
struct ForwardParamImpl<T &&> {
    using Type = T &&;
};

template <class T>
using ForwardParam = typename ForwardParamImpl<T>::Type;

#if defined(__cpp_lib_reference_from_temporary)
template <class RefT, class FromT>
inline constexpr bool kRefConvertsFromTemporary = std::reference_converts_from_temporary_v<RefT, FromT>;
#elif defined(__has_builtin)
#if __has_builtin(__reference_converts_from_temporary)
template <class RefT, class FromT>
inline constexpr bool kRefConvertsFromTemporary = __reference_converts_from_temporary(RefT, FromT);
#else
template <class RefT, class FromT>
inline constexpr bool kRefConvertsFromTemporary =
    std::is_reference_v<RefT> &&
    (!std::is_reference_v<FromT> || (!std::is_same_v<std::remove_cvref_t<RefT>, std::remove_cvref_t<FromT>> &&
                                     !std::is_base_of_v<std::remove_cvref_t<RefT>, std::remove_cvref_t<FromT>>) );
#endif
#else
template <class RefT, class FromT>
inline constexpr bool kRefConvertsFromTemporary =
    std::is_reference_v<RefT> &&
    (!std::is_reference_v<FromT> || (!std::is_same_v<std::remove_cvref_t<RefT>, std::remove_cvref_t<FromT>> &&
                                     !std::is_base_of_v<std::remove_cvref_t<RefT>, std::remove_cvref_t<FromT>>) );
#endif

enum class QualKind {
    MutUnqual,
    ConstUnqual,
    MutLRef,
    ConstLRef,
    MutRRef,
    ConstRRef,
};

template <class Sig>
struct SignatureTraits;

// Each specialization spells its FnPtr type directly with or without `noexcept` so MSVC/Clang
// never see a dependent `noexcept(expr)` inside a function-pointer type alias.
#define DYN_DETAIL_SIG_TRAITS(QUAL_TOKENS, IS_CONST, IS_LREF, IS_RREF, IS_NOEX, QUAL_KIND, NOEX_TOKENS, SELF_MOD)                \
    template <class R, class... Args>                                                                                            \
    struct SignatureTraits<R(Args...) QUAL_TOKENS NOEX_TOKENS> {                                                                 \
        using Return = R;                                                                                                        \
        using ArgsList = TypeList<Args...>;                                                                                      \
        static constexpr bool kIsConst = (IS_CONST);                                                                             \
        static constexpr bool kIsLValueRef = (IS_LREF);                                                                          \
        static constexpr bool kIsRValueRef = (IS_RREF);                                                                          \
        static constexpr bool kIsNoexcept = (IS_NOEX);                                                                           \
        static constexpr QualKind kQual = QualKind::QUAL_KIND;                                                                   \
        using ErasedPtr = std::conditional_t<kIsConst, const void *, void *>;                                                    \
        using FnPtr = R (*)(ErasedPtr, ForwardParam<Args>...) NOEX_TOKENS;                                                       \
        template <class T>                                                                                                       \
        using ApplySelf = SELF_MOD;                                                                                              \
        template <class Tag, class T>                                                                                            \
        struct ThunkHolder {                                                                                                     \
            static R call(ErasedPtr self, ForwardParam<Args>... args) NOEX_TOKENS {                                              \
                auto *typed = std::launder(static_cast<std::conditional_t<kIsConst, const T *, T *>>(self));                     \
                if constexpr (std::is_void_v<R>) {                                                                               \
                    static_cast<void>(Tag::invoke(static_cast<ApplySelf<T>>(*typed), static_cast<ForwardParam<Args>>(args)...)); \
                } else {                                                                                                         \
                    return Tag::invoke(static_cast<ApplySelf<T>>(*typed), static_cast<ForwardParam<Args>>(args)...);             \
                }                                                                                                                \
            }                                                                                                                    \
        };                                                                                                                       \
        template <class Tag, class T>                                                                                            \
        static constexpr bool check_impl() noexcept {                                                                            \
            if constexpr (!requires(ApplySelf<T> s, ForwardParam<Args>... a) {                                                   \
                              Tag::invoke(static_cast<ApplySelf<T>>(s), static_cast<ForwardParam<Args>>(a)...);                  \
                          }) {                                                                                                   \
                return false;                                                                                                    \
            } else {                                                                                                             \
                using InvokeRet = decltype(Tag::invoke(std::declval<ApplySelf<T>>(), std::declval<ForwardParam<Args>>()...));    \
                constexpr bool kNoexOk =                                                                                         \
                    !kIsNoexcept || noexcept(Tag::invoke(std::declval<ApplySelf<T>>(), std::declval<ForwardParam<Args>>()...));  \
                if constexpr (!kNoexOk) {                                                                                        \
                    return false;                                                                                                \
                } else if constexpr (std::is_void_v<R>) {                                                                        \
                    return true;                                                                                                 \
                } else if constexpr (std::is_same_v<InvokeRet, R>) {                                                             \
                    return true;                                                                                                 \
                } else if constexpr (!std::is_convertible_v<InvokeRet, R>) {                                                     \
                    return false;                                                                                                \
                } else {                                                                                                         \
                    constexpr bool kRefSafe = !std::is_reference_v<R> || !kRefConvertsFromTemporary<R, InvokeRet>;               \
                    constexpr bool kRetNoexOk = !kIsNoexcept || std::is_nothrow_convertible_v<InvokeRet, R>;                     \
                    return kRefSafe && kRetNoexOk;                                                                               \
                }                                                                                                                \
            }                                                                                                                    \
        }                                                                                                                        \
    }

DYN_DETAIL_SIG_TRAITS(, false, false, false, false, MutUnqual, , T &);
DYN_DETAIL_SIG_TRAITS(, false, false, false, true, MutUnqual, noexcept, T &);
DYN_DETAIL_SIG_TRAITS(const, true, false, false, false, ConstUnqual, , const T &);
DYN_DETAIL_SIG_TRAITS(const, true, false, false, true, ConstUnqual, noexcept, const T &);
DYN_DETAIL_SIG_TRAITS(&, false, true, false, false, MutLRef, , T &);
DYN_DETAIL_SIG_TRAITS(&, false, true, false, true, MutLRef, noexcept, T &);
DYN_DETAIL_SIG_TRAITS(const &, true, true, false, false, ConstLRef, , const T &);
DYN_DETAIL_SIG_TRAITS(const &, true, true, false, true, ConstLRef, noexcept, const T &);
DYN_DETAIL_SIG_TRAITS(&&, false, false, true, false, MutRRef, , T &&);
DYN_DETAIL_SIG_TRAITS(&&, false, false, true, true, MutRRef, noexcept, T &&);
DYN_DETAIL_SIG_TRAITS(const &&, true, false, true, false, ConstRRef, , const T &&);
DYN_DETAIL_SIG_TRAITS(const &&, true, false, true, true, ConstRRef, noexcept, const T &&);

#undef DYN_DETAIL_SIG_TRAITS

template <class TagT, class SigT>
struct Entry {
    using Tag = TagT;
    using Sig = SigT;
    using SigTraits = SignatureTraits<SigT>;
    using FnPtr = typename SigTraits::FnPtr;

    template <class T>
    static constexpr FnPtr thunk_ptr() noexcept {
        return &SigTraits::template ThunkHolder<TagT, T>::call;
    }

    template <class T>
    static constexpr bool kSatisfiedBy = SigTraits::template check_impl<TagT, T>();
};

template <std::size_t Index, class EntryT>
struct VTableSlot {
    typename EntryT::FnPtr fn;
};

template <class IndexSeq, class EntryList>
struct VTableImpl;

template <std::size_t... Is, class... Entries>
struct VTableImpl<std::index_sequence<Is...>, TypeList<Entries...>> : VTableSlot<Is, Entries>... {
    template <std::size_t I, class EntryT>
    constexpr typename EntryT::FnPtr get() const noexcept {
        return static_cast<const VTableSlot<I, EntryT> *>(this)->fn;
    }

    template <class T>
    static consteval VTableImpl make() noexcept {
        return VTableImpl{VTableSlot<Is, Entries>{Entries::template thunk_ptr<T>()}...};
    }
};

template <class EntryList>
struct VTableFor;

template <class... Entries>
struct VTableFor<TypeList<Entries...>> {
    using Type = VTableImpl<std::index_sequence_for<Entries...>, TypeList<Entries...>>;
};

template <class EntryT, bool IsMut, bool AllowRValue>
inline constexpr bool kEntryEnabled = (EntryT::SigTraits::kIsConst || IsMut) && (!EntryT::SigTraits::kIsRValueRef || AllowRValue);

template <class TagT, bool IsMut, bool AllowRValue, class... RestEntries>
inline constexpr bool kTailHasVisibleTag =
    ((std::is_same_v<TagT, typename RestEntries::Tag> && kEntryEnabled<RestEntries, IsMut, AllowRValue>) || ...);

// Linear single-inheritance chain guarantees MSVC ABI EBO without [[no_unique_address]]
// or __declspec(empty_bases), keeping Ref/Mut standard-layout and 2*sizeof(void*).
struct EmptyMixinBase {};

template <class Derived, bool IsMut, bool AllowRValue, std::size_t Index, class EntryList>
struct MixinChain;

template <class Derived, bool IsMut, bool AllowRValue, std::size_t Index>
struct MixinChain<Derived, IsMut, AllowRValue, Index, TypeList<>> : EmptyMixinBase {};

template <class Derived, bool IsMut, bool AllowRValue, std::size_t Index, class Head, class... Tail>
struct MixinChain<Derived, IsMut, AllowRValue, Index, TypeList<Head, Tail...>>
    : std::conditional_t<kEntryEnabled<Head, IsMut, AllowRValue>,
                         typename Head::Tag::template Slot<Derived, MixinChain<Derived, IsMut, AllowRValue, Index + 1, TypeList<Tail...>>,
                                                           Index, Head, AllowRValue,
                                                           kTailHasVisibleTag<typename Head::Tag, IsMut, AllowRValue, Tail...>,
                                                           Head::SigTraits::kQual>,
                         MixinChain<Derived, IsMut, AllowRValue, Index + 1, TypeList<Tail...>>> {};

struct Access {
    template <class Handle>
    static constexpr auto *data(const Handle &h) noexcept {
        return h.data_;
    }

    template <class Handle>
    static constexpr const auto *vtable(const Handle &h) noexcept {
        return h.vtable_;
    }

    template <class TraitT>
    static constexpr Ref<TraitT> make_ref(const void *data, const typename TraitT::VTable *vtable) noexcept {
        return Ref<TraitT>(data, vtable);
    }

    template <class TraitT>
    static constexpr Mut<TraitT> make_mut(void *data, const typename TraitT::VTable *vtable) noexcept {
        return Mut<TraitT>(data, vtable);
    }
};

template <std::size_t Index, class EntryT, class Handle, class... Args>
constexpr typename EntryT::SigTraits::Return dispatch(const Handle &handle, Args &&...args) noexcept(EntryT::SigTraits::kIsNoexcept) {
    auto fn = Access::vtable(handle)->template get<Index, EntryT>();
    return fn(Access::data(handle), static_cast<Args &&>(args)...);
}

// Non-rvalue borrow returned by Box::operator*() & and SmallBox::operator*() & so lvalue
// dereference allows `&` and `const` methods while rejecting `&&`-qualified methods.
template <class TraitT, bool IsMut>
class LValueBorrow : public MixinChain<LValueBorrow<TraitT, IsMut>, IsMut, /*AllowRValue=*/false, 0, typename TraitT::DynEntries> {
    using DataPtr = std::conditional_t<IsMut, void *, const void *>;

public:
    constexpr LValueBorrow(DataPtr data, const typename TraitT::VTable *vtable) noexcept : data_(data), vtable_(vtable) {}

    constexpr operator Ref<TraitT>() const noexcept { return Access::make_ref<TraitT>(data_, vtable_); }

    constexpr operator Mut<TraitT>() const noexcept
        requires(IsMut)
    {
        return Access::make_mut<TraitT>(data_, vtable_);
    }

private:
    friend struct Access;

    DataPtr data_;
    const typename TraitT::VTable *vtable_;
};

// Non-copyable, non-movable rvalue borrow returned by Box::operator*() && and
// SmallBox::operator*() && so `(*std::move(box))()` dispatches `&&` methods cleanly
// without allowing conversion into a dangling Ref/Mut handle.
template <class TraitT, bool IsMut>
class RValueBorrow : public MixinChain<RValueBorrow<TraitT, IsMut>, IsMut, /*AllowRValue=*/true, 0, typename TraitT::DynEntries> {
    using DataPtr = std::conditional_t<IsMut, void *, const void *>;

public:
    constexpr RValueBorrow(DataPtr data, const typename TraitT::VTable *vtable) noexcept : data_(data), vtable_(vtable) {}

    RValueBorrow(const RValueBorrow &) = delete;
    RValueBorrow &operator=(const RValueBorrow &) = delete;
    RValueBorrow(RValueBorrow &&) = delete;
    RValueBorrow &operator=(RValueBorrow &&) = delete;
    ~RValueBorrow() = default;

private:
    friend struct Access;

    DataPtr data_;
    const typename TraitT::VTable *vtable_;
};

template <class View>
struct ArrowProxy {
    View view;

    constexpr View *operator->() noexcept { return &view; }
};

template <class T>
inline constexpr bool kIsDynHandle = false;

template <class TraitT>
inline constexpr bool kIsDynHandle<Ref<TraitT>> = true;

template <class TraitT>
inline constexpr bool kIsDynHandle<Mut<TraitT>> = true;

template <class TraitT>
inline constexpr bool kIsDynHandle<Box<TraitT>> = true;

template <class TraitT, std::size_t Cap, std::size_t Align>
inline constexpr bool kIsDynHandle<SmallBox<TraitT, Cap, Align>> = true;

template <class TraitT, bool IsMut>
inline constexpr bool kIsDynHandle<LValueBorrow<TraitT, IsMut>> = true;

template <class TraitT, bool IsMut>
inline constexpr bool kIsDynHandle<RValueBorrow<TraitT, IsMut>> = true;

template <class T, class EntryList>
inline constexpr bool kSatisfiesEntries = false;

template <class T, class... Entries>
inline constexpr bool kSatisfiesEntries<T, TypeList<Entries...>> = (Entries::template kSatisfiedBy<T> && ...);

template <class TraitT, class T>
inline constexpr typename TraitT::VTable kVTable = TraitT::VTable::template make<T>();

template <class TraitT>
struct BoxVTable {
    // Kept first at offset 0 so reborrowing Box -> Ref/Mut needs zero pointer adjustment.
    typename TraitT::VTable methods;
    void (*destroy)(void *) noexcept;
};

template <class T>
struct HeapDestroy {
    static void call(void *p) noexcept { delete static_cast<T *>(p); }
};

template <class TraitT, class T>
inline constexpr BoxVTable<TraitT> kBoxVTable{
    TraitT::VTable::template make<T>(),
    &HeapDestroy<T>::call,
};

template <class TraitT>
struct SmallBoxVTable {
    // Kept first at offset 0 so reborrowing SmallBox -> Ref/Mut needs zero pointer adjustment.
    typename TraitT::VTable methods;
    void (*destroy)(void *storage) noexcept;
    void (*relocate)(void *dst, void *src) noexcept;
    bool is_inline;
};

template <class T>
struct InlineOps {
    static void destroy(void *storage) noexcept { std::destroy_at(std::launder(reinterpret_cast<T *>(storage))); }

    static void relocate(void *dst, void *src) noexcept {
        auto *src_obj = std::launder(reinterpret_cast<T *>(src));
        ::new (dst) T(static_cast<T &&>(*src_obj));
        std::destroy_at(src_obj);
    }
};

template <class T>
struct HeapSlotOps {
    // Heap slots always store and read back `void *` so laundered reads stay strict-aliasing clean.
    static void destroy(void *storage) noexcept {
        void *ptr = *std::launder(reinterpret_cast<void **>(storage));
        delete static_cast<T *>(ptr);
    }

    static void relocate(void *dst, void *src) noexcept {
        void *ptr = *std::launder(reinterpret_cast<void **>(src));
        ::new (dst) void *(ptr);
    }
};

template <class TraitT, class T>
inline constexpr SmallBoxVTable<TraitT> kSmallBoxInlineVTable{
    TraitT::VTable::template make<T>(),
    &InlineOps<T>::destroy,
    &InlineOps<T>::relocate,
    true,
};

template <class TraitT, class T>
inline constexpr SmallBoxVTable<TraitT> kSmallBoxHeapVTable{
    TraitT::VTable::template make<T>(),
    &HeapSlotOps<T>::destroy,
    &HeapSlotOps<T>::relocate,
    false,
};

template <class Sig>
struct FnSigHelper;

template <class R, class... Args>
struct FnSigHelper<R(Args...)> {
    using Const = R(Args...) const;
    using Mut = R(Args...);
    using Once = R(Args...) &&;
};

template <class R, class... Args>
struct FnSigHelper<R(Args...) noexcept> {
    using Const = R(Args...) const noexcept;
    using Mut = R(Args...) noexcept;
    using Once = R(Args...) && noexcept;
};

} // namespace detail

// Internal macro generating a method descriptor Tag and its `template <class... Sigs> struct`.
// Partial specializations of member class template `Slot` are valid at both namespace and class scope.
#define DYN_DETAIL_DEFINE_METHOD_TAG(TAG_NAME, STRUCT_NAME, MEMBER_DECL, CALL_EXPR)                                                     \
    struct TAG_NAME {                                                                                                                   \
        template <class Self, class... Args>                                                                                            \
        static constexpr decltype(auto) invoke(Self &&self, Args &&...args) noexcept(noexcept(CALL_EXPR))                               \
            requires requires { CALL_EXPR; }                                                                                            \
        {                                                                                                                               \
            return CALL_EXPR;                                                                                                           \
        }                                                                                                                               \
                                                                                                                                        \
        template <class Derived, class Base, std::size_t Index, class Entry, bool AllowRValue, bool HasPrior,                           \
                  ::dyn::detail::QualKind Kind, class R = typename Entry::SigTraits::Return,                                            \
                  class ArgsList = typename Entry::SigTraits::ArgsList>                                                                 \
        struct Slot;                                                                                                                    \
                                                                                                                                        \
        template <class Derived, class Base, std::size_t Index, class Entry, bool AllowRValue, class R, class... Args>                  \
        struct Slot<Derived, Base, Index, Entry, AllowRValue, false, ::dyn::detail::QualKind::MutUnqual, R,                             \
                    ::dyn::detail::TypeList<Args...>> : Base {                                                                          \
            constexpr R MEMBER_DECL(Args... args) noexcept(Entry::SigTraits::kIsNoexcept) {                                             \
                return ::dyn::detail::dispatch<Index, Entry>(*static_cast<Derived *>(this),                                             \
                                                             static_cast<::dyn::detail::ForwardParam<Args>>(args)...);                  \
            }                                                                                                                           \
        };                                                                                                                              \
        template <class Derived, class Base, std::size_t Index, class Entry, bool AllowRValue, class R, class... Args>                  \
        struct Slot<Derived, Base, Index, Entry, AllowRValue, true, ::dyn::detail::QualKind::MutUnqual, R,                              \
                    ::dyn::detail::TypeList<Args...>> : Base {                                                                          \
            using Base::MEMBER_DECL;                                                                                                    \
            constexpr R MEMBER_DECL(Args... args) noexcept(Entry::SigTraits::kIsNoexcept) {                                             \
                return ::dyn::detail::dispatch<Index, Entry>(*static_cast<Derived *>(this),                                             \
                                                             static_cast<::dyn::detail::ForwardParam<Args>>(args)...);                  \
            }                                                                                                                           \
        };                                                                                                                              \
                                                                                                                                        \
        template <class Derived, class Base, std::size_t Index, class Entry, bool AllowRValue, class R, class... Args>                  \
        struct Slot<Derived, Base, Index, Entry, AllowRValue, false, ::dyn::detail::QualKind::ConstUnqual, R,                           \
                    ::dyn::detail::TypeList<Args...>> : Base {                                                                          \
            constexpr R MEMBER_DECL(Args... args) const noexcept(Entry::SigTraits::kIsNoexcept) {                                       \
                return ::dyn::detail::dispatch<Index, Entry>(*static_cast<const Derived *>(this),                                       \
                                                             static_cast<::dyn::detail::ForwardParam<Args>>(args)...);                  \
            }                                                                                                                           \
        };                                                                                                                              \
        template <class Derived, class Base, std::size_t Index, class Entry, bool AllowRValue, class R, class... Args>                  \
        struct Slot<Derived, Base, Index, Entry, AllowRValue, true, ::dyn::detail::QualKind::ConstUnqual, R,                            \
                    ::dyn::detail::TypeList<Args...>> : Base {                                                                          \
            using Base::MEMBER_DECL;                                                                                                    \
            constexpr R MEMBER_DECL(Args... args) const noexcept(Entry::SigTraits::kIsNoexcept) {                                       \
                return ::dyn::detail::dispatch<Index, Entry>(*static_cast<const Derived *>(this),                                       \
                                                             static_cast<::dyn::detail::ForwardParam<Args>>(args)...);                  \
            }                                                                                                                           \
        };                                                                                                                              \
                                                                                                                                        \
        template <class Derived, class Base, std::size_t Index, class Entry, class R, class... Args>                                    \
        struct Slot<Derived, Base, Index, Entry, true, false, ::dyn::detail::QualKind::MutLRef, R, ::dyn::detail::TypeList<Args...>>    \
            : Base {                                                                                                                    \
            constexpr R MEMBER_DECL(Args... args) & noexcept(Entry::SigTraits::kIsNoexcept) {                                           \
                return ::dyn::detail::dispatch<Index, Entry>(*static_cast<Derived *>(this),                                             \
                                                             static_cast<::dyn::detail::ForwardParam<Args>>(args)...);                  \
            }                                                                                                                           \
        };                                                                                                                              \
        template <class Derived, class Base, std::size_t Index, class Entry, class R, class... Args>                                    \
        struct Slot<Derived, Base, Index, Entry, true, true, ::dyn::detail::QualKind::MutLRef, R, ::dyn::detail::TypeList<Args...>>     \
            : Base {                                                                                                                    \
            using Base::MEMBER_DECL;                                                                                                    \
            constexpr R MEMBER_DECL(Args... args) & noexcept(Entry::SigTraits::kIsNoexcept) {                                           \
                return ::dyn::detail::dispatch<Index, Entry>(*static_cast<Derived *>(this),                                             \
                                                             static_cast<::dyn::detail::ForwardParam<Args>>(args)...);                  \
            }                                                                                                                           \
        };                                                                                                                              \
        template <class Derived, class Base, std::size_t Index, class Entry, class R, class... Args>                                    \
        struct Slot<Derived, Base, Index, Entry, false, false, ::dyn::detail::QualKind::MutLRef, R, ::dyn::detail::TypeList<Args...>>   \
            : Base {                                                                                                                    \
            constexpr R MEMBER_DECL(Args... args) noexcept(Entry::SigTraits::kIsNoexcept) {                                             \
                return ::dyn::detail::dispatch<Index, Entry>(*static_cast<Derived *>(this),                                             \
                                                             static_cast<::dyn::detail::ForwardParam<Args>>(args)...);                  \
            }                                                                                                                           \
        };                                                                                                                              \
        template <class Derived, class Base, std::size_t Index, class Entry, class R, class... Args>                                    \
        struct Slot<Derived, Base, Index, Entry, false, true, ::dyn::detail::QualKind::MutLRef, R, ::dyn::detail::TypeList<Args...>>    \
            : Base {                                                                                                                    \
            using Base::MEMBER_DECL;                                                                                                    \
            constexpr R MEMBER_DECL(Args... args) noexcept(Entry::SigTraits::kIsNoexcept) {                                             \
                return ::dyn::detail::dispatch<Index, Entry>(*static_cast<Derived *>(this),                                             \
                                                             static_cast<::dyn::detail::ForwardParam<Args>>(args)...);                  \
            }                                                                                                                           \
        };                                                                                                                              \
                                                                                                                                        \
        template <class Derived, class Base, std::size_t Index, class Entry, class R, class... Args>                                    \
        struct Slot<Derived, Base, Index, Entry, true, false, ::dyn::detail::QualKind::ConstLRef, R, ::dyn::detail::TypeList<Args...>>  \
            : Base {                                                                                                                    \
            constexpr R MEMBER_DECL(Args... args) const & noexcept(Entry::SigTraits::kIsNoexcept) {                                     \
                return ::dyn::detail::dispatch<Index, Entry>(*static_cast<const Derived *>(this),                                       \
                                                             static_cast<::dyn::detail::ForwardParam<Args>>(args)...);                  \
            }                                                                                                                           \
        };                                                                                                                              \
        template <class Derived, class Base, std::size_t Index, class Entry, class R, class... Args>                                    \
        struct Slot<Derived, Base, Index, Entry, true, true, ::dyn::detail::QualKind::ConstLRef, R, ::dyn::detail::TypeList<Args...>>   \
            : Base {                                                                                                                    \
            using Base::MEMBER_DECL;                                                                                                    \
            constexpr R MEMBER_DECL(Args... args) const & noexcept(Entry::SigTraits::kIsNoexcept) {                                     \
                return ::dyn::detail::dispatch<Index, Entry>(*static_cast<const Derived *>(this),                                       \
                                                             static_cast<::dyn::detail::ForwardParam<Args>>(args)...);                  \
            }                                                                                                                           \
        };                                                                                                                              \
        template <class Derived, class Base, std::size_t Index, class Entry, class R, class... Args>                                    \
        struct Slot<Derived, Base, Index, Entry, false, false, ::dyn::detail::QualKind::ConstLRef, R, ::dyn::detail::TypeList<Args...>> \
            : Base {                                                                                                                    \
            constexpr R MEMBER_DECL(Args... args) const noexcept(Entry::SigTraits::kIsNoexcept) {                                       \
                return ::dyn::detail::dispatch<Index, Entry>(*static_cast<const Derived *>(this),                                       \
                                                             static_cast<::dyn::detail::ForwardParam<Args>>(args)...);                  \
            }                                                                                                                           \
        };                                                                                                                              \
        template <class Derived, class Base, std::size_t Index, class Entry, class R, class... Args>                                    \
        struct Slot<Derived, Base, Index, Entry, false, true, ::dyn::detail::QualKind::ConstLRef, R, ::dyn::detail::TypeList<Args...>>  \
            : Base {                                                                                                                    \
            using Base::MEMBER_DECL;                                                                                                    \
            constexpr R MEMBER_DECL(Args... args) const noexcept(Entry::SigTraits::kIsNoexcept) {                                       \
                return ::dyn::detail::dispatch<Index, Entry>(*static_cast<const Derived *>(this),                                       \
                                                             static_cast<::dyn::detail::ForwardParam<Args>>(args)...);                  \
            }                                                                                                                           \
        };                                                                                                                              \
                                                                                                                                        \
        template <class Derived, class Base, std::size_t Index, class Entry, class R, class... Args>                                    \
        struct Slot<Derived, Base, Index, Entry, true, false, ::dyn::detail::QualKind::MutRRef, R, ::dyn::detail::TypeList<Args...>>    \
            : Base {                                                                                                                    \
            constexpr R MEMBER_DECL(Args... args) && noexcept(Entry::SigTraits::kIsNoexcept) {                                          \
                return ::dyn::detail::dispatch<Index, Entry>(*static_cast<Derived *>(this),                                             \
                                                             static_cast<::dyn::detail::ForwardParam<Args>>(args)...);                  \
            }                                                                                                                           \
        };                                                                                                                              \
        template <class Derived, class Base, std::size_t Index, class Entry, class R, class... Args>                                    \
        struct Slot<Derived, Base, Index, Entry, true, true, ::dyn::detail::QualKind::MutRRef, R, ::dyn::detail::TypeList<Args...>>     \
            : Base {                                                                                                                    \
            using Base::MEMBER_DECL;                                                                                                    \
            constexpr R MEMBER_DECL(Args... args) && noexcept(Entry::SigTraits::kIsNoexcept) {                                          \
                return ::dyn::detail::dispatch<Index, Entry>(*static_cast<Derived *>(this),                                             \
                                                             static_cast<::dyn::detail::ForwardParam<Args>>(args)...);                  \
            }                                                                                                                           \
        };                                                                                                                              \
                                                                                                                                        \
        template <class Derived, class Base, std::size_t Index, class Entry, class R, class... Args>                                    \
        struct Slot<Derived, Base, Index, Entry, true, false, ::dyn::detail::QualKind::ConstRRef, R, ::dyn::detail::TypeList<Args...>>  \
            : Base {                                                                                                                    \
            constexpr R MEMBER_DECL(Args... args) const && noexcept(Entry::SigTraits::kIsNoexcept) {                                    \
                return ::dyn::detail::dispatch<Index, Entry>(*static_cast<const Derived *>(this),                                       \
                                                             static_cast<::dyn::detail::ForwardParam<Args>>(args)...);                  \
            }                                                                                                                           \
        };                                                                                                                              \
        template <class Derived, class Base, std::size_t Index, class Entry, class R, class... Args>                                    \
        struct Slot<Derived, Base, Index, Entry, true, true, ::dyn::detail::QualKind::ConstRRef, R, ::dyn::detail::TypeList<Args...>>   \
            : Base {                                                                                                                    \
            using Base::MEMBER_DECL;                                                                                                    \
            constexpr R MEMBER_DECL(Args... args) const && noexcept(Entry::SigTraits::kIsNoexcept) {                                    \
                return ::dyn::detail::dispatch<Index, Entry>(*static_cast<const Derived *>(this),                                       \
                                                             static_cast<::dyn::detail::ForwardParam<Args>>(args)...);                  \
            }                                                                                                                           \
        };                                                                                                                              \
    };                                                                                                                                  \
    template <class... Sigs>                                                                                                            \
    struct STRUCT_NAME {                                                                                                                \
        using DynEntries = ::dyn::detail::TypeList<::dyn::detail::Entry<TAG_NAME, Sigs>...>;                                            \
    }

#define DYN_METHOD(Name, member) \
    DYN_DETAIL_DEFINE_METHOD_TAG(Name##DynTag, Name, member, static_cast<Self &&>(self).member(static_cast<Args &&>(args)...))

// Built-in macro-free callable method descriptor for `operator()`.
DYN_DETAIL_DEFINE_METHOD_TAG(CallDynTag, Call, operator(), static_cast<Self &&>(self)(static_cast<Args &&>(args)...));

template <class... Items>
struct Trait {
    using DynEntries = typename detail::FlattenLists<typename Items::DynEntries...>::Type;
    using VTable = typename detail::VTableFor<DynEntries>::Type;
};

template <class T, class TraitT>
concept Impl = (!std::is_reference_v<T>) && (!std::is_const_v<T>) && (!std::is_volatile_v<T>) && (!detail::kIsDynHandle<T>) &&
               detail::kSatisfiesEntries<T, typename TraitT::DynEntries>;

template <class Sig>
using Fn = Trait<Call<typename detail::FnSigHelper<Sig>::Const>>;

template <class Sig>
using FnMut = Trait<Call<typename detail::FnSigHelper<Sig>::Mut>>;

template <class Sig>
using FnOnce = Trait<Call<typename detail::FnSigHelper<Sig>::Once>>;

// Non-owning, non-null immutable fat pointer (Rust `&dyn Trait`).
template <class TraitT>
class Ref : public detail::MixinChain<Ref<TraitT>, /*IsMut=*/false, /*AllowRValue=*/true, 0, typename TraitT::DynEntries> {
public:
    using TraitType = TraitT;

    Ref() = delete;
    constexpr Ref(const Ref &) noexcept = default;
    constexpr Ref &operator=(const Ref &) noexcept = default;
    constexpr Ref(Ref &&) noexcept = default;
    constexpr Ref &operator=(Ref &&) noexcept = default;
    ~Ref() = default;

    template <class T>
        requires(!detail::kIsDynHandle<std::remove_cvref_t<T>>) && Impl<std::remove_cvref_t<T>, TraitT>
    constexpr Ref(const T &obj) noexcept : data_(std::addressof(obj)), vtable_(&detail::kVTable<TraitT, std::remove_cvref_t<T>>) {}

    template <class T>
        requires(!detail::kIsDynHandle<std::remove_cvref_t<T>>) && Impl<std::remove_cvref_t<T>, TraitT>
    Ref(const T &&) = delete;

private:
    friend struct detail::Access;

    constexpr Ref(const void *data, const typename TraitT::VTable *vtable) noexcept : data_(data), vtable_(vtable) {}

    const void *data_;
    const typename TraitT::VTable *vtable_;
};

// Non-owning, non-null mutable fat pointer (Rust `&mut dyn Trait`).
template <class TraitT>
class Mut : public detail::MixinChain<Mut<TraitT>, /*IsMut=*/true, /*AllowRValue=*/true, 0, typename TraitT::DynEntries> {
public:
    using TraitType = TraitT;

    Mut() = delete;
    constexpr Mut(const Mut &) noexcept = default;
    constexpr Mut &operator=(const Mut &) noexcept = default;
    constexpr Mut(Mut &&) noexcept = default;
    constexpr Mut &operator=(Mut &&) noexcept = default;
    ~Mut() = default;

    template <class T>
        requires(!std::is_const_v<T>) && (!detail::kIsDynHandle<std::remove_cvref_t<T>>) && Impl<T, TraitT>
    constexpr Mut(T &obj) noexcept : data_(std::addressof(obj)), vtable_(&detail::kVTable<TraitT, T>) {}

    template <class T>
        requires(!detail::kIsDynHandle<std::remove_cvref_t<T>>) && Impl<std::remove_cvref_t<T>, TraitT>
    Mut(const T &&) = delete;

    [[nodiscard]] constexpr Ref<TraitT> as_ref() const noexcept { return detail::Access::make_ref<TraitT>(data_, vtable_); }

    constexpr operator Ref<TraitT>() const noexcept { return as_ref(); }

private:
    friend struct detail::Access;

    constexpr Mut(void *data, const typename TraitT::VTable *vtable) noexcept : data_(data), vtable_(vtable) {}

    void *data_;
    const typename TraitT::VTable *vtable_;
};

// Sole-ownership heap trait object (Rust `Box<dyn Trait>`), nullable and move-only.
template <class TraitT>
class Box {
public:
    using TraitType = TraitT;

    constexpr Box() noexcept = default;

    constexpr Box(std::nullptr_t) noexcept {}

    Box(const Box &) = delete;
    Box &operator=(const Box &) = delete;

    Box(Box &&other) noexcept : data_(std::exchange(other.data_, nullptr)), vtable_(std::exchange(other.vtable_, nullptr)) {}

    Box &operator=(Box &&other) noexcept {
        if (this != &other) {
            // Extract other's state before destroying *this: other may be owned inside *this.
            auto *next_data = std::exchange(other.data_, nullptr);
            auto *next_vtable = std::exchange(other.vtable_, nullptr);
            auto *old_data = std::exchange(data_, next_data);
            auto *old_vtable = std::exchange(vtable_, next_vtable);
            if (old_data != nullptr) {
                old_vtable->destroy(old_data);
            }
        }
        return *this;
    }

    Box &operator=(std::nullptr_t) noexcept {
        reset();
        return *this;
    }

    ~Box() noexcept { reset(); }

    template <class T>
        requires(!std::is_const_v<T>) && (!std::is_array_v<T>) && Impl<T, TraitT>
    explicit Box(std::unique_ptr<T, std::default_delete<T>> ptr) noexcept
        : data_(ptr.release()), vtable_(data_ ? &detail::kBoxVTable<TraitT, T> : nullptr) {}

    template <class T, class... Args>
        requires(!std::is_const_v<T>) && (!std::is_array_v<T>) && Impl<T, TraitT> && std::constructible_from<T, Args...>
    explicit Box(std::in_place_type_t<T>, Args &&...args)
        : data_(new T(static_cast<Args &&>(args)...)), vtable_(&detail::kBoxVTable<TraitT, T>) {}

    template <class T, class... Args>
        requires(!std::is_const_v<T>) && (!std::is_array_v<T>) && Impl<T, TraitT> && std::constructible_from<T, Args...>
    [[nodiscard]] static Box make(Args &&...args) {
        return Box(std::in_place_type<T>, static_cast<Args &&>(args)...);
    }

    template <class U>
        requires(!detail::kIsDynHandle<std::remove_cvref_t<U>>) && Impl<std::decay_t<U>, TraitT> &&
                std::constructible_from<std::decay_t<U>, U>
    [[nodiscard]] static Box from(U &&value) {
        return make<std::decay_t<U>>(static_cast<U &&>(value));
    }

    void reset() noexcept {
        if (data_ != nullptr) {
            auto *vtable = std::exchange(vtable_, nullptr);
            auto *data = std::exchange(data_, nullptr);
            vtable->destroy(data);
        }
    }

    void swap(Box &other) noexcept {
        std::swap(data_, other.data_);
        std::swap(vtable_, other.vtable_);
    }

    friend void swap(Box &a, Box &b) noexcept { a.swap(b); }

    [[nodiscard]] constexpr bool has_value() const noexcept { return data_ != nullptr; }

    [[nodiscard]] constexpr explicit operator bool() const noexcept { return data_ != nullptr; }

    [[nodiscard]] friend constexpr bool operator==(const Box &b, std::nullptr_t) noexcept { return b.data_ == nullptr; }

    [[nodiscard]] Ref<TraitT> as_ref() const & noexcept {
        assert(has_value());
        return detail::Access::make_ref<TraitT>(data_, &vtable_->methods);
    }

    Ref<TraitT> as_ref() const && = delete;

    [[nodiscard]] Mut<TraitT> as_mut() & noexcept {
        assert(has_value());
        return detail::Access::make_mut<TraitT>(data_, &vtable_->methods);
    }

    Mut<TraitT> as_mut() && = delete;

    [[nodiscard]] detail::ArrowProxy<Ref<TraitT>> operator->() const noexcept {
        assert(has_value());
        return {detail::Access::make_ref<TraitT>(data_, &vtable_->methods)};
    }

    [[nodiscard]] detail::ArrowProxy<Mut<TraitT>> operator->() noexcept {
        assert(has_value());
        return {detail::Access::make_mut<TraitT>(data_, &vtable_->methods)};
    }

    [[nodiscard]] detail::LValueBorrow<TraitT, false> operator*() const & noexcept {
        assert(has_value());
        return detail::LValueBorrow<TraitT, false>(data_, &vtable_->methods);
    }

    [[nodiscard]] detail::LValueBorrow<TraitT, true> operator*() & noexcept {
        assert(has_value());
        return detail::LValueBorrow<TraitT, true>(data_, &vtable_->methods);
    }

    [[nodiscard]] detail::RValueBorrow<TraitT, false> operator*() const && noexcept {
        assert(has_value());
        return detail::RValueBorrow<TraitT, false>(data_, &vtable_->methods);
    }

    [[nodiscard]] detail::RValueBorrow<TraitT, true> operator*() && noexcept {
        assert(has_value());
        return detail::RValueBorrow<TraitT, true>(data_, &vtable_->methods);
    }

private:
    void *data_ = nullptr;
    const detail::BoxVTable<TraitT> *vtable_ = nullptr;
};

template <class TraitT, class T, class... Args>
    requires(!std::is_const_v<T>) && (!std::is_array_v<T>) && Impl<T, TraitT> && std::constructible_from<T, Args...>
[[nodiscard]] Box<TraitT> make_box(Args &&...args) {
    return Box<TraitT>::template make<T>(static_cast<Args &&>(args)...);
}

template <class TraitT, class U>
    requires(!detail::kIsDynHandle<std::remove_cvref_t<U>>) && Impl<std::decay_t<U>, TraitT> && std::constructible_from<std::decay_t<U>, U>
[[nodiscard]] Box<TraitT> make_box(U &&value) {
    return Box<TraitT>::from(static_cast<U &&>(value));
}

// Small-buffer owning trait object with automatic heap fallback when T exceeds Capacity/Align
// or is not nothrow-move-constructible. Move operations are unconditionally noexcept.
template <class TraitT, std::size_t Capacity, std::size_t Align>
class SmallBox {
    static_assert(Capacity >= sizeof(void *), "SmallBox Capacity must fit at least one pointer");
    static_assert(Align >= alignof(void *) && (Align & (Align - 1)) == 0, "SmallBox Align must be a power of two >= alignof(void *)");

public:
    using TraitType = TraitT;
    static constexpr std::size_t kCapacity = Capacity;
    static constexpr std::size_t kAlign = Align;

    template <class T>
    static constexpr bool kFitsInline = (sizeof(T) <= Capacity) && (alignof(T) <= Align) && std::is_nothrow_move_constructible_v<T>;

    SmallBox() noexcept = default;

    SmallBox(std::nullptr_t) noexcept {}

    SmallBox(const SmallBox &) = delete;
    SmallBox &operator=(const SmallBox &) = delete;

    SmallBox(SmallBox &&other) noexcept {
        if (other.vtable_ != nullptr) {
            auto *vt = std::exchange(other.vtable_, nullptr);
            vt->relocate(storage_, other.storage_);
            vtable_ = vt;
        }
    }

    SmallBox &operator=(SmallBox &&other) noexcept {
        if (this != &other) {
            // Move other into a local temporary before destroying *this: other may live inside *this.
            SmallBox tmp(std::move(other));
            reset();
            if (tmp.vtable_ != nullptr) {
                auto *vt = std::exchange(tmp.vtable_, nullptr);
                vt->relocate(storage_, tmp.storage_);
                vtable_ = vt;
            }
        }
        return *this;
    }

    SmallBox &operator=(std::nullptr_t) noexcept {
        reset();
        return *this;
    }

    ~SmallBox() noexcept { reset(); }

    template <class T>
        requires(!std::is_const_v<T>) && (!std::is_array_v<T>) && Impl<T, TraitT>
    explicit SmallBox(std::unique_ptr<T, std::default_delete<T>> ptr) noexcept {
        if (T *raw = ptr.release()) {
            ::new (static_cast<void *>(storage_)) void *(static_cast<void *>(raw));
            vtable_ = &detail::kSmallBoxHeapVTable<TraitT, T>;
        }
    }

    template <class T, class... Args>
        requires(!std::is_const_v<T>) && (!std::is_array_v<T>) && Impl<T, TraitT> && std::constructible_from<T, Args...>
    explicit SmallBox(std::in_place_type_t<T>, Args &&...args) noexcept(kFitsInline<T> && std::is_nothrow_constructible_v<T, Args...>) {
        if constexpr (kFitsInline<T>) {
            ::new (static_cast<void *>(storage_)) T(static_cast<Args &&>(args)...);
            vtable_ = &detail::kSmallBoxInlineVTable<TraitT, T>;
        } else {
            T *raw = new T(static_cast<Args &&>(args)...);
            ::new (static_cast<void *>(storage_)) void *(static_cast<void *>(raw));
            vtable_ = &detail::kSmallBoxHeapVTable<TraitT, T>;
        }
    }

    template <class T, class... Args>
        requires(!std::is_const_v<T>) && (!std::is_array_v<T>) && Impl<T, TraitT> && std::constructible_from<T, Args...>
    [[nodiscard]] static SmallBox make(Args &&...args) noexcept(kFitsInline<T> && std::is_nothrow_constructible_v<T, Args...>) {
        return SmallBox(std::in_place_type<T>, static_cast<Args &&>(args)...);
    }

    template <class U>
        requires(!detail::kIsDynHandle<std::remove_cvref_t<U>>) && Impl<std::decay_t<U>, TraitT> &&
                std::constructible_from<std::decay_t<U>, U>
    [[nodiscard]] static SmallBox from(U &&value) noexcept(kFitsInline<std::decay_t<U>> &&
                                                           std::is_nothrow_constructible_v<std::decay_t<U>, U>) {
        return make<std::decay_t<U>>(static_cast<U &&>(value));
    }

    void reset() noexcept {
        if (vtable_ != nullptr) {
            auto *vt = std::exchange(vtable_, nullptr);
            vt->destroy(storage_);
        }
    }

    void swap(SmallBox &other) noexcept {
        if (this == &other) return;
        if (vtable_ == nullptr && other.vtable_ == nullptr) return;
        if (vtable_ == nullptr) {
            auto *vt = std::exchange(other.vtable_, nullptr);
            vt->relocate(storage_, other.storage_);
            vtable_ = vt;
        } else if (other.vtable_ == nullptr) {
            auto *vt = std::exchange(vtable_, nullptr);
            vt->relocate(other.storage_, storage_);
            other.vtable_ = vt;
        } else {
            alignas(Align) std::byte tmp[Capacity];
            vtable_->relocate(tmp, storage_);
            other.vtable_->relocate(storage_, other.storage_);
            vtable_->relocate(other.storage_, tmp);
            std::swap(vtable_, other.vtable_);
        }
    }

    friend void swap(SmallBox &a, SmallBox &b) noexcept { a.swap(b); }

    [[nodiscard]] constexpr bool has_value() const noexcept { return vtable_ != nullptr; }

    [[nodiscard]] constexpr explicit operator bool() const noexcept { return vtable_ != nullptr; }

    [[nodiscard]] friend constexpr bool operator==(const SmallBox &b, std::nullptr_t) noexcept { return b.vtable_ == nullptr; }

    [[nodiscard]] bool is_inline() const noexcept { return vtable_ != nullptr && vtable_->is_inline; }

    [[nodiscard]] Ref<TraitT> as_ref() const & noexcept {
        assert(has_value());
        return detail::Access::make_ref<TraitT>(data_ptr(), &vtable_->methods);
    }

    Ref<TraitT> as_ref() const && = delete;

    [[nodiscard]] Mut<TraitT> as_mut() & noexcept {
        assert(has_value());
        return detail::Access::make_mut<TraitT>(data_ptr(), &vtable_->methods);
    }

    Mut<TraitT> as_mut() && = delete;

    [[nodiscard]] detail::ArrowProxy<Ref<TraitT>> operator->() const noexcept {
        assert(has_value());
        return {detail::Access::make_ref<TraitT>(data_ptr(), &vtable_->methods)};
    }

    [[nodiscard]] detail::ArrowProxy<Mut<TraitT>> operator->() noexcept {
        assert(has_value());
        return {detail::Access::make_mut<TraitT>(data_ptr(), &vtable_->methods)};
    }

    [[nodiscard]] detail::LValueBorrow<TraitT, false> operator*() const & noexcept {
        assert(has_value());
        return detail::LValueBorrow<TraitT, false>(data_ptr(), &vtable_->methods);
    }

    [[nodiscard]] detail::LValueBorrow<TraitT, true> operator*() & noexcept {
        assert(has_value());
        return detail::LValueBorrow<TraitT, true>(data_ptr(), &vtable_->methods);
    }

    [[nodiscard]] detail::RValueBorrow<TraitT, false> operator*() const && noexcept {
        assert(has_value());
        return detail::RValueBorrow<TraitT, false>(data_ptr(), &vtable_->methods);
    }

    [[nodiscard]] detail::RValueBorrow<TraitT, true> operator*() && noexcept {
        assert(has_value());
        return detail::RValueBorrow<TraitT, true>(data_ptr(), &vtable_->methods);
    }

private:
    [[nodiscard]] const void *data_ptr() const noexcept {
        return vtable_->is_inline ? static_cast<const void *>(storage_) : *std::launder(reinterpret_cast<void *const *>(storage_));
    }

    [[nodiscard]] void *data_ptr() noexcept {
        return vtable_->is_inline ? static_cast<void *>(storage_) : *std::launder(reinterpret_cast<void *const *>(storage_));
    }

    alignas(Align) std::byte storage_[Capacity];
    const detail::SmallBoxVTable<TraitT> *vtable_ = nullptr;
};

template <class TraitT, class T, std::size_t Capacity = 2 * sizeof(void *), std::size_t Align = alignof(void *), class... Args>
    requires(!std::is_const_v<T>) && (!std::is_array_v<T>) && Impl<T, TraitT> && std::constructible_from<T, Args...>
[[nodiscard]] SmallBox<TraitT, Capacity, Align>
make_small_box(Args &&...args) noexcept(SmallBox<TraitT, Capacity, Align>::template kFitsInline<T> &&
                                        std::is_nothrow_constructible_v<T, Args...>) {
    return SmallBox<TraitT, Capacity, Align>::template make<T>(static_cast<Args &&>(args)...);
}

template <class TraitT, std::size_t Capacity = 2 * sizeof(void *), std::size_t Align = alignof(void *), class U>
    requires(!detail::kIsDynHandle<std::remove_cvref_t<U>>) && Impl<std::decay_t<U>, TraitT> && std::constructible_from<std::decay_t<U>, U>
[[nodiscard]] SmallBox<TraitT, Capacity, Align>
make_small_box(U &&value) noexcept(SmallBox<TraitT, Capacity, Align>::template kFitsInline<std::decay_t<U>> &&
                                   std::is_nothrow_constructible_v<std::decay_t<U>, U>) {
    return SmallBox<TraitT, Capacity, Align>::from(static_cast<U &&>(value));
}

} // namespace dyn
