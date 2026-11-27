#include "dyn/dyn.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <memory>
#include <new>
#include <string>
#include <type_traits>
#include <utility>

#if defined(__cpp_exceptions)
#include <stdexcept>
#endif

#include "test_runner.h"

namespace {

// --- Trait Definitions (namespace scope & class scope) ---

DYN_METHOD(GetVal, get);
DYN_METHOD(SetVal, set);
DYN_METHOD(Touch, touch);
DYN_METHOD(Consume, consume);
DYN_METHOD(NoexCall, noex_call);
DYN_METHOD(ThrowCall, throw_call);
DYN_METHOD(SelfAddr, self_addr);
DYN_METHOD(PassStr, pass_str);
DYN_METHOD(PassUnique, pass_unique);
DYN_METHOD(PassTrivial, pass_trivial);
DYN_METHOD(RetRef, ret_ref);

DYN_METHOD(M1, m1);
DYN_METHOD(M2, m2);
DYN_METHOD(M3, m3);
DYN_METHOD(M4, m4);
DYN_METHOD(M5, m5);
DYN_METHOD(M6, m6);
DYN_METHOD(M7, m7);
DYN_METHOD(M8, m8);

using ReadOnlyTrait = dyn::Trait<GetVal<int() const>>;
using ReadWriteTrait = dyn::Trait<GetVal<int() const>, SetVal<void(int)>>;
using OverloadedTouch = dyn::Trait<Touch<int() const, void(int)>>;
using RefQualTrait = dyn::Trait<GetVal<int() const &>, SetVal<void(int) &>, Consume<int() && noexcept>>;
using NestedTrait = dyn::Trait<dyn::Trait<M1<int() const>>, M2<int()>>;
using EightMethodTrait =
    dyn::Trait<M1<int() const>, M2<int() const>, M3<int() const>, M4<int() const>, M5<int()>, M6<int()>, M7<int()>, M8<int()>>;

struct ClassScopedTraitOwner {
    DYN_METHOD(Ping, ping);
    using Trait = dyn::Trait<Ping<int(int) const noexcept>>;
};

// --- Static Layout & ABI Guarantees ---

static_assert(sizeof(dyn::Ref<ReadOnlyTrait>) == 2 * sizeof(void *));
static_assert(sizeof(dyn::Mut<ReadOnlyTrait>) == 2 * sizeof(void *));
static_assert(sizeof(dyn::Box<ReadOnlyTrait>) == 2 * sizeof(void *));

static_assert(sizeof(dyn::Ref<ReadWriteTrait>) == 2 * sizeof(void *));
static_assert(sizeof(dyn::Mut<ReadWriteTrait>) == 2 * sizeof(void *));
static_assert(sizeof(dyn::Box<ReadWriteTrait>) == 2 * sizeof(void *));

static_assert(sizeof(dyn::Ref<EightMethodTrait>) == 2 * sizeof(void *));
static_assert(sizeof(dyn::Mut<EightMethodTrait>) == 2 * sizeof(void *));
static_assert(sizeof(dyn::Box<EightMethodTrait>) == 2 * sizeof(void *));

static_assert(sizeof(dyn::SmallBox<dyn::FnOnce<void() noexcept>, 32>) == 32 + sizeof(void *));

static_assert(std::is_trivially_copyable_v<dyn::Ref<ReadOnlyTrait>>);
static_assert(std::is_trivially_copyable_v<dyn::Mut<ReadOnlyTrait>>);
static_assert(std::is_trivially_copyable_v<dyn::Ref<EightMethodTrait>>);
static_assert(std::is_trivially_copyable_v<dyn::Mut<EightMethodTrait>>);

static_assert(std::is_standard_layout_v<dyn::Ref<ReadOnlyTrait>>);
static_assert(std::is_standard_layout_v<dyn::Mut<ReadOnlyTrait>>);
static_assert(std::is_standard_layout_v<dyn::Ref<EightMethodTrait>>);
static_assert(std::is_standard_layout_v<dyn::Mut<EightMethodTrait>>);

// Ownership / move-only / borrow direction guarantees
static_assert(!std::is_default_constructible_v<dyn::Ref<ReadOnlyTrait>>);
static_assert(!std::is_default_constructible_v<dyn::Mut<ReadOnlyTrait>>);

static_assert(std::is_convertible_v<dyn::Mut<ReadWriteTrait>, dyn::Ref<ReadWriteTrait>>);
static_assert(!std::is_convertible_v<dyn::Ref<ReadWriteTrait>, dyn::Mut<ReadWriteTrait>>);

static_assert(!std::is_copy_constructible_v<dyn::Box<ReadWriteTrait>>);
static_assert(!std::is_copy_assignable_v<dyn::Box<ReadWriteTrait>>);
static_assert(std::is_nothrow_move_constructible_v<dyn::Box<ReadWriteTrait>>);
static_assert(std::is_nothrow_move_assignable_v<dyn::Box<ReadWriteTrait>>);

static_assert(!std::is_copy_constructible_v<dyn::SmallBox<ReadWriteTrait>>);
static_assert(!std::is_copy_assignable_v<dyn::SmallBox<ReadWriteTrait>>);
static_assert(std::is_nothrow_move_constructible_v<dyn::SmallBox<ReadWriteTrait>>);
static_assert(std::is_nothrow_move_assignable_v<dyn::SmallBox<ReadWriteTrait>>);

// --- Concept & noexcept Propagation Checks ---

struct GoodCounter {
    int value = 0;

    int get() const noexcept { return value; }

    void set(int v) noexcept { value = v; }

    int consume() && noexcept { return std::exchange(value, -1); }

    void noex_call() const noexcept {}

    void throw_call() const {}

    const void *self_addr() const noexcept { return this; }
};

struct ThrowingNoex {
    void noex_call() const {} // not noexcept

    void throw_call() const {}
};

struct OnlyConst {
    int get() const { return 7; }
};

struct ReturnsTempRef {
    int ret_ref() const { return 1; }
};

struct ReturnsConvertedRef {
    int val = 1;

    const int &ret_ref() const { return val; }
};

struct ReturnsExactRef {
    double val = 1.0;

    const double &ret_ref() const { return val; }
};

using NoexTrait = dyn::Trait<NoexCall<void() const noexcept>>;
using ThrowTrait = dyn::Trait<ThrowCall<void() const>>;
using RefReturnTrait = dyn::Trait<RetRef<const int &() const>>;
using DoubleRefReturnTrait = dyn::Trait<RetRef<const double &() const>>;

static_assert(dyn::Impl<GoodCounter, ReadOnlyTrait>);
static_assert(dyn::Impl<GoodCounter, ReadWriteTrait>);
static_assert(dyn::Impl<GoodCounter, RefQualTrait>);
static_assert(dyn::Impl<GoodCounter, NoexTrait>);
static_assert(dyn::Impl<GoodCounter, ThrowTrait>);

static_assert(!dyn::Impl<ThrowingNoex, NoexTrait>);
static_assert(dyn::Impl<ThrowingNoex, ThrowTrait>);
static_assert(!dyn::Impl<OnlyConst, ReadWriteTrait>);
static_assert(!dyn::Impl<ReturnsTempRef, RefReturnTrait>);
static_assert(!dyn::Impl<ReturnsConvertedRef, DoubleRefReturnTrait>);
static_assert(dyn::Impl<ReturnsExactRef, DoubleRefReturnTrait>);

// Dangling temporary guard on Ref & Mut
static_assert(!std::is_constructible_v<dyn::Ref<ReadOnlyTrait>, GoodCounter &&>);
static_assert(!std::is_constructible_v<dyn::Mut<ReadOnlyTrait>, GoodCounter &&>);
static_assert(!std::is_constructible_v<dyn::Mut<ReadOnlyTrait>, const GoodCounter &>);

// noexcept propagation through Ref / Mut
static_assert(noexcept(std::declval<dyn::Ref<NoexTrait>>().noex_call()));
static_assert(noexcept(std::declval<dyn::Mut<NoexTrait>>().noex_call()));
static_assert(!noexcept(std::declval<dyn::Ref<ThrowTrait>>().throw_call()));
static_assert(!noexcept(std::declval<dyn::Mut<ThrowTrait>>().throw_call()));

// Const vs mut method visibility on Ref, const Box&, and lvalue deref vs rvalue deref
template <class T>
concept CanCallGet = requires(T t) { t.get(); };
template <class T>
concept CanCallSet = requires(T t) { t.set(1); };
template <class T>
concept CanArrowGet = requires(T t) { t->get(); };
template <class T>
concept CanArrowSet = requires(T t) { t->set(1); };
template <class T>
concept CanDerefSet = requires(T t) { (*t).set(1); };
template <class T>
concept CanDerefGet = requires(T t) { (*t).get(); };
template <class T>
concept CanDerefConsume = requires(T t) { (*static_cast<T>(t)).consume(); };
template <class T>
concept CanCallConsume = requires(T t) { static_cast<T>(t).consume(); };

static_assert(CanCallGet<dyn::Ref<ReadWriteTrait>>);
static_assert(!CanCallSet<dyn::Ref<ReadWriteTrait>>);
static_assert(CanCallGet<dyn::Mut<ReadWriteTrait>>);
static_assert(CanCallSet<dyn::Mut<ReadWriteTrait>>);

static_assert(CanArrowGet<const dyn::Box<ReadWriteTrait> &>);
static_assert(!CanArrowSet<const dyn::Box<ReadWriteTrait> &>);
static_assert(!CanDerefSet<const dyn::Box<RefQualTrait> &>);
static_assert(!CanDerefConsume<dyn::Box<RefQualTrait> &>);
static_assert(CanDerefGet<dyn::Box<RefQualTrait> &>);
static_assert(CanDerefSet<dyn::Box<RefQualTrait> &>);
static_assert(CanDerefConsume<dyn::Box<RefQualTrait> &&>);

static_assert(!CanCallConsume<dyn::Mut<RefQualTrait> &>);
static_assert(CanCallConsume<dyn::Mut<RefQualTrait>>);

// Unique pointer only on Box (raw pointers, shared_ptr, custom deleter rejected)
static_assert(std::is_constructible_v<dyn::Box<ReadOnlyTrait>, std::unique_ptr<GoodCounter>>);
static_assert(!std::is_convertible_v<std::unique_ptr<GoodCounter>, dyn::Box<ReadOnlyTrait>>);
static_assert(!std::is_constructible_v<dyn::Box<ReadOnlyTrait>, GoodCounter *>);
static_assert(!std::is_constructible_v<dyn::Box<ReadOnlyTrait>, std::shared_ptr<GoodCounter>>);

struct CustomDeleter {
    void operator()(GoodCounter *p) const noexcept { delete p; }
};

static_assert(!std::is_constructible_v<dyn::Box<ReadOnlyTrait>, std::unique_ptr<GoodCounter, CustomDeleter>>);

// Cross-trait handle binding must be rejected across all handles and factories
static_assert(!dyn::Impl<dyn::Ref<ReadWriteTrait>, ReadOnlyTrait>);
static_assert(!dyn::Impl<dyn::Mut<ReadWriteTrait>, ReadOnlyTrait>);
static_assert(!dyn::Impl<dyn::Box<ReadWriteTrait>, ReadOnlyTrait>);
static_assert(!dyn::Impl<dyn::SmallBox<ReadWriteTrait>, ReadOnlyTrait>);

static_assert(!std::is_constructible_v<dyn::Ref<ReadOnlyTrait>, dyn::Mut<ReadWriteTrait> &>);
static_assert(!std::is_constructible_v<dyn::Mut<ReadOnlyTrait>, dyn::Mut<ReadWriteTrait> &>);
static_assert(!std::is_constructible_v<dyn::Ref<ReadOnlyTrait>, dyn::Box<ReadWriteTrait> &>);
static_assert(!std::is_constructible_v<dyn::Mut<ReadOnlyTrait>, dyn::Box<ReadWriteTrait> &>);
static_assert(!std::is_constructible_v<dyn::Ref<ReadOnlyTrait>, dyn::SmallBox<ReadWriteTrait> &>);
static_assert(!std::is_constructible_v<dyn::Mut<ReadOnlyTrait>, dyn::SmallBox<ReadWriteTrait> &>);

template <class TargetTrait, class Arg>
concept CanBoxFrom = requires(Arg &&a) { dyn::Box<TargetTrait>::from(std::forward<Arg>(a)); };
template <class TargetTrait, class Arg>
concept CanSmallBoxFrom = requires(Arg &&a) { dyn::SmallBox<TargetTrait>::from(std::forward<Arg>(a)); };
template <class TargetTrait, class BoxT>
concept CanRefFromDeref = requires(BoxT &&b) { dyn::Ref<TargetTrait>(*std::forward<BoxT>(b)); };

static_assert(!CanBoxFrom<ReadOnlyTrait, dyn::Mut<ReadWriteTrait> &>);
static_assert(!CanBoxFrom<ReadOnlyTrait, dyn::Ref<ReadWriteTrait> &>);
static_assert(!CanSmallBoxFrom<ReadOnlyTrait, dyn::Mut<ReadWriteTrait> &>);
static_assert(!CanSmallBoxFrom<ReadOnlyTrait, dyn::Ref<ReadWriteTrait> &>);
static_assert(!CanRefFromDeref<ReadOnlyTrait, dyn::Box<ReadWriteTrait> &>);
static_assert(!CanRefFromDeref<ReadOnlyTrait, dyn::Box<ReadWriteTrait> &&>);

// Temporary-owner borrow guards (rvalue as_ref/as_mut deleted; operator*() && returns non-movable RValueBorrow)
template <class T>
concept CanAsRef = requires(T &&t) { std::forward<T>(t).as_ref(); };
template <class T>
concept CanAsMut = requires(T &&t) { std::forward<T>(t).as_mut(); };

static_assert(CanAsRef<const dyn::Box<ReadOnlyTrait> &>);
static_assert(!CanAsRef<dyn::Box<ReadOnlyTrait> &&>);
static_assert(!CanAsRef<const dyn::Box<ReadOnlyTrait> &&>);
static_assert(CanAsMut<dyn::Box<ReadWriteTrait> &>);
static_assert(!CanAsMut<dyn::Box<ReadWriteTrait> &&>);

static_assert(CanAsRef<const dyn::SmallBox<ReadOnlyTrait> &>);
static_assert(!CanAsRef<dyn::SmallBox<ReadOnlyTrait> &&>);
static_assert(!CanAsRef<const dyn::SmallBox<ReadOnlyTrait> &&>);
static_assert(CanAsMut<dyn::SmallBox<ReadWriteTrait> &>);
static_assert(!CanAsMut<dyn::SmallBox<ReadWriteTrait> &&>);

using BoxRValDeref = decltype(*std::declval<dyn::Box<ReadWriteTrait> &&>());
using SmallBoxRValDeref = decltype(*std::declval<dyn::SmallBox<ReadWriteTrait> &&>());
static_assert(!std::is_copy_constructible_v<BoxRValDeref>);
static_assert(!std::is_move_constructible_v<BoxRValDeref>);
static_assert(!std::is_convertible_v<BoxRValDeref, dyn::Ref<ReadWriteTrait>>);
static_assert(!std::is_convertible_v<BoxRValDeref, dyn::Mut<ReadWriteTrait>>);
static_assert(!std::is_copy_constructible_v<SmallBoxRValDeref>);
static_assert(!std::is_move_constructible_v<SmallBoxRValDeref>);
static_assert(!std::is_convertible_v<SmallBoxRValDeref, dyn::Ref<ReadWriteTrait>>);
static_assert(!std::is_convertible_v<SmallBoxRValDeref, dyn::Mut<ReadWriteTrait>>);

// Forward-declared incomplete reference parameters must not evaluate sizeof(T)
struct IncompleteOpaque;
DYN_METHOD(AcceptOpaque, accept_opaque);
using OpaqueRefTrait = dyn::Trait<AcceptOpaque<int(IncompleteOpaque &) const>, dyn::Call<void(IncompleteOpaque &&) const>>;
using OpaqueFn = dyn::Fn<void(IncompleteOpaque &)>;
static_assert(sizeof(dyn::Ref<OpaqueRefTrait>) == 2 * sizeof(void *));
static_assert(sizeof(dyn::Ref<OpaqueFn>) == 2 * sizeof(void *));

struct DefinedLater;
using LaterFn = dyn::Fn<int(DefinedLater &)>;
static_assert(sizeof(dyn::Ref<LaterFn>) == 2 * sizeof(void *));

// --- Helper Types for Runtime Tests ---

struct LifecycleStats {
    int constructed = 0;
    int moved = 0;
    int copied = 0;
    int destroyed = 0;
    int allocs = 0;
    int frees = 0;

    void reset() noexcept { *this = LifecycleStats{}; }

    int live() const noexcept { return constructed - destroyed; }
};

struct TrackedObject {
    LifecycleStats *stats = nullptr;
    int id = 0;
    const TrackedObject *self = this;
    bool moved_from = false;

    explicit TrackedObject(LifecycleStats *s, int v) noexcept : stats(s), id(v) { ++stats->constructed; }

    TrackedObject(const TrackedObject &other) noexcept : stats(other.stats), id(other.id) {
        ++stats->constructed;
        ++stats->copied;
    }

    TrackedObject(TrackedObject &&other) noexcept : stats(other.stats), id(other.id) {
        ++stats->constructed;
        ++stats->moved;
        other.moved_from = true;
    }

    TrackedObject &operator=(const TrackedObject &) = delete;
    TrackedObject &operator=(TrackedObject &&) = delete;

    ~TrackedObject() {
        if (self != this) {
            std::abort();
        }
        ++stats->destroyed;
    }

    static void *operator new(std::size_t sz) { return ::operator new(sz); }

    static void operator delete(void *p) noexcept { ::operator delete(p); }

    int get() const noexcept { return id; }

    void set(int v) noexcept { id = v; }

    int consume() && noexcept {
        moved_from = true;
        return std::exchange(id, -1);
    }

    const void *self_addr() const noexcept { return this; }
};

struct AllocCountedObject {
    LifecycleStats *stats = nullptr;
    int value = 0;

    AllocCountedObject(LifecycleStats *s, int v) noexcept : stats(s), value(v) { ++stats->constructed; }

    AllocCountedObject(AllocCountedObject &&other) noexcept : stats(other.stats), value(other.value) {
        ++stats->constructed;
        ++stats->moved;
    }

    ~AllocCountedObject() { ++stats->destroyed; }

    static void *operator new(std::size_t sz) { return ::operator new(sz); }

    static void operator delete(void *p) noexcept { ::operator delete(p); }

    int get() const noexcept { return value; }

    void set(int v) noexcept { value = v; }
};

struct alignas(64) OverAlignedObject {
    LifecycleStats *stats;
    int value;
    std::byte pad[64 - sizeof(LifecycleStats *) - sizeof(int)]{};

    OverAlignedObject(LifecycleStats *s, int v) noexcept : stats(s), value(v) { ++stats->constructed; }

    OverAlignedObject(OverAlignedObject &&other) noexcept : stats(other.stats), value(other.value) {
        ++stats->constructed;
        ++stats->moved;
    }

    ~OverAlignedObject() { ++stats->destroyed; }

    int get() const noexcept { return value; }

    void set(int v) noexcept { value = v; }

    const void *self_addr() const noexcept { return this; }
};

struct ThrowingMoveObject {
    LifecycleStats *stats;
    int value;

    ThrowingMoveObject(LifecycleStats *s, int v) noexcept : stats(s), value(v) { ++stats->constructed; }

    ThrowingMoveObject(ThrowingMoveObject &&other) noexcept(false) : stats(other.stats), value(other.value) {
        ++stats->constructed;
        ++stats->moved;
    }

    ~ThrowingMoveObject() { ++stats->destroyed; }

    int get() const noexcept { return value; }

    void set(int v) noexcept { value = v; }

    const void *self_addr() const noexcept { return this; }
};

struct OversizedObject {
    LifecycleStats *stats;
    std::uint64_t words[8]{};

    OversizedObject(LifecycleStats *s, int v) noexcept : stats(s) {
        words[0] = static_cast<std::uint64_t>(v);
        ++stats->constructed;
    }

    OversizedObject(OversizedObject &&other) noexcept : stats(other.stats) {
        words[0] = other.words[0];
        ++stats->constructed;
        ++stats->moved;
    }

    ~OversizedObject() { ++stats->destroyed; }

    int get() const noexcept { return static_cast<int>(words[0]); }

    void set(int v) noexcept { words[0] = static_cast<std::uint64_t>(v); }

    const void *self_addr() const noexcept { return this; }
};

struct EightMethodImpl {
    int base = 10;

    int m1() const { return base + 1; }

    int m2() const { return base + 2; }

    int m3() const { return base + 3; }

    int m4() const { return base + 4; }

    int m5() { return base += 5; }

    int m6() { return base += 6; }

    int m7() { return base += 7; }

    int m8() { return base += 8; }
};

struct SmallTrivial {
    int a;
    int b;
};

static_assert(std::is_trivially_copyable_v<SmallTrivial> && sizeof(SmallTrivial) <= 2 * sizeof(void *));

struct ParamTarget {
    std::string last;
    int total = 0;

    std::size_t pass_str(std::string s) {
        last = std::move(s);
        return last.size();
    }

    int pass_unique(std::unique_ptr<int> p) {
        total += p ? *p : 0;
        return total;
    }

    int pass_trivial(SmallTrivial t) const noexcept { return t.a + t.b; }
};

using ParamTrait =
    dyn::Trait<PassStr<std::size_t(std::string)>, PassUnique<int(std::unique_ptr<int>)>, PassTrivial<int(SmallTrivial) const noexcept>>;

struct SelfAddrTraitOwner {
    using Trait = dyn::Trait<GetVal<int() const>, SetVal<void(int)>, SelfAddr<const void *() const noexcept>>;
};

// --- Unit Tests ---

DYN_TEST(Borrow, RefAndMutZeroAllocAndCoercion) {
    GoodCounter counter{41};
    dyn::Mut<SelfAddrTraitOwner::Trait> mut(counter);
    DYN_CHECK_EQ(mut.self_addr(), static_cast<const void *>(&counter));
    DYN_CHECK_EQ(mut.get(), 41);
    mut.set(99);
    DYN_CHECK_EQ(counter.value, 99);

    dyn::Ref<SelfAddrTraitOwner::Trait> ref = mut;
    DYN_CHECK_EQ(ref.self_addr(), static_cast<const void *>(&counter));
    DYN_CHECK_EQ(ref.get(), 99);

    dyn::Ref<SelfAddrTraitOwner::Trait> direct_ref(counter);
    DYN_CHECK_EQ(direct_ref.get(), 99);
}

DYN_TEST(Traits, OverloadsNestedAndClassScope) {
    struct Impl {
        int v = 5;

        int touch() const { return v; }

        void touch(int x) { v += x; }
    };

    Impl obj;
    dyn::Mut<OverloadedTouch> mut(obj);
    DYN_CHECK_EQ(mut.touch(), 5);
    mut.touch(7);
    dyn::Ref<OverloadedTouch> ref = mut;
    DYN_CHECK_EQ(ref.touch(), 12);

    EightMethodImpl eight;
    dyn::Mut<EightMethodTrait> em(eight);
    dyn::Ref<EightMethodTrait> er = em;
    DYN_CHECK_EQ(er.m1(), 11);
    DYN_CHECK_EQ(er.m4(), 14);
    DYN_CHECK_EQ(em.m5(), 15);
    DYN_CHECK_EQ(em.m8(), 23);

    dyn::Mut<NestedTrait> nm(eight);
    DYN_CHECK_EQ(nm.m2(), 25);

    struct Pinger {
        int bias = 100;

        int ping(int x) const noexcept { return bias + x; }
    };

    Pinger p;
    dyn::Ref<ClassScopedTraitOwner::Trait> pr(p);
    DYN_CHECK_EQ(pr.ping(23), 123);
    static_assert(noexcept(pr.ping(23)));
}

DYN_TEST(Dispatch, ValueMoveOnlyAndTrivialParams) {
    ParamTarget target;
    dyn::Mut<ParamTrait> mut(target);

    std::string hello = "hello dyn";
    DYN_CHECK_EQ(mut.pass_str(hello), 9u);
    DYN_CHECK_EQ(target.last, "hello dyn");

    DYN_CHECK_EQ(mut.pass_unique(std::make_unique<int>(17)), 17);
    DYN_CHECK_EQ(mut.pass_unique(std::make_unique<int>(25)), 42);

    dyn::Ref<ParamTrait> ref = mut;
    DYN_CHECK_EQ(ref.pass_trivial(SmallTrivial{19, 23}), 42);
}

DYN_TEST(Callables, FnFnMutFnOnce) {
    int acc = 10;
    auto fn_const = [&acc](int x) noexcept { return acc + x; };
    dyn::Ref<dyn::Fn<int(int) noexcept>> f1(fn_const);
    DYN_CHECK_EQ(f1(5), 15);
    static_assert(noexcept(f1(5)));

    auto fn_mut = [count = 0](int x) mutable {
        count += x;
        return count;
    };
    dyn::Mut<dyn::FnMut<int(int)>> f2(fn_mut);
    DYN_CHECK_EQ(f2(3), 3);
    DYN_CHECK_EQ(f2(4), 7);

    auto move_only = [p = std::make_unique<int>(33)](int x) mutable noexcept {
        auto owned = std::move(p);
        return (owned ? *owned : 0) + x;
    };
    auto f3 = dyn::SmallBox<dyn::FnOnce<int(int) noexcept>, 32>::from(std::move(move_only));
    DYN_CHECK_TRUE(f3.is_inline());
    DYN_CHECK_EQ((*std::move(f3))(9), 42);
}

DYN_TEST(Box, LifecycleMoveNullAndReset) {
    LifecycleStats stats;
    {
        dyn::Box<RefQualTrait> empty;
        DYN_CHECK_FALSE(empty);
        DYN_CHECK_FALSE(empty.has_value());
        DYN_CHECK_TRUE(empty == nullptr);

        dyn::Box<RefQualTrait> null_box(nullptr);
        DYN_CHECK_TRUE(null_box == nullptr);

        dyn::Box<RefQualTrait> from_null_uptr(std::unique_ptr<TrackedObject>{});
        DYN_CHECK_FALSE(from_null_uptr.has_value());

        auto b1 = dyn::make_box<RefQualTrait, TrackedObject>(&stats, 10);
        DYN_REQUIRE(b1.has_value());
        DYN_CHECK_EQ(stats.live(), 1);
        DYN_CHECK_EQ((*b1).get(), 10);
        (*b1).set(20);
        DYN_CHECK_EQ(std::as_const(b1)->get(), 20);

        // Move construct leaves source empty without moving concrete object
        const int moves_before = stats.moved;
        dyn::Box<RefQualTrait> b2(std::move(b1));
        DYN_CHECK_FALSE(b1.has_value());
        DYN_REQUIRE(b2.has_value());
        DYN_CHECK_EQ(stats.moved, moves_before);
        DYN_CHECK_EQ(b2->get(), 20);

        // Self-move assignment is a safe no-op
        auto *b2_ptr = &b2;
        b2 = std::move(*b2_ptr);
        DYN_REQUIRE(b2.has_value());
        DYN_CHECK_EQ(b2->get(), 20);

        // Overwrite move-assign destroys previous occupant
        auto b3 = dyn::make_box<RefQualTrait, TrackedObject>(&stats, 30);
        DYN_CHECK_EQ(stats.live(), 2);
        b3 = std::move(b2);
        DYN_CHECK_FALSE(b2.has_value());
        DYN_CHECK_EQ(stats.live(), 1);
        DYN_CHECK_EQ(b3->get(), 20);

        // Rvalue invocation leaves underlying TrackedObject valid for ~Box
        DYN_CHECK_EQ((*std::move(b3)).consume(), 20);
        DYN_CHECK_TRUE(b3.has_value());

        b3.reset();
        DYN_CHECK_FALSE(b3.has_value());
        DYN_CHECK_EQ(stats.live(), 0);

        // Unique ptr ownership transfer
        auto b4 = dyn::Box<RefQualTrait>(std::make_unique<TrackedObject>(&stats, 77));
        DYN_REQUIRE(b4.has_value());
        DYN_CHECK_EQ(b4->get(), 77);
        b4 = nullptr;
        DYN_CHECK_FALSE(b4.has_value());
    }
    DYN_CHECK_EQ(stats.constructed, stats.destroyed);
    DYN_CHECK_EQ(stats.live(), 0);
}

DYN_TEST(Box, OverAlignedHeapAllocation) {
    LifecycleStats stats;
    {
        auto b = dyn::make_box<SelfAddrTraitOwner::Trait, OverAlignedObject>(&stats, 55);
        DYN_REQUIRE(b.has_value());
        const auto addr = reinterpret_cast<std::uintptr_t>(b->self_addr());
        DYN_CHECK_EQ(addr % 64, 0u);
        DYN_CHECK_EQ(b->get(), 55);
        b->set(66);
        DYN_CHECK_EQ(b->get(), 66);
    }
    DYN_CHECK_EQ(stats.constructed, stats.destroyed);
    DYN_CHECK_EQ(stats.live(), 0);
}

DYN_TEST(SmallBox, InlineZeroAllocAndSelfAddressRelocation) {
    LifecycleStats stats;
    {
        auto sb = dyn::make_small_box<SelfAddrTraitOwner::Trait, TrackedObject, 64, alignof(TrackedObject)>(&stats, 11);
        DYN_REQUIRE(sb.has_value());
        DYN_CHECK_TRUE(sb.is_inline());

        const auto addr = reinterpret_cast<std::uintptr_t>(sb->self_addr());
        const auto box_begin = reinterpret_cast<std::uintptr_t>(&sb);
        DYN_CHECK(addr >= box_begin && addr < box_begin + sizeof(sb));
        DYN_CHECK_EQ(sb->get(), 11);

        // Move construct relocates inline storage to destination address
        auto sb2(std::move(sb));
        DYN_CHECK_FALSE(sb.has_value());
        DYN_REQUIRE(sb2.has_value());
        DYN_CHECK_TRUE(sb2.is_inline());
        const auto addr2 = reinterpret_cast<std::uintptr_t>(sb2->self_addr());
        const auto box2_begin = reinterpret_cast<std::uintptr_t>(&sb2);
        DYN_CHECK(addr2 >= box2_begin && addr2 < box2_begin + sizeof(sb2));
        DYN_CHECK_EQ(sb2->get(), 11);

        // Self-move assignment
        auto *sb2_ptr = &sb2;
        sb2 = std::move(*sb2_ptr);
        DYN_REQUIRE(sb2.has_value());
        DYN_CHECK_EQ(sb2->get(), 11);
    }
    DYN_CHECK_EQ(stats.constructed, stats.destroyed);
    DYN_CHECK_EQ(stats.live(), 0);
}

DYN_TEST(SmallBox, HeapFallbackCasesAndSwap) {
    LifecycleStats stats;
    {
        // 1. Oversized type falls back to heap
        auto big = dyn::make_small_box<SelfAddrTraitOwner::Trait, OversizedObject, 16>(&stats, 101);
        DYN_REQUIRE(big.has_value());
        DYN_CHECK_FALSE(big.is_inline());
        DYN_CHECK_EQ(big->get(), 101);

        // 2. Over-aligned type falls back to aligned heap when SmallBox Align < alignof(T)
        auto aligned_heap = dyn::make_small_box<SelfAddrTraitOwner::Trait, OverAlignedObject, 128, alignof(void *)>(&stats, 202);
        DYN_REQUIRE(aligned_heap.has_value());
        DYN_CHECK_FALSE(aligned_heap.is_inline());
        DYN_CHECK_EQ(reinterpret_cast<std::uintptr_t>(aligned_heap->self_addr()) % 64, 0u);

        // 3. Over-aligned type fits inline when SmallBox Align >= alignof(T)
        auto aligned_inline = dyn::make_small_box<SelfAddrTraitOwner::Trait, OverAlignedObject, 64, 64>(&stats, 303);
        DYN_REQUIRE(aligned_inline.has_value());
        DYN_CHECK_TRUE(aligned_inline.is_inline());
        DYN_CHECK_EQ(reinterpret_cast<std::uintptr_t>(aligned_inline->self_addr()) % 64, 0u);

        // 4. Throwing move constructor falls back to heap (keeps SmallBox move noexcept)
        auto throwing = dyn::make_small_box<SelfAddrTraitOwner::Trait, ThrowingMoveObject, 64>(&stats, 404);
        DYN_REQUIRE(throwing.has_value());
        DYN_CHECK_FALSE(throwing.is_inline());

        // 5. Swap between inline and heap at same SmallBox specialization
        auto small_inline = dyn::make_small_box<SelfAddrTraitOwner::Trait, TrackedObject, 32>(&stats, 1);
        auto small_heap = dyn::make_small_box<SelfAddrTraitOwner::Trait, OversizedObject, 32>(&stats, 2);
        DYN_CHECK_TRUE(small_inline.is_inline());
        DYN_CHECK_FALSE(small_heap.is_inline());

        swap(small_inline, small_heap);
        DYN_CHECK_FALSE(small_inline.is_inline());
        DYN_CHECK_TRUE(small_heap.is_inline());
        DYN_CHECK_EQ(small_inline->get(), 2);
        DYN_CHECK_EQ(small_heap->get(), 1);

        // Swap with empty
        dyn::SmallBox<SelfAddrTraitOwner::Trait, 32> empty;
        swap(empty, small_heap);
        DYN_CHECK_FALSE(small_heap.has_value());
        DYN_CHECK_TRUE(empty.has_value());
        DYN_CHECK_EQ(empty->get(), 1);
    }
    DYN_CHECK_EQ(stats.constructed, stats.destroyed);
    DYN_CHECK_EQ(stats.live(), 0);
}

#if defined(__cpp_exceptions)
DYN_TEST(Exceptions, ThrowingMethodPropagatesCleanly) {
    struct Bomb {
        void throw_call() const { throw std::runtime_error("boom"); }
    };

    auto b = dyn::make_box<ThrowTrait, Bomb>();
    bool caught = false;
    try {
        b->throw_call();
    } catch (const std::runtime_error &e) {
        caught = std::string(e.what()) == "boom";
    }
    DYN_CHECK_TRUE(caught);
}
#endif

// --- Consumer Mirror Smoke Tests ---

// 1. OutputWaiter mirror (engrave_mcp/mcp_transport.cpp:214)
using OutputWaiter = dyn::SmallBox<dyn::FnOnce<void() noexcept>, 32>;

struct ArmedWaiter {
    OutputWaiter waiter;
    bool invoked = false;

    explicit ArmedWaiter(OutputWaiter w) noexcept : waiter(std::move(w)) {}

    ArmedWaiter(ArmedWaiter &&other) noexcept : waiter(std::move(other.waiter)), invoked(std::exchange(other.invoked, true)) {}

    ArmedWaiter &operator=(ArmedWaiter &&) = delete;

    ~ArmedWaiter() {
        if (!invoked && waiter.has_value()) {
            (*std::move(waiter))();
        }
    }

    void operator()() noexcept {
        invoked = true;
        if (waiter.has_value()) {
            (*std::move(waiter))();
        }
    }
};

DYN_TEST(ConsumerSmoke, OutputWaiterMoveOnce) {
    int calls = 0;
    int destroyed = 0;

    struct Guard {
        int *destroyed_ptr;

        ~Guard() {
            if (destroyed_ptr) {
                ++(*destroyed_ptr);
            }
        }

        Guard(int *d) noexcept : destroyed_ptr(d) {}

        Guard(Guard &&o) noexcept : destroyed_ptr(std::exchange(o.destroyed_ptr, nullptr)) {}

        Guard &operator=(Guard &&) = delete;
    };

    std::deque<OutputWaiter> queue;
    queue.push_back(OutputWaiter::from([&calls, g = Guard(&destroyed)]() mutable noexcept {
        auto taken = std::move(g);
        (void) taken;
        ++calls;
    }));
    DYN_CHECK_TRUE(queue.front().is_inline());

    {
        ArmedWaiter armed(std::move(queue.front()));
        queue.pop_front();
        armed();
    }
    DYN_CHECK_EQ(calls, 1);
    DYN_CHECK_EQ(destroyed, 1);

    // Destructor fallback if operator() not called
    queue.push_back(OutputWaiter::from([&calls, g = Guard(&destroyed)]() mutable noexcept {
        auto taken = std::move(g);
        (void) taken;
        ++calls;
    }));
    {
        ArmedWaiter armed(std::move(queue.front()));
        queue.pop_front();
    }
    DYN_CHECK_EQ(calls, 2);
    DYN_CHECK_EQ(destroyed, 2);
}

// 2. AudioEncoder + UniqueEncoder mirror (audioencoder.h:39)
DYN_METHOD(EncoderBegin, begin);
DYN_METHOD(EncoderEncode, encode);
DYN_METHOD(EncoderEnd, end);

using SamplesT = std::uint64_t;

struct MockRet {
    bool ok = true;
};

using EncoderTrait = dyn::Trait<EncoderBegin<bool(SamplesT)>, EncoderEncode<std::size_t(SamplesT, const float *)>, EncoderEnd<MockRet()>>;
using AudioEncoder = dyn::Box<EncoderTrait>;

struct UniqueEncoder {
    UniqueEncoder() = default;

    template <class T>
        requires dyn::Impl<T, EncoderTrait>
    UniqueEncoder(std::unique_ptr<T> owner) noexcept : encoder_(std::move(owner)) {}

    AudioEncoder take() && noexcept { return std::move(encoder_); }

private:
    AudioEncoder encoder_;
};

struct StubEncoder {
    bool *ended = nullptr;
    SamplesT total = 0;

    bool begin(SamplesT s) {
        total = s;
        return true;
    }

    std::size_t encode(SamplesT n, const float *buf) {
        if (!buf) {
            return 0;
        }
        return static_cast<std::size_t>(n);
    }

    MockRet end() {
        if (ended) {
            *ended = true;
        }
        return MockRet{true};
    }
};

static_assert(std::is_convertible_v<std::unique_ptr<StubEncoder>, UniqueEncoder>);
static_assert(!std::is_convertible_v<StubEncoder *, UniqueEncoder>);
static_assert(!std::is_convertible_v<std::shared_ptr<StubEncoder>, UniqueEncoder>);

DYN_TEST(ConsumerSmoke, AudioEncoderAndUniqueEncoder) {
    bool ended = false;
    UniqueEncoder factory_ok = std::make_unique<StubEncoder>(&ended, 0);
    AudioEncoder enc = std::move(factory_ok).take();
    DYN_REQUIRE(static_cast<bool>(enc));

    DYN_CHECK_TRUE(enc->begin(1024));
    const float samples[4] = {0.1f, 0.2f, 0.3f, 0.4f};
    DYN_CHECK_EQ(enc->encode(4, samples), 4u);
    DYN_CHECK_TRUE(enc->end().ok);
    DYN_CHECK_TRUE(ended);

    enc.reset();
    DYN_CHECK_FALSE(static_cast<bool>(enc));

    // Null unique_ptr normalizes to empty encoder
    UniqueEncoder factory_null = std::unique_ptr<StubEncoder>{};
    AudioEncoder empty_enc = std::move(factory_null).take();
    DYN_CHECK_FALSE(static_cast<bool>(empty_enc));
}

struct DefinedLater {
    int value = 0;
};

DYN_TEST(Traits, IncompleteReferenceParameter) {
    auto fn = [](DefinedLater &d) { return d.value + 10; };
    dyn::Ref<LaterFn> ref(fn);
    DefinedLater item{32};
    DYN_CHECK_EQ(ref(item), 42);
}

DYN_METHOD(NestedPtr, nested_ptr);

DYN_TEST(Lifecycle, NestedMoveAssignNoUseAfterFree) {
    LifecycleStats stats;

    // 1. Box: head = std::move(child_owned_inside_head)
    {
        struct BoxNode {
            LifecycleStats *s;
            int id;
            dyn::Box<ReadWriteTrait> nested;

            BoxNode(LifecycleStats *st, int v, dyn::Box<ReadWriteTrait> n) noexcept : s(st), id(v), nested(std::move(n)) {
                ++s->constructed;
            }

            ~BoxNode() { ++s->destroyed; }

            int get() const noexcept { return id; }

            void set(int v) noexcept { id = v; }
        };

        auto *owner_raw = new BoxNode(&stats, 77, dyn::make_box<ReadWriteTrait, TrackedObject>(&stats, 88));
        dyn::Box<ReadWriteTrait> head{std::unique_ptr<BoxNode>(owner_raw)};
        DYN_CHECK_EQ(stats.live(), 2);
        head = std::move(owner_raw->nested);
        DYN_REQUIRE(head.has_value());
        DYN_CHECK_EQ(stats.live(), 1);
        DYN_CHECK_EQ(head->get(), 88);
    }

    // 2. SmallBox heap-fallback: sb_heap = std::move(nested_inside_sb_heap)
    {
        struct HeapSmallNode {
            LifecycleStats *s;
            int id;
            dyn::SmallBox<ReadWriteTrait, 64> nested;

            HeapSmallNode(LifecycleStats *st, int v, dyn::SmallBox<ReadWriteTrait, 64> n) noexcept : s(st), id(v), nested(std::move(n)) {
                ++s->constructed;
            }

            HeapSmallNode(HeapSmallNode &&other) noexcept : s(other.s), id(other.id), nested(std::move(other.nested)) {
                ++s->constructed;
                ++s->moved;
            }

            ~HeapSmallNode() { ++s->destroyed; }

            int get() const noexcept { return id; }

            void set(int v) noexcept { id = v; }
        };

        auto *heap_owner = new HeapSmallNode(&stats, 11, dyn::make_small_box<ReadWriteTrait, TrackedObject, 64>(&stats, 22));
        dyn::SmallBox<ReadWriteTrait, 64> sb_heap{std::unique_ptr<HeapSmallNode>(heap_owner)};
        DYN_CHECK_FALSE(sb_heap.is_inline());
        sb_heap = std::move(heap_owner->nested);
        DYN_REQUIRE(sb_heap.has_value());
        DYN_CHECK_TRUE(sb_heap.is_inline());
        DYN_CHECK_EQ(sb_heap->get(), 22);
    }

    // 3. SmallBox inline: sb_inline = std::move(*nested_owned_by_inline_node)
    {
        using SelfSmallTrait = dyn::Trait<GetVal<int() const>, SetVal<void(int)>, NestedPtr<void *()>>;

        struct InlineSmallNode {
            LifecycleStats *s;
            int id;
            std::unique_ptr<dyn::SmallBox<SelfSmallTrait, 64>> nested;

            InlineSmallNode(LifecycleStats *st, int v, std::unique_ptr<dyn::SmallBox<SelfSmallTrait, 64>> n) noexcept
                : s(st), id(v), nested(std::move(n)) {
                ++s->constructed;
            }

            InlineSmallNode(InlineSmallNode &&other) noexcept : s(other.s), id(other.id), nested(std::move(other.nested)) {
                ++s->constructed;
                ++s->moved;
            }

            ~InlineSmallNode() { ++s->destroyed; }

            int get() const noexcept { return id; }

            void set(int v) noexcept { id = v; }

            void *nested_ptr() noexcept { return nested.get(); }
        };

        static_assert(dyn::SmallBox<SelfSmallTrait, 64>::kFitsInline<InlineSmallNode>);

        auto inner = std::make_unique<dyn::SmallBox<SelfSmallTrait, 64>>(
            dyn::make_small_box<SelfSmallTrait, InlineSmallNode, 64>(&stats, 44, nullptr));
        auto sb_inline = dyn::make_small_box<SelfSmallTrait, InlineSmallNode, 64>(&stats, 33, std::move(inner));
        DYN_REQUIRE(sb_inline.is_inline());
        DYN_CHECK_EQ(stats.live(), 2);
        auto *nested_box = static_cast<dyn::SmallBox<SelfSmallTrait, 64> *>(sb_inline->nested_ptr());
        sb_inline = std::move(*nested_box);
        DYN_REQUIRE(sb_inline.has_value());
        DYN_CHECK_TRUE(sb_inline.is_inline());
        DYN_CHECK_EQ(stats.live(), 1);
        DYN_CHECK_EQ(sb_inline->get(), 44);
    }

    DYN_CHECK_EQ(stats.constructed, stats.destroyed);
    DYN_CHECK_EQ(stats.live(), 0);
}

} // namespace

DYN_TEST_MAIN()
