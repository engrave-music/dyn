# dyn

Lean, header-only C++23 fat-pointer trait objects inspired by Rust's `dyn Trait`.

## Highlights

- **Zero-overhead borrowed fat pointers**: `dyn::Ref<Trait>` and `dyn::Mut<Trait>` are trivially copyable, standard-layout `{ptr, vtable}` pairs (`2 * sizeof(void*)`). `dyn::Mut<Trait>` implicitly coerces to `dyn::Ref<Trait>` with zero pointer adjustment.
- **Sole-ownership handles**:
  - `dyn::Box<Trait>`: nullable, move-only heap handle (`2 * sizeof(void*)`), constructible from `std::unique_ptr<T>` (rejects raw and shared pointers at compile time), `Box::make<T>(...)`, `Box::from(value)`, or `dyn::make_box`.
  - `dyn::SmallBox<Trait, Capacity, Align>`: inline small-buffer owning handle with automatic heap fallback when `sizeof(T) > Capacity`, `alignof(T) > Align`, or `!std::is_nothrow_move_constructible_v<T>`. Move construction and move assignment are unconditionally `noexcept`.
- **Qualifier & `noexcept` fidelity**: Supports `const`, mutable `&`, unqualified, `&&`, `const &&`, and `noexcept` method signatures, overloaded methods per tag, and strict `dyn::Impl<T, Trait>` concept verification.
- **Portable ABI**: Linear single-inheritance mixin chains and static member function thunks (`&ThunkHolder::call`) with zero `[[no_unique_address]]` layout traps and zero lambdas in `constexpr` vtables.
- **Minimal dependencies & `-fno-exceptions`-safe**: Depends only on core standard headers (`<concepts>`, `<cstddef>`, `<memory>`, `<new>`, `<type_traits>`, `<utility>`). Throws no exceptions.

## Usage

```cpp
#include <dyn/dyn.h>

DYN_METHOD(Begin, begin);
DYN_METHOD(Encode, encode);
DYN_METHOD(End, end);

using EncoderTrait = dyn::Trait<
    Begin<bool(std::size_t)>,
    Encode<std::size_t(std::size_t, const float *)>,
    End<bool()>
>;

using AudioEncoder = dyn::Box<EncoderTrait>;
```

Single-shot move-only callables using built-in `dyn::FnOnce`:

```cpp
using Waiter = dyn::SmallBox<dyn::FnOnce<void() noexcept>, 32>;

Waiter w = Waiter::from([p = std::make_unique<int>(42)]() mutable noexcept {
    auto owned = std::move(p);
    // ...
});
(*std::move(w))();
```

## Building and Testing (Bazel)

Requires Bazel 9 (`9.3.2`) and a C++23 toolchain (configured via `xclang` for `x86_64-pc-windows-msvc` + `libc++` and `x86_64-unknown-linux-gnu`):

```sh
bazel test --config=release //...
bazel test --config=asan //...
```

Both `//:dyn_test` (with exceptions enabled) and `//:dyn_test_noexcept` (`-fno-exceptions`) are exercised in every test run.

## License

[MIT](LICENSE)
